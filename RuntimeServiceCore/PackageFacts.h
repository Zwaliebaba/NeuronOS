// RuntimeServiceCore/PackageFacts.h
//
// What a package is, held against the apps that this device has (ADR-142): which app it is a version of, what it asks
// for, and what a yes hands it. Both the question and the function that publishes go by this, so that neither can take
// a package for a version of an app that it isn't one of.
#pragma once

#include "AppPackage/PackageFile.h"
#include "Crypto/Hash256.h"
#include "Encoding/AppManifest.h"
#include "PCode/ComponentShape.h"
#include "RuntimeServiceCore/AppSurvey.h"
#include "Views/ShownPackage.h"

#include <cstddef>
#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

/// Different interfaces that lead out of an app. One that asks for more is refused, because what matters would be lost
/// among the others.
inline constexpr std::size_t APP_IMPORTS_MAX = 32;

/// Every interface that an import leads out of the app by, once.
[[nodiscard]] std::map<Crypto::Hash256, PCode::InterfaceShape> ImportsOutOf(const Encoding::AppManifest& _manifest) noexcept;

/// Whether the app has one version to follow, and it is the one with this number.
[[nodiscard]] bool HasAsNewest(const SurveyedApp& _app, const Crypto::Hash256& _number) noexcept;

/// The end of a package that is wrong whatever apps there are, and None for one that isn't. `_known` holds the
/// interfaces that NeuronCore stands behind.
[[nodiscard]] Views::PackageEnd FaultOf(const AppPackage::Package& _package, std::span<const PCode::InterfaceShape> _known) noexcept;

/// What the person said, or what was asked for, besides the package itself.
/// R8: a public aggregate, so plain fields.
struct PackageWish
{
  Crypto::Hash256 task{};
  /// The app that the person picked for a package that nobody signed.
  std::optional<Crypto::Hash256> picked;
  /// The app that the package was read from, to publish a version of it again.
  std::optional<Crypto::Hash256> storedIn;
};

/// The objects on this device that were made for an app.
using ObjectsOf = std::function<std::vector<Views::PackageObject>(const Crypto::Hash256&)>;

/// All that the question says, or why there is none to ask. The package has no fault.
[[nodiscard]] std::expected<Views::PackageFacts, Views::PackageEnd> FactsOf(const AppPackage::Package& _package, const PackageWish& _wish,
                                                                            const SurveyedApps& _apps,
                                                                            std::span<const PCode::InterfaceShape> _known,
                                                                            const ObjectsOf& _objectsOf) noexcept;

} // namespace Neuron::RuntimeServiceCore
