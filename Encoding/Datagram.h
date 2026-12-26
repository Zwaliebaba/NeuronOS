// Encoding/Datagram.h
//
// What two machines send each other over UDP, as far as it can be read without a key (ADR-052). There are six kinds:
//
//   knock    starter to answerer   is anybody there? As large as a datagram gets, so that no answer is larger
//   cookie   answerer to starter   what a machine at the claimed address has to show from here on
//   hello    starter to answerer   the first message of the handshake, in pieces, each with the cookie
//   reply    answerer to starter   its second message, in pieces
//   finish   starter to answerer   its third message, in pieces
//   sealed   both ways             everything after that, encrypted and authenticated one datagram at a time
//
// The network gate reads these headers and nothing below them (Design/Platform.md, "The network gate"). It puts the
// pieces of a handshake message together. It never does that for a sealed datagram: what a sealed datagram holds a
// part of, only the broker can tell, after it has checked that the datagram is authentic.
#pragma once

#include "Crypto/ChaCha20Poly1305.h"
#include "Encoding/EncodingFault.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t DATAGRAM_VERSION = 1;
/// The largest payload that is sent over UDP: it gets through every link that carries IPv6.
inline constexpr std::size_t DATAGRAM_BYTES_MAX = 1200;
inline constexpr std::size_t COOKIE_BYTES = 32;

/// The version, the kind and the connection ID, with which every datagram begins.
inline constexpr std::size_t DATAGRAM_HEAD_BYTES = 2 + 1 + 8;
inline constexpr std::size_t PIECE_PLACE_BYTES = 2;
inline constexpr std::size_t KNOCK_PADDING_BYTES = DATAGRAM_BYTES_MAX - DATAGRAM_HEAD_BYTES;
inline constexpr std::size_t COOKIE_DATAGRAM_BYTES = DATAGRAM_HEAD_BYTES + COOKIE_BYTES;
/// The name of a place at which two machines look for each other (ADR-152), and a datagram that asks for one or answers.
inline constexpr std::size_t PLACE_NAME_BYTES = 16;
inline constexpr std::size_t PLACE_DATAGRAM_BYTES = DATAGRAM_HEAD_BYTES + PLACE_NAME_BYTES;
/// All a sealed datagram has in front of its sealed bytes, and what is authenticated with them.
inline constexpr std::size_t SEALED_HEADER_BYTES = DATAGRAM_HEAD_BYTES + 1 + 8;

/// What a full piece of each handshake message holds. Every piece but a message's last one is full.
inline constexpr std::size_t HELLO_PIECE_BYTES = DATAGRAM_BYTES_MAX - DATAGRAM_HEAD_BYTES - COOKIE_BYTES - PIECE_PLACE_BYTES;
inline constexpr std::size_t REPLY_PIECE_BYTES = DATAGRAM_BYTES_MAX - DATAGRAM_HEAD_BYTES - 8 - PIECE_PLACE_BYTES;
inline constexpr std::size_t FINISH_PIECE_BYTES = DATAGRAM_BYTES_MAX - DATAGRAM_HEAD_BYTES - PIECE_PLACE_BYTES;
/// A hello holds two keys made for one session and nothing else. The other two messages also hold a certificate.
inline constexpr std::uint8_t HELLO_PIECES_MAX = 2;
inline constexpr std::uint8_t REPLY_PIECES_MAX = 32;
inline constexpr std::uint8_t FINISH_PIECES_MAX = 32;

/// What a sealed datagram holds, before it is sealed.
inline constexpr std::size_t SEALED_CONTENT_BYTES_MAX = DATAGRAM_BYTES_MAX - SEALED_HEADER_BYTES - Crypto::AEAD_TAG_BYTES;

/// Names one end's side of a connection. Each end draws its own from the platform's generator, and it is never zero.
using ConnectionId = std::uint64_t;
/// Made and checked by the gate that gives it out. To everyone else it is only bytes.
using Cookie = std::array<std::uint8_t, COOKIE_BYTES>;
/// To whoever has not been told what it was made from, it is only bytes.
using PlaceName = std::array<std::uint8_t, PLACE_NAME_BYTES>;

/// Which piece of a handshake message this is, from zero, and how many there are.
struct PiecePlace
{
  std::uint8_t index = 0;
  std::uint8_t count = 0;

  bool operator==(const PiecePlace&) const = default;
};

// Each kind's first field is the connection ID in the datagram's head: the receiver's, or the starter's own while the
// answerer has none. The spans are views of the bytes that were read, or of what is to be written.

struct KnockDatagram
{
  ConnectionId starterId = 0;
};

struct CookieDatagram
{
  ConnectionId starterId = 0;
  Cookie cookie{};
};

struct HelloDatagram
{
  ConnectionId starterId = 0;
  Cookie cookie{};
  PiecePlace place;
  std::span<const std::uint8_t> piece;
};

struct ReplyDatagram
{
  ConnectionId starterId = 0;
  ConnectionId answererId = 0;
  PiecePlace place;
  std::span<const std::uint8_t> piece;
};

struct FinishDatagram
{
  ConnectionId answererId = 0;
  PiecePlace place;
  std::span<const std::uint8_t> piece;
};

struct SealedDatagram
{
  ConnectionId receiverId = 0;
  std::uint8_t keyPhase = 0;            // which of the connection's keys, counted from zero and starting over after 255
  std::uint64_t number = 0;             // of the datagram under that key, and the cipher's nonce
  std::span<const std::uint8_t> sealed; // with its tag
};

/// Asks every machine that hears it whether it waits at a place (ADR-152, "The local network"). The first field is a
/// number the asker drew for this asking, where the other kinds have a connection ID. It names no connection.
struct SeekDatagram
{
  ConnectionId askingId = 0;
  PlaceName place{};
};

/// The answer of the machine that waits there, to the address the question came from. It is as long as the question.
struct HereDatagram
{
  ConnectionId askingId = 0; // as the question had it
  PlaceName place{};
};

// A kind's number on the wire is its position here, from one. New kinds come last, so that none changes its number.
using Datagram =
  std::variant<KnockDatagram, CookieDatagram, HelloDatagram, ReplyDatagram, FinishDatagram, SealedDatagram, SeekDatagram, HereDatagram>;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteDatagram(const Datagram& _datagram) noexcept;
/// What is read views `_bytes`.
[[nodiscard]] std::expected<Datagram, EncodingFault> ReadDatagram(std::span<const std::uint8_t> _bytes) noexcept;

/// The first bytes of a sealed datagram, for the cipher to authenticate. `_datagram.sealed` is not looked at.
[[nodiscard]] std::array<std::uint8_t, SEALED_HEADER_BYTES> SealedHeader(const SealedDatagram& _datagram) noexcept;

} // namespace Neuron::Encoding
