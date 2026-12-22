// Encoding/BrokerGateCalls.h
//
// The calls between the identity broker and the network gate (ADR-111; Design/Platform.md, "The network gate"). The gate
// holds the sockets and no key. It adds nothing to a datagram, changes nothing in it, and reads its header alone
// (Encoding/Datagram.h, ADR-052).
//
// The gate may have been taken over by whoever sent it a datagram, so the broker takes nothing in MessageArrived for
// true but that these bytes arrived. The address is a claim until the session has shown who is there.
#pragma once

#include "Encoding/EncodingFault.h"
#include "Encoding/PeerAddress.h"
#include "Encoding/ServiceAnswer.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

/// What UDP carries at most over IPv4, as Platform/Port.h has it.
inline constexpr std::size_t GATE_DATAGRAM_BYTES_MAX = 65507;
/// One SendDatagrams, or one MessageArrived.
inline constexpr std::size_t GATE_DATAGRAMS_MAX = 64;
/// How many MessageArrived the gate leaves unanswered at once, and how many bytes their records have together. The
/// window the broker states for the gate is at least this, or the shares the gate gives each sender of it don't hold
/// (ADR-051).
inline constexpr std::size_t GATE_MESSAGES_WAITING_MAX = 256;
inline constexpr std::size_t GATE_MESSAGE_BYTES_WAITING_MAX = std::size_t{4} * 1024 * 1024;

/// Datagrams that are finished, header included. *Done* once all were handed to the platform, which promises nothing
/// about their arrival. *Busy* when there is no room, and then none was sent.
struct SendDatagrams
{
  PeerAddress address;
  std::vector<std::vector<std::uint8_t>> datagrams;

  bool operator==(const SendDatagrams&) const = default;
};

using BrokerToGate = std::variant<SendDatagrams>;

struct DatagramsSent
{
  bool operator==(const DatagramsSent&) const = default;
};

using BrokerToGateAnswer = ServiceAnswer<std::variant<DatagramsSent>>;

/// One datagram, or the pieces of one handshake message, which show without a key that they belong together, in their
/// order. Each is as it arrived. A sealed datagram shows no such thing, so it always comes alone.
struct MessageArrived
{
  PeerAddress address;
  std::vector<std::vector<std::uint8_t>> datagrams;

  bool operator==(const MessageArrived&) const = default;
};

using GateToBroker = std::variant<MessageArrived>;

/// Says only that there is room for another, and nothing about what the broker made of it.
struct MessageTaken
{
  bool operator==(const MessageTaken&) const = default;
};

using GateToBrokerAnswer = ServiceAnswer<std::variant<MessageTaken>>;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBrokerToGate(const BrokerToGate& _request) noexcept;
[[nodiscard]] std::expected<BrokerToGate, EncodingFault> ReadBrokerToGate(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBrokerToGateAnswer(const BrokerToGateAnswer& _answer) noexcept;
[[nodiscard]] std::expected<BrokerToGateAnswer, EncodingFault> ReadBrokerToGateAnswer(std::span<const std::uint8_t> _bytes) noexcept;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteGateToBroker(const GateToBroker& _request) noexcept;
[[nodiscard]] std::expected<GateToBroker, EncodingFault> ReadGateToBroker(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteGateToBrokerAnswer(const GateToBrokerAnswer& _answer) noexcept;
[[nodiscard]] std::expected<GateToBrokerAnswer, EncodingFault> ReadGateToBrokerAnswer(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
