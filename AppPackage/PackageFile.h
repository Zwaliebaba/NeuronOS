// AppPackage/PackageFile.h
//
// An app as one file, to be handed from its maker to whoever wants it (ADR-142): what is published of it, in one piece.
//
//   u32  PACKAGE_MARK, little-endian
//   u32  the bytes of the publication, little-endian
//        the publication (Encoding/AppManifest.h)
//        the bytes of every build, in the order the manifest names them
//
// All of it is a stranger's. Nothing here takes a component apart.
#pragma once

#include "AppPackage/AppPublication.h"
#include "AppPackage/DoorWord.h"
#include "Crypto/Hash256.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::AppPackage
{

inline constexpr std::size_t PACKAGE_BYTES_MAX = std::size_t{64} * 1024 * 1024;
inline constexpr std::uint32_t PACKAGE_MARK = 0x5041'434Eu; // "NCAP"

/// A package whose parts fit each other: each build is the one the manifest names, and the publisher, where it names one,
/// signed it. The spans are of the bytes it was read from.
/// R8: a public aggregate, so plain fields.
struct Package
{
  Crypto::Hash256 number{}; // of the manifest, which is what a person is shown
  std::span<const std::uint8_t> publication;
  CheckedPublication checked;
  std::vector<std::span<const std::uint8_t>> builds; // in the manifest's order
};

[[nodiscard]] std::expected<Package, PublicationFault> ReadPackage(std::span<const std::uint8_t> _bytes) noexcept;

/// The package of an app. It is checked as ComposePublication checks it.
[[nodiscard]] std::expected<std::vector<std::uint8_t>, PublicationFault>
WritePackage(const Encoding::AppManifest& _manifest, const std::optional<Encoding::PublisherSignature>& _publisher,
             std::span<const std::span<const std::uint8_t>> _builds) noexcept;

/// The content of each chunk of the version that publishes a package, as they stand in it.
[[nodiscard]] std::vector<std::span<const std::uint8_t>> ChunksOf(const Package& _package) noexcept;

/// The bytes of the package that has these for its chunks, so that a version that was published can be offered again.
[[nodiscard]] std::vector<std::uint8_t> PackageOf(std::span<const std::vector<std::uint8_t>> _chunks) noexcept;

/// What whoever handed it in is told of it.
[[nodiscard]] DoorWord WordOf(PublicationFault _fault) noexcept;

} // namespace Neuron::AppPackage
