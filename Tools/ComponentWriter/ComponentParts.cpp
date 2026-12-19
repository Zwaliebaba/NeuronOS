// Tools/ComponentWriter/ComponentParts.cpp
#include "pch.h"
#include "Tools/ComponentWriter/ComponentParts.h"
#include "CoreLibrary/ByteWriter.h"

#include <array>
#include <limits>

namespace Neuron::ComponentWriter
{

namespace
{

constexpr std::uint64_t U16_MAX = std::numeric_limits<std::uint16_t>::max();
constexpr std::uint64_t U32_MAX = std::numeric_limits<std::uint32_t>::max();

[[nodiscard]] std::unexpected<WriteError> Refused(WriteFault _fault) noexcept
{
  return std::unexpected(WriteError{.fault = _fault, .interfaceIndex = 0});
}

} // namespace

std::expected<std::vector<std::uint8_t>, WriteError> WriteComponent(const ComponentParts& _parts, std::size_t _fileBytesMax) noexcept
{
  // What the header and a function's record hold in 32 bits or in 16.
  if (_parts.interfaces.size() > U32_MAX || _parts.exports.size() > U32_MAX || _parts.functions.size() > U32_MAX)
  {
    return Refused(WriteFault::CountOutOfRange);
  }
  std::uint64_t instructionCount = 0;
  for (const FunctionParts& function : _parts.functions)
  {
    if (function.parameterCount > U16_MAX || function.returnsValue > U16_MAX || function.code.size() > U32_MAX)
    {
      return Refused(WriteFault::CountOutOfRange);
    }
    instructionCount += function.code.size();
    // Each function's first instruction is named in 32 bits.
    if (instructionCount > U32_MAX)
    {
      return Refused(WriteFault::CountOutOfRange);
    }
  }

  // The memory is zero past the image, so zeros at its end are not written: a component has one spelling (ADR-004).
  // The read-only part keeps its zeros, since its size says which bytes can't be written; an image shorter than the
  // read-only part is written as it is, for the verifier to refuse.
  std::size_t imageBytes = _parts.memoryImage.size();
  const std::size_t readOnlyBytes = _parts.readOnlyBytes < imageBytes ? static_cast<std::size_t>(_parts.readOnlyBytes) : imageBytes;
  while (imageBytes > readOnlyBytes && _parts.memoryImage[imageBytes - 1] == 0)
  {
    --imageBytes;
  }
  const std::span<const std::uint8_t> memoryImage = _parts.memoryImage.first(imageBytes);

  // A write that does not fit is remembered by the writer, and asked about once at the end.
  // The interface section: a count, a zero, and each interface with its role and its description.
  CoreLibrary::ByteWriter interfaceSection(_fileBytesMax);
  interfaceSection.WriteU32(static_cast<std::uint32_t>(_parts.interfaces.size()));
  interfaceSection.WriteU32(0);
  for (const InterfaceEntry& entry : _parts.interfaces)
  {
    if (entry.description.size() > U32_MAX)
    {
      return Refused(WriteFault::CountOutOfRange);
    }
    interfaceSection.WriteU32(entry.role);
    interfaceSection.WriteU32(static_cast<std::uint32_t>(entry.description.size()));
    interfaceSection.WriteBytes(entry.description);
    interfaceSection.PadWithZeros(PCode::SECTION_ALIGNMENT_BYTES);
  }

  CoreLibrary::ByteWriter file(_fileBytesMax);
  file.WriteBytes(PCode::COMPONENT_MARK);
  file.WriteU32(_parts.version);
  file.WriteU32(0);
  file.WriteU64(_parts.memoryBytes);
  file.WriteU64(_parts.readOnlyBytes);
  file.WriteU64(_parts.callAreaBytes);
  file.WriteU64(_parts.frameSlotCount);
  file.WriteU64(interfaceSection.SizeBytes());
  file.WriteU32(static_cast<std::uint32_t>(_parts.exports.size()));
  file.WriteU32(static_cast<std::uint32_t>(_parts.functions.size()));
  file.WriteU64(instructionCount);
  file.WriteU64(_parts.constants.size());
  file.WriteU64(memoryImage.size());

  file.WriteBytes(interfaceSection.Bytes());
  file.PadWithZeros(PCode::SECTION_ALIGNMENT_BYTES);

  for (const std::uint32_t functionNumber : _parts.exports)
  {
    file.WriteU32(functionNumber);
  }
  file.PadWithZeros(PCode::SECTION_ALIGNMENT_BYTES);

  // Every function begins where the one before it ends.
  std::uint64_t firstInstruction = 0;
  for (const FunctionParts& function : _parts.functions)
  {
    PCode::FunctionRecord record{};
    record.firstInstruction = static_cast<std::uint32_t>(firstInstruction);
    record.instructionCount = static_cast<std::uint32_t>(function.code.size());
    record.slotCount = function.slotCount;
    record.parameterCount = static_cast<std::uint16_t>(function.parameterCount);
    record.returnsValue = static_cast<std::uint16_t>(function.returnsValue);
    std::array<std::uint8_t, PCode::FUNCTION_RECORD_BYTES> encoded{};
    PCode::StoreFunctionRecord(encoded.data(), record);
    file.WriteBytes(encoded);
    firstInstruction += function.code.size();
  }
  for (const FunctionParts& function : _parts.functions)
  {
    for (const std::uint64_t word : function.code)
    {
      file.WriteU64(word);
    }
  }
  for (const std::uint64_t constant : _parts.constants)
  {
    file.WriteU64(constant);
  }
  file.WriteBytes(memoryImage);

  if (interfaceSection.Failed() || file.Failed())
  {
    return Refused(WriteFault::TooLarge);
  }
  return file.TakeBytes();
}

} // namespace Neuron::ComponentWriter
