// AppPackage/AppPublication.h
//
// The content of one version of an app's object, made and read (Encoding/AppManifest.h; ADR-096). Whoever publishes an
// app makes it, and the runtime reads it. Whether you published it is not in the content: that is the broker's word on
// the version's change.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/AppManifest.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::AppPackage
{

enum class PublicationFault : std::uint8_t
{
  Unreadable,         // not a publication, or one whose parts do not fit each other
  UnsupportedVersion, // of its encoding, or of the publisher's signature: this build can't say whether it holds
  PublisherUnsigned,  // it names a publisher that is somebody else, and that publisher's signature does not hold
  BuildDiffers        // a build is not the component the manifest names
};

/// Where the bytes of one build lie among the version's chunks.
/// R8: a public aggregate, so plain fields.
struct BuildPlace
{
  Encoding::ComponentBuild build;
  std::uint32_t componentIndex = 0;
  std::size_t firstChunk = 0; // counted from the version's first, which is the publication itself
  std::size_t chunkCount = 0;
  std::uint64_t byteCount = 0;
};

/// A publication whose parts fit each other and whose publisher, where it is somebody else, signed it.
/// R8: a public aggregate, so plain fields.
struct CheckedPublication
{
  Encoding::AppManifest manifest;
  std::vector<BuildPlace> builds; // in the manifest's order
};

/// A publication, read without its version: the bytes of its manifest, as they were signed, and how many chunks the
/// version has that publishes it.
/// R8: a public aggregate, so plain fields.
struct ReadManifest
{
  CheckedPublication publication;
  std::vector<std::uint8_t> manifest;
  std::size_t chunkCount = 0;
};

[[nodiscard]] std::expected<ReadManifest, PublicationFault> ReadPublication(std::span<const std::uint8_t> _content) noexcept;

/// Reads the first chunk's content of a version that has `_chunkCount` chunks.
[[nodiscard]] std::expected<CheckedPublication, PublicationFault> ReadPublication(std::span<const std::uint8_t> _content,
                                                                                  std::size_t _chunkCount) noexcept;

/// The content of each chunk of a version that publishes this app, in order. `_builds` holds the bytes of every build in
/// the manifest's order. The publisher's signature is there exactly where the manifest names a publisher, and it is
/// checked here: to publish somebody else's app is to countersign it, and nobody countersigns what was never signed.
[[nodiscard]] std::expected<std::vector<std::vector<std::uint8_t>>, PublicationFault>
ComposePublication(const Encoding::AppManifest& _manifest, const std::optional<Encoding::PublisherSignature>& _publisher,
                   std::span<const std::span<const std::uint8_t>> _builds) noexcept;

/// The bytes of a build as the chunks have them, one after the other.
[[nodiscard]] std::vector<std::span<const std::uint8_t>> PiecesOf(std::span<const std::uint8_t> _build) noexcept;

} // namespace Neuron::AppPackage
