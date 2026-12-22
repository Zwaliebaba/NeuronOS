// Encoding/PieceAssembly.cpp
#include "pch.h"
#include "Encoding/PieceAssembly.h"

#include <algorithm>
#include <utility>

namespace Neuron::Encoding
{

PieceAssembly::PieceAssembly(std::uint32_t _pieceCount, std::size_t _fullPieceBytes) noexcept
  : m_bytes(_pieceCount * _fullPieceBytes),
    m_hasPiece(_pieceCount),
    m_fullPieceBytes(_fullPieceBytes),
    m_missingCount(_pieceCount)
{
}

bool PieceAssembly::Add(std::uint32_t _index, std::span<const std::uint8_t> _piece) noexcept
{
  if (_index >= m_hasPiece.size() || _piece.empty() || _piece.size() > m_fullPieceBytes)
  {
    return false;
  }
  const bool isLast = std::size_t{_index} + 1 == m_hasPiece.size();
  if (!isLast && _piece.size() != m_fullPieceBytes)
  {
    return false;
  }
  if (m_hasPiece[_index])
  {
    return true;
  }
  std::ranges::copy(_piece, m_bytes.begin() + static_cast<std::ptrdiff_t>(_index * m_fullPieceBytes));
  m_hasPiece[_index] = true;
  --m_missingCount;
  if (isLast)
  {
    m_lastPieceBytes = _piece.size();
  }
  return true;
}

std::uint32_t PieceAssembly::PieceCount() const noexcept
{
  return static_cast<std::uint32_t>(m_hasPiece.size());
}

bool PieceAssembly::IsWhole() const noexcept
{
  return m_missingCount == 0;
}

std::size_t PieceAssembly::HeldBytes() const noexcept
{
  return m_bytes.size();
}

std::vector<std::uint8_t> PieceAssembly::TakeMessage() noexcept
{
  if (!IsWhole())
  {
    return {};
  }
  m_bytes.resize(m_bytes.size() - m_fullPieceBytes + m_lastPieceBytes);
  return std::exchange(m_bytes, {});
}

} // namespace Neuron::Encoding
