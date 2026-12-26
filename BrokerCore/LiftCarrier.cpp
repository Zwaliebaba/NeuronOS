// BrokerCore/LiftCarrier.cpp
#include "pch.h"
#include "BrokerCore/LiftCarrier.h"
#include "Crypto/HashKind.h"
#include "BrokerCore/StoredKeyEvents.h"
#include "Encoding/KeyEvent.h"
#include "Platform/Program.h"
#include "Rules/KeyEventLog.h"

#include <algorithm>
#include <expected>
#include <iterator>
#include <ranges>
#include <set>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{
namespace
{

constexpr std::uint64_t SECOND = 1'000'000'000;
constexpr std::uint64_t MESSAGE_NANOSECONDS = 30 * SECOND;

[[nodiscard]] Crypto::Hash256 NameOf(const Encoding::SignedRecord& _event) noexcept
{
  return Crypto::HashOf(Crypto::HashKind::KeyEvent, _event.record);
}

} // namespace

std::deque<Encoding::PeerKeyEvents> LiftMessages(std::span<const Encoding::SignedRecord> _log,
                                                 std::span<const Crypto::Hash256> _lifts) noexcept
{
  // From the lifts down: the log is in an order in which each event comes after those it rests on.
  std::set<Crypto::Hash256> needed(_lifts.begin(), _lifts.end());
  std::vector<const Encoding::SignedRecord*> chosen;
  for (const Encoding::SignedRecord& event : _log | std::views::reverse)
  {
    const auto read = needed.contains(NameOf(event))
                        ? Encoding::ReadKeyEvent(event.record)
                        : std::expected<Encoding::KeyEvent, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
    if (!read)
    {
      continue;
    }
    for (const Crypto::Hash256& rested : Encoding::WhatItRestsOn(*read))
    {
      needed.insert(rested);
    }
    // The device holds its identity's inception, or nothing here would reach it. A suspension is an item of a chain,
    // and no lift rests on one.
    if (!std::holds_alternative<Encoding::Inception>(read->body) && !std::holds_alternative<Encoding::SuspendDevice>(read->body))
    {
      chosen.push_back(&event);
    }
  }
  std::deque<Encoding::PeerKeyEvents> messages;
  std::size_t byteCount = 0;
  for (const Encoding::SignedRecord* event : chosen | std::views::reverse)
  {
    const std::size_t size = event->record.size() + event->signatures.size();
    if (messages.empty() || messages.back().events.size() == Encoding::PAIRING_EVENTS_MAX ||
        byteCount + size > Encoding::PAIRING_EVENT_BYTES_MAX)
    {
      messages.emplace_back();
      byteCount = 0;
    }
    messages.back().events.push_back(*event);
    byteCount += size;
  }
  return messages;
}

LiftCarrier::LiftCarrier(ServingParts& _parts, Submit&& _submit) noexcept
  : m_parts(_parts),
    m_submit(std::move(_submit))
{
}

// ── The device that holds the lift ──

void LiftCarrier::FindLifted() noexcept
{
  const LocalIdentity& identity = m_parts.identity;
  const std::uint64_t now = m_parts.port.MonotonicNanoseconds();
  std::map<Crypto::Hash256, Carried> lifted;
  for (const Crypto::Hash256& device : identity.log.Members())
  {
    // Not a removed device, which gets nothing, and not one that is suspended as the log stands: there is no lift to
    // tell it of. A lift that accepts everything asks for no new key, and that device is heard as before.
    Encoding::LogPosition lifts = identity.log.LiftsToCite(device);
    if (device == identity.Self() || !identity.log.IsAccepted(device) || lifts.empty())
    {
      continue;
    }
    Carried carried{.lifts = std::move(lifts), .delivered = {}, .tryAtNanoseconds = now};
    if (const auto before = m_devices.find(device); before != m_devices.end() && before->second.lifts == carried.lifts)
    {
      carried = std::move(before->second);
    }
    else if (before != m_devices.end())
    {
      carried.isBusy = before->second.isBusy; // what is on its way ends first
    }
    lifted.emplace(device, std::move(carried));
  }
  m_devices = std::move(lifted);
  std::vector<Crypto::Hash256> names;
  names.reserve(m_devices.size());
  for (const auto& [device, carried] : m_devices)
  {
    names.push_back(device);
  }
  m_parts.sessions.SetLifted(names);
}

