// Tools/FixtureCore/ComponentInterface.cpp
#include "pch.h"
#include "Tools/FixtureCore/ComponentInterface.h"
#include "Crypto/HashKind.h"
#include "PCode/ComponentFile.h"
#include "PCode/InterfaceDescription.h"
#include "PCode/InterfaceSection.h"

#include <optional>
#include <vector>

namespace Neuron::FixtureCore
{

namespace
{

/// Whether the name carries the module word of what NeuronCore offers apps (AGENTS.md §1, "C for apps").
[[nodiscard]] bool IsOffered(std::span<const std::uint8_t> _name) noexcept
{
  return _name.size() >= 2 && _name[0] == 'N' && _name[1] == 'c';
}

/// An interface of a component's list, with its description read. The views are of the component's bytes.
struct ListedInterface
{
  PCode::InterfaceRole role;
  std::span<const std::uint8_t> name;
  Crypto::Hash256 hash;
};

[[nodiscard]] std::expected<std::vector<ListedInterface>, FixtureFault> InterfacesOf(std::span<const std::uint8_t> _component) noexcept
{
  PCode::ComponentHeader header{};
  PCode::ComponentLayout layout{};
  if (!PCode::HasComponentMark(_component) || !PCode::ReadComponentHeader(_component, header) || header.version != PCode::PCODE_VERSION ||
      !PCode::ComputeComponentLayout(header, layout) || layout.fileBytes != _component.size() ||
      layout.interfaceOffset > _component.size() || header.interfaceBytes > _component.size() - layout.interfaceOffset)
  {
    return std::unexpected(FixtureFault::ComponentRefused);
  }
  std::vector<PCode::InterfaceSectionEntry> entries;
  if (PCode::ReadInterfaceSection(
        _component.subspan(static_cast<std::size_t>(layout.interfaceOffset), static_cast<std::size_t>(header.interfaceBytes)), entries) !=
      PCode::InterfaceSectionFault::None)
  {
    return std::unexpected(FixtureFault::ComponentRefused);
  }
  std::vector<ListedInterface> interfaces;
  interfaces.reserve(entries.size());
  for (const PCode::InterfaceSectionEntry& entry : entries)
  {
    PCode::InterfaceDescription description;
    if (PCode::ReadInterfaceDescription(entry.description, description) != PCode::DescriptionFault::None)
    {
      return std::unexpected(FixtureFault::ComponentRefused);
    }
    interfaces.push_back(
      {.role = entry.role, .name = description.name, .hash = Crypto::HashOf(Crypto::HashKind::Interface, entry.description)});
  }
  return interfaces;
}

} // namespace

std::expected<Crypto::Hash256, FixtureFault> ExportedInterfaceOf(std::span<const std::uint8_t> _component) noexcept
{
  const auto interfaces = InterfacesOf(_component);
  if (!interfaces)
  {
    return std::unexpected(interfaces.error());
  }
  std::optional<Crypto::Hash256> exported;
  for (const ListedInterface& listed : *interfaces)
  {
    if (listed.role != PCode::InterfaceRole::Exported || IsOffered(listed.name))
    {
      continue;
    }
    if (exported)
    {
      return std::unexpected(FixtureFault::ComponentRefused);
    }
    exported = listed.hash;
  }
  if (!exported)
  {
    return std::unexpected(FixtureFault::ComponentRefused);
  }
  return *exported;
}

std::expected<std::vector<ImportedInterface>, FixtureFault> ImportsOf(std::span<const std::uint8_t> _component) noexcept
{
  const auto interfaces = InterfacesOf(_component);
  if (!interfaces)
  {
    return std::unexpected(interfaces.error());
  }
  std::vector<ImportedInterface> imports;
  for (const ListedInterface& listed : *interfaces)
  {
    if (listed.role == PCode::InterfaceRole::Imported)
    {
      imports.push_back({.name = {listed.name.begin(), listed.name.end()}, .hash = listed.hash});
    }
  }
  return imports;
}

} // namespace Neuron::FixtureCore
