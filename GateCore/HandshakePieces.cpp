// GateCore/HandshakePieces.cpp
#include "pch.h"
#include "GateCore/HandshakePieces.h"
#include "GateCore/Sender.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace Neuron::GateCore
{
namespace
{

[[nodiscard]] std::size_t RoomOf(const PieceKey& _key) noexcept
{
  return _key.count * Encoding::DATAGRAM_BYTES_MAX;
}

} // namespace

HandshakePieces::HandshakePieces(std::size_t _bytesMax) noexcept
  : m_bytesMax(_bytesMax)
{
}

std::optional<std::vector<std::vector<std::uint8_t>>> HandshakePieces::Add(const PieceKey& _key, std::uint8_t _index,
                                                                           std::span<const std::uint8_t> _datagram,
                                                                           std::uint64_t _nowNanoseconds) noexcept
{
  std::vector<std::uint8_t> datagram(_datagram.begin(), _datagram.end());
  if (_key.count == 1)
  {
    std::vector<std::vector<std::uint8_t>> whole;
    whole.push_back(std::move(datagram));
    return whole;
  }

  auto found = std::ranges::find(m_begun, _key, &Begun::key);
  if (found == m_begun.end())
  {
    if (RoomOf(_key) > m_bytesMax)
    {
      return std::nullopt;
    }
    MakeRoom(_key);
    m_countedBytes += RoomOf(_key);
    m_begun.push_back({.key = _key,
                       .deadlineNanoseconds = _nowNanoseconds + PIECES_KEPT_NANOSECONDS,
                       .missingCount = _key.count,
                       .datagrams = std::vector<std::vector<std::uint8_t>>(_key.count)});
    found = m_begun.end() - 1;
  }
  if (!found->datagrams[_index].empty())
  {
    return std::nullopt;
  }
  found->datagrams[_index] = std::move(datagram);
  --found->missingCount;
  if (found->missingCount > 0)
  {
    return std::nullopt;
  }
  auto whole = std::move(found->datagrams);
  m_countedBytes -= RoomOf(_key);
  m_begun.erase(found);
  return whole;
}

void HandshakePieces::PassTime(std::uint64_t _nowNanoseconds) noexcept
{
  // They are all kept equally long, so the oldest are the first to go.
  const auto kept = std::ranges::find_if(m_begun, [&](const Begun& _begun) { return _begun.deadlineNanoseconds > _nowNanoseconds; });
  for (auto each = m_begun.begin(); each != kept; ++each)
  {
    m_countedBytes -= RoomOf(each->key);
  }
  m_begun.erase(m_begun.begin(), kept);
}

std::uint64_t HandshakePieces::NextDeadlineNanoseconds() const noexcept
{
  return m_begun.empty() ? std::numeric_limits<std::uint64_t>::max() : m_begun.front().deadlineNanoseconds;
}

std::size_t HandshakePieces::CountedBytes() const noexcept
{
  return m_countedBytes;
}

void HandshakePieces::MakeRoom(const PieceKey& _key) noexcept
{
  const auto isOfSender = [sender = SenderOf(_key.address)](const Begun& _begun) { return SenderOf(_begun.key.address) == sender; };
  if (std::ranges::count_if(m_begun, isOfSender) >= static_cast<std::ptrdiff_t>(PIECES_PER_SENDER_MAX))
  {
    const auto oldest = std::ranges::find_if(m_begun, isOfSender);
    m_countedBytes -= RoomOf(oldest->key);
    m_begun.erase(oldest);
  }
  auto kept = m_begun.begin();
  while (kept != m_begun.end() && m_countedBytes + RoomOf(_key) > m_bytesMax)
  {
    m_countedBytes -= RoomOf(kept->key);
    ++kept;
  }
  m_begun.erase(m_begun.begin(), kept);
}

} // namespace Neuron::GateCore
