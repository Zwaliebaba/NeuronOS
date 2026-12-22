// Session/OutgoingMessage.h
//
// A request or an answer on its way out: its bytes, and which pieces have left, arrived, or have to be sent again.
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::Session
{

class OutgoingMessage
{
public:
  /// `_bytes` has at least one byte and at most SESSION_MESSAGE_BYTES_MAX.
  OutgoingMessage(std::vector<std::uint8_t>&& _bytes, std::uint64_t _deadlineNanoseconds) noexcept;

  [[nodiscard]] std::size_t SizeBytes() const noexcept;
  [[nodiscard]] std::uint32_t PieceCount() const noexcept;
  [[nodiscard]] std::span<const std::uint8_t> Piece(std::uint32_t _index) const noexcept;
  [[nodiscard]] std::uint64_t DeadlineNanoseconds() const noexcept;

  /// The piece to send next, or none when every piece is on its way or there.
  [[nodiscard]] std::optional<std::uint32_t> NextPiece() const noexcept;
  /// NextPiece has been put into a datagram.
  void OnSent() noexcept;
  void OnArrived(std::uint32_t _index) noexcept;
  /// The piece may be lost, and is sent again unless it has arrived or is to be sent already.
  void OnLost(std::uint32_t _index) noexcept;

  /// Whether any part of it was ever sent. What this says decides between *unreachable* and *timed out*.
  [[nodiscard]] bool HasLeft() const noexcept;
  [[nodiscard]] bool HasArrived() const noexcept;

  /// Hands the bytes back, of a message that has not left.
  [[nodiscard]] std::vector<std::uint8_t> TakeBytes() noexcept;

private:
  enum class PieceState : std::uint8_t
  {
    Waiting, // not sent yet, or to be sent again
    Sent,
    Arrived
  };

  void SkipArrived() noexcept;

  std::vector<std::uint8_t> m_bytes;
  std::vector<PieceState> m_pieces;
  std::deque<std::uint32_t> m_again;
  std::uint32_t m_firstUnsent = 0;
  std::uint32_t m_arrivedCount = 0;
  std::uint64_t m_deadlineNanoseconds;
};

} // namespace Neuron::Session
