// Platform/Windows/WipedBytes.h
//
// Bytes that are zero before their memory is given back: what a channel holds of its messages. A message may carry a
// secret, and the port doesn't know which one does, so it treats every message so (ADR-146).
#pragma once

#include "Platform/Windows/WindowsSdk.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace Neuron::Platform
{

/// The standard allocator, except that memory is wiped before it is freed. A vector with it therefore leaves nothing
/// behind however it lets memory go: when it grows, is replaced or ends.
template <typename T> class WipingAllocator
{
public:
  // NOLINTBEGIN(readability-identifier-naming): the standard library asks for an allocator's members by these names
  using value_type = T;

  WipingAllocator() noexcept = default;

  /// Any allocator of this kind frees what another one gave. The conversion is implicit because the standard library
  /// makes use of it.
  template <typename Other> WipingAllocator(const WipingAllocator<Other>& /*_other*/) noexcept {}

  [[nodiscard]] T* allocate(std::size_t _count)
  {
    return std::allocator<T>{}.allocate(_count);
  }

  void deallocate(T* _memory, std::size_t _count) noexcept
  {
    SecureZeroMemory(_memory, _count * sizeof(T));
    std::allocator<T>{}.deallocate(_memory, _count);
  }
  // NOLINTEND(readability-identifier-naming)

  template <typename Other> [[nodiscard]] bool operator==(const WipingAllocator<Other>& /*_other*/) const noexcept
  {
    return true;
  }
};

using WipedBytes = std::vector<std::uint8_t, WipingAllocator<std::uint8_t>>;

} // namespace Neuron::Platform
