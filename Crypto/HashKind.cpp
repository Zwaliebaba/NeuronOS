// Crypto/HashKind.cpp
#include "pch.h"
#include "Crypto/HashKind.h"
#include "Crypto/Blake2b.h"
#include "CoreLibrary/LittleEndian.h"

#include <array>

namespace Neuron::Crypto
{

Hash256 HashOf(HashKind _kind, std::span<const std::uint8_t> _bytes) noexcept
{
  std::array<std::uint8_t, HASH_KIND_BYTES> kind{};
  CoreLibrary::StoreLe32(kind.data(), static_cast<std::uint32_t>(_kind));

  Hash256 hash{};
  // The size is one Blake2b accepts, so it can't refuse.
  static_cast<void>(Blake2b(kind, _bytes, hash));
  return hash;
}

} // namespace Neuron::Crypto
