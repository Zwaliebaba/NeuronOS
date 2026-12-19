// PCode/ComponentFile.h
//
// The layout of a component file (Design/Components.md, "The component file"): a fixed header of 88 bytes and six
// sections, always all six and always in this order. Everything is little-endian and every section starts at a
// multiple of 8 bytes. The header says how big each section is and not where it is: a section begins where the one
// before it ends, rounded up to 8 bytes, and the file ends where the last one does.
//
// This is the layout and nothing more. Whether a file is a well-formed component is the verifier's to say.
#pragma once

#include <array>
#include <cstdint>
#include <span>

namespace Neuron::PCode
{

/// The one version of P-code this tree builds and runs. Zero is never a version.
inline constexpr std::uint32_t PCODE_VERSION = 1;

inline constexpr std::array<std::uint8_t, 8> COMPONENT_MARK{'N', 'C', 'P', 'C', 'O', 'D', 'E', 0};

inline constexpr std::uint64_t COMPONENT_HEADER_BYTES = 88;
inline constexpr std::uint64_t SECTION_ALIGNMENT_BYTES = 8;
inline constexpr std::uint64_t EXPORT_ENTRY_BYTES = 4;
inline constexpr std::uint64_t FUNCTION_RECORD_BYTES = 16;
inline constexpr std::uint64_t INSTRUCTION_BYTES = 8;
inline constexpr std::uint64_t CONSTANT_BYTES = 8;

/// An instance's memory begins at this address and not at zero, so that a null pointer stops the instance.
inline constexpr std::uint64_t MEMORY_BASE_ADDRESS = 65536;

inline constexpr std::uint32_t FUNCTION_COUNT_MAX = 65535;
inline constexpr std::uint32_t FUNCTION_SLOT_COUNT_MAX = 65536;

// Where each field of the header lies, in bytes from the start of the file.
inline constexpr std::uint64_t HEADER_MARK_OFFSET = 0;
inline constexpr std::uint64_t HEADER_VERSION_OFFSET = 8;
inline constexpr std::uint64_t HEADER_ZERO_OFFSET = 12;
inline constexpr std::uint64_t HEADER_MEMORY_BYTES_OFFSET = 16;
inline constexpr std::uint64_t HEADER_READ_ONLY_BYTES_OFFSET = 24;
inline constexpr std::uint64_t HEADER_CALL_AREA_BYTES_OFFSET = 32;
inline constexpr std::uint64_t HEADER_FRAME_SLOT_COUNT_OFFSET = 40;
inline constexpr std::uint64_t HEADER_INTERFACE_BYTES_OFFSET = 48;
inline constexpr std::uint64_t HEADER_EXPORT_COUNT_OFFSET = 56;
inline constexpr std::uint64_t HEADER_FUNCTION_COUNT_OFFSET = 60;
inline constexpr std::uint64_t HEADER_INSTRUCTION_COUNT_OFFSET = 64;
inline constexpr std::uint64_t HEADER_CONSTANT_COUNT_OFFSET = 72;
inline constexpr std::uint64_t HEADER_MEMORY_IMAGE_BYTES_OFFSET = 80;

/// The header's fields after the mark, as numbers. Reading one checks nothing but that 88 bytes were there.
struct ComponentHeader
{
  std::uint32_t version;
  std::uint32_t zero;
  std::uint64_t memoryBytes;
  std::uint64_t readOnlyBytes;
  std::uint64_t callAreaBytes;
  std::uint64_t frameSlotCount;
  std::uint64_t interfaceBytes;
  std::uint32_t exportCount;
  std::uint32_t functionCount;
  std::uint64_t instructionCount;
  std::uint64_t constantCount;
  std::uint64_t memoryImageBytes;
};

/// Where each section begins, in bytes from the start of the file, and where the file ends.
struct ComponentLayout
{
  std::uint64_t interfaceOffset;
  std::uint64_t exportsOffset;
  std::uint64_t functionsOffset;
  std::uint64_t codeOffset;
  std::uint64_t constantsOffset;
  std::uint64_t memoryImageOffset;
  std::uint64_t fileBytes;
};

/// One record of the functions section.
struct FunctionRecord
{
  std::uint32_t firstInstruction;
  std::uint32_t instructionCount;
  std::uint32_t slotCount;
  std::uint16_t parameterCount;
  std::uint16_t returnsValue;
};

/// True when the file begins with the eight bytes of the mark.
[[nodiscard]] bool HasComponentMark(std::span<const std::uint8_t> _file) noexcept;

/// Reads the header's fields. False, with nothing written, when the file is shorter than a header.
[[nodiscard]] bool ReadComponentHeader(std::span<const std::uint8_t> _file, ComponentHeader& _outHeader) noexcept;

/// Works out where each section lies from the sizes in the header. False, with nothing written, when a size is so
/// large that a position does not fit in 64 bits; such a header describes no file.
[[nodiscard]] bool ComputeComponentLayout(const ComponentHeader& _header, ComponentLayout& _outLayout) noexcept;

/// Reads one function record from its 16 bytes.
[[nodiscard]] FunctionRecord LoadFunctionRecord(const std::uint8_t* _bytes) noexcept;

/// Writes one function record as its 16 bytes.
void StoreFunctionRecord(std::uint8_t* _bytes, const FunctionRecord& _record) noexcept;

} // namespace Neuron::PCode
