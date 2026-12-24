// Encoding/AddressText.cpp
#include "pch.h"
#include "Encoding/AddressText.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace Neuron::Encoding
{
namespace
{

constexpr std::size_t IPV6_GROUP_COUNT = 8;
constexpr std::size_t IPV4_PART_COUNT = 4;

/// A decimal number of at most `_max`, written in its one way.
[[nodiscard]] std::optional<std::uint32_t> ReadDecimal(std::string_view _text, std::uint32_t _max) noexcept
{
  if (_text.empty() || _text.size() > 5 || (_text.size() > 1 && _text.front() == '0'))
  {
    return std::nullopt;
  }
  std::uint32_t value = 0;
  for (const char character : _text)
  {
    if (character < '0' || character > '9')
    {
      return std::nullopt;
    }
    value = value * 10 + static_cast<std::uint32_t>(character - '0');
  }
  return value <= _max ? std::optional(value) : std::nullopt;
}

/// One group of an IPv6 address: one to four hexadecimal digits.
[[nodiscard]] std::optional<std::uint32_t> ReadGroup(std::string_view _text) noexcept
{
  if (_text.empty() || _text.size() > 4)
  {
    return std::nullopt;
  }
  std::uint32_t value = 0;
  for (const char character : _text)
  {
    std::uint32_t digit = 0;
    if (character >= '0' && character <= '9')
    {
      digit = static_cast<std::uint32_t>(character - '0');
    }
    else if (character >= 'a' && character <= 'f')
    {
      digit = static_cast<std::uint32_t>(character - 'a') + 10;
    }
    else if (character >= 'A' && character <= 'F')
    {
      digit = static_cast<std::uint32_t>(character - 'A') + 10;
    }
    else
    {
      return std::nullopt;
    }
    value = value * 16 + digit;
  }
  return value;
}

/// Takes what comes before the next `_separator`, or the rest, out of the front of `_text`. Says whether there was a
/// separator, so that something has to follow.
bool TakePart(std::string_view& _text, char _separator, std::string_view& _outPart) noexcept
{
  const std::size_t end = _text.find(_separator);
  _outPart = _text.substr(0, end);
  _text.remove_prefix(end == std::string_view::npos ? _text.size() : end + 1);
  return end != std::string_view::npos;
}

[[nodiscard]] bool ReadIpv4(std::string_view _text, PeerAddress& _outAddress) noexcept
{
  _outAddress.ipv6[10] = 0xFF;
  _outAddress.ipv6[11] = 0xFF;
  for (std::size_t index = 0; index < IPV4_PART_COUNT; ++index)
  {
    std::string_view part;
    const bool goesOn = TakePart(_text, '.', part);
    const auto value = ReadDecimal(part, 255);
    if (!value || goesOn != (index + 1 < IPV4_PART_COUNT))
    {
      return false;
    }
    _outAddress.ipv6[12 + index] = static_cast<std::uint8_t>(*value);
  }
  return true;
}

/// Groups with a colon between them, or none at all.
[[nodiscard]] bool ReadGroups(std::string_view _text, std::array<std::uint32_t, IPV6_GROUP_COUNT>& _outGroups,
                              std::size_t& _outCount) noexcept
{
  _outCount = 0;
  bool goesOn = !_text.empty();
  while (goesOn)
  {
    std::string_view part;
    goesOn = TakePart(_text, ':', part);
    const auto group = ReadGroup(part);
    if (!group || _outCount == IPV6_GROUP_COUNT)
    {
      return false;
    }
    _outGroups[_outCount++] = *group;
  }
  return true;
}

[[nodiscard]] bool ReadIpv6(std::string_view _text, PeerAddress& _outAddress) noexcept
{
  // Groups before `::` count from the front and those after it from the back. Without one there are eight.
  const std::size_t gap = _text.find("::");
  std::array<std::uint32_t, IPV6_GROUP_COUNT> front{};
  std::array<std::uint32_t, IPV6_GROUP_COUNT> back{};
  std::size_t frontCount = 0;
  std::size_t backCount = 0;
  if (!ReadGroups(_text.substr(0, gap), front, frontCount))
  {
    return false;
  }
  if (gap == std::string_view::npos)
  {
    if (frontCount != IPV6_GROUP_COUNT)
    {
      return false;
    }
  }
  else if (!ReadGroups(_text.substr(gap + 2), back, backCount) || frontCount + backCount >= IPV6_GROUP_COUNT)
  {
    return false;
  }
  for (std::size_t index = 0; index < backCount; ++index)
  {
    front[IPV6_GROUP_COUNT - backCount + index] = back[index];
  }
  for (std::size_t index = 0; index < IPV6_GROUP_COUNT; ++index)
  {
    _outAddress.ipv6[2 * index] = static_cast<std::uint8_t>(front[index] >> 8u);
    _outAddress.ipv6[2 * index + 1] = static_cast<std::uint8_t>(front[index] & 0xFFu);
  }
  return true;
}

} // namespace

std::optional<PeerAddress> ReadAddressText(std::string_view _text) noexcept
{
  PeerAddress address;
  std::string_view numberText;
  if (_text.starts_with('['))
  {
    const std::size_t end = _text.find("]:");
    if (end == std::string_view::npos || !ReadIpv6(_text.substr(1, end - 1), address))
    {
      return std::nullopt;
    }
    numberText = _text.substr(end + 2);
  }
  else
  {
    std::string_view host;
    if (!TakePart(_text, ':', host) || !ReadIpv4(host, address))
    {
      return std::nullopt;
    }
    numberText = _text;
  }
  const auto number = ReadDecimal(numberText, 0xFFFF);
  if (!number || *number == 0)
  {
    return std::nullopt;
  }
  address.portNumber = static_cast<std::uint16_t>(*number);
  return address;
}

} // namespace Neuron::Encoding
