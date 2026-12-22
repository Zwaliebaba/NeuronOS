// Encoding/PeerAddress.h
//
// Where a machine is reached, as the identity broker, the session and the network gate name it to each other. It says
// what Platform/UdpAddress.h says, which Encoding can't include.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace Neuron::Encoding
{

inline constexpr std::size_t PEER_ADDRESS_BYTES = 16;

struct PeerAddress
{
  std::array<std::uint8_t, PEER_ADDRESS_BYTES> ipv6{}; // in network order; an IPv4 address is held IPv4-mapped
  std::uint16_t portNumber = 0;                        // never zero

  bool operator==(const PeerAddress&) const = default;
};

} // namespace Neuron::Encoding
