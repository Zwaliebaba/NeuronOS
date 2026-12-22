// GateCore/HandshakePieces.h
//
// Handshake messages of which some pieces have arrived and some have not (ADR-051). This is all the gate holds between
// two datagrams on anyone's behalf, so everything here has a bound: what one sender may have begun, what all of them may
// have begun, and how long it is kept.
//
// The room a message may come to need is counted in full when its first piece arrives, and taken as the pieces come.
#pragma once

#include "Encoding/Datagram.h"
#include "Encoding/PeerAddress.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::GateCore
{

/// How many messages one sender may have begun. Beyond it the sender's oldest makes room.
inline constexpr std::size_t PIECES_PER_SENDER_MAX = 8;
/// How long the pieces of a message have to arrive, which its sender sends one right after the other.
inline constexpr std::uint64_t PIECES_KEPT_NANOSECONDS = 5'000'000'000;

/// What every piece of one message has in common.
struct PieceKey
{
  Encoding::PeerAddress address;
  std::size_t kind = 0; // the datagram's index in Encoding::Datagram
  Encoding::ConnectionId id = 0;
  Encoding::ConnectionId otherId = 0; // a reply's second one
  std::uint8_t count = 0;

  bool operator==(const PieceKey&) const = default;
};

class HandshakePieces
{
public:
  /// `_bytesMax` is what the messages that have been begun may together come to need. Beyond it the oldest makes room.
  explicit HandshakePieces(std::size_t _bytesMax) noexcept;

  /// Takes a datagram that holds piece `_index`, which is below the key's count. When that was the last one missing, hands
  /// over the datagrams of the whole message in their order, each as it arrived. A piece that is already there stays as it
  /// was.
  [[nodiscard]] std::optional<std::vector<std::vector<std::uint8_t>>>
  Add(const PieceKey& _key, std::uint8_t _index, std::span<const std::uint8_t> _datagram, std::uint64_t _nowNanoseconds) noexcept;

  /// Forgets what has been kept long enough.
  void PassTime(std::uint64_t _nowNanoseconds) noexcept;

  /// When PassTime has something to forget. The largest number there is when nothing is kept.
  [[nodiscard]] std::uint64_t NextDeadlineNanoseconds() const noexcept;

  /// What the messages that have been begun may together come to need.
  [[nodiscard]] std::size_t CountedBytes() const noexcept;

private:
  struct Begun
  {
    PieceKey key;
    std::uint64_t deadlineNanoseconds = 0;
    std::uint8_t missingCount = 0;
    std::vector<std::vector<std::uint8_t>> datagrams; // an empty one has not arrived
  };

  void MakeRoom(const PieceKey& _key) noexcept;

  std::size_t m_bytesMax;
  std::size_t m_countedBytes = 0;
  std::vector<Begun> m_begun; // the oldest first
};

} // namespace Neuron::GateCore
