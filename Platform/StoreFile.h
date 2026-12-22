// Platform/StoreFile.h
//
// What a byte store needs of the platform underneath it: one file, and the four things done to it (ADR-035). A port
// implements it over its platform's file, and Platform/StoreLog.h decides what is done and in which order. The two are
// apart so that the order is tested against a disk that loses what was never flushed, which no real disk does on
// request.
#pragma once

#include "Platform/PortFault.h"

#include <cstdint>
#include <expected>
#include <span>

namespace Neuron::Platform
{

/// A store's file. Every call does the whole of what it was asked before it returns, or fails, and after a failure
/// nothing is known about what was done. What was written or cut is durable only once a later Flush has succeeded.
class StoreFile
{
public:
  virtual ~StoreFile() = default;

  StoreFile(const StoreFile&) = delete;
  StoreFile& operator=(const StoreFile&) = delete;
  StoreFile(StoreFile&&) = delete;
  StoreFile& operator=(StoreFile&&) = delete;

  [[nodiscard]] virtual std::expected<std::uint64_t, PortFault> SizeBytes() noexcept = 0;

  /// Reads exactly these bytes, all of them inside the file, as the disk holds them and not as a cache remembers them.
  [[nodiscard]] virtual std::expected<void, PortFault> Read(std::uint64_t _offset, std::span<std::uint8_t> _bytes) noexcept = 0;

  /// Writes all of the bytes, making the file longer if they end past its end. A failure to put them on the disk is
  /// reported here or by the next Flush, and never lost.
  [[nodiscard]] virtual std::expected<void, PortFault> Write(std::uint64_t _offset, std::span<const std::uint8_t> _bytes) noexcept = 0;

  /// Makes the file this much shorter: _sizeBytes is at most its size.
  [[nodiscard]] virtual std::expected<void, PortFault> Cut(std::uint64_t _sizeBytes) noexcept = 0;

  /// Makes everything written and cut so far durable, the file's size and its place in its folder included.
  [[nodiscard]] virtual std::expected<void, PortFault> Flush() noexcept = 0;

protected:
  StoreFile() = default;
};

} // namespace Neuron::Platform
