// RuntimeServiceCore/AppLinks.cpp
#include "pch.h"
#include "RuntimeServiceCore/AppLinks.h"
#include "Crypto/HashKind.h"
#include "PCode/ComponentFile.h"

#include <algorithm>
#include <limits>
#include <numeric>
#include <set>
#include <utility>

namespace Neuron::RuntimeServiceCore
{

std::optional<std::uint32_t> FindInterface(const ComponentShape& _shape, PCode::InterfaceRole _role, const Crypto::Hash256& _hash) noexcept
{
  for (std::size_t index = 0; index < _shape.interfaces.size(); ++index)
  {
    if (_shape.interfaces[index].role == _role && _shape.interfaces[index].hash == _hash)
    {
      return static_cast<std::uint32_t>(index);
    }
  }
  return std::nullopt;
}

const Encoding::AppLink* FindLink(const Encoding::AppManifest& _manifest, std::uint32_t _importer,
                                  const Crypto::Hash256& _interfaceHash) noexcept
{
  const auto found = std::ranges::find_if(_manifest.links, [&](const Encoding::AppLink& _link)
                                          { return _link.importer == _importer && _link.interfaceHash == _interfaceHash; });
  return found == _manifest.links.end() ? nullptr : &*found;
}

LinkFault CheckLinks(const Encoding::AppManifest& _manifest, std::span<const ComponentShape> _shapes,
                     std::span<const Crypto::Hash256> _provided) noexcept
{
  for (const Encoding::AppLink& link : _manifest.links)
  {
    // The indexes are inside the manifest's list, which reading it saw to.
    const auto import = link.importer < _shapes.size()
                          ? FindInterface(_shapes[link.importer], PCode::InterfaceRole::Imported, link.interfaceHash)
                          : std::nullopt;
    if (!import)
    {
      return LinkFault::NotImported;
    }
    const auto exported = link.exporter < _shapes.size()
                            ? FindInterface(_shapes[link.exporter], PCode::InterfaceRole::Exported, link.interfaceHash)
                            : std::nullopt;
    if (!exported)
    {
      return LinkFault::NotExported;
    }
    // One hash is one description, so the two agree with each other wherever one of them agrees. Both are looked at all
    // the same: this is where it would show if they did not.
    if (_shapes[link.importer].interfaces[*import].linkKind != link.kind ||
        _shapes[link.exporter].interfaces[*exported].linkKind != link.kind)
    {
      return LinkFault::KindDiffers;
    }
  }
  for (std::size_t index = 0; index < _shapes.size(); ++index)
  {
    for (const InterfaceShape& entry : _shapes[index].interfaces)
    {
      if (entry.role == PCode::InterfaceRole::Imported && entry.linkKind == PCode::LinkKind::Fused &&
          FindLink(_manifest, static_cast<std::uint32_t>(index), entry.hash) == nullptr && !std::ranges::contains(_provided, entry.hash))
      {
        return LinkFault::ImportWithoutEnd;
      }
    }
  }
  return CheckNeeds(_manifest, _shapes);
}

LinkFault CheckNeeds(const Encoding::AppManifest& _manifest, std::span<const ComponentShape> _shapes) noexcept
{
  for (std::size_t index = 0; index < _manifest.components.size() && index < _shapes.size(); ++index)
  {
    const std::vector<Encoding::ComponentBuild>& builds = _manifest.components[index].builds;
    const auto build = std::ranges::find(builds, PCode::PCODE_VERSION, &Encoding::ComponentBuild::pcodeVersion);
    if (build != builds.end() && build->memoryBytes != _shapes[index].memoryBytes)
    {
      return LinkFault::NeedsDiffer;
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

Encoding::AppManifest DescribeApp(std::uint64_t _version, std::span<const ComponentToPublish> _components,
                                  std::span<const Crypto::Hash256> _provided, std::vector<std::size_t>& _outOrder) noexcept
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
  manifest.version = _version;
  for (const std::size_t place : _outOrder)
  {
    manifest.components.push_back({.builds = {{.pcodeVersion = PCode::PCODE_VERSION,
                                               .component = names[place],
                                               .hardware = _components[place].hardware,
                                               .memoryBytes = _components[place].shape.memoryBytes}}});
  }
  for (std::size_t importer = 0; importer < _outOrder.size(); ++importer)
  {
    for (const InterfaceShape& import : _components[_outOrder[importer]].shape.interfaces)
    {
      if (import.role != PCode::InterfaceRole::Imported || std::ranges::contains(_provided, import.hash) ||
          FindLink(manifest, static_cast<std::uint32_t>(importer), import.hash) != nullptr)
      {
        continue;
      }
      std::optional<std::uint32_t> only;
      std::size_t exporterCount = 0;
      for (std::size_t exporter = 0; exporter < _outOrder.size(); ++exporter)
      {
        if (FindInterface(_components[_outOrder[exporter]].shape, PCode::InterfaceRole::Exported, import.hash))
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
