// Encoding/BrokerGateCalls.h
//
// The calls between the identity broker and the network gate (ADR-111; Design/Platform.md, "The network gate"). The gate
// holds the sockets and no key. It adds nothing to a datagram, changes nothing in it, and reads its header alone
// (Encoding/Datagram.h, ADR-052).
//
// The gate may have been taken over by whoever sent it a datagram, so the broker takes nothing in MessageArrived for
// true but that these bytes arrived. The address is a claim until the session has shown who is there.
#pragma once

#include "Encoding/Datagram.h"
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

/// Wait at this place: whoever asks for it on the local network is answered, so that it learns this machine's address
/// and nothing else (ADR-152, "The local network"). It takes the place of an earlier one. The gate leaves a place by
/// itself after GATE_PLACE_SECONDS_MAX, so that a broker that is gone leaves nobody waiting.
struct WaitAtPlace
{
  PlaceName place{};

  bool operator==(const WaitAtPlace&) const = default;
};

/// Ask every machine on the local network for this place, again and again until LeavePlaces or
/// GATE_PLACE_SECONDS_MAX. The question goes to the port number that this gate has itself, so two machines find each
/// other when theirs are the same, which they are unless somebody chose another. Each address that answers is told
/// once, by PlaceAnswered. It takes the place of an earlier asking.
struct AskForPlace
{
  PlaceName place{};

  bool operator==(const AskForPlace&) const = default;
};

/// Neither wait nor ask any more.
struct LeavePlaces
{
  bool operator==(const LeavePlaces&) const = default;
};

using BrokerToGate = std::variant<SendDatagrams, WaitAtPlace, AskForPlace, LeavePlaces>;

/// How long the gate waits at a place or asks for one at most: a pairing's five minutes, and one more.
inline constexpr std::uint32_t GATE_PLACE_SECONDS_MAX = 360;
/// How many addresses that answered one asking are told to the broker. Two are already one too many for it.
inline constexpr std::size_t GATE_PLACE_ANSWERS_MAX = 4;

struct DatagramsSent
{
  bool operator==(const DatagramsSent&) const = default;
};

/// The gate took what was said about places. It promises nothing about who hears a question.
struct PlacesNoted
{
  bool operator==(const PlacesNoted&) const = default;
};

using BrokerToGateAnswer = ServiceAnswer<std::variant<DatagramsSent, PlacesNoted>>;

/// One datagram, or the pieces of one handshake message, which show without a key that they belong together, in their
/// order. Each is as it arrived. A sealed datagram shows no such thing, so it always comes alone.
struct MessageArrived
{
  PeerAddress address;
  std::vector<std::vector<std::uint8_t>> datagrams;

  bool operator==(const MessageArrived&) const = default;
};

/// A machine at this address says that it waits at the place the broker asks for. The address is a claim, as
/// MessageArrived's is, and whoever is on the local network can make it: the session shows who is there.
struct PlaceAnswered
{
  PlaceName place{};
  PeerAddress address;

  bool operator==(const PlaceAnswered&) const = default;
};

using GateToBroker = std::variant<MessageArrived, PlaceAnswered>;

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
