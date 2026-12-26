// RuntimeServiceCore/ViewHanding.cpp
#include "pch.h"
#include "RuntimeServiceCore/ViewHanding.h"

#include "RuntimeServiceCore/AppLinks.h"
#include "RuntimeServiceCore/RuntimeCore.h"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace Neuron::RuntimeServiceCore
{
namespace
{

/// What a component asks of others than those that run in its instance.
struct AskedOutside
{
  const PCode::InterfaceShape* shape = nullptr;
  std::optional<std::uint32_t> exporter;
};

/// In the order in which the instance's imports are bound.
[[nodiscard]] std::vector<AskedOutside> AskedBy(const Encoding::AppManifest& _manifest, std::uint32_t _entry) noexcept
{
  std::vector<AskedOutside> asked;
  for (const std::uint32_t member : FusedGroupOf(_manifest, _entry))
  {
    for (const PCode::InterfaceShape& shape : _manifest.components[member].interfaces)
    {
      const Encoding::AppLink* const link = FindLink(_manifest, member, shape.hash);
      if (shape.role == PCode::InterfaceRole::Imported && (link == nullptr || link->kind == PCode::LinkKind::Splittable))
      {
        asked.push_back({.shape = &shape, .exporter = link == nullptr ? std::nullopt : std::optional(link->exporter)});
      }
    }
  }
  return asked;
}

/// Whether the object is one that this leads to, as ADR-097 has it for every import.
[[nodiscard]] bool Fits(const ViewObject& _object, const AskedOutside& _asked, const Encoding::AppManifest& _manifest,
                        const Crypto::Hash256& _app) noexcept
{
  return _object.binding.exportedInterface == _asked.shape->hash &&
         (_asked.exporter
            ? _object.binding.app == _app && std::ranges::contains(_manifest.components[*_asked.exporter].builds, _object.binding.component,
                                                                   &Encoding::ComponentBuild::component)
            : _object.binding.app != _app);
}

} // namespace

std::optional<std::uint32_t> ViewOf(const Encoding::AppManifest& _manifest, const ProvidedInterfaces& _interfaces) noexcept
{
  std::optional<std::uint32_t> view;
  for (std::uint32_t index = 0; index < _manifest.components.size(); ++index)
  {
    const Encoding::AppComponent& component = _manifest.components[index];
    if (!FindInterface(component, PCode::InterfaceRole::Exported, _interfaces.program) ||
        !FindInterface(component, PCode::InterfaceRole::Imported, _interfaces.view) ||
        FindLink(_manifest, index, _interfaces.view) != nullptr)
    {
      continue;
    }
    if (view)
    {
      return std::nullopt;
    }
    view = index;
  }
  return view;
}

std::optional<ViewPlan> PlanView(const Encoding::AppManifest& _manifest, const Crypto::Hash256& _app, std::span<const ViewObject> _objects,
                                 const ViewChoices& _chosen, const ProvidedInterfaces& _interfaces) noexcept
{
  const auto view = ViewOf(_manifest, _interfaces);
  if (!view)
  {
    return std::nullopt;
  }
  ViewPlan plan{.component = *view, .needs = {}};
  std::size_t watchCount = 0;
  for (const AskedOutside& asked : AskedBy(_manifest, *view))
  {
    const Crypto::Hash256& hash = asked.shape->hash;
    if (!asked.exporter && hash == _interfaces.watch)
    {
      ++watchCount;
      continue;
    }
    if (!asked.exporter && (hash == _interfaces.view || hash == _interfaces.console))
    {
      continue;
    }
    if (asked.shape->linkKind != PCode::LinkKind::Splittable)
    {
      plan.isFit = false; // NeuronCore's, for the object that an activation runs on, and a view runs on none
      continue;
    }
    const auto known = std::ranges::find(plan.needs, hash, [](const ViewNeed& _need) { return _need.shape.hash; });
    if (known != plan.needs.end())
    {
      plan.isFit = plan.isFit && known->exporter == asked.exporter;
      continue;
    }
    ViewNeed need{.shape = *asked.shape, .exporter = asked.exporter, .fitting = {}};
    for (const ViewObject& object : _objects)
    {
      if (Fits(object, asked, _manifest, _app))
      {
        need.fitting.push_back(object.object);
      }
    }
    std::ranges::sort(need.fitting);
    const auto chosen = _chosen.find(hash);
    if (chosen != _chosen.end() && std::ranges::binary_search(need.fitting, chosen->second))
    {
      need.object = chosen->second;
    }
    else if (need.exporter && need.fitting.size() == 1)
    {
      need.object = need.fitting.front();
    }
    plan.needs.push_back(std::move(need));
  }
  plan.isFit = plan.isFit && watchCount <= plan.needs.size();
  return plan;
}

std::optional<std::vector<Encoding::ProgramImport>> ImportsOfView(const Encoding::AppManifest& _manifest, const ViewPlan& _plan,
                                                                  const ProvidedInterfaces& _interfaces) noexcept
{
  if (!_plan.isFit)
  {
    return std::nullopt;
  }
  std::vector<Encoding::ProgramImport> imports;
  std::size_t watchCount = 0;
  for (const AskedOutside& asked : AskedBy(_manifest, _plan.component))
  {
    const Crypto::Hash256& hash = asked.shape->hash;
    if (!asked.exporter && hash == _interfaces.view)
    {
      continue;
    }
    if (!asked.exporter && hash == _interfaces.console)
    {
      imports.emplace_back(Encoding::ConsoleImport{});
      continue;
    }
    const bool isWatch = !asked.exporter && hash == _interfaces.watch;
    const auto need = isWatch ? _plan.needs.begin() + static_cast<std::ptrdiff_t>(std::min(watchCount++, _plan.needs.size()))
                              : std::ranges::find(_plan.needs, hash, [](const ViewNeed& _need) { return _need.shape.hash; });
    const std::optional<Crypto::Hash256> object = need != _plan.needs.end() ? need->object : std::nullopt;
    if (!object)
    {
      return std::nullopt;
    }
    if (isWatch)
    {
      imports.emplace_back(Encoding::WatchImport{.object = *object});
      continue;
    }
    imports.emplace_back(
      Encoding::ActiveObjectImport{.capability = {.object = *object, .delegation = std::nullopt}, .interfaceHash = hash});
  }
  return imports;
}

std::optional<Encoding::CreateObject> ObjectFor(const Encoding::AppManifest& _manifest, const Crypto::Hash256& _app,
                                                std::uint32_t _component, const Crypto::Hash256& _interfaceHash,
                                                const Crypto::Hash256& _task, const Crypto::Hash256& _device,
                                                const ProvidedInterfaces& _interfaces) noexcept
{
  const Encoding::ComponentBuild* const build = BuildToRun(_manifest.components[_component]);
  if (build == nullptr)
  {
    return std::nullopt;
  }
  bool hasCounter = false;
  bool hasValue = false;
  for (const AskedOutside& asked : AskedBy(_manifest, _component))
  {
    const Crypto::Hash256& hash = asked.shape->hash;
    const bool isValue = hash == _interfaces.value || hash == _interfaces.content;
    if (asked.exporter || (hash != _interfaces.counter && !isValue && hash != _interfaces.keeper && hash != _interfaces.console))
    {
      return std::nullopt;
    }
    hasCounter = hasCounter || hash == _interfaces.counter;
    hasValue = hasValue || isValue;
  }
  if (hasCounter && hasValue)
  {
    return std::nullopt; // no object is both
  }
  return Encoding::CreateObject{.mode = hasValue ? Encoding::ConsistencyMode{Encoding::DecidedByOneDevice{.device = _device}}
                                                 : Encoding::ConsistencyMode{Encoding::MergeMode{}},
                                .objectType = hasValue ? Encoding::VALUE_OBJECT_TYPE : Encoding::COUNTER_OBJECT_TYPE,
                                .owningTask = _task,
                                .binding =
                                  Encoding::ActiveBinding{.app = _app, .component = build->component, .exportedInterface = _interfaceHash},
                                // A value and a large content are written whole each time, so what a version replaced
                                // may go after a time (ADR-130). Nothing else the runtime makes says so.
                                .isEachVersionWhole = hasValue};
}

} // namespace Neuron::RuntimeServiceCore
