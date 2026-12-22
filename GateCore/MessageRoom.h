// GateCore/MessageRoom.h
//
// Which messages go to the broker when more arrive than it can take (ADR-051). The broker takes a stated number at once.
// The gate keeps no queue of its own: a message there is no room for is dropped, as the network may drop any datagram,
// and whoever sent it sends it again.
//
// So that nobody takes all the room, one sender has a share at most, and so has everything from addresses that may be
// made up, and everything from those that have shown no more than that they are there. What is left over by both is for
// the broker's own connections.
#pragma once

#include "Encoding/BrokerGateCalls.h"
#include "Encoding/PeerAddress.h"
#include "GateCore/DatagramFilter.h"
#include "GateCore/Sender.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>

namespace Neuron::GateCore
{

/// How many messages of each standing may be with the broker at once.
inline constexpr std::size_t CLAIMED_MESSAGES_MAX = Encoding::GATE_MESSAGES_WAITING_MAX / 4;
inline constexpr std::size_t SHOWN_MESSAGES_MAX = Encoding::GATE_MESSAGES_WAITING_MAX / 4;
/// And how many of one sender: of messages without a connection of the broker's, and of all its messages.
inline constexpr std::size_t SENDER_MESSAGES_WITHOUT_CONNECTION_MAX = 16;
inline constexpr std::size_t SENDER_MESSAGES_MAX = Encoding::GATE_MESSAGES_WAITING_MAX / 2;

class MessageRoom
{
public:
  /// A message that is with the broker, for giving its room back.
  struct Place
  {
    Sender sender{};
    Standing standing = Standing::Claimed;
    std::size_t bytes = 0;
  };

  /// Whether a message may go to the broker now.
  [[nodiscard]] bool HasRoom(const Place& _place) const noexcept;

  void Take(const Place& _place) noexcept;
  /// The broker has answered a message that took this.
  void GiveBack(const Place& _place) noexcept;

  [[nodiscard]] std::size_t MessageCount() const noexcept;

private:
  struct Share
  {
    std::size_t messages = 0;
    std::size_t withoutConnection = 0;
  };

  std::array<std::size_t, 3> m_ofStanding{};
  std::map<Sender, Share> m_ofSender; // of those that have a message there, and no others
  std::size_t m_messageCount = 0;
  std::size_t m_bytes = 0;
};

} // namespace Neuron::GateCore
