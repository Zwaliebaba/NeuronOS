// RuntimeServiceCore/AppLinks.h
//
// The links of an app held against what its components declare (Design/Components.md, "What is not in the file";
// ADR-097), and which of its components run together. Both sides use it: whoever publishes an app, so that a mistake
// shows at once, and the runtime, which takes nobody's word for it.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/AppManifest.h"
#include "RuntimeServiceCore/ComponentShape.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

enum class LinkFault : std::uint8_t
{
  None,
  NotImported,      // the importer has no import of that interface
  NotExported,      // the exporter has no export of it
  KindDiffers,      // the interface declares another kind of link than the manifest gives
  ImportWithoutEnd, // an import across a fused link that no link names, and that NeuronCore does not provide
  NeedsDiffer       // the manifest gives a component another size of memory than it has itself
};

/// Checks every link and every import of the app, and what the manifest says that each component needs (`CheckNeeds`). `_shapes` holds one shape for each component of the manifest, in its
/// order, and `_provided` the interfaces that NeuronCore stands behind. An import across a splittable link may be without
/// a link: it leads out of the app, to an object the app is handed.
[[nodiscard]] LinkFault CheckLinks(const Encoding::AppManifest& _manifest, std::span<const ComponentShape> _shapes,
                                   std::span<const Crypto::Hash256> _provided) noexcept;

/// Whether the manifest says of each component what the component says itself. `_shapes` is of the builds for this build's
/// version of P-code, in the manifest's order. A component says nothing of hardware, so that is not held against it.
[[nodiscard]] LinkFault CheckNeeds(const Encoding::AppManifest& _manifest, std::span<const ComponentShape> _shapes) noexcept;

/// What a machine must have to run an instance: what all of its components need together.
/// R8: a public aggregate, so plain fields.
struct ComponentNeeds
{
  std::vector<Encoding::HardwareKind> hardware; // in ascending order
  std::uint64_t memoryBytes = 0;

  bool operator==(const ComponentNeeds&) const = default;
};

/// What the instance needs that starts from this build of a component, by the manifest alone. Of the others in it, the
/// build for the same version of P-code counts, and the first where there is none. Nothing where the app has no such
/// component.
[[nodiscard]] std::optional<ComponentNeeds> NeedsOf(const Encoding::AppManifest& _manifest, const Crypto::Hash256& _component) noexcept;

/// The link for this import, or null where it leads out of the app.
[[nodiscard]] const Encoding::AppLink* FindLink(const Encoding::AppManifest& _manifest, std::uint32_t _importer,
                                                const Crypto::Hash256& _interfaceHash) noexcept;

/// The components that run in one instance with `_entry`: it, and all that fused links lead to from it. `_entry` is
/// first, and the others follow in the manifest's order.
[[nodiscard]] std::vector<std::uint32_t> FusedGroupOf(const Encoding::AppManifest& _manifest, std::uint32_t _entry) noexcept;

/// The place of an interface in a component's list, or nothing where the component does not list it in that role.
[[nodiscard]] std::optional<std::uint32_t> FindInterface(const ComponentShape& _shape, PCode::InterfaceRole _role,
                                                         const Crypto::Hash256& _hash) noexcept;

/// One component to publish: the bytes of its one build, its shape, and the hardware it needs, in ascending order.
/// R8: a public aggregate, so plain fields.
struct ComponentToPublish
{
  std::span<const std::uint8_t> file;
  ComponentShape shape;
  std::vector<Encoding::HardwareKind> hardware = {};
};

/// The manifest of an app of these components, each with a build for this build's version of P-code. A link is made for
/// every import that exactly one of them exports, unless NeuronCore provides it. The components of the manifest are in
/// the order of their hashes: `_outOrder` says which of `_components` each one is.
[[nodiscard]] Encoding::AppManifest DescribeApp(std::uint64_t _version, std::span<const ComponentToPublish> _components,
                                                std::span<const Crypto::Hash256> _provided, std::vector<std::size_t>& _outOrder) noexcept;

} // namespace Neuron::RuntimeServiceCore
