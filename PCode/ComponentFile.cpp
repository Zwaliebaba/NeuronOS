// PCode/ComponentFile.cpp
#include "pch.h"
#include "PCode/ComponentFile.h"
#include "CoreLibrary/CheckedMath.h"
#include "CoreLibrary/LittleEndian.h"

#include <cstddef>

namespace Neuron::PCode
{

namespace
{

// Adds a section of `_count` entries of `_entryBytes` each at `_offset`, and gives where the next section begins.
[[nodiscard]] bool EndOfSection(std::uint64_t _offset, std::uint64_t _count, std::uint64_t _entryBytes, bool _alignEnd,
                                std::uint64_t& _outEnd) noexcept
{
  std::uint64_t sectionBytes = 0;
  std::uint64_t end = 0;
  if (!CoreLibrary::CheckedMultiply(_count, _entryBytes, sectionBytes) || !CoreLibrary::CheckedAdd(_offset, sectionBytes, end))
  {
    return false;
  }
  if (_alignEnd && !CoreLibrary::CheckedAlignUp(end, SECTION_ALIGNMENT_BYTES, end))
  {
    return false;
  }
  _outEnd = end;
  return true;
}

} // namespace

bool HasComponentMark(std::span<const std::uint8_t> _file) noexcept
{
  if (_file.size() < COMPONENT_MARK.size())
  {
    return false;
  }
  for (std::size_t index = 0; index < COMPONENT_MARK.size(); ++index)
  {
    if (_file[index] != COMPONENT_MARK[index])
    {
      return false;
    }
  }
  return true;
}

bool ReadComponentHeader(std::span<const std::uint8_t> _file, ComponentHeader& _outHeader) noexcept
{
  if (_file.size() < COMPONENT_HEADER_BYTES)
  {
    return false;
  }
  const std::uint8_t* bytes = _file.data();
  _outHeader.version = CoreLibrary::LoadLe32(bytes + HEADER_VERSION_OFFSET);
  _outHeader.zero = CoreLibrary::LoadLe32(bytes + HEADER_ZERO_OFFSET);
  _outHeader.memoryBytes = CoreLibrary::LoadLe64(bytes + HEADER_MEMORY_BYTES_OFFSET);
  _outHeader.readOnlyBytes = CoreLibrary::LoadLe64(bytes + HEADER_READ_ONLY_BYTES_OFFSET);
  _outHeader.callAreaBytes = CoreLibrary::LoadLe64(bytes + HEADER_CALL_AREA_BYTES_OFFSET);
  _outHeader.frameSlotCount = CoreLibrary::LoadLe64(bytes + HEADER_FRAME_SLOT_COUNT_OFFSET);
  _outHeader.interfaceBytes = CoreLibrary::LoadLe64(bytes + HEADER_INTERFACE_BYTES_OFFSET);
  _outHeader.exportCount = CoreLibrary::LoadLe32(bytes + HEADER_EXPORT_COUNT_OFFSET);
  _outHeader.functionCount = CoreLibrary::LoadLe32(bytes + HEADER_FUNCTION_COUNT_OFFSET);
  _outHeader.instructionCount = CoreLibrary::LoadLe64(bytes + HEADER_INSTRUCTION_COUNT_OFFSET);
  _outHeader.constantCount = CoreLibrary::LoadLe64(bytes + HEADER_CONSTANT_COUNT_OFFSET);
  _outHeader.memoryImageBytes = CoreLibrary::LoadLe64(bytes + HEADER_MEMORY_IMAGE_BYTES_OFFSET);
  return true;
}

bool ComputeComponentLayout(const ComponentHeader& _header, ComponentLayout& _outLayout) noexcept
{
  ComponentLayout layout{};
  layout.interfaceOffset = COMPONENT_HEADER_BYTES;
  if (!EndOfSection(layout.interfaceOffset, _header.interfaceBytes, 1, true, layout.exportsOffset) ||
      !EndOfSection(layout.exportsOffset, _header.exportCount, EXPORT_ENTRY_BYTES, true, layout.functionsOffset) ||
      !EndOfSection(layout.functionsOffset, _header.functionCount, FUNCTION_RECORD_BYTES, true, layout.codeOffset) ||
      !EndOfSection(layout.codeOffset, _header.instructionCount, INSTRUCTION_BYTES, true, layout.constantsOffset) ||
      !EndOfSection(layout.constantsOffset, _header.constantCount, CONSTANT_BYTES, true, layout.memoryImageOffset) ||
      !EndOfSection(layout.memoryImageOffset, _header.memoryImageBytes, 1, false, layout.fileBytes))
  {
    return false;
  }
  _outLayout = layout;
  return true;
}

FunctionRecord LoadFunctionRecord(const std::uint8_t* _bytes) noexcept
{
  FunctionRecord record{};
  record.firstInstruction = CoreLibrary::LoadLe32(_bytes);
  record.instructionCount = CoreLibrary::LoadLe32(_bytes + 4);
  record.slotCount = CoreLibrary::LoadLe32(_bytes + 8);
  record.parameterCount = CoreLibrary::LoadLe16(_bytes + 12);
  record.returnsValue = CoreLibrary::LoadLe16(_bytes + 14);
  return record;
}

void StoreFunctionRecord(std::uint8_t* _bytes, const FunctionRecord& _record) noexcept
{
  CoreLibrary::StoreLe32(_bytes, _record.firstInstruction);
  CoreLibrary::StoreLe32(_bytes + 4, _record.instructionCount);
  CoreLibrary::StoreLe32(_bytes + 8, _record.slotCount);
  CoreLibrary::StoreLe16(_bytes + 12, _record.parameterCount);
  CoreLibrary::StoreLe16(_bytes + 14, _record.returnsValue);
}

} // namespace Neuron::PCode
