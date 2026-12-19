// PCode/InterfaceSection.h
//
// The interface section of a component file (Design/Components.md, "The interface's encoding"): a count, then for
// each interface its role, the size of its description, and the description, filled up with zeros to a multiple of
// 8 bytes. `calli` names an interface by its place in this list, counted from 0.
//
// This splits the section into its entries. Reading a description is PCode/InterfaceDescription.h.
#pragma once

#include "PCode/InterfaceEncoding.h"

#include <cstdint>
#include <span>
#include <vector>

namespace Neuron::PCode
{

enum class InterfaceSectionFault : std::uint32_t
{
  None = 0,
  Truncated,      // the section ends before its entries do
  ZeroNotZero,    // the field that must be zero is not
  BadRole,        // not imported, exported or named
  PaddingNotZero, // a byte that only fills up to a multiple of 8 is not zero
  TrailingBytes,  // bytes after the last entry
  TooManyEntries  // the section says it holds more than INTERFACE_COUNT_MAX
};

struct InterfaceSectionEntry
{
  InterfaceRole role = InterfaceRole::Imported;
  std::span<const std::uint8_t> description; // a view of the section's bytes
};

/// Splits the section into its entries. On anything but None, `_outEntries` is not to be used. The count the
/// section states is held against INTERFACE_COUNT_MAX and against the section's size before a list is made for
/// it, so the list is never larger than that many entries.
[[nodiscard]] InterfaceSectionFault ReadInterfaceSection(std::span<const std::uint8_t> _section,
                                                         std::vector<InterfaceSectionEntry>& _outEntries) noexcept;

} // namespace Neuron::PCode