void LiftCarrier::FindSwitched() noexcept
{
  // The switches that count, and what they name: an addition that a switch brought back is named and not rested on.
  const LocalIdentity& identity = m_parts.identity;
  const Rules::JudgedLog& judged = identity.log.Judged();
  Encoding::LogPosition named;
  for (std::size_t index = 0; index < judged.events.size(); ++index)
  {
    const Rules::KeyEvent& event = judged.events[index];
    if (event.kind == Rules::KeyEventKind::Switch && judged.standings[index] == Rules::EventStanding::Counts)
    {
      named.push_back(event.id);
      named.insert(named.end(), event.hadSeen.begin(), event.hadSeen.end());
    }
  }
  std::ranges::sort(named);
  named.erase(std::ranges::unique(named).begin(), named.end());
  std::map<Crypto::Hash256, Carried> switched;
  // A device that is no device of yours hands nothing over: what it holds may be the forger's.
  if (!named.empty() && Rules::StandingOf(judged, identity.Self()).isYours)
  {
    const std::uint64_t now = m_parts.port.MonotonicNanoseconds();
    for (const Crypto::Hash256& device : identity.log.Members())
    {
      if (device == identity.Self() || !identity.log.IsAccepted(device))
      {
        continue;
      }
      Carried carried{.lifts = named, .delivered = {}, .tryAtNanoseconds = now};
      if (const auto before = m_switched.find(device); before != m_switched.end() && before->second.lifts == carried.lifts)
      {
        carried = std::move(before->second);
      }
      else if (before != m_switched.end())
      {
        carried.isBusy = before->second.isBusy; // what is on its way ends first
      }
      switched.emplace(device, std::move(carried));
    }
  }
  m_switched = std::move(switched);
  // The other end: while this device is void, the devices whose additions it kept may dial it to hand a switch over.
  std::vector<Crypto::Hash256> answered;
  if (!Rules::StandingOf(judged, identity.Self()).isYours)
  {
    answered = identity.log.ShelvedDeviceNames(SWITCHED_DEVICES_MAX);
    std::erase(answered, identity.Self());
  }
  if (answered.empty())
  {
    m_namedBySwitches.clear();
  }
  m_parts.sessions.SetSwitched(answered);
}

std::map<Crypto::Hash256, LiftCarrier::Carried>& LiftCarrier::DevicesOf(Load _load) noexcept
{
  return _load == Load::Lift ? m_devices : m_switched;
}

void LiftCarrier::Turn() noexcept
{
  if (!m_hasLooked || m_revision != m_parts.identity.log.Revision())
  {
    m_hasLooked = true;
    m_revision = m_parts.identity.log.Revision();
    FindLifted();
    FindSwitched();
  }
  const std::uint64_t now = m_parts.port.MonotonicNanoseconds();
  for (auto& [device, carried] : m_switched)
  {
    // Whether the device was heard says nothing here: one that is void answers a dial, and is no device to itself.
    if (carried.delivered != carried.lifts && !carried.isBusy && now >= carried.tryAtNanoseconds)
    {
      carried.isBusy = true;
      Read(Load::Switch, device);
    }
  }
  for (auto& [device, carried] : m_devices)
  {
    if (carried.delivered == carried.lifts || carried.isBusy)
    {
      continue;
    }
    if (now < carried.tryAtNanoseconds)
    {
      continue;
    }
    if (m_parts.sessions.WasThere(device))
    {
      // Heard as a device, so it has a working key made since. Whether it still is there is looked at again later:
      // what was heard a while ago decides nothing.
      carried.tryAtNanoseconds = now + carried.waitNanoseconds;
      continue;
    }
    {
      carried.isBusy = true;
      Read(Load::Lift, device);
    }
  }
}

std::uint64_t LiftCarrier::NextWakeNanoseconds() const noexcept
{
  std::uint64_t next = Platform::WAIT_FOREVER;
  for (const auto* devices : {&m_devices, &m_switched})
  {
    for (const auto& [device, carried] : *devices)
    {
      if (carried.delivered != carried.lifts && !carried.isBusy)
      {
        next = std::min(next, carried.tryAtNanoseconds);
      }
    }
  }
  return next;
}

void LiftCarrier::Read(Load _load, const Crypto::Hash256& _device) noexcept
{
  // The events with their signatures are the store's: the log here holds what they say, and not their bytes.
  ReadStoredKeyEvents(m_parts.port, m_parts.store, CARRIED_LOG_EVENTS_MAX, CARRIED_LOG_BYTES_MAX,
                      [this, _load, _device](StoredKeyEvents&& _events)
                      {
                        const auto carried = DevicesOf(_load).find(_device);
                        if (carried == DevicesOf(_load).end())
                        {
                          return; // the log has changed since: it is no lifted device any more
                        }
                        if (!_events)
                        {
                          End(_load, _device, false);
                          return;
                        }
                        std::deque<Encoding::PeerKeyEvents> messages = LiftMessages(*_events, carried->second.lifts);
                        if (_load == Load::Switch && messages.size() > 1)
                        {
                          // The other end looks only at what a switch names, and the switch comes last. So where there
                          // is more than one message, the switches go ahead alone: they are not taken yet, and say
                          // what of the messages that follow is theirs.
                          Encoding::PeerKeyEvents ahead;
                          for (const Encoding::PeerKeyEvents& message : messages)
                          {
                            for (const Encoding::SignedRecord& event : message.events)
                            {
                              const auto read = Encoding::ReadKeyEvent(event.record);
                              if (read && std::holds_alternative<Encoding::SwitchRootKeys>(read->body) &&
                                  ahead.events.size() < Encoding::PAIRING_EVENTS_MAX)
                              {
                                ahead.events.push_back(event);
                              }
                            }
                          }
                          if (!ahead.events.empty())
                          {
                            messages.push_front(std::move(ahead));
                          }
                        }
                        Send(_load, _device, std::move(messages));
                      });
}

