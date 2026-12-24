// WorkspaceCore/WrittenDown.cpp
#include "pch.h"
#include "WorkspaceCore/WrittenDown.h"

#include "WorkspaceCore/Entries.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace Neuron::WorkspaceCore
{
namespace
{

constexpr std::uint8_t NO_ADDRESS = 0; // the first byte of the value, and all of an identity's
constexpr std::uint8_t WITH_ADDRESS = 1;
constexpr std::size_t VALUE_BYTES = 1 + Encoding::PEER_ADDRESS_BYTES + 2;

[[nodiscard]] Merge::Value ValueOf(const std::optional<Encoding::PeerAddress>& _address) noexcept
{
  if (!_address)
  {
    return {NO_ADDRESS};
  }
  Merge::Value value;
  value.reserve(VALUE_BYTES);
  value.push_back(WITH_ADDRESS);
  value.insert(value.end(), _address->ipv6.begin(), _address->ipv6.end());
  value.push_back(static_cast<std::uint8_t>(_address->portNumber & 0xFFU));
  value.push_back(static_cast<std::uint8_t>(_address->portNumber >> 8U));
  return value;
}

/// Nothing where this is none of the two forms: then nothing counts as written down.
[[nodiscard]] std::optional<WrittenDown> WrittenIn(const Crypto::Hash256& _thing, Merge::ValueView _value) noexcept
{
  if (_value.size() == 1 && _value[0] == NO_ADDRESS)
  {
    return WrittenDown{.thing = _thing, .address = {}};
  }
  if (_value.size() != VALUE_BYTES || _value[0] != WITH_ADDRESS)
  {
    return std::nullopt;
  }
  Encoding::PeerAddress address;
  std::ranges::copy(_value.subspan(1, Encoding::PEER_ADDRESS_BYTES), address.ipv6.begin());
  address.portNumber = static_cast<std::uint16_t>(_value[VALUE_BYTES - 2] + (std::uint32_t{_value[VALUE_BYTES - 1]} << 8U));
  return address.portNumber == 0 ? std::nullopt : std::optional(WrittenDown{.thing = _thing, .address = address});
}

} // namespace

bool MarkWrittenDown(Edit& _edit, const WrittenDown& _written) noexcept
{
  if (_written.thing == Crypto::Hash256{} || (_written.address && _written.address->portNumber == 0))
  {
    return false;
  }
  _edit.Put(KeyOf(EntryKind::WrittenDown, _written.thing), ValueOf(_written.address));
  return true;
}

std::vector<WrittenDown> WrittenDownIn(const MergeDocument& _workspace) noexcept
{
  std::vector<WrittenDown> all;
  for (const Crypto::Hash256& thing : HashesOf(_workspace, EntryKind::WrittenDown))
  {
    for (const Merge::ValueView value : _workspace.ValuesAt(KeyOf(EntryKind::WrittenDown, thing)))
    {
      if (const auto written = WrittenIn(thing, value); written && !std::ranges::contains(all, *written))
      {
        all.push_back(*written);
      }
    }
  }
  return all;
}

} // namespace Neuron::WorkspaceCore
