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

} // namespace

std::expected<Crypto::Hash256, FixtureFault> ExportedInterfaceOf(std::span<const std::uint8_t> _component) noexcept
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
  std::optional<Crypto::Hash256> exported;
  for (const PCode::InterfaceSectionEntry& entry : entries)
  {
    if (entry.role != PCode::InterfaceRole::Exported)
    {
      continue;
    }
    PCode::InterfaceDescription description;
    if (PCode::ReadInterfaceDescription(entry.description, description) != PCode::DescriptionFault::None)
    {
      return std::unexpected(FixtureFault::ComponentRefused);
    }
    if (IsOffered(description.name))
    {
      continue;
    }
    if (exported)
    {
      return std::unexpected(FixtureFault::ComponentRefused);
    }
    exported = Crypto::HashOf(Crypto::HashKind::Interface, entry.description);
  }
  if (!exported)
  {
    return std::unexpected(FixtureFault::ComponentRefused);
  }
  return *exported;
}

} // namespace Neuron::FixtureCore