void LiftCarrier::Send(Load _load, const Crypto::Hash256& _device, std::deque<Encoding::PeerKeyEvents>&& _messages) noexcept
{
  if (_messages.empty())
  {
    End(_load, _device, false); // the store does not hold the lift that the log names: tried again
    return;
  }
  auto record = Encoding::WritePeerRequest(Encoding::PeerRequest{std::move(_messages.front())});
  _messages.pop_front();
  auto onEnded =
    [this, _load, _device, rest = std::move(_messages)](Session::RequestOutcome _outcome, std::vector<std::uint8_t>&& _answer) mutable
  {
    const auto answer = Encoding::ReadPeerAnswer(_answer);
    if (_outcome != Session::RequestOutcome::Answered || !answer || !std::holds_alternative<Encoding::PeerKeyEventsTaken>(*answer))
    {
      End(_load, _device, false);
    }
    else if (rest.empty())
    {
      End(_load, _device, true);
    }
    else
    {
      Send(_load, _device, std::move(rest));
    }
  };
  const std::uint64_t deadline = m_parts.port.MonotonicNanoseconds() + MESSAGE_NANOSECONDS;
  // A lifted device is dialed as one. A switch goes to a device as a device: this end takes it for one, whatever it
  // takes itself for.
  const bool isAsked =
    record && (_load == Load::Lift ? m_parts.sessions.AskLifted(_device, std::move(*record), deadline, std::move(onEnded))
                                   : m_parts.sessions.Ask(_device, std::move(*record), deadline, std::move(onEnded)));
  if (!isAsked)
  {
    End(_load, _device, false);
  }
}

void LiftCarrier::End(Load _load, const Crypto::Hash256& _device, bool _isDelivered) noexcept
{
  const auto carried = DevicesOf(_load).find(_device);
  if (carried == DevicesOf(_load).end())
  {
    return;
  }
  carried->second.isBusy = false;
  if (_isDelivered)
  {
    carried->second.delivered = carried->second.lifts;
    return;
  }
  // Not there, or not to be reached as a lifted device because it has a new key already. Later, and further apart.
  carried->second.tryAtNanoseconds = m_parts.port.MonotonicNanoseconds() + carried->second.waitNanoseconds;
  carried->second.waitNanoseconds = std::min(carried->second.waitNanoseconds * 2, LIFT_LAST_WAIT_NANOSECONDS);
}

// ── The device that is told ──

void LiftCarrier::Receive(Encoding::PeerKeyEvents&& _sent, bool _isOfASwitch, OnDone&& _onDone) noexcept
{
  if (_isOfASwitch)
  {
    // The switches first, in the order they came in: one may be signed by the key that the one before committed to.
    const KeyLog& log = m_parts.identity.log;
    std::vector<Crypto::Hash256> committed;
    // What a switch named that came in an earlier message counts too: a switch with what it names fills several.
    std::set<Crypto::Hash256>& named = m_namedBySwitches;
    if (named.size() > SWITCH_NAMED_MAX)
    {
      named.clear();
    }
    for (const Encoding::SignedRecord& event : _sent.events)
    {
      const auto read = log.IsByTheFallbackKey(event, committed)
                          ? Encoding::ReadKeyEvent(event.record)
                          : std::expected<Encoding::KeyEvent, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
      const Encoding::SwitchRootKeys* switched = read ? std::get_if<Encoding::SwitchRootKeys>(&read->body) : nullptr;
      if (switched == nullptr)
      {
        continue;
      }
      committed.push_back(switched->nextFallbackCommitment);
      named.insert(NameOf(event));
      named.insert(read->restsOn.begin(), read->restsOn.end());
      named.insert(read->hadSeen.begin(), read->hadSeen.end());
    }
    std::erase_if(_sent.events, [&named](const Encoding::SignedRecord& _event) { return !named.contains(NameOf(_event)); });
  }
  auto events = std::make_shared<std::deque<Encoding::SignedRecord>>();
  for (Encoding::SignedRecord& event : _sent.events)
  {
    // What is held already is not kept a second time.
    if (Rules::FindEvent(m_parts.identity.log.Judged(), NameOf(event)) == Rules::NO_EVENT)
    {
      events->push_back(std::move(event));
    }
  }
  SubmitNext(events, std::make_shared<OnDone>(std::move(_onDone)));
}

void LiftCarrier::SubmitNext(const std::shared_ptr<std::deque<Encoding::SignedRecord>>& _events,
                             const std::shared_ptr<OnDone>& _onDone) noexcept
{
  if (m_parts.hasEnded)
  {
    _events->clear(); // nothing more is judged by a log that is no longer the device's
  }
  if (_events->empty())
  {
    (*_onDone)();
    return;
  }
  Encoding::SignedRecord event = std::move(_events->front());
  _events->pop_front();
  // One after the other: each is durable before the next is judged, as with those a person hands in.
  m_submit(std::move(event), [this, _events, _onDone]() { SubmitNext(_events, _onDone); });
}

} // namespace Neuron::BrokerCore
