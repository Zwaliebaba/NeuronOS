// Tools/ComponentWriter/ComponentParts.h
//
// A component as its parts, and the one function that writes them as a component file (Design/Components.md, "The
// component file"). The assembler and the compiler both write a component through here, so that the file has one
// writer. Every meaningless byte is zero and every section lies where the header says, which is what the verifier
// holds a file to; what the parts say is written as given, but for the zeros at the end of the memory image. The
// constants are written as given too: a front that asks its ConstantPool in the order of the code gets them in the
// order the verifier wants.
#pragma once

#include "Tools/ComponentWriter/WriteFault.h"
#include "PCode/ComponentFile.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace Neuron::ComponentWriter
{

/// One entry of the interface section: what the component does with the interface, and its description.
struct InterfaceEntry
{
  std::uint32_t role = 0;
  std::span<const std::uint8_t> description;
};

/// One function: its record, and its instructions as 64-bit words.
struct FunctionParts
{
  std::uint32_t slotCount = 0;
  std::uint32_t parameterCount = 0;
  std::uint32_t returnsValue = 0;
  std::span<const std::uint64_t> code;
};

struct ComponentParts
{
  std::uint32_t version = PCode::PCODE_VERSION;
  std::uint64_t memoryBytes = 0;
  std::uint64_t readOnlyBytes = 0;
  std::uint64_t callAreaBytes = 0;
  std::uint64_t frameSlotCount = 0;
  std::span<const InterfaceEntry> interfaces;
  std::span<const std::uint32_t> exports; // for each operation of each exported interface, in order: its function's number
  std::span<const FunctionParts> functions;
  std::span<const std::uint64_t> constants;
  std::span<const std::uint8_t> memoryImage; // what the start of the instance's memory holds when it starts; zeros at
                                             // its end, past the read-only part, are not written
};

/// Writes the component file. Nothing is written when a count does not fit its field or the file would be larger
/// than `_fileBytesMax`.
[[nodiscard]] std::expected<std::vector<std::uint8_t>, WriteError> WriteComponent(const ComponentParts& _parts,
                                                                                  std::size_t _fileBytesMax) noexcept;

} // namespace Neuron::ComponentWriter
