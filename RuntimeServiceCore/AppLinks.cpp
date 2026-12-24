// RuntimeServiceCore/AppLinks.cpp
#include "pch.h"
#include "RuntimeServiceCore/AppLinks.h"
#include "Crypto/HashKind.h"
#include "PCode/ComponentFile.h"

#include <algorithm>
#include <limits>
#include <map>
#include <numeric>
#include <set>
#include <utility>

namespace Neuron::RuntimeServiceCore
{

namespace
{

[[nodiscard]] bool IsKnownImport(std::span<const PCode::InterfaceShape> _known, const Crypto::Hash256& _hash) noexcept
{
  return std::ranges::any_of(_known, [&_hash](const PCode::InterfaceShape& _one)
                             { return _one.role == PCode::InterfaceRole::Imported && _one.hash == _hash; });
}

} // namespace

std::optional<std::uint32_t> FindInterface(const Encoding::AppComponent& _component, PCode::InterfaceRole _role,
                                           const Crypto::Hash256& _hash) noexcept
{
  for (std::size_t index = 0; index < _component.interfaces.size(); ++index)
  {
    if (_component.interfaces[index].role == _role && _component.interfaces[index].hash == _hash)
    {
      return static_cast<std::uint32_t>(index);
    }
  }
  return std::nullopt;
}

const Encoding::ComponentBuild* BuildToRun(const Encoding::AppComponent& _component) noexcept
{
  const auto build = std::ranges::find(_component.builds, PCode::PCODE_VERSION, &Encoding::ComponentBuild::pcodeVersion);
  return build == _component.builds.end() ? nullptr : &*build;
}

PCode::ComponentShape ShapeOf(const Encoding::AppComponent& _component, const Encoding::ComponentBuild& _build) noexcept
{
  return {.interfaces = _component.interfaces, .memoryBytes = _build.memoryBytes, .frameSlotCount = _build.frameSlotCount};
}

const Encoding::AppLink* FindLink(const Encoding::AppManifest& _manifest, std::uint32_t _importer,
                                  const Crypto::Hash256& _interfaceHash) noexcept
{
  const auto found = std::ranges::find_if(_manifest.links, [&](const Encoding::AppLink& _link)
                                          { return _link.importer == _importer && _link.interfaceHash == _interfaceHash; });
  return found == _manifest.links.end() ? nullptr : &*found;
}

LinkFault CheckLinks(const Encoding::AppManifest& _manifest, std::span<const PCode::InterfaceShape> _known) noexcept
{
  // What is said of each name: by NeuronCore first, and then by whichever component comes first.
  std::map<Crypto::Hash256, const PCode::InterfaceShape*> said;
  for (const PCode::InterfaceShape& entry : _known)
  {
    said.emplace(entry.hash, &entry);
  }
  for (const Encoding::AppComponent& component : _manifest.components)
  {
    for (const PCode::InterfaceShape& entry : component.interfaces)
    {
      const PCode::InterfaceShape& first = *said.emplace(entry.hash, &entry).first->second;
      if (first.linkKind != entry.linkKind || first.operations != entry.operations)
      {
        return LinkFault::InterfaceDiffers;
      }
    }
  }
  for (const Encoding::AppLink& link : _manifest.links)
  {
    // The indexes are inside the manifest's list, which reading it saw to.
    if (link.importer >= _manifest.components.size() ||
        !FindInterface(_manifest.components[link.importer], PCode::InterfaceRole::Imported, link.interfaceHash))
    {
      return LinkFault::NotImported;
    }
    if (link.exporter >= _manifest.components.size() ||
        !FindInterface(_manifest.components[link.exporter], PCode::InterfaceRole::Exported, link.interfaceHash))
    {
      return LinkFault::NotExported;
    }
    if (said.at(link.interfaceHash)->linkKind != link.kind)
    {
      return LinkFault::KindDiffers;
    }
  }
  for (std::size_t index = 0; index < _manifest.components.size(); ++index)
  {
    for (const PCode::InterfaceShape& entry : _manifest.components[index].interfaces)
    {
      if (entry.role == PCode::InterfaceRole::Imported && entry.linkKind == PCode::LinkKind::Fused &&
          FindLink(_manifest, static_cast<std::uint32_t>(index), entry.hash) == nullptr && !IsKnownImport(_known, entry.hash))
      {
        return LinkFault::ImportWithoutEnd;
      }
    }
  }
  return LinkFault::None;
}

std::optional<ComponentNeeds> NeedsOf(const Encoding::AppManifest& _manifest, const Crypto::Hash256& _component) noexcept
{
  for (std::size_t index = 0; index < _manifest.components.size(); ++index)
  {
    const std::vector<Encoding::ComponentBuild>& entryBuilds = _manifest.components[index].builds;
    const auto entry = std::ranges::find(entryBuilds, _component, &Encoding::ComponentBuild::component);
    if (entry == entryBuilds.end())
    {
      continue;
    }
    ComponentNeeds needs;
    std::set<Encoding::HardwareKind> hardware;
    for (const std::uint32_t member : FusedGroupOf(_manifest, static_cast<std::uint32_t>(index)))
    {
      const std::vector<Encoding::ComponentBuild>& builds = _manifest.components[member].builds;
      const auto same = std::ranges::find(builds, entry->pcodeVersion, &Encoding::ComponentBuild::pcodeVersion);
      const Encoding::ComponentBuild& build = same == builds.end() ? builds.front() : *same;
      hardware.insert(build.hardware.begin(), build.hardware.end());
      needs.memoryBytes += std::min(build.memoryBytes, std::numeric_limits<std::uint64_t>::max() - needs.memoryBytes);
    }
    needs.hardware.assign(hardware.begin(), hardware.end());
    return needs;
  }
  return std::nullopt;
}

std::vector<std::uint32_t> FusedGroupOf(const Encoding::AppManifest& _manifest, std::uint32_t _entry) noexcept
{
  std::vector<std::uint32_t> group{_entry};
  for (std::size_t next = 0; next < group.size(); ++next)
  {
    for (const Encoding::AppLink& link : _manifest.links)
    {
      if (link.importer == group[next] && link.kind == PCode::LinkKind::Fused && !std::ranges::contains(group, link.exporter))
      {
        group.push_back(link.exporter);
      }
    }
  }
  std::sort(group.begin() + 1, group.end());
  return group;
}

Encoding::AppManifest DescribeApp(const AppLabel& _label, std::span<const ComponentToPublish> _components,
                                  std::span<const PCode::InterfaceShape> _known, std::vector<std::size_t>& _outOrder) noexcept
{
  std::vector<Crypto::Hash256> names;
  names.reserve(_components.size());
  for (const ComponentToPublish& component : _components)
  {
    names.push_back(Crypto::HashOf(Crypto::HashKind::Component, component.file));
  }
  _outOrder.resize(_components.size());
  std::iota(_outOrder.begin(), _outOrder.end(), std::size_t{0});
  std::ranges::sort(_outOrder, {}, [&names](std::size_t _index) { return names[_index]; });

  Encoding::AppManifest manifest;
  manifest.name = _label.name;
  manifest.mark = _label.mark;
  manifest.version = _label.version;
  for (const std::size_t place : _outOrder)
  {
    const PCode::ComponentShape& shape = _components[place].shape;
    manifest.components.push_back({.interfaces = shape.interfaces,
                                   .builds = {{.pcodeVersion = PCode::PCODE_VERSION,
                                               .component = names[place],
                                               .hardware = _components[place].hardware,
                                               .memoryBytes = shape.memoryBytes,
                                               .frameSlotCount = shape.frameSlotCount}}});
  }
  for (std::size_t importer = 0; importer < manifest.components.size(); ++importer)
  {
    for (const PCode::InterfaceShape& import : manifest.components[importer].interfaces)
    {
      if (import.role != PCode::InterfaceRole::Imported || IsKnownImport(_known, import.hash) ||
          FindLink(manifest, static_cast<std::uint32_t>(importer), import.hash) != nullptr)
      {
        continue;
      }
      std::optional<std::uint32_t> only;
      std::size_t exporterCount = 0;
      for (std::size_t exporter = 0; exporter < manifest.components.size(); ++exporter)
      {
        if (FindInterface(manifest.components[exporter], PCode::InterfaceRole::Exported, import.hash))
        {
          only = static_cast<std::uint32_t>(exporter);
          ++exporterCount;
        }
      }
      if (only && exporterCount == 1)
      {
        manifest.links.push_back(
          {.importer = static_cast<std::uint32_t>(importer), .interfaceHash = import.hash, .exporter = *only, .kind = import.linkKind});
      }
    }
  }
  std::ranges::sort(manifest.links, {}, [](const Encoding::AppLink& _link) { return std::pair(_link.importer, _link.interfaceHash); });
  return manifest;
}

} // namespace Neuron::RuntimeServiceCore
