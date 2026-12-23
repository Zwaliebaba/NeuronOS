// BrokerCore/LiftCarrier.cpp
#include "pch.h"
#include "BrokerCore/LiftCarrier.h"
#include "Crypto/HashKind.h"
#include "Encoding/BrokerStoreCalls.h"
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
constexpr std::uint32_t EVENTS_ANSWER_BYTES_MAX = std::uint32_t{16} * 1024 * 1024;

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

void LiftCarrier::Turn() noexcept
{
  if (!m_hasLooked || m_revision != m_parts.identity.log.Revision())
  {
    m_hasLooked = true;
    m_revision = m_parts.identity.log.Revision();
    FindLifted();
  }
  const std::uint64_t now = m_parts.port.MonotonicNanoseconds();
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
      auto reading = std::make_shared<Reading>();
      reading->device = device;
      Read(std::move(reading));
    }
  }
}

std::uint64_t LiftCarrier::NextWakeNanoseconds() const noexcept
{
  std::uint64_t next = Platform::WAIT_FOREVER;
  for (const auto& [device, carried] : m_devices)
  {
    if (carried.delivered != carried.lifts && !carried.isBusy)
    {
      next = std::min(next, carried.tryAtNanoseconds);
    }
  }
  return next;
}

void LiftCarrier::Read(std::shared_ptr<Reading> _reading) noexcept
{
  // The events with their signatures are the store's: the log here holds what they say, and not their bytes.
  auto record = Encoding::WriteBrokerToStore(Encoding::BrokerToStore{Encoding::ReadKeyEvents{_reading->events.size()}});
  m_parts.store.Call(std::move(record).value_or(std::vector<std::uint8_t>{}), EVENTS_ANSWER_BYTES_MAX,
                     m_parts.port.MonotonicNanoseconds() + MESSAGE_NANOSECONDS,
                     [this, reading = std::move(_reading)](CallResult&& _result) mutable
                     {
                       const auto* bytes = std::get_if<std::vector<std::uint8_t>>(&_result);
                       auto answer = bytes != nullptr ? Encoding::ReadBrokerToStoreAnswer(*bytes)
                                                      : std::expected<Encoding::BrokerToStoreAnswer, Encoding::EncodingFault>(
                                                          std::unexpected(Encoding::EncodingFault::Truncated));
                       auto* read = answer && answer->outcome == PCode::Outcome::Done && answer->results
                                      ? std::get_if<Encoding::KeyEventsRead>(&*answer->results)
                                      : nullptr;
                       if (read == nullptr || (read->events.empty() && !read->isLast) ||
                           reading->events.size() + read->events.size() > CARRIED_LOG_EVENTS_MAX)
                       {
                         End(reading->device, false);
                         return;
                       }
                       std::ranges::move(read->events, std::back_inserter(reading->events));
                       if (!read->isLast)
                       {
                         Read(std::move(reading));
                         return;
                       }
                       const auto carried = m_devices.find(reading->device);
                       if (carried == m_devices.end())
                       {
                         return; // the log has changed since: it is no lifted device any more
                       }
                       Send(reading->device, LiftMessages(reading->events, carried->second.lifts));
                     });
}

void LiftCarrier::Send(const Crypto::Hash256& _device, std::deque<Encoding::PeerKeyEvents>&& _messages) noexcept
{
  if (_messages.empty())
  {
    End(_device, false); // the store does not hold the lift that the log names: tried again
    return;
  }
  auto record = Encoding::WritePeerRequest(Encoding::PeerRequest{std::move(_messages.front())});
  _messages.pop_front();
  const bool isAsked =
    record &&
    m_parts.sessions.AskLifted(
      _device, std::move(*record), m_parts.port.MonotonicNanoseconds() + MESSAGE_NANOSECONDS,
      [this, _device, rest = std::move(_messages)](Session::RequestOutcome _outcome, std::vector<std::uint8_t>&& _answer) mutable
      {
        const auto answer = Encoding::ReadPeerAnswer(_answer);
        if (_outcome != Session::RequestOutcome::Answered || !answer || !std::holds_alternative<Encoding::PeerKeyEventsTaken>(*answer))
        {
          End(_device, false);
        }
        else if (rest.empty())
        {
          End(_device, true);
        }
        else
        {
          Send(_device, std::move(rest));
        }
      });
  if (!isAsked)
  {
    End(_device, false);
  }
}

void LiftCarrier::End(const Crypto::Hash256& _device, bool _isDelivered) noexcept
{
  const auto carried = m_devices.find(_device);
  if (carried == m_devices.end())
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

void LiftCarrier::Receive(Encoding::PeerKeyEvents&& _sent, OnDone&& _onDone) noexcept
{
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
