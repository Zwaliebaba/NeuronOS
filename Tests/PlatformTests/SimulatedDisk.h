// Tests/PlatformTests/SimulatedDisk.h
//
// A store's file on a disk that loses what was never flushed (ADR-035). It keeps what is durable apart from what was
// written since the last flush, and a crash keeps any part of the second, in any order: each few bytes of a write are
// there or not whatever came before them, the file is as long as it was at any moment since the flush, and what it is
// long enough for and was not written is zero, or, past the file's first pages, anything at all. That is more than a real
// disk does wrong. A file that is still being made is only ever zero there, because a store counts on that of a file
// system (ADR-035).
//
// Damage is separate, and is the test's to do: through Bytes, and as pages the disk can no longer read.
#pragma once

#include "Platform/PortFault.h"
#include "Platform/StoreFile.h"
#include "Platform/StoreLog.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <random>
#include <set>
#include <span>
#include <utility>
#include <vector>

namespace Neuron::PlatformTests
{

class SimulatedDisk final : public Platform::StoreFile
{
public:
  explicit SimulatedDisk(std::uint32_t _seed)
    : m_random(_seed)
  {
  }

  /// The call that fails, counted from now over writes, cuts and flushes. Every call after it fails too, until Crash.
  void FailAfter(std::uint32_t _calls)
  {
    m_callsLeft = _calls;
  }

  /// Fails every read, as a disk that does not answer.
  void FailReads(bool _fail)
  {
    m_readsFail = _fail;
  }

  /// The page this byte is in can no longer be read, until it is written again.
  void LosePage(std::uint64_t _offset)
  {
    m_lostPages.insert(_offset / Platform::STORE_PAGE_BYTES);
  }

  /// The machine stops: what was flushed is there, and any part of the rest. It is what a failed call leaves too.
  void Crash()
  {
    const std::size_t sizeBytes = m_sizes[Below(m_sizes.size())];
    std::vector<std::uint8_t> survived = m_durable;
    survived.resize(std::max(sizeBytes, survived.size()));
    const bool isGarbage = Below(2) == 0 && m_durable.size() >= Platform::STORE_RECORDS_OFFSET;
    for (std::size_t index = m_durable.size(); index < survived.size(); ++index)
      survived[index] = isGarbage ? static_cast<std::uint8_t>(Below(256)) : std::uint8_t{0};
    // Some crashes keep nearly everything and some nearly nothing, so that both are seen often.
    const std::size_t keptOfEight = Below(9);
    for (const Piece& piece : m_pending)
    {
      if (Below(8) >= keptOfEight)
        continue;
      for (std::size_t index = 0; index < piece.bytes.size() && piece.offset + index < survived.size(); ++index)
        survived[piece.offset + index] = piece.bytes[index];
    }
    survived.resize(sizeBytes);
    m_current = std::move(survived);
    MakeDurable();
    m_callsLeft = std::numeric_limits<std::uint32_t>::max();
  }

  [[nodiscard]] std::uint32_t FlushCount() const
  {
    return m_flushCount;
  }
  [[nodiscard]] std::vector<std::uint8_t>& Bytes()
  {
    return m_current;
  }

  /// What is there now is durable, as if it had long been.
  void MakeDurable()
  {
    m_durable = m_current;
    m_pending.clear();
    m_sizes = {m_durable.size()};
  }

  std::expected<std::uint64_t, Platform::PortFault> SizeBytes() noexcept override
  {
    return m_current.size();
  }

  std::expected<void, Platform::PortFault> Read(std::uint64_t _offset, std::span<std::uint8_t> _bytes) noexcept override
  {
    if (m_readsFail || _offset + _bytes.size() > m_current.size())
      return std::unexpected(Platform::PortFault::Failed);
    if (!_bytes.empty())
    {
      const auto page = m_lostPages.lower_bound(_offset / Platform::STORE_PAGE_BYTES);
      if (page != m_lostPages.end() && *page <= (_offset + _bytes.size() - 1) / Platform::STORE_PAGE_BYTES)
        return std::unexpected(Platform::PortFault::Damaged);
    }
    std::copy_n(m_current.begin() + static_cast<std::ptrdiff_t>(_offset), _bytes.size(), _bytes.begin());
    return {};
  }

  std::expected<void, Platform::PortFault> Write(std::uint64_t _offset, std::span<const std::uint8_t> _bytes) noexcept override
  {
    const bool succeeds = TakeCall();
    const auto offset = static_cast<std::size_t>(_offset);
    m_current.resize(std::max(m_current.size(), offset + _bytes.size()));
    std::ranges::copy(_bytes, m_current.begin() + static_cast<std::ptrdiff_t>(offset));
    std::erase_if(
      m_lostPages, [&](std::uint64_t _page)
      { return _page >= _offset / Platform::STORE_PAGE_BYTES && _page * Platform::STORE_PAGE_BYTES < _offset + _bytes.size(); });
    for (std::size_t start = 0; start < _bytes.size();)
    {
      const std::size_t length = std::min(1 + Below(PIECE_BYTES_MAX), _bytes.size() - start);
      const auto piece = _bytes.subspan(start, length);
      m_pending.push_back({offset + start, {piece.begin(), piece.end()}});
      start += length;
      m_sizes.push_back(std::max(m_sizes.back(), offset + start));
    }
    return Answer(succeeds);
  }

  std::expected<void, Platform::PortFault> Cut(std::uint64_t _sizeBytes) noexcept override
  {
    const bool succeeds = TakeCall();
    m_current.resize(static_cast<std::size_t>(_sizeBytes));
    m_sizes.push_back(m_current.size());
    return Answer(succeeds);
  }

  std::expected<void, Platform::PortFault> Flush() noexcept override
  {
    ++m_flushCount;
    const bool succeeds = TakeCall();
    if (succeeds)
      MakeDurable();
    return Answer(succeeds);
  }

private:
  struct Piece
  {
    std::size_t offset;
    std::vector<std::uint8_t> bytes;
  };

  static constexpr std::size_t PIECE_BYTES_MAX = 24;

  std::size_t Below(std::size_t _bound)
  {
    return static_cast<std::size_t>(m_random() % _bound);
  }

  bool TakeCall()
  {
    if (m_callsLeft == 0)
      return false;
    --m_callsLeft;
    return true;
  }

  static std::expected<void, Platform::PortFault> Answer(bool _succeeds)
  {
    if (!_succeeds)
      return std::unexpected(Platform::PortFault::Failed);
    return {};
  }

  std::mt19937 m_random;
  std::vector<std::uint8_t> m_durable;
  std::vector<std::uint8_t> m_current;
  std::vector<Piece> m_pending;           // written since the last flush
  std::vector<std::size_t> m_sizes = {0}; // how long the file has been since the last flush
  std::uint32_t m_callsLeft = std::numeric_limits<std::uint32_t>::max();
  std::uint32_t m_flushCount = 0;
  std::set<std::uint64_t> m_lostPages; // by number
  bool m_readsFail = false;
};

} // namespace Neuron::PlatformTests
