// CoreLibrary/ByteReader.h
//
// The checked way to take numbers out of bytes that came from somewhere else: a component file, an interface's
// description, a message. Every read says whether the bytes were there, and a read that fails moves nothing and
// writes nothing. All numbers are little-endian (AGENTS.md R21).
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::CoreLibrary
{

class ByteReader
{
public:
  explicit ByteReader(std::span<const std::uint8_t> _bytes) noexcept;

  [[nodiscard]] std::size_t PositionBytes() const noexcept;
  [[nodiscard]] std::size_t RemainingBytes() const noexcept;

  [[nodiscard]] bool ReadU8(std::uint8_t& _outValue) noexcept;
  [[nodiscard]] bool ReadU16(std::uint16_t& _outValue) noexcept;
  [[nodiscard]] bool ReadU32(std::uint32_t& _outValue) noexcept;
  [[nodiscard]] bool ReadU64(std::uint64_t& _outValue) noexcept;

  /// The next `_byteCount` bytes, as a view of the bytes this reader was given.
  [[nodiscard]] bool ReadBytes(std::size_t _byteCount, std::span<const std::uint8_t>& _outBytes) noexcept;

  /// Reads up to the next multiple of `_multiple` bytes from the start. False if a byte passed over is not zero, if
  /// the bytes end first, or if `_multiple` is zero.
  [[nodiscard]] bool SkipZeroPadding(std::size_t _multiple) noexcept;

private:
  std::span<const std::uint8_t> m_bytes;
  std::size_t m_positionBytes = 0;
};

} // namespace Neuron::CoreLibrary
