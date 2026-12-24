// Encoding/AppManifest.h
//
// What an app is made of, and what is stored when it is published (Design/Execution.md, "Components"; ADR-096).
//
// An app is an object. Each version of its content is a publication: the first chunk is an AppPublication, and the
// chunks after it hold the bytes of the component builds the manifest names, in pieces of APP_PIECE_BYTES. Whose app
// it is follows from the version's change, which a device of yours signs as it signs every change, and the broker takes
// none from a node or for an agent. So your signature is not in here, and neither is a countersignature: publishing
// somebody else's app is countersigning it.
//
// It says of each component what has to be known to start it, so that the runtime reads no component: that is for the
// instance, which holds the component against this before anything runs (ADR-142). Whether the links hold is judged in
// RuntimeServiceCore/AppLinks.h.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/HardwareKind.h"
#include "Encoding/Keys.h"
#include "PCode/ComponentShape.h"
#include "PCode/InterfaceEncoding.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Neuron::Encoding
{

/// The type of an app's object, and the version of the encoding of its content.
inline constexpr std::uint32_t APP_OBJECT_TYPE = 4;
inline constexpr std::uint32_t APP_CONTENT_VERSION = 1;

inline constexpr std::uint16_t APP_MANIFEST_VERSION = 1;
inline constexpr std::size_t APP_MANIFEST_BYTES_MAX = std::size_t{256} * 1024;
inline constexpr std::size_t APP_NAME_BYTES_MAX = 128;
inline constexpr std::size_t APP_COMPONENTS_MAX = 64;
inline constexpr std::size_t COMPONENT_BUILDS_MAX = 4;
inline constexpr std::size_t APP_LINKS_MAX = 1024;

inline constexpr std::uint16_t APP_PUBLICATION_VERSION = 1;
inline constexpr std::size_t APP_PUBLICATION_BYTES_MAX = std::size_t{3} * 1024 * 1024; // below what one chunk holds
inline constexpr std::size_t APP_PIECE_BYTES = std::size_t{1024} * 1024;
inline constexpr std::uint64_t COMPONENT_BUILD_BYTES_MAX = std::uint64_t{15} * 1024 * 1024; // below what one IPC record holds

/// One component compiled for one version of P-code.
struct ComponentBuild
{
  std::uint32_t pcodeVersion = 0; // never zero
  Crypto::Hash256 component{};    // HashOf(HashKind::Component, the file)
  /// What a machine must have to run it, so that placement can tell without the component's file. No component can say
  /// itself what hardware it needs, so that is the publisher's word. The rest is the component's own, or its instance
  /// refuses to start.
  std::vector<HardwareKind> hardware = {}; // in ascending order
  std::uint64_t memoryBytes = 0;
  std::uint64_t frameSlotCount = 0;

  bool operator==(const ComponentBuild&) const = default;
};

struct AppComponent
{
  /// As the component lists them, and the same in every build: an app asks for the same on every machine.
  std::vector<PCode::InterfaceShape> interfaces = {};
  std::vector<ComponentBuild> builds; // at least one, in ascending order of the version

  bool operator==(const AppComponent&) const = default;
};

/// One import of one component, and the component that exports what it asks for. An import no link names leads out of
/// the app, to NeuronCore or to what the app is handed.
struct AppLink
{
  std::uint32_t importer = 0; // an index in AppManifest::components
  Crypto::Hash256 interfaceHash{};
  std::uint32_t exporter = 0;
  PCode::LinkKind kind = PCode::LinkKind::Fused;

  bool operator==(const AppLink&) const = default;
};

/// Who made an app that is somebody else's.
struct AppPublisher
{
  Crypto::Hash256 keys{}; // the name of the publisher's key group
  std::string name;       // what it calls itself, which nobody checked: plain text as the app's name

  bool operator==(const AppPublisher&) const = default;
};

struct AppManifest
{
  std::string name;                      // plain text (CoreLibrary/PlainText.h) of 1 to APP_NAME_BYTES_MAX bytes
  Crypto::Hash256 mark{};                // drawn once by the maker and kept in every version, so anybody can copy it; never zero
  std::optional<AppPublisher> publisher; // none where nobody else signed it
  std::uint64_t version = 0;             // the publisher's count of its publications; never zero
  std::vector<AppComponent> components;  // in ascending order of the first build's hash
  std::vector<AppLink> links;            // in ascending order of importer and interface, and one for each pair

  bool operator==(const AppManifest&) const = default;
};

/// The signature of a publisher that is somebody else, over the manifest's name.
struct PublisherSignature
{
  KeyGroup keys;
  std::vector<std::uint8_t> signatures; // the SignatureRecord

  bool operator==(const PublisherSignature&) const = default;
};

struct AppPublication
{
  std::vector<std::uint8_t> manifest; // the AppManifest
  std::optional<PublisherSignature> publisher;
  std::vector<std::uint64_t> buildSizes; // in bytes, of every build in the order the manifest names them

  bool operator==(const AppPublication&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteAppManifest(const AppManifest& _manifest) noexcept;
[[nodiscard]] std::expected<AppManifest, EncodingFault> ReadAppManifest(std::span<const std::uint8_t> _bytes) noexcept;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteAppPublication(const AppPublication& _publication) noexcept;
[[nodiscard]] std::expected<AppPublication, EncodingFault> ReadAppPublication(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
