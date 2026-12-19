// Runtime/Memory.h
//
// One component's memory inside an instance, as the interpreter and the calls across an interface see it
// (Design/Components.md, "The P-code machine"): bytes that begin at MEMORY_BASE_ADDRESS, the first of which can't be
// written. Nothing here owns the bytes. Whoever starts the instance does (ADR-006).
//
// Every access of an instance's memory asks Contains first, and a write asks IsWritable too. At turns an address that
// was checked into a place in our own memory, and is the one spot where that happens (AGENTS.md R6, R27).
#pragma once

#include "PCode/ComponentFile.h"

#include <cstdint>
#include <span>

namespace Neuron::Runtime
{

class Memory
{
public:
  Memory() noexcept = default;

  Memory(std::span<std::uint8_t> _bytes, std::uint64_t _readOnlyBytes) noexcept
    : m_bytes(_bytes),
      m_readOnlyBytes(_readOnlyBytes)
  {
  }

  /// True when `_byteCount` bytes from `_address` all lie in the memory. Written so that nothing can wrap into a
  /// pass: an address below the memory's start becomes a huge number in the subtraction and fails the comparison like
  /// one past the end.
  [[nodiscard]] bool Contains(std::uint64_t _address, std::uint64_t _byteCount) const noexcept
  {
    return _byteCount <= m_bytes.size() && _address - PCode::MEMORY_BASE_ADDRESS <= m_bytes.size() - _byteCount;
  }

  /// True when an address that is in the memory lies in the part that can be written. That part is everything
  /// after the first bytes, so a range that begins in it lies in it.
  [[nodiscard]] bool IsWritable(std::uint64_t _address) const noexcept
  {
    return _address - PCode::MEMORY_BASE_ADDRESS >= m_readOnlyBytes;
  }

  /// An address of the memory as a place in it. The caller has asked Contains.
  [[nodiscard]] std::uint8_t* At(std::uint64_t _address) const noexcept
  {
    return m_bytes.data() + (_address - PCode::MEMORY_BASE_ADDRESS);
  }

  [[nodiscard]] std::uint64_t ByteCount() const noexcept
  {
    return m_bytes.size();
  }

private:
  std::span<std::uint8_t> m_bytes;
  std::uint64_t m_readOnlyBytes = 0;
};

} // namespace Neuron::Runtime
