// PCode/InterfaceSection.cpp
#include "pch.h"
#include "PCode/InterfaceSection.h"
#include "CoreLibrary/ByteReader.h"

#include <utility>

namespace Neuron::PCode
{

namespace
{

// What the smallest entry takes in the section: its role and the size of a description of no bytes.
constexpr std::size_t ENTRY_BYTES_MIN = 8;

} // namespace

InterfaceSectionFault ReadInterfaceSection(std::span<const std::uint8_t> _section, std::vector<InterfaceSectionEntry>& _outEntries) noexcept
{
  CoreLibrary::ByteReader reader(_section);
  std::uint32_t interfaceCount = 0;
  std::uint32_t zero = 0;
  if (!reader.ReadU32(interfaceCount) || !reader.ReadU32(zero))
  {
    return InterfaceSectionFault::Truncated;
  }
  if (zero != 0)
  {
    return InterfaceSectionFault::ZeroNotZero;
  }

  // The count is the file's. It is held against the ceiling, and against the entries the section has room for,
  // before anything is sized by it (AGENTS.md R16): an entry in the list is larger than the 8 bytes the smallest
  // one takes in the file.
  if (interfaceCount > INTERFACE_COUNT_MAX)
  {
    return InterfaceSectionFault::TooManyEntries;
  }
  if (interfaceCount > reader.RemainingBytes() / ENTRY_BYTES_MIN)
  {
    return InterfaceSectionFault::Truncated;
  }
  std::vector<InterfaceSectionEntry> entries;
  entries.reserve(interfaceCount);
  for (std::uint32_t index = 0; index < interfaceCount; ++index)
  {
    std::uint32_t role = 0;
    std::uint32_t descriptionBytes = 0;
    if (!reader.ReadU32(role) || !reader.ReadU32(descriptionBytes))
    {
      return InterfaceSectionFault::Truncated;
    }
    if (role != static_cast<std::uint32_t>(InterfaceRole::Imported) && role != static_cast<std::uint32_t>(InterfaceRole::Exported) &&
        role != static_cast<std::uint32_t>(InterfaceRole::Named))
    {
      return InterfaceSectionFault::BadRole;
    }
    InterfaceSectionEntry entry{};
    entry.role = static_cast<InterfaceRole>(role);
    if (!reader.ReadBytes(descriptionBytes, entry.description))
    {
      return InterfaceSectionFault::Truncated;
    }
    // Told apart from a non-zero byte: a section that ends inside the padding is truncated.
    const std::size_t paddingBytes = (8 - reader.PositionBytes() % 8) % 8;
    if (reader.RemainingBytes() < paddingBytes)
    {
      return InterfaceSectionFault::Truncated;
    }
    if (!reader.SkipZeroPadding(8))
    {
      return InterfaceSectionFault::PaddingNotZero;
    }
    entries.push_back(entry);
  }
  if (reader.RemainingBytes() != 0)
  {
    return InterfaceSectionFault::TrailingBytes;
  }
  _outEntries = std::move(entries);
  return InterfaceSectionFault::None;
}

} // namespace Neuron::PCode
