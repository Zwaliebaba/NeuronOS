// Encoding/Manifest.h
//
// What is needed to read one version of an object, and nothing else (Design/Objects.md, "What an object is"). Its name
// is HashOf(HashKind::Manifest, its bytes), and the change that made the version names it, so the signature that
// covers the change covers the manifest.
//
// The change can't be named here in turn. The version is named by the device that wrote it and the number its change
// has on that device's chain, and whoever reads the two together holds them against each other.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t MANIFEST_VERSION = 1;
inline constexpr std::size_t MANIFEST_BYTES_MAX = std::size_t{8} * 1024 * 1024;
inline constexpr std::size_t MANIFEST_CHUNKS_MAX = 65536;

struct ManifestChunk
{
  Crypto::Hash256 address{}; // HashOf(HashKind::Chunk, the encrypted bytes)
  Crypto::Hash256 epoch{};   // HashOf(HashKind::EpochRecord, the record of the epoch it was encrypted under)
  Crypto::Hash256 writer{};  // the device that encrypted it

  bool operator==(const ManifestChunk&) const = default;
};

struct Manifest
{
  Crypto::Hash256 object{};
  Crypto::Hash256 device{};         // the signer of the version's change
  std::uint64_t number = 0;         // that change's number on the signer's chain
  std::uint32_t objectType = 0;     // as the object's creation declared it
  std::uint32_t contentVersion = 0; // of the encoding of what the chunks hold, which belongs to the type; never zero
  std::vector<ManifestChunk> chunks;

  bool operator==(const Manifest&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteManifest(const Manifest& _manifest) noexcept;
[[nodiscard]] std::expected<Manifest, EncodingFault> ReadManifest(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
