// GateCore/Sender.h
//
// Whom a limit on one sender counts for (ADR-051). A port number is free to whoever sends, and so are the last 64 bits
// of an IPv6 address, because a network hands out 64 at once. So a sender is an IPv4 address, or the first half of an
// IPv6 one, and machines behind one address translator share what one sender may have.
#pragma once

#include "Encoding/PeerAddress.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace Neuron::GateCore
{

inline constexpr std::size_t IPV6_NETWORK_BYTES = 8;

using Sender = std::array<std::uint8_t, Encoding::PEER_ADDRESS_BYTES>;

[[nodiscard]] constexpr bool IsIpv4(const Encoding::PeerAddress& _address) noexcept
{
  for (std::size_t index = 0; index < 10; ++index)
  {
    if (_address.ipv6[index] != 0)
    {
      return false;
    }
  }
  return _address.ipv6[10] == 0xFF && _address.ipv6[11] == 0xFF;
}

[[nodiscard]] constexpr Sender SenderOf(const Encoding::PeerAddress& _address) noexcept
{
  Sender sender = _address.ipv6;
  if (!IsIpv4(_address))
  {
    for (std::size_t index = IPV6_NETWORK_BYTES; index < sender.size(); ++index)
    {
      sender[index] = 0;
    }
  }
  return sender;
}

} // namespace Neuron::GateCore
