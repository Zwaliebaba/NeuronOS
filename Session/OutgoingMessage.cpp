// Session/OutgoingMessage.cpp
#include "pch.h"
#include "Session/OutgoingMessage.h"
#include "Encoding/SessionContent.h"

#include <algorithm>
#include <utility>

namespace Neuron::Session
{

OutgoingMessage::OutgoingMessage(std::vector<std::uint8_t>&& _bytes, std::uint64_t _deadlineNanoseconds) noexcept
  : m_bytes(std::move(_bytes)),
    m_pieces((m_bytes.size() + Encoding::MESSAGE_PIECE_BYTES - 1) / Encoding::MESSAGE_PIECE_BYTES, PieceState::Waiting),
    m_deadlineNanoseconds(_deadlineNanoseconds)
{
}

std::size_t OutgoingMessage::SizeBytes() const noexcept
{
  return m_bytes.size();
}

std::uint32_t OutgoingMessage::PieceCount() const noexcept
{
  return static_cast<std::uint32_t>(m_pieces.size());
}

std::span<const std::uint8_t> OutgoingMessage::Piece(std::uint32_t _index) const noexcept
{
  const std::size_t offsetBytes = _index * Encoding::MESSAGE_PIECE_BYTES;
  return std::span(m_bytes).subspan(offsetBytes, std::min(Encoding::MESSAGE_PIECE_BYTES, m_bytes.size() - offsetBytes));
}

std::uint64_t OutgoingMessage::DeadlineNanoseconds() const noexcept
{
  return m_deadlineNanoseconds;
}

std::optional<std::uint32_t> OutgoingMessage::NextPiece() const noexcept
{
  if (!m_again.empty())
  {
    return m_again.front();
  }
  if (m_firstUnsent < m_pieces.size())
  {
    return m_firstUnsent;
  }
  return std::nullopt;
}

void OutgoingMessage::OnSent() noexcept
{
  const std::optional<std::uint32_t> index = NextPiece();
  if (!index)
  {
    return;
  }
  m_pieces[*index] = PieceState::Sent;
  if (m_again.empty())
  {
    ++m_firstUnsent;
  }
  else
  {
    m_again.pop_front();
    SkipArrived();
  }
}

void OutgoingMessage::OnArrived(std::uint32_t _index) noexcept
{
  if (m_pieces[_index] != PieceState::Arrived)
  {
    m_pieces[_index] = PieceState::Arrived;
    ++m_arrivedCount;
    SkipArrived();
  }
}

void OutgoingMessage::OnLost(std::uint32_t _index) noexcept
{
  if (m_pieces[_index] == PieceState::Sent)
  {
    m_pieces[_index] = PieceState::Waiting;
    m_again.push_back(_index);
  }
}

bool OutgoingMessage::HasLeft() const noexcept
{
  return m_firstUnsent != 0;
}

bool OutgoingMessage::HasArrived() const noexcept
{
  return m_arrivedCount == m_pieces.size();
}

std::vector<std::uint8_t> OutgoingMessage::TakeBytes() noexcept
{
  return std::exchange(m_bytes, {});
}

void OutgoingMessage::SkipArrived() noexcept
{
  while (!m_again.empty() && m_pieces[m_again.front()] == PieceState::Arrived)
  {
    m_again.pop_front();
  }
}

} // namespace Neuron::Session
