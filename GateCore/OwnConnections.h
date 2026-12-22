// GateCore/OwnConnections.h
//
// Which connection IDs are the broker's own, as far as this gate has seen (ADR-051). The broker draws each at random
// and its datagrams go through the gate, so the gate learns them from the headers of what it sends: from a knock and a
// hello the ID of a connection the broker starts, and from a reply that of one it answers.
//
// Someone who can't see the traffic can't guess one. So an ID that is here tells what was asked for from what a stranger
// made up: a cookie, a reply or a finish without one is dropped, and a sealed datagram with one is not held up by a flood
// of those without. It is a filter and no proof: whoever sees the traffic can copy an ID, and the broker authenticates
// everything.
#pragma once

#include "Encoding/Datagram.h"
#include "Encoding/PeerAddress.h"
#include "GateCore/Sender.h"

#include <cstddef>
#include <cstdint>
#include <map>

namespace Neuron::GateCore
{

/// How many are remembered. Beyond it the one that was used longest ago is forgotten.
inline constexpr std::size_t OWN_CONNECTIONS_MAX = 4096;
/// How many of them one sender may have made the broker answer.
inline constexpr std::size_t ANSWERED_PER_SENDER_MAX = 64;

/// Which end of the connection the broker is.
enum class OwnRole : std::uint8_t
{
  Starter,
  Answerer
};

class OwnConnections
{
public:
  /// Learns from a datagram that is about to be sent.
  void NoteSent(const Encoding::Datagram& _datagram, const Encoding::PeerAddress& _to) noexcept;

  /// Whether the broker talks to this address, in this role and under this ID.
  [[nodiscard]] bool IsAt(Encoding::ConnectionId _id, OwnRole _role, const Encoding::PeerAddress& _address) const noexcept;

  /// Whether the ID is the broker's, wherever the datagram came from: a session survives a change of address. One that is
  /// becomes the last to be forgotten.
  [[nodiscard]] bool Use(Encoding::ConnectionId _id) noexcept;

  [[nodiscard]] std::size_t Count() const noexcept;

private:
  struct Own
  {
    OwnRole role = OwnRole::Starter;
    Encoding::PeerAddress address;
    std::uint64_t lastUse = 0; // the higher, the later
  };

  using Connections = std::map<Encoding::ConnectionId, Own>;

  void Note(Encoding::ConnectionId _id, OwnRole _role, const Encoding::PeerAddress& _address) noexcept;
  void MakeRoom(OwnRole _role, const Sender& _sender) noexcept;

  Connections m_connections;
  std::uint64_t m_useCount = 0;
};

} // namespace Neuron::GateCore
