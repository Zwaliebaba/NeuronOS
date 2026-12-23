// Runtime/Component.cpp
//
// The verifier. It is one pass over the file in the order the file is laid out, and every loop in it is bounded by
// the size of the file: the header's sizes are checked against the file's size before anything is read by them.
#include "pch.h"
#include "Runtime/Component.h"

#include "CoreLibrary/CheckedMath.h"
#include "CoreLibrary/LittleEndian.h"
#include "Crypto/ConstantTime.h"
#include "Crypto/HashKind.h"
#include "PCode/Instruction.h"
#include "PCode/InterfaceSection.h"
#include "PCode/Opcode.h"
#include "Runtime/CallValues.h"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <utility>
#include <vector>

namespace Neuron::Runtime
{

namespace
{

[[nodiscard]] VerifyError Fault(VerifyFault _fault) noexcept
{
  VerifyError error{};
  error.fault = _fault;
  return error;
}

[[nodiscard]] VerifyError InterfaceFault(VerifyFault _fault, std::size_t _interfaceIndex, std::uint32_t _detail = 0) noexcept
{
  VerifyError error{};
  error.fault = _fault;
  error.interfaceIndex = static_cast<std::uint32_t>(_interfaceIndex);
  error.detail = _detail;
  return error;
}

[[nodiscard]] VerifyError ConstantFault(VerifyFault _fault, std::uint64_t _constantIndex) noexcept
{
  VerifyError error;
  error.fault = _fault;
  error.constantIndex = _constantIndex;
  return error;
}

[[nodiscard]] VerifyError FunctionFault(VerifyFault _fault, std::size_t _functionIndex, std::uint32_t _instructionIndex = 0) noexcept
{
  VerifyError error{};
  error.fault = _fault;
  error.functionNumber = static_cast<std::uint32_t>(_functionIndex + 1);
  error.instructionIndex = _instructionIndex;
  return error;
}

[[nodiscard]] bool AllZero(std::span<const std::uint8_t> _bytes) noexcept
{
  return std::ranges::all_of(_bytes, [](std::uint8_t _byte) { return _byte == 0; });
}

[[nodiscard]] bool SameHash(std::span<const std::uint8_t> _left, std::span<const std::uint8_t> _right) noexcept
{
  return Crypto::ConstantTimeEqual(_left, _right);
}

// An order for the hashes of the interfaces in one list, to find one among many. The hashes are public names and
// this decides nothing by itself: whether two are the same is still SameHash's answer.
[[nodiscard]] bool HashBefore(std::span<const std::uint8_t> _left, std::span<const std::uint8_t> _right) noexcept
{
  return std::ranges::lexicographical_compare(_left, _right);
}

} // namespace

std::uint32_t OperationSlotCount(const PCode::InterfaceDescription& _description, const PCode::OperationDescription& _operation) noexcept
{
  return 1 + ValueSlotCount(_description, _operation); // the handle, then the values
}

std::expected<Component, VerifyError> Component::Verify(std::span<const std::uint8_t> _file) noexcept
{
  Component component;
  component.m_file.assign(_file.begin(), _file.end());

  VerifyError error = component.VerifyFile();
  if (error.fault == VerifyFault::None)
  {
    error = component.VerifyMemory();
  }
  if (error.fault == VerifyFault::None)
  {
    error = component.VerifyInterfaces();
  }
  if (error.fault == VerifyFault::None)
  {
    error = component.VerifyFunctions();
  }
  if (error.fault == VerifyFault::None)
  {
    error = component.VerifyExports();
  }
  if (error.fault == VerifyFault::None)
  {
    error = component.VerifyCode();
  }
  if (error.fault == VerifyFault::None)
  {
    error = component.VerifyConstants();
  }
  if (error.fault != VerifyFault::None)
  {
    return std::unexpected(error);
  }
  return component;
}

const PCode::ComponentHeader& Component::Header() const noexcept
{
  return m_header;
}

std::span<const std::uint8_t> Component::File() const noexcept
{
  return m_file;
}

std::span<const ComponentInterface> Component::Interfaces() const noexcept
{
  return m_interfaces;
}

std::span<const PCode::FunctionRecord> Component::Functions() const noexcept
{
  return m_functions;
}

std::span<const std::uint8_t> Component::Code() const noexcept
{
  return Section(m_layout.codeOffset, m_header.instructionCount * PCode::INSTRUCTION_BYTES);
}

std::span<const std::uint8_t> Component::Constants() const noexcept
{
  return Section(m_layout.constantsOffset, m_header.constantCount * PCode::CONSTANT_BYTES);
}

std::span<const std::uint8_t> Component::MemoryImage() const noexcept
{
  return Section(m_layout.memoryImageOffset, m_header.memoryImageBytes);
}

std::uint32_t Component::ExportedFunction(std::uint32_t _exportIndex) const noexcept
{
  if (_exportIndex >= m_header.exportCount)
  {
    return 0; // never a function's number
  }
  const std::span<const std::uint8_t> exports = Section(m_layout.exportsOffset, m_header.exportCount * PCode::EXPORT_ENTRY_BYTES);
  return CoreLibrary::LoadLe32(exports.subspan(static_cast<std::size_t>(_exportIndex) * PCode::EXPORT_ENTRY_BYTES).data());
}

// A part of the file. Only called once VerifyFile has found every section inside it.
std::span<const std::uint8_t> Component::Section(std::uint64_t _offset, std::uint64_t _byteCount) const noexcept
{
  return std::span<const std::uint8_t>(m_file).subspan(static_cast<std::size_t>(_offset), static_cast<std::size_t>(_byteCount));
}

VerifyError Component::VerifyFile() noexcept
{
  if (!PCode::ReadComponentHeader(m_file, m_header))
  {
    return Fault(VerifyFault::TooShort);
  }
  if (!PCode::HasComponentMark(m_file))
  {
    return Fault(VerifyFault::BadMark);
  }
  if (m_header.version != PCode::PCODE_VERSION)
  {
    return Fault(VerifyFault::UnsupportedVersion);
  }
  if (m_header.zero != 0)
  {
    return Fault(VerifyFault::HeaderZeroNotZero);
  }
  if (m_header.functionCount > PCode::FUNCTION_COUNT_MAX)
  {
    return Fault(VerifyFault::TooManyFunctions);
  }
  if (!PCode::ComputeComponentLayout(m_header, m_layout))
  {
    return Fault(VerifyFault::SizesOverflow);
  }
  // From here on every section's size in the header is no larger than the file, which the caller bounded. The
  // memory, the call area and the frame slots are sizes of another kind: nothing here is sized by them.
  if (m_layout.fileBytes != m_file.size())
  {
    return Fault(VerifyFault::WrongFileSize);
  }

  // What lies between the end of one section and the start of the next only fills up to a multiple of 8.
  const std::pair<std::uint64_t, std::uint64_t> gaps[] = {
    {m_layout.interfaceOffset + m_header.interfaceBytes, m_layout.exportsOffset},
    {m_layout.exportsOffset + m_header.exportCount * PCode::EXPORT_ENTRY_BYTES, m_layout.functionsOffset},
    {m_layout.functionsOffset + m_header.functionCount * PCode::FUNCTION_RECORD_BYTES, m_layout.codeOffset},
    {m_layout.codeOffset + m_header.instructionCount * PCode::INSTRUCTION_BYTES, m_layout.constantsOffset},
    {m_layout.constantsOffset + m_header.constantCount * PCode::CONSTANT_BYTES, m_layout.memoryImageOffset},
  };
  for (const auto& [gapStart, gapEnd] : gaps)
  {
    if (!AllZero(Section(gapStart, gapEnd - gapStart)))
    {
      return Fault(VerifyFault::PaddingNotZero);
    }
  }
  return Fault(VerifyFault::None);
}

VerifyError Component::VerifyMemory() const noexcept
{
  // Every byte of the memory has an address: the memory begins at MEMORY_BASE_ADDRESS, and an address is 64 bits.
  if (m_header.memoryBytes > std::numeric_limits<std::uint64_t>::max() - PCode::MEMORY_BASE_ADDRESS)
  {
    return Fault(VerifyFault::MemoryTooLarge);
  }
  if (m_header.callAreaBytes > m_header.memoryBytes)
  {
    return Fault(VerifyFault::CallAreaExceedsMemory);
  }
  if (m_header.memoryImageBytes > m_header.memoryBytes - m_header.callAreaBytes)
  {
    return Fault(VerifyFault::ImageExceedsMemory);
  }
  if (m_header.readOnlyBytes > m_header.memoryImageBytes)
  {
    return Fault(VerifyFault::ReadOnlyExceedsImage);
  }
  // The memory is zero past the image, so a zero at its end could be stated or not: one component, two files. The
  // read-only part is another matter, since its size says which bytes can't be written, so the image may end in
  // zeros of its own.
  if (m_header.memoryImageBytes > m_header.readOnlyBytes && MemoryImage().back() == 0)
  {
    return Fault(VerifyFault::ImageEndsInZero);
  }
  return Fault(VerifyFault::None);
}

VerifyError Component::VerifyInterfaces() noexcept
{
  std::vector<PCode::InterfaceSectionEntry> entries;
  const PCode::InterfaceSectionFault sectionFault =
    PCode::ReadInterfaceSection(Section(m_layout.interfaceOffset, m_header.interfaceBytes), entries);
  if (sectionFault == PCode::InterfaceSectionFault::TooManyEntries)
  {
    return Fault(VerifyFault::TooManyInterfaces);
  }
  if (sectionFault != PCode::InterfaceSectionFault::None)
  {
    VerifyError error = Fault(VerifyFault::InterfaceSectionBad);
    error.detail = static_cast<std::uint32_t>(sectionFault);
    return error;
  }

  std::uint32_t importCount = 0;
  std::uint64_t exportCount = 0;
  for (std::size_t index = 0; index < entries.size(); ++index)
  {
    ComponentInterface entry;
    entry.role = entries[index].role;
    const PCode::DescriptionFault descriptionFault = PCode::ReadInterfaceDescription(entries[index].description, entry.description);
    if (descriptionFault != PCode::DescriptionFault::None)
    {
      return InterfaceFault(VerifyFault::InterfaceDescriptionBad, index, static_cast<std::uint32_t>(descriptionFault));
    }
    entry.hash = Crypto::HashOf(Crypto::HashKind::Interface, entries[index].description);
    for (const PCode::OperationDescription& operation : entry.description.operations)
    {
      entry.operationSlotCounts.push_back(OperationSlotCount(entry.description, operation));
    }
    if (entry.role == PCode::InterfaceRole::Imported)
    {
      ++importCount;
      entry.handleNumber = importCount;
    }
    else if (entry.role == PCode::InterfaceRole::Exported)
    {
      // At most 65,536 interfaces of at most 65,535 operations each, so the count stays below 2 to the 32nd.
      entry.firstExport = static_cast<std::uint32_t>(exportCount);
      exportCount += entry.description.operations.size();
    }
    m_interfaces.push_back(std::move(entry));
  }
  if (exportCount != m_header.exportCount)
  {
    return Fault(VerifyFault::WrongExportCount);
  }

  // The list in the order of its hashes, and by place where two entries are the same interface, so that finding a
  // named interface is a search and not a walk of the whole list for each one.
  std::vector<std::uint32_t> byHash(m_interfaces.size());
  for (std::size_t index = 0; index < byHash.size(); ++index)
  {
    byHash[index] = static_cast<std::uint32_t>(index);
  }
  std::ranges::sort(byHash,
                    [this](std::uint32_t _left, std::uint32_t _right) noexcept
                    {
                      if (HashBefore(m_interfaces[_left].hash, m_interfaces[_right].hash))
                      {
                        return true;
                      }
                      if (HashBefore(m_interfaces[_right].hash, m_interfaces[_left].hash))
                      {
                        return false;
                      }
                      return _left < _right;
                    });

  // An entry that is only named is no other entry's interface: it is in the list because something names it.
  for (std::size_t position = 0; position + 1 < byHash.size(); ++position)
  {
    const ComponentInterface& first = m_interfaces[byHash[position]];
    const ComponentInterface& second = m_interfaces[byHash[position + 1]];
    if (SameHash(first.hash, second.hash) && (first.role == PCode::InterfaceRole::Named || second.role == PCode::InterfaceRole::Named))
    {
      const std::uint32_t named = first.role == PCode::InterfaceRole::Named ? byHash[position] : byHash[position + 1];
      return InterfaceFault(VerifyFault::NamedInterfaceListedTwice, named);
    }
  }

  std::vector<bool> isNamed(m_interfaces.size(), false);
  for (std::size_t index = 0; index < m_interfaces.size(); ++index)
  {
    ComponentInterface& entry = m_interfaces[index];
    const std::span<const std::uint8_t> hashes = entry.description.namedInterfaceHashes;
    const std::size_t namedCount = entry.description.namedInterfaceCount;
    for (std::size_t named = 0; named < namedCount; ++named)
    {
      const std::span<const std::uint8_t> hash = hashes.subspan(named * PCode::INTERFACE_HASH_BYTES, PCode::INTERFACE_HASH_BYTES);
      for (std::size_t earlier = 0; earlier < named; ++earlier)
      {
        if (SameHash(hash, hashes.subspan(earlier * PCode::INTERFACE_HASH_BYTES, PCode::INTERFACE_HASH_BYTES)))
        {
          return InterfaceFault(VerifyFault::NamedHashRepeated, index);
        }
      }
      // The first entry, in the order above, whose hash is not before the one looked for.
      const auto found =
        std::ranges::lower_bound(byHash, hash, HashBefore, [this](std::uint32_t _place) noexcept -> std::span<const std::uint8_t>
                                 { return m_interfaces[_place].hash; });
      if (found == byHash.end() || !SameHash(m_interfaces[*found].hash, hash))
      {
        return InterfaceFault(VerifyFault::NamedInterfaceMissing, index);
      }
      entry.namedInterfaces.push_back(*found);
      isNamed[*found] = true;
    }
  }
  for (std::size_t index = 0; index < m_interfaces.size(); ++index)
  {
    if (m_interfaces[index].role == PCode::InterfaceRole::Named && !isNamed[index])
    {
      return InterfaceFault(VerifyFault::NamedInterfaceUnnamed, index);
    }
  }
  return Fault(VerifyFault::None);
}

VerifyError Component::VerifyFunctions() noexcept
{
  const std::span<const std::uint8_t> records = Section(m_layout.functionsOffset, m_header.functionCount * PCode::FUNCTION_RECORD_BYTES);
  std::uint64_t nextInstruction = 0;
  for (std::size_t index = 0; index < m_header.functionCount; ++index)
  {
    const PCode::FunctionRecord record = PCode::LoadFunctionRecord(records.subspan(index * PCode::FUNCTION_RECORD_BYTES).data());
    if (record.firstInstruction != nextInstruction)
    {
      return FunctionFault(VerifyFault::FunctionNotInOrder, index);
    }
    if (record.instructionCount == 0)
    {
      return FunctionFault(VerifyFault::FunctionEmpty, index);
    }
    if (record.slotCount == 0 || record.slotCount > PCode::FUNCTION_SLOT_COUNT_MAX)
    {
      return FunctionFault(VerifyFault::BadSlotCount, index);
    }
    if (record.parameterCount > record.slotCount)
    {
      return FunctionFault(VerifyFault::ParametersExceedSlots, index);
    }
    if (record.returnsValue > 1)
    {
      return FunctionFault(VerifyFault::BadReturnsValue, index);
    }
    nextInstruction += record.instructionCount;
    m_functions.push_back(record);
  }
  if (nextInstruction != m_header.instructionCount)
  {
    return Fault(VerifyFault::CodeNotCovered);
  }
  return Fault(VerifyFault::None);
}

VerifyError Component::VerifyExports() const noexcept
{
  for (std::size_t index = 0; index < m_interfaces.size(); ++index)
  {
    const ComponentInterface& entry = m_interfaces[index];
    if (entry.role != PCode::InterfaceRole::Exported)
    {
      continue;
    }
    for (std::size_t operation = 0; operation < entry.operationSlotCounts.size(); ++operation)
    {
      const std::uint32_t exportIndex = entry.firstExport + static_cast<std::uint32_t>(operation);
      const std::uint32_t functionNumber = ExportedFunction(exportIndex);
      VerifyError error = InterfaceFault(VerifyFault::None, index);
      error.exportIndex = exportIndex;
      if (functionNumber == 0 || functionNumber > m_functions.size())
      {
        error.fault = VerifyFault::ExportNoSuchFunction;
        return error;
      }
      // An exported function is called with the slots a call of its operation passes, and what it returns is the
      // outcome's detail (ADR-004).
      const PCode::FunctionRecord& function = m_functions[functionNumber - 1];
      if (function.parameterCount != entry.operationSlotCounts[operation] || function.returnsValue != 1)
      {
        error.fault = VerifyFault::ExportWrongSignature;
        error.functionNumber = functionNumber;
        return error;
      }
    }
  }
  return Fault(VerifyFault::None);
}

VerifyError Component::VerifyCode() const noexcept
{
  const std::span<const std::uint8_t> code = Code();
  // The constants section holds its entries in the order the code first loads them (ADR-004), so an entry is loaded
  // first only once every entry ahead of it has been.
  std::uint64_t constantsLoaded = 0;
  for (std::size_t index = 0; index < m_functions.size(); ++index)
  {
    const PCode::FunctionRecord& function = m_functions[index];
    const std::span<const std::uint8_t> words =
      code.subspan(static_cast<std::size_t>(function.firstInstruction) * PCode::INSTRUCTION_BYTES,
                   static_cast<std::size_t>(function.instructionCount) * PCode::INSTRUCTION_BYTES);
    std::uint64_t word = 0;
    for (std::uint32_t instruction = 0; instruction < function.instructionCount; ++instruction)
    {
      word = CoreLibrary::LoadLe64(words.subspan(static_cast<std::size_t>(instruction) * PCode::INSTRUCTION_BYTES).data());
      const VerifyFault fault = VerifyInstruction(word, function);
      if (fault != VerifyFault::None)
      {
        return FunctionFault(fault, index, instruction);
      }
      if (static_cast<PCode::Opcode>(PCode::OpcodeOf(word)) == PCode::Opcode::ConstW)
      {
        const std::uint32_t entry = PCode::FieldK(word);
        if (entry > constantsLoaded)
        {
          return FunctionFault(VerifyFault::ConstantOutOfOrder, index, instruction);
        }
        if (entry == constantsLoaded)
        {
          ++constantsLoaded;
        }
      }
    }
    // Running off the end of a function can't happen: the last instruction always goes somewhere else.
    const PCode::Opcode last = static_cast<PCode::Opcode>(PCode::OpcodeOf(word));
    if (last != PCode::Opcode::Jmp && last != PCode::Opcode::Ret && last != PCode::Opcode::RetV && last != PCode::Opcode::Stop &&
        last != PCode::Opcode::End)
    {
      return FunctionFault(VerifyFault::FunctionDoesNotEnd, index, function.instructionCount - 1);
    }
  }
  if (constantsLoaded < m_header.constantCount)
  {
    // Every entry before this one was loaded, in order, and this one never was.
    return ConstantFault(VerifyFault::ConstantUnused, constantsLoaded);
  }
  return Fault(VerifyFault::None);
}

VerifyError Component::VerifyConstants() const noexcept
{
  // Equal numbers share one entry. Sorted by number, and by place among equal numbers, the entries that repeat one
  // before them lie just after it; the one reported is the first in the section, whatever the sort's own order of
  // equal elements, since no two elements are equal here (AGENTS.md R21). The section is bounded by the file's size.
  const std::span<const std::uint8_t> constants = Constants();
  std::vector<std::pair<std::uint64_t, std::uint64_t>> entries(static_cast<std::size_t>(m_header.constantCount));
  for (std::size_t index = 0; index < entries.size(); ++index)
  {
    entries[index] = {CoreLibrary::LoadLe64(constants.subspan(index * PCode::CONSTANT_BYTES).data()), index};
  }
  std::ranges::sort(entries);
  std::uint64_t repeated = std::numeric_limits<std::uint64_t>::max();
  for (std::size_t position = 1; position < entries.size(); ++position)
  {
    if (entries[position].first == entries[position - 1].first)
    {
      repeated = std::min(repeated, entries[position].second);
    }
  }
  if (repeated != std::numeric_limits<std::uint64_t>::max())
  {
    return ConstantFault(VerifyFault::ConstantRepeated, repeated);
  }
  return Fault(VerifyFault::None);
}

VerifyFault Component::VerifyInstruction(std::uint64_t _word, const PCode::FunctionRecord& _function) const noexcept
{
  const PCode::InstructionInfo* info = PCode::FindInstruction(PCode::OpcodeOf(_word));
  if (info == nullptr)
  {
    return VerifyFault::UnknownInstruction;
  }
  const std::uint32_t a = PCode::FieldA(_word);
  const std::uint32_t b = PCode::FieldB(_word);
  const std::uint32_t c = PCode::FieldC(_word);
  const std::uint32_t k = PCode::FieldK(_word);
  const std::uint32_t slotCount = _function.slotCount;

  // What every instruction's row says of its fields.
  const auto checkField = [this, slotCount](PCode::FieldUse _use, std::uint32_t _value) noexcept
  {
    switch (_use)
    {
    case PCode::FieldUse::Unused:
      return _value == 0 ? VerifyFault::None : VerifyFault::UnusedFieldNotZero;
    case PCode::FieldUse::Slot:
      return _value < slotCount ? VerifyFault::None : VerifyFault::SlotOutsideFrame;
    case PCode::FieldUse::Function:
      return _value != 0 && _value <= m_functions.size() ? VerifyFault::None : VerifyFault::NoSuchFunction;
    case PCode::FieldUse::Number:
      break;
    }
    return VerifyFault::None;
  };
  VerifyFault fault = checkField(info->a, a);
  if (fault == VerifyFault::None && info->form == PCode::InstructionForm::Fields)
  {
    fault = checkField(info->b, b);
    if (fault == VerifyFault::None)
    {
      fault = checkField(info->c, c);
    }
  }
  if (fault != VerifyFault::None)
  {
    return fault;
  }

  // What a row can't say. `slotCount` is at least 1 and every field is at most 65,535, so no sum below can wrap.
  switch (static_cast<PCode::Opcode>(PCode::OpcodeOf(_word)))
  {
  case PCode::Opcode::Jmp:
  case PCode::Opcode::Jz:
  case PCode::Opcode::Jnz:
    return k < _function.instructionCount ? VerifyFault::None : VerifyFault::JumpOutsideFunction;

  case PCode::Opcode::ConstW:
    return k < m_header.constantCount ? VerifyFault::None : VerifyFault::NoSuchConstant;

  case PCode::Opcode::Call:
  {
    // The parameters are a run of slots that starts at b, and the result goes to c. A field that stands for nothing,
    // because the function takes or returns nothing, is zero like any other unused field.
    const PCode::FunctionRecord& callee = m_functions[a - 1];
    if (callee.parameterCount == 0 && b != 0)
    {
      return VerifyFault::UnusedFieldNotZero;
    }
    if (b + callee.parameterCount > slotCount)
    {
      return VerifyFault::SlotOutsideFrame;
    }
    if (callee.returnsValue == 0 && c != 0)
    {
      return VerifyFault::UnusedFieldNotZero;
    }
    return VerifyFault::None;
  }

  case PCode::Opcode::CallP:
  case PCode::Opcode::CallPV:
    // b parameters, in the slots after a.
    return a + b < slotCount ? VerifyFault::None : VerifyFault::SlotOutsideFrame;

  case PCode::Opcode::Compare:
    // The second address is in the slot after b.
    return b + 1 < slotCount ? VerifyFault::None : VerifyFault::SlotOutsideFrame;

  case PCode::Opcode::CallI:
  case PCode::Opcode::RetryI:
  case PCode::Opcode::LookUpI:
  {
    const std::uint32_t interfaceIndex = k >> 16u;
    const std::uint32_t operationIndex = k & 0xFFFFu;
    if (interfaceIndex >= m_interfaces.size())
    {
      return VerifyFault::NoSuchInterface;
    }
    const ComponentInterface& callee = m_interfaces[interfaceIndex];
    if (callee.role == PCode::InterfaceRole::Exported)
    {
      return VerifyFault::InterfaceNotCallable;
    }
    if (operationIndex >= callee.operationSlotCounts.size())
    {
      return VerifyFault::NoSuchOperation;
    }
    // The arguments are in the slots after a; a splittable interface has the time to wait among them.
    const std::uint32_t waitSlots = callee.description.linkKind == PCode::LinkKind::Splittable ? 1u : 0u;
    return a + callee.operationSlotCounts[operationIndex] + waitSlots < slotCount ? VerifyFault::None : VerifyFault::SlotOutsideFrame;
  }

  case PCode::Opcode::Ret:
    return _function.returnsValue == 1 ? VerifyFault::None : VerifyFault::WrongReturn;

  case PCode::Opcode::RetV:
    return _function.returnsValue == 0 ? VerifyFault::None : VerifyFault::WrongReturn;

  default:
    return VerifyFault::None;
  }
}

} // namespace Neuron::Runtime
