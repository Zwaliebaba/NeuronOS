// Platform/UdpAddress.h
//
// Where a datagram goes or came from: an IPv6 address and a UDP port number (AGENTS.md R24; ADR-025). An IPv4 address
// is held IPv4-mapped (::ffff:a.b.c.d), so one type and one socket serve both, and nothing above the port says which
// of the two a peer uses.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace Neuron::Platform
{

inline constexpr std::size_t IPV6_ADDRESS_BYTES = 16;
inline constexpr std::size_t IPV4_ADDRESS_BYTES = 4;

/// R8: a public aggregate, so plain fields.
struct UdpAddress
{
  std::array<std::uint8_t, IPV6_ADDRESS_BYTES> ipv6{}; // in network order, as written
  std::uint16_t portNumber = 0;                        // a number, not bytes: the port puts it in network order

  [[nodiscard]] friend constexpr bool operator==(const UdpAddress&, const UdpAddress&) noexcept = default;
};

/// An IPv4 address and port number, held IPv4-mapped.
[[nodiscard]] constexpr UdpAddress Ipv4Address(const std::array<std::uint8_t, IPV4_ADDRESS_BYTES>& _octets,
                                               std::uint16_t _portNumber) noexcept
{
  UdpAddress address{};
  address.ipv6[10] = 0xFF;
  address.ipv6[11] = 0xFF;
  for (std::size_t index = 0; index < IPV4_ADDRESS_BYTES; ++index)
    address.ipv6[12 + index] = _octets[index];
  address.portNumber = _portNumber;
  return address;
}

/// Whether an address is an IPv4 address held IPv4-mapped.
[[nodiscard]] constexpr bool IsIpv4(const UdpAddress& _address) noexcept
{
  for (std::size_t index = 0; index < 10; ++index)
    if (_address.ipv6[index] != 0)
      return false;
  return _address.ipv6[10] == 0xFF && _address.ipv6[11] == 0xFF;
}

} // namespace Neuron::Platform
