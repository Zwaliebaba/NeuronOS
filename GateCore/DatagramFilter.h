// GateCore/DatagramFilter.h
//
// What becomes of a datagram that arrives, decided from its header and its sender's address, without any key of the
// device's (ADR-051; Design/Platform.md, "The network gate"). Everything handed in here was written by whoever felt like
// it.
//
//   knock     answered with a cookie, and nothing is kept
//   hello     with a cookie that holds, a piece of a message for the broker; without, answered with a new cookie
//   cookie    the broker's, if it is for a connection the broker starts and comes from where it knocks; otherwise dropped
//   reply     the same, and a piece of a message
//   finish    the same, for a connection the broker answers
//   sealed    the broker's, with whether its connection ID is one of the broker's own
//   seek      answered with a here, if the broker waits at the place it asks for (GateCore/Places.h); otherwise dropped
//   here      told to the broker, if it answers what the broker asks for and its address was not told yet
//   the rest  dropped
//
// It touches no port and reads no clock, so that every ordering can be tried in a test and the whole of it can be fuzzed.
#pragma once

#include "Crypto/SecretBytes.h"
#include "Encoding/Datagram.h"
#include "Encoding/PeerAddress.h"
#include "GateCore/CookieMaker.h"
#include "GateCore/HandshakePieces.h"
#include "GateCore/OwnConnections.h"
#include "GateCore/Places.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::GateCore
{

/// What messages that have been begun may together come to need: hellos, which anyone can begin who is at some address, and
/// the replies and finishes the broker waits for. They are apart, so that the first can't push out the second.
inline constexpr std::size_t HELLO_BYTES_MAX = std::size_t{1} << 20u;
inline constexpr std::size_t AWAITED_BYTES_MAX = std::size_t{4} << 20u;

/// How much is known of who sent a message, from the least to the most. It decides who goes first when the broker is
/// behind, and nothing else.
enum class Standing : std::uint8_t
{
  Claimed,   // nothing: the address may be made up
  Shown,     // whoever sent it receives at that address
  Connection // it carries a connection ID that the broker drew
};

/// Nothing is done, and nothing is kept.
struct Dropped
{
};

/// This datagram goes back to the address it came from. It is never larger than what arrived.
struct AnswerWith
{
  std::vector<std::uint8_t> datagram;
};

/// This goes to the broker.
struct PassOn
{
  Standing standing = Standing::Claimed;
  std::vector<std::vector<std::uint8_t>> datagrams;
};

/// A piece was kept, and others are to come.
struct Kept
{
};

/// The address this came from says that it waits at the place the broker asks for. The broker is told.
struct PlaceFound
{
  Encoding::PlaceName place{};
};

using Verdict = std::variant<Dropped, AnswerWith, PassOn, Kept, PlaceFound>;

class DatagramFilter
{
public:
  explicit DatagramFilter(Crypto::SecretBytes<COOKIE_SECRET_BYTES> _secret) noexcept;

  [[nodiscard]] Verdict Judge(const Encoding::PeerAddress& _from, std::span<const std::uint8_t> _bytes,
                              std::uint64_t _nowNanoseconds) noexcept;

  /// Learns from what the broker sends, just before it is sent.
  void NoteSent(const Encoding::Datagram& _datagram, const Encoding::PeerAddress& _to) noexcept;

  /// Forgets the pieces that have waited long enough, and says when to come back.
  void PassTime(std::uint64_t _nowNanoseconds) noexcept;
  [[nodiscard]] std::uint64_t NextDeadlineNanoseconds() const noexcept;

  /// Where this machine waits and what it asks for, as the broker says.
  [[nodiscard]] Places& LocalPlaces() noexcept;

  /// What is counted for messages that have been begun.
  [[nodiscard]] std::size_t HelloBytes() const noexcept;
  [[nodiscard]] std::size_t AwaitedBytes() const noexcept;

private:
  struct Arrival
  {
    const Encoding::PeerAddress& from;
    std::span<const std::uint8_t> bytes;
    std::uint64_t nowNanoseconds;
  };

  [[nodiscard]] Verdict JudgeKind(const Encoding::KnockDatagram& _knock, const Arrival& _arrival) noexcept;
  [[nodiscard]] Verdict JudgeKind(const Encoding::CookieDatagram& _cookie, const Arrival& _arrival) noexcept;
  [[nodiscard]] Verdict JudgeKind(const Encoding::HelloDatagram& _hello, const Arrival& _arrival) noexcept;
  [[nodiscard]] Verdict JudgeKind(const Encoding::ReplyDatagram& _reply, const Arrival& _arrival) noexcept;
  [[nodiscard]] Verdict JudgeKind(const Encoding::FinishDatagram& _finish, const Arrival& _arrival) noexcept;
  [[nodiscard]] Verdict JudgeKind(const Encoding::SealedDatagram& _sealed, const Arrival& _arrival) noexcept;

  [[nodiscard]] Verdict GiveCookie(Encoding::ConnectionId _starterId, const Arrival& _arrival) const noexcept;

  CookieMaker m_cookies;
  OwnConnections m_own;
  HandshakePieces m_hellos{HELLO_BYTES_MAX};
  HandshakePieces m_awaited{AWAITED_BYTES_MAX};
  Places m_places;
};

} // namespace Neuron::GateCore
