// RuntimeServiceCore/ViewHanding.h
//
// The view of an app that was published, and what it is handed when it is opened in a task (ADR-128). Its manifest says
// all of it: the view is the component that asks for `NcView` and can be run, and each other thing it asks for is an
// object of that task. Nothing is written down beforehand, so what the person sees and what the runtime does come from
// the same function.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/AppManifest.h"
#include "Encoding/Change.h"
#include "Encoding/StartedPrograms.h"
#include "PCode/ComponentShape.h"

#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

struct ProvidedInterfaces;

/// An active object that the task owns.
/// R8: a public aggregate, so plain fields.
struct ViewObject
{
  Crypto::Hash256 object{};
  Encoding::ActiveBinding binding;

  bool operator==(const ViewObject&) const = default;
};

/// One kind of object that the view asks for.
/// R8: a public aggregate, so plain fields.
struct ViewNeed
{
  PCode::InterfaceShape shape;
  std::optional<std::uint32_t> exporter;   // the component of the same app it is linked to, or none for another app's object
  std::vector<Crypto::Hash256> fitting;    // the objects of the task that it can lead to, in ascending order
  std::optional<Crypto::Hash256> object{}; // the one it is handed
};

/// R8: a public aggregate, so plain fields.
struct ViewPlan
{
  std::uint32_t component = 0; // its place in the manifest
  std::vector<ViewNeed> needs; // each interface once, in the order in which the view asks for them
  bool isFit = true;           // it asks for nothing that a view can't have
};

/// By the interface of a need, the object that the person chose for it.
using ViewChoices = std::map<Crypto::Hash256, Crypto::Hash256>;

/// The component that is the app's view. None where the app has no view, or more than one.
[[nodiscard]] std::optional<std::uint32_t> ViewOf(const Encoding::AppManifest& _manifest, const ProvidedInterfaces& _interfaces) noexcept;

/// What the view would be handed in a task that owns these objects. An object of its own app is taken where it is the
/// only one that fits. One of another app is never taken unless the person chose it.
[[nodiscard]] std::optional<ViewPlan> PlanView(const Encoding::AppManifest& _manifest, const Crypto::Hash256& _app,
                                               std::span<const ViewObject> _objects, const ViewChoices& _chosen,
                                               const ProvidedInterfaces& _interfaces) noexcept;

/// What it is handed, in the order in which its instance's members ask, without the view itself. A watch is on the object
/// of the need at the same place. Nothing where something is missing.
[[nodiscard]] std::optional<std::vector<Encoding::ProgramImport>>
ImportsOfView(const Encoding::AppManifest& _manifest, const ViewPlan& _plan, const ProvidedInterfaces& _interfaces) noexcept;

/// How to make an object that a component of the app runs in: it keeps a value that this device decides, or is one that
/// merges. Nothing where the component calls other objects itself, since nobody would have handed them to it.
[[nodiscard]] std::optional<Encoding::CreateObject> ObjectFor(const Encoding::AppManifest& _manifest, const Crypto::Hash256& _app,
                                                              std::uint32_t _component, const Crypto::Hash256& _interfaceHash,
                                                              const Crypto::Hash256& _task, const Crypto::Hash256& _device,
                                                              const ProvidedInterfaces& _interfaces) noexcept;

} // namespace Neuron::RuntimeServiceCore
