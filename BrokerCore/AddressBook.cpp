// BrokerCore/AddressBook.cpp
#include "pch.h"
#include "BrokerCore/AddressBook.h"

#include <algorithm>
#include <utility>

namespace Neuron::BrokerCore
{
namespace
{

/// How many devices may be under a pause without an address of their own: those tried at the address that names none.
constexpr std::size_t PAUSED_DEVICES_MAX = Encoding::ADDRESSED_DEVICES_MAX;

} // namespace

AddressBook::Known* AddressBook::Find(const Crypto::Hash256& _device) noexcept
{
  const auto found = m_devices.find(_device);
  return found == m_devices.end() ? nullptr : &found->second;
}

AddressBook::Known* AddressBook::FindOrAdd(const Crypto::Hash256& _device) noexcept
{
  if (Known* known = Find(_device))
  {
    return known;
  }
  // R16: a device beyond the bound is not written down. It is found when it dials.
  if (m_devices.size() >= Encoding::ADDRESSED_DEVICES_MAX + PAUSED_DEVICES_MAX)
  {
    return nullptr;
  }
  return &m_devices[_device];
}

void AddressBook::KeepHintOwnerAmong(std::span<const Crypto::Hash256> _accepted) noexcept
{
  if (m_hintOwner && std::ranges::find(_accepted, *m_hintOwner) == _accepted.end())
  {
    m_hintOwner.reset();
  }
}

void AddressBook::KeepHeardFrom(std::span<const Crypto::Hash256> _accepted) noexcept
{
  for (auto& [device, known] : m_devices)
  {
    const std::size_t droppedCount = std::erase_if(known.heard, [&_accepted](const Encoding::HeardAddress& _heard)
                                                   { return std::ranges::find(_accepted, _heard.teller) == _accepted.end(); });
    m_isChanged = m_isChanged || droppedCount != 0;
  }
}

void AddressBook::Load(const Encoding::DeviceAddresses& _kept) noexcept
{
  for (const Encoding::AddressesOfDevice& kept : _kept.devices)
  {
    Known* known = FindOrAdd(kept.device);
    if (known == nullptr)
    {
      break;
    }
    if (!kept.seen.empty())
    {
      known->seen = kept.seen.front();
    }
    known->heard.assign(kept.heard.begin(),
                        kept.heard.begin() + static_cast<std::ptrdiff_t>(std::min(kept.heard.size(), Encoding::HEARD_ADDRESSES_MAX)));
  }
}

void AddressBook::SetHint(const std::optional<Encoding::PeerAddress>& _address) noexcept
{
  m_hint = _address;
}

void AddressBook::Retain(const std::function<bool(const Crypto::Hash256&)>& _isKept) noexcept
{
  const std::size_t before = m_devices.size();
  std::erase_if(m_devices, [&_isKept](const auto& _known) { return !_isKept(_known.first); });
  // And what such a device passed on: it is no device of yours any more.
  std::size_t droppedCount = 0;
  for (auto& [device, known] : m_devices)
  {
    droppedCount += std::erase_if(known.heard, [&_isKept](const Encoding::HeardAddress& _heard) { return !_isKept(_heard.teller); });
  }
  if (m_devices.size() != before || droppedCount != 0)
  {
    m_isChanged = true;
    ++m_seenNumber;
  }
}

std::vector<Encoding::PeerAddress> AddressBook::Candidates(const Crypto::Hash256& /*_device*/, const Known* _known) const noexcept
{
  std::vector<Encoding::PeerAddress> candidates;
  if (_known != nullptr)
  {
    if (_known->seen)
    {
      candidates.push_back(*_known->seen);
    }
    for (const Encoding::HeardAddress& heard : _known->heard)
    {
      if (std::ranges::find(candidates, heard.address) == candidates.end())
      {
        candidates.push_back(heard.address);
      }
    }
  }
  // The address that names no device, last, and only until a session has proved which device is there. Last and not
  // only where nothing else is known: it is how a person says where a device is now, when what was kept is old.
  if (m_hint && !m_hintOwner && std::ranges::find(candidates, *m_hint) == candidates.end())
  {
    candidates.push_back(*m_hint);
  }
  return candidates;
}

bool AddressBook::HasAddressFor(const Crypto::Hash256& _device) const noexcept
{
  const auto found = m_devices.find(_device);
  return !Candidates(_device, found == m_devices.end() ? nullptr : &found->second).empty();
}

std::optional<Encoding::PeerAddress> AddressBook::First(const Crypto::Hash256& _device) const noexcept
{
  const auto found = m_devices.find(_device);
  const std::vector<Encoding::PeerAddress> candidates = Candidates(_device, found == m_devices.end() ? nullptr : &found->second);
  return candidates.empty() ? std::nullopt : std::optional(candidates.front());
}

std::optional<Encoding::PeerAddress> AddressBook::Dial(const Crypto::Hash256& _device, std::uint64_t _nowNanoseconds) noexcept
{
  const Known* held = Find(_device);
  const std::vector<Encoding::PeerAddress> candidates = Candidates(_device, held);
  if (candidates.empty() || (held != nullptr && _nowNanoseconds < held->nextDialNanoseconds))
  {
    return std::nullopt;
  }
  // The allowance fills by one every so often, up to its bound.
  if (_nowNanoseconds >= m_allowanceAtNanoseconds + DIAL_ALLOWANCE_NANOSECONDS)
  {
    const std::uint64_t gained = (_nowNanoseconds - m_allowanceAtNanoseconds) / DIAL_ALLOWANCE_NANOSECONDS;
    m_allowance = static_cast<std::uint32_t>(std::min<std::uint64_t>(DIAL_ALLOWANCE_MAX, m_allowance + gained));
    m_allowanceAtNanoseconds =
      m_allowance == DIAL_ALLOWANCE_MAX ? _nowNanoseconds : m_allowanceAtNanoseconds + gained * DIAL_ALLOWANCE_NANOSECONDS;
  }
  if (m_allowance == 0)
  {
    return std::nullopt;
  }
  Known* known = FindOrAdd(_device);
  if (known == nullptr)
  {
    return std::nullopt;
  }
  if (m_allowance == DIAL_ALLOWANCE_MAX)
  {
    m_allowanceAtNanoseconds = _nowNanoseconds;
  }
  --m_allowance;
  // Until the try has ended, no other begins: the pause is set as if it had failed, and a session that proves the
  // device takes it away.
  known->nextDialNanoseconds = _nowNanoseconds + DIAL_PAUSE_FIRST_NANOSECONDS;
  return candidates[known->turn % candidates.size()];
}

void AddressBook::NoteFailed(const Crypto::Hash256& _device, std::uint64_t _nowNanoseconds) noexcept
{
  Known* known = FindOrAdd(_device);
  if (known == nullptr)
  {
    return;
  }
  std::uint64_t pause = DIAL_PAUSE_FIRST_NANOSECONDS;
  for (std::uint32_t count = 0; count < known->failedCount && pause < DIAL_PAUSE_LAST_NANOSECONDS; ++count)
  {
    pause *= 2;
  }
  known->nextDialNanoseconds = _nowNanoseconds + std::min(pause, DIAL_PAUSE_LAST_NANOSECONDS);
  known->failedCount = std::min<std::uint32_t>(known->failedCount + 1, 64);
  ++known->turn;
}

void AddressBook::NoteSeen(const Crypto::Hash256& _device, const Encoding::PeerAddress& _address) noexcept
{
  Known* known = FindOrAdd(_device);
  if (known == nullptr || _address.portNumber == 0)
  {
    return;
  }
  known->nextDialNanoseconds = 0;
  known->failedCount = 0;
  known->turn = 0;
  if (m_hint == _address)
  {
    m_hintOwner = _device;
  }
  else if (m_hintOwner == _device)
  {
    m_hintOwner.reset();
  }
  if (known->seen != _address)
  {
    // Another device that was seen there keeps it: one answer must not take the only way to it away for good. A device
    // that moved is found elsewhere, and until then the address costs a try at the longest pause.
    known->seen = _address;
    // What was passed on and is the same says nothing more now.
    std::erase_if(known->heard, [&_address](const Encoding::HeardAddress& _heard) { return _heard.address == _address; });
    m_isChanged = true;
    ++m_seenNumber;
  }
}

void AddressBook::NoteLocked(const Crypto::Hash256& _device) noexcept
{
  if (Known* known = Find(_device))
  {
    ++known->turn; // the pause that began with the try stands
  }
  GiveBack();
}

void AddressBook::GiveBack() noexcept
{
  m_allowance = std::min(m_allowance + 1, DIAL_ALLOWANCE_MAX);
}

bool AddressBook::HasAny() const noexcept
{
  return m_hint.has_value() ||
         std::ranges::any_of(m_devices, [](const auto& _known) { return _known.second.seen || !_known.second.heard.empty(); });
}

void AddressBook::NoteHeard(const Crypto::Hash256& _teller, const Crypto::Hash256& _device, const Encoding::PeerAddress& _address) noexcept
{
  if (_address.portNumber == 0)
  {
    return;
  }
  Known* known = FindOrAdd(_device);
  if (known == nullptr || known->seen == _address)
  {
    return;
  }
  if (!known->heard.empty() && known->heard.front().teller == _teller && known->heard.front().address == _address)
  {
    return;
  }
  // The newest first, and each teller once: one teller can't fill the places of the others.
  std::erase_if(known->heard, [&_teller](const Encoding::HeardAddress& _heard) { return _heard.teller == _teller; });
  known->heard.insert(known->heard.begin(), Encoding::HeardAddress{.teller = _teller, .address = _address});
  if (known->heard.size() > Encoding::HEARD_ADDRESSES_MAX)
  {
    known->heard.resize(Encoding::HEARD_ADDRESSES_MAX);
  }
  m_isChanged = true;
}

std::vector<Encoding::AddressOfDevice> AddressBook::Seen() const noexcept
{
  std::vector<Encoding::AddressOfDevice> seen;
  for (const auto& [device, known] : m_devices)
  {
    if (known.seen && seen.size() < Encoding::PEER_ADDRESSES_MAX)
    {
      seen.push_back({.device = device, .address = *known.seen});
    }
  }
  return seen;
}

std::uint64_t AddressBook::SeenNumber() const noexcept
{
  return m_seenNumber;
}

bool AddressBook::IsChanged() const noexcept
{
  return m_isChanged;
}

void AddressBook::MarkChanged() noexcept
{
  m_isChanged = true;
}

std::optional<Encoding::DeviceAddresses> AddressBook::TakeChanged() noexcept
{
  if (!std::exchange(m_isChanged, false))
  {
    return std::nullopt;
  }
  Encoding::DeviceAddresses kept;
  for (const auto& [device, known] : m_devices)
  {
    if ((known.seen || !known.heard.empty()) && kept.devices.size() < Encoding::ADDRESSED_DEVICES_MAX)
    {
      Encoding::AddressesOfDevice& one = kept.devices.emplace_back();
      one.device = device;
      if (known.seen)
      {
        one.seen.push_back(*known.seen);
      }
      one.heard = known.heard;
    }
  }
  return kept;
}

} // namespace Neuron::BrokerCore
