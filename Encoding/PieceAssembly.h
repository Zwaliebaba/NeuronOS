// Encoding/PieceAssembly.h
//
// A message that arrives in pieces, in any order and some of them twice (ADR-052). Every piece but the last is of one
// size, so a piece has one place and two pieces never overlap. The room for the whole message is taken at once, when
// the first piece arrives: whoever makes one of these has held the count against a ceiling of its own (AGENTS.md R16).
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace Neuron::Encoding
{

class PieceAssembly
{
public:
  /// `_pieceCount` and `_fullPieceBytes` are at least 1.
  PieceAssembly(std::uint32_t _pieceCount, std::size_t _fullPieceBytes) noexcept;

  /// Puts a piece in its place. A piece that is already there stays as it was. False when the message has no such
  /// place, or the piece is not of the size its place asks for, and then nothing changes.
  [[nodiscard]] bool Add(std::uint32_t _index, std::span<const std::uint8_t> _piece) noexcept;

  [[nodiscard]] std::uint32_t PieceCount() const noexcept;
  [[nodiscard]] bool IsWhole() const noexcept;
  /// The room taken for the message, which is the bound its owner counts.
  [[nodiscard]] std::size_t HeldBytes() const noexcept;

  /// Hands a whole message over, and nothing before it is whole. The assembly is not used again.
  [[nodiscard]] std::vector<std::uint8_t> TakeMessage() noexcept;

private:
  std::vector<std::uint8_t> m_bytes;
  std::vector<bool> m_hasPiece;
  std::size_t m_fullPieceBytes;
  std::size_t m_lastPieceBytes = 0;
  std::uint32_t m_missingCount;
};

} // namespace Neuron::Encoding
