// CoreLibrary/ByteWriter.h
//
// Builds a run of bytes, little-endian (AGENTS.md R21), under a ceiling the caller states (R16). A write that would
// pass the ceiling writes nothing and marks the writer as failed, and so does a patch outside what was written. The
// mark stays, so a caller writes a whole structure and asks once at the end.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace Neuron::CoreLibrary
{

class ByteWriter
{
public:
  explicit ByteWriter(std::size_t _maxBytes) noexcept;

  void WriteU8(std::uint8_t _value) noexcept;
  void WriteU16(std::uint16_t _value) noexcept;
  void WriteU32(std::uint32_t _value) noexcept;
  void WriteU64(std::uint64_t _value) noexcept;
  void WriteBytes(std::span<const std::uint8_t> _bytes) noexcept;
  void WriteZeros(std::size_t _byteCount) noexcept;

  /// Zero bytes up to the next multiple of `_multiple` bytes from the start. A multiple of zero fails the writer.
  void PadWithZeros(std::size_t _multiple) noexcept;

  /// Overwrites bytes already written, at `_offsetBytes` from the start.
  void PatchU32(std::size_t _offsetBytes, std::uint32_t _value) noexcept;
  void PatchU64(std::size_t _offsetBytes, std::uint64_t _value) noexcept;

  [[nodiscard]] bool Failed() const noexcept;
  [[nodiscard]] std::size_t SizeBytes() const noexcept;
  [[nodiscard]] std::span<const std::uint8_t> Bytes() const noexcept;

  /// Hands the bytes over and leaves the writer empty.
  [[nodiscard]] std::vector<std::uint8_t> TakeBytes() noexcept;

private:
  [[nodiscard]] bool Reserve(std::size_t _byteCount) noexcept;

  std::vector<std::uint8_t> m_bytes;
  std::size_t m_maxBytes;
  bool m_failed = false;
};

} // namespace Neuron::CoreLibrary
