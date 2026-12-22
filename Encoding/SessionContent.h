// Encoding/SessionContent.h
//
// What a sealed datagram holds once it is opened, and what the null handshake says (ADR-052). A message between two
// machines is a request or the answer to one. It is cut into pieces, each datagram carries as many items as fit, and
// the other end says which datagrams arrived.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/Datagram.h"
#include "Encoding/EncodingFault.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t SESSION_GREETING_VERSION = 1;

/// The largest request or answer a session carries: a call at its ceiling with its credentials and signatures.
inline constexpr std::size_t SESSION_MESSAGE_BYTES_MAX = std::size_t{24} * 1024 * 1024;
/// What is in a sealed datagram beside the bytes of a piece that fills it: the count of items, the item's kind, the
/// message's name, the piece's index and count, and the length.
inline constexpr std::size_t MESSAGE_PIECE_OVERHEAD_BYTES = 4 + 1 + 1 + 8 + 4 + 4 + 4;
/// What every piece of a message holds, except the last.
inline constexpr std::size_t MESSAGE_PIECE_BYTES = SEALED_CONTENT_BYTES_MAX - MESSAGE_PIECE_OVERHEAD_BYTES;
inline constexpr std::uint32_t MESSAGE_PIECES_MAX =
  static_cast<std::uint32_t>((SESSION_MESSAGE_BYTES_MAX + MESSAGE_PIECE_BYTES - 1) / MESSAGE_PIECE_BYTES);
inline constexpr std::size_t ARRIVED_RANGES_MAX = 16;

/// Datagrams from the first to the last number, both included.
struct NumberRange
{
  std::uint64_t first = 0;
  std::uint64_t last = 0;

  bool operator==(const NumberRange&) const = default;
};

/// Which datagrams have arrived, in ascending order, with a gap between any two ranges.
struct ArrivedDatagrams
{
  std::vector<NumberRange> ranges;

  bool operator==(const ArrivedDatagrams&) const = default;
};

/// Asks for a sign of life, which the answer to any datagram but a bare ArrivedDatagrams is.
struct Ping
{
  bool operator==(const Ping&) const = default;
};

/// Whoever asks numbers its requests, from zero on, once for each connection. An answer has its request's number.
struct MessageName
{
  bool isAnswer = false;
  std::uint64_t number = 0;

  auto operator<=>(const MessageName&) const = default;
};

struct MessagePiece
{
  MessageName message;
  std::uint32_t index = 0;
  std::uint32_t count = 0;
  std::vector<std::uint8_t> bytes;

  bool operator==(const MessagePiece&) const = default;
};

/// The sender gives this message up. Pieces that are missing will not come.
struct Withdrawal
{
  MessageName message;

  bool operator==(const Withdrawal&) const = default;
};

using SessionItem = std::variant<ArrivedDatagrams, Ping, MessagePiece, Withdrawal>;

struct SessionContent
{
  std::vector<SessionItem> items;

  bool operator==(const SessionContent&) const = default;
};

/// What all three messages of the null handshake hold: that there is no encryption, which the version says, and who
/// the sender claims to be. The real handshake begins with another version, so neither is taken for the other.
struct SessionGreeting
{
  Crypto::Hash256 device{};

  bool operator==(const SessionGreeting&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteSessionContent(const SessionContent& _content) noexcept;
[[nodiscard]] std::expected<SessionContent, EncodingFault> ReadSessionContent(std::span<const std::uint8_t> _bytes) noexcept;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteSessionGreeting(const SessionGreeting& _greeting) noexcept;
[[nodiscard]] std::expected<SessionGreeting, EncodingFault> ReadSessionGreeting(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
