// RuntimeServiceCore/AppLinks.h
//
// The links of an app held against what its manifest says that its components import and export (Design/Components.md,
// "What is not in the file"; ADR-097), and which of its components run together. Both sides use it: whoever publishes an
// app, so that a mistake shows at once, and the runtime at every start.
//
// Nothing here reads a component. Whether each one is what the manifest says of it is for the instance that runs it, and
// no code of an app runs before that (ADR-142).
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/AppManifest.h"
#include "PCode/ComponentShape.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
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
  InterfaceDiffers  // two components say different things of one interface, or one says of NeuronCore's what is not so
};

/// Checks every link and every import of the app. `_known` holds the interfaces that NeuronCore stands behind, in the
/// role that a component has them in. An import across a splittable link may be without a link: it leads out of the app,
/// to an object the app is handed.
///
/// A name of an interface covers the kind of its link and of each operation, so what is said of one name has to be the
/// same everywhere. Otherwise a manifest could call a write a read.
[[nodiscard]] LinkFault CheckLinks(const Encoding::AppManifest& _manifest, std::span<const PCode::InterfaceShape> _known) noexcept;

/// The build of a component for this build's version of P-code, or null where it has none.
[[nodiscard]] const Encoding::ComponentBuild* BuildToRun(const Encoding::AppComponent& _component) noexcept;

/// What the manifest says of one build, as its instance is told.
[[nodiscard]] PCode::ComponentShape ShapeOf(const Encoding::AppComponent& _component, const Encoding::ComponentBuild& _build) noexcept;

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
[[nodiscard]] std::optional<std::uint32_t> FindInterface(const Encoding::AppComponent& _component, PCode::InterfaceRole _role,
                                                         const Crypto::Hash256& _hash) noexcept;

/// One component to publish: the bytes of its one build, its shape, and the hardware it needs, in ascending order.
/// R8: a public aggregate, so plain fields.
struct ComponentToPublish
{
  std::span<const std::uint8_t> file;
  PCode::ComponentShape shape;
  std::vector<Encoding::HardwareKind> hardware = {};
};

/// What a manifest says of the app as a whole.
/// R8: a public aggregate, so plain fields.
struct AppLabel
{
  std::string name;
  Crypto::Hash256 mark{};
  std::uint64_t version = 0;
};

/// The manifest of an app of these components, each with a build for this build's version of P-code, and of no
/// publisher. A link is made for every import that exactly one of them exports, unless NeuronCore provides it. The
/// components of the manifest are in the order of their hashes: `_outOrder` says which of `_components` each one is.
[[nodiscard]] Encoding::AppManifest DescribeApp(const AppLabel& _label, std::span<const ComponentToPublish> _components,
                                                std::span<const PCode::InterfaceShape> _known,
                                                std::vector<std::size_t>& _outOrder) noexcept;

} // namespace Neuron::RuntimeServiceCore
