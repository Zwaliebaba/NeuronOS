// Assembler/Printer.cpp
#include "pch.h"
#include "Assembler/Printer.h"
#include "Assembler/Assembler.h"
#include "CoreLibrary/LittleEndian.h"
#include "Crypto/HashKind.h"
#include "PCode/ComponentFile.h"
#include "PCode/Instruction.h"
#include "PCode/InterfaceDescription.h"
#include "PCode/InterfaceEncoding.h"
#include "PCode/InterfaceSection.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <string_view>
#include <utility>
#include <vector>

namespace Neuron::Assembler
{

namespace
{

constexpr std::size_t IMAGE_BYTES_PER_LINE = 16;
constexpr std::uint32_t INTERFACE_PLACE_FACTOR = 65536;

// Text that stops growing at the ceiling, and says so once at the end.
class TextWriter
{
public:
  void Write(std::string_view _text) noexcept
  {
    if (m_failed || _text.size() > ASSEMBLER_TEXT_BYTES_MAX - m_text.size())
    {
      m_failed = true;
      return;
    }
    m_text.append(_text);
  }

  void WriteNumber(std::uint64_t _number) noexcept
  {
    std::array<char, 24> digits{};
    const std::to_chars_result result = std::to_chars(digits.data(), digits.data() + digits.size(), _number);
    Write(std::string_view(digits.data(), static_cast<std::size_t>(result.ptr - digits.data())));
  }

  // In hexadecimal, with at least `_digitCount` digits.
  void WriteHex(std::uint64_t _number, std::size_t _digitCount = 1) noexcept
  {
    std::array<char, 24> digits{};
    const std::to_chars_result result = std::to_chars(digits.data(), digits.data() + digits.size(), _number, 16);
    const std::size_t written = static_cast<std::size_t>(result.ptr - digits.data());
    Write("0x");
    for (std::size_t count = written; count < _digitCount; ++count)
    {
      Write("0");
    }
    Write(std::string_view(digits.data(), written));
  }

  // A 32-bit number as the signed one it is when its top bit is set.
  void WriteSigned32(std::uint32_t _number) noexcept
  {
    if ((_number & 0x80000000u) != 0)
    {
      Write("-");
      WriteNumber(std::uint32_t{0} - _number);
      return;
    }
    WriteNumber(_number);
  }

  [[nodiscard]] bool Failed() const noexcept
  {
    return m_failed;
  }

  [[nodiscard]] std::string Take() noexcept
  {
    return std::move(m_text);
  }

private:
  std::string m_text;
  bool m_failed = false;
};

[[nodiscard]] std::string_view AsText(std::span<const std::uint8_t> _bytes) noexcept
{
  // The bytes of a name are a C identifier's, which the description's reader checked.
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): bytes read as the characters they are
  return {reinterpret_cast<const char*>(_bytes.data()), _bytes.size()};
}

[[nodiscard]] bool AllZero(std::span<const std::uint8_t> _bytes) noexcept
{
  return std::ranges::all_of(_bytes, [](std::uint8_t _byte) { return _byte == 0; });
}

constexpr std::array<std::string_view, 13> VALUE_KIND_NAMES{"",    "u8",  "u16",  "u32", "u64", "i8",    "i16",
                                                            "i32", "i64", "bool", "f32", "f64", "handle"};

class ComponentPrinter
{
public:
  explicit ComponentPrinter(std::span<const std::uint8_t> _file) noexcept
    : m_file(_file)
  {
  }

  [[nodiscard]] std::expected<std::string, PrintFault> Run() noexcept;

private:
  [[nodiscard]] PrintFault ReadFile() noexcept;
  [[nodiscard]] PrintFault ReadInterfaces() noexcept;
  [[nodiscard]] PrintFault ReadFunctions() noexcept;
  [[nodiscard]] std::span<const std::uint8_t> Section(std::uint64_t _offset, std::uint64_t _byteCount) const noexcept;
  [[nodiscard]] std::uint64_t Word(std::uint64_t _instructionIndex) const noexcept;
  [[nodiscard]] static bool IsInstruction(std::uint64_t _word) noexcept;
  [[nodiscard]] bool ConstantsAreThePool() const noexcept;
  void FindNamesThatSayWhich() noexcept;

  void PrintInterfaces() noexcept;
  void PrintValue(std::size_t _interfaceIndex, std::string_view _directive, const PCode::ValueDescription& _value) noexcept;
  void PrintRunKind(std::size_t _interfaceIndex, const PCode::ValueRun& _run) noexcept;
  void PrintData() noexcept;
  void PrintBytes(std::span<const std::uint8_t> _bytes) noexcept;
  void PrintFunctions() noexcept;
  void PrintInstruction(const PCode::FunctionRecord& _function, std::uint64_t _word) noexcept;
  void PrintFunctionNumber(std::uint64_t _number) noexcept;

  std::span<const std::uint8_t> m_file;
  PCode::ComponentHeader m_header{};
  PCode::ComponentLayout m_layout{};
  std::vector<PCode::InterfaceSectionEntry> m_entries;
  std::vector<PCode::InterfaceDescription> m_descriptions;
  std::vector<std::vector<std::size_t>> m_namedInterfaces; // for each interface, where each one it names is listed
  std::vector<bool> m_interfaceNameSaysWhich;              // no other interface has its name, and it is not `self`
  std::vector<std::vector<bool>> m_operationNameSaysWhich; // no other operation of its interface has its name
  std::vector<PCode::FunctionRecord> m_functions;
  bool m_constantsAreThePool = false;
  TextWriter m_text;
};

std::span<const std::uint8_t> ComponentPrinter::Section(std::uint64_t _offset, std::uint64_t _byteCount) const noexcept
{
  // ReadFile checked that every section lies inside the file.
  return m_file.subspan(static_cast<std::size_t>(_offset), static_cast<std::size_t>(_byteCount));
}

std::uint64_t ComponentPrinter::Word(std::uint64_t _instructionIndex) const noexcept
{
  return CoreLibrary::LoadLe64(&m_file[static_cast<std::size_t>(m_layout.codeOffset + _instructionIndex * PCode::INSTRUCTION_BYTES)]);
}

PrintFault ComponentPrinter::ReadFile() noexcept
{
  if (m_file.size() > ASSEMBLER_COMPONENT_BYTES_MAX)
  {
    return PrintFault::TooLarge;
  }
  if (!PCode::ReadComponentHeader(m_file, m_header))
  {
    return PrintFault::TooShort;
  }
  if (!PCode::HasComponentMark(m_file))
  {
    return PrintFault::BadMark;
  }
  if (m_header.zero != 0)
  {
    return PrintFault::HeaderZeroNotZero;
  }
  if (!PCode::ComputeComponentLayout(m_header, m_layout))
  {
    return PrintFault::SizesOverflow;
  }
  // From here on every size in the header is no larger than the file.
  if (m_layout.fileBytes != m_file.size())
  {
    return PrintFault::WrongFileSize;
  }
  const std::pair<std::uint64_t, std::uint64_t> gaps[] = {
    {m_layout.interfaceOffset + m_header.interfaceBytes, m_layout.exportsOffset},
    {m_layout.exportsOffset + m_header.exportCount * PCode::EXPORT_ENTRY_BYTES, m_layout.functionsOffset},
  };
  for (const auto& [gapStart, gapEnd] : gaps)
  {
    if (!AllZero(Section(gapStart, gapEnd - gapStart)))
    {
      return PrintFault::PaddingNotZero;
    }
  }
  if (m_header.readOnlyBytes > m_header.memoryImageBytes)
  {
    return PrintFault::ReadOnlyExceedsImage;
  }
  return PrintFault::None;
}

PrintFault ComponentPrinter::ReadInterfaces() noexcept
{
  if (PCode::ReadInterfaceSection(Section(m_layout.interfaceOffset, m_header.interfaceBytes), m_entries) !=
      PCode::InterfaceSectionFault::None)
  {
    return PrintFault::InterfaceSectionBad;
  }
  std::vector<Crypto::Hash256> hashes;
  hashes.reserve(m_entries.size());
  m_descriptions.resize(m_entries.size());
  m_namedInterfaces.resize(m_entries.size());
  std::uint64_t exportCount = 0;
  for (std::size_t index = 0; index < m_entries.size(); ++index)
  {
    if (PCode::ReadInterfaceDescription(m_entries[index].description, m_descriptions[index]) != PCode::DescriptionFault::None)
    {
      return PrintFault::InterfaceDescriptionBad;
    }
    hashes.push_back(Crypto::HashOf(Crypto::HashKind::Interface, m_entries[index].description));
    if (m_entries[index].role == PCode::InterfaceRole::Exported)
    {
      exportCount += m_descriptions[index].operations.size();
    }
  }
  if (exportCount != m_header.exportCount)
  {
    return PrintFault::WrongExportCount;
  }

  // The text names an interface by where it is listed, so each hash is looked up among the ones listed: the first
  // of those that have it. The hashes are of bytes anyone may read, so comparing them tells nobody anything.
  std::vector<std::pair<Crypto::Hash256, std::size_t>> listed;
  listed.reserve(hashes.size());
  for (std::size_t index = 0; index < hashes.size(); ++index)
  {
    listed.emplace_back(hashes[index], index);
  }
  std::ranges::sort(listed);
  for (std::size_t index = 0; index < m_entries.size(); ++index)
  {
    const std::span<const std::uint8_t> named = m_descriptions[index].namedInterfaceHashes;
    for (std::size_t offset = 0; offset < named.size(); offset += PCode::INTERFACE_HASH_BYTES)
    {
      Crypto::Hash256 hash{};
      std::ranges::copy(named.subspan(offset, PCode::INTERFACE_HASH_BYTES), hash.begin());
      const auto found = std::ranges::lower_bound(listed, std::pair<Crypto::Hash256, std::size_t>(hash, 0));
      if (found == listed.end() || found->first != hash)
      {
        return PrintFault::NamedInterfaceMissing;
      }
      m_namedInterfaces[index].push_back(found->second);
    }
  }
  FindNamesThatSayWhich();
  return PrintFault::None;
}

// Works out, once, which names say which interface or operation is meant, so that printing a call looks it up.
void ComponentPrinter::FindNamesThatSayWhich() noexcept
{
  // Sorted by name, the ones that share a name lie side by side.
  const auto markOnlyOnes = [](std::vector<std::pair<std::string_view, std::size_t>>& _names, std::vector<bool>& _outSaysWhich) noexcept
  {
    std::ranges::sort(_names);
    _outSaysWhich.assign(_names.size(), false);
    for (std::size_t position = 0; position < _names.size(); ++position)
    {
      const bool isSameAsBefore = position > 0 && _names[position - 1].first == _names[position].first;
      const bool isSameAsNext = position + 1 < _names.size() && _names[position + 1].first == _names[position].first;
      _outSaysWhich[_names[position].second] = !isSameAsBefore && !isSameAsNext;
    }
  };
  std::vector<std::pair<std::string_view, std::size_t>> names;
  names.reserve(m_descriptions.size());
  for (std::size_t index = 0; index < m_descriptions.size(); ++index)
  {
    names.emplace_back(AsText(m_descriptions[index].name), index);
  }
  markOnlyOnes(names, m_interfaceNameSaysWhich);
  m_operationNameSaysWhich.resize(m_descriptions.size());
  for (std::size_t index = 0; index < m_descriptions.size(); ++index)
  {
    // `self` is the word for the interface a handle is written in, so an interface of that name is said by number.
    if (AsText(m_descriptions[index].name) == "self")
    {
      m_interfaceNameSaysWhich[index] = false;
    }
    names.clear();
    const std::vector<PCode::OperationDescription>& operations = m_descriptions[index].operations;
    for (std::size_t operation = 0; operation < operations.size(); ++operation)
    {
      names.emplace_back(AsText(operations[operation].name), operation);
    }
    markOnlyOnes(names, m_operationNameSaysWhich[index]);
  }
}

PrintFault ComponentPrinter::ReadFunctions() noexcept
{
  // The assembler lays each function after the one before it, so that is all the text can say.
  const std::span<const std::uint8_t> records =
    Section(m_layout.functionsOffset, std::uint64_t{m_header.functionCount} * PCode::FUNCTION_RECORD_BYTES);
  m_functions.reserve(m_header.functionCount);
  std::uint64_t nextInstruction = 0;
  for (std::size_t index = 0; index < m_header.functionCount; ++index)
  {
    const PCode::FunctionRecord record = PCode::LoadFunctionRecord(&records[index * PCode::FUNCTION_RECORD_BYTES]);
    if (record.firstInstruction != nextInstruction)
    {
      return PrintFault::FunctionsNotInOrder;
    }
    if (record.returnsValue > 1)
    {
      return PrintFault::BadReturnsValue;
    }
    nextInstruction += record.instructionCount;
    m_functions.push_back(record);
  }
  return nextInstruction == m_header.instructionCount ? PrintFault::None : PrintFault::FunctionsNotInOrder;
}

// True for a word that an instruction's line gives back: a known instruction with nothing in a field it does not
// use. Anything else is printed as `.word`.
bool ComponentPrinter::IsInstruction(std::uint64_t _word) noexcept
{
  const PCode::InstructionInfo* info = PCode::FindInstruction(PCode::OpcodeOf(_word));
  if (info == nullptr)
  {
    return false;
  }
  if (info->a == PCode::FieldUse::Unused && PCode::FieldA(_word) != 0)
  {
    return false;
  }
  if (info->form == PCode::InstructionForm::Constant)
  {
    return true;
  }
  return (info->b != PCode::FieldUse::Unused || PCode::FieldB(_word) == 0) &&
         (info->c != PCode::FieldUse::Unused || PCode::FieldC(_word) == 0);
}

// True when the constants section is what `=` would make of the instructions: each entry first used in its turn,
// and no number twice. Then the text says `=number`; otherwise it lists the section and gives each use its index.
bool ComponentPrinter::ConstantsAreThePool() const noexcept
{
  std::uint64_t nextEntry = 0;
  for (std::uint64_t index = 0; index < m_header.instructionCount; ++index)
  {
    const std::uint64_t word = Word(index);
    if (!IsInstruction(word) || PCode::FindInstruction(PCode::OpcodeOf(word))->k != PCode::ConstantUse::Entry ||
        PCode::FindInstruction(PCode::OpcodeOf(word))->form != PCode::InstructionForm::Constant)
    {
      continue;
    }
    const std::uint32_t entry = PCode::FieldK(word);
    if (entry > nextEntry)
    {
      return false;
    }
    if (entry == nextEntry)
    {
      ++nextEntry;
    }
  }
  if (nextEntry != m_header.constantCount)
  {
    return false;
  }
  std::vector<std::uint64_t> constants;
  constants.reserve(static_cast<std::size_t>(m_header.constantCount));
  for (std::uint64_t index = 0; index < m_header.constantCount; ++index)
  {
    constants.push_back(CoreLibrary::LoadLe64(&m_file[static_cast<std::size_t>(m_layout.constantsOffset + index * PCode::CONSTANT_BYTES)]));
  }
  std::ranges::sort(constants);
  return std::ranges::adjacent_find(constants) == constants.end();
}

void ComponentPrinter::PrintFunctionNumber(std::uint64_t _number) noexcept
{
  // A number that names no function is printed as the number it is.
  if (_number >= 1 && _number <= m_functions.size())
  {
    m_text.Write("f");
  }
  m_text.WriteNumber(_number);
}

void ComponentPrinter::PrintRunKind(std::size_t _interfaceIndex, const PCode::ValueRun& _run) noexcept
{
  m_text.Write(VALUE_KIND_NAMES[static_cast<std::size_t>(_run.kind)]);
  if (_run.kind != PCode::ValueKind::Handle)
  {
    return;
  }
  m_text.Write(_run.handleMode == PCode::HandleMode::Lent ? " lend " : " give ");
  if (_run.handleInterface == 0)
  {
    m_text.Write("self");
    return;
  }
  const std::size_t target = m_namedInterfaces[_interfaceIndex][_run.handleInterface - 1u];
  if (m_interfaceNameSaysWhich[target])
  {
    m_text.Write(AsText(m_descriptions[target].name));
    return;
  }
  m_text.WriteNumber(target);
}

void ComponentPrinter::PrintValue(std::size_t _interfaceIndex, std::string_view _directive, const PCode::ValueDescription& _value) noexcept
{
  const std::span<const PCode::ValueRun> runs = m_descriptions[_interfaceIndex].RunsOf(_value);
  m_text.Write(_directive);
  if (_value.shape == PCode::ValueShape::One)
  {
    m_text.Write("value ");
    PrintRunKind(_interfaceIndex, runs.front());
    m_text.Write("\n");
    return;
  }
  m_text.Write(_value.shape == PCode::ValueShape::Block ? "block " : "array ");
  m_text.WriteNumber(_value.elementBytes);
  m_text.Write(" {");
  bool isFirst = true;
  for (const PCode::ValueRun& run : runs)
  {
    m_text.Write(isFirst ? " " : ", ");
    isFirst = false;
    PrintRunKind(_interfaceIndex, run);
    m_text.Write("*");
    m_text.WriteNumber(run.count);
    m_text.Write(" @");
    m_text.WriteNumber(run.placeBytes);
  }
  m_text.Write(" }\n");
}

void ComponentPrinter::PrintInterfaces() noexcept
{
  const std::span<const std::uint8_t> exports =
    Section(m_layout.exportsOffset, std::uint64_t{m_header.exportCount} * PCode::EXPORT_ENTRY_BYTES);
  std::size_t exportIndex = 0;
  for (std::size_t index = 0; index < m_entries.size(); ++index)
  {
    const PCode::InterfaceDescription& description = m_descriptions[index];
    const PCode::InterfaceRole role = m_entries[index].role;
    m_text.Write("\n.interface ");
    m_text.Write(AsText(description.name));
    m_text.Write(description.linkKind == PCode::LinkKind::Fused ? " fused" : " splittable");
    m_text.Write(role == PCode::InterfaceRole::Imported ? " import\n" : role == PCode::InterfaceRole::Exported ? " export\n" : " named\n");
    if (description.stateCount != 1)
    {
      m_text.Write("  .states ");
      m_text.WriteNumber(description.stateCount);
      m_text.Write("\n");
    }
    for (const PCode::OperationDescription& operation : description.operations)
    {
      m_text.Write("  .operation ");
      m_text.Write(AsText(operation.name));
      m_text.Write(operation.kind == PCode::OperationKind::Read ? " read\n" : " write\n");

      // Nothing is written for a call allowed in every state that changes none, which is what leaving it out means.
      const std::span<const PCode::ProtocolStep> protocol = description.ProtocolOf(operation);
      bool isAllowedSomewhere = false;
      bool isDefault = true;
      for (std::size_t state = 0; state < protocol.size(); ++state)
      {
        isAllowedSomewhere = isAllowedSomewhere || protocol[state].allowed;
        isDefault =
          isDefault && protocol[state].allowed && protocol[state].stateWhenDone == state && protocol[state].stateWhenNone == state;
      }
      if (!isAllowedSomewhere)
      {
        m_text.Write("    .protocol never\n");
      }
      for (std::size_t state = 0; state < protocol.size() && !isDefault; ++state)
      {
        if (!protocol[state].allowed)
        {
          continue;
        }
        m_text.Write("    .protocol ");
        m_text.WriteNumber(state);
        for (const std::uint8_t after : {protocol[state].stateWhenDone, protocol[state].stateWhenNone})
        {
          m_text.Write(" ");
          if (after == PCode::STATE_CLOSED)
          {
            m_text.Write("closed");
          }
          else
          {
            m_text.WriteNumber(after);
          }
        }
        m_text.Write("\n");
      }
      for (const PCode::ValueDescription& value : description.ParametersOf(operation))
      {
        PrintValue(index, "    .param ", value);
      }
      for (const PCode::ValueDescription& value : description.ResultsOf(operation))
      {
        PrintValue(index, "    .result ", value);
      }
      if (role == PCode::InterfaceRole::Exported)
      {
        // ReadInterfaces checked that there is one export for each of these.
        m_text.Write("    .export ");
        PrintFunctionNumber(CoreLibrary::LoadLe32(&exports[exportIndex * PCode::EXPORT_ENTRY_BYTES]));
        m_text.Write("\n");
        ++exportIndex;
      }
    }
    m_text.Write(".end\n");
  }
}

void ComponentPrinter::PrintBytes(std::span<const std::uint8_t> _bytes) noexcept
{
  // How many zeros lie at `_from`, counted no further than a line is long.
  const auto zerosAt = [_bytes](std::size_t _from) noexcept
  {
    std::size_t count = 0;
    while (count < IMAGE_BYTES_PER_LINE && _from + count < _bytes.size() && _bytes[_from + count] == 0)
    {
      ++count;
    }
    return count;
  };
  std::size_t position = 0;
  while (position < _bytes.size() && !m_text.Failed())
  {
    // A long stretch of zeros is one line.
    if (zerosAt(position) == IMAGE_BYTES_PER_LINE)
    {
      std::size_t zeroCount = IMAGE_BYTES_PER_LINE;
      while (position + zeroCount < _bytes.size() && _bytes[position + zeroCount] == 0)
      {
        ++zeroCount;
      }
      m_text.Write("    .zero ");
      m_text.WriteNumber(zeroCount);
      m_text.Write("\n");
      position += zeroCount;
      continue;
    }
    // Any other line is up to 16 bytes, and ends where a long stretch of zeros begins.
    m_text.Write("    .u8 ");
    const std::size_t lineStart = position;
    while (position < _bytes.size() && position - lineStart < IMAGE_BYTES_PER_LINE &&
           (position == lineStart || zerosAt(position) != IMAGE_BYTES_PER_LINE))
    {
      m_text.Write(position == lineStart ? "" : ", ");
      m_text.WriteHex(_bytes[position], 2);
      ++position;
    }
    m_text.Write("\n");
  }
}

void ComponentPrinter::PrintData() noexcept
{
  const std::span<const std::uint8_t> image = Section(m_layout.memoryImageOffset, m_header.memoryImageBytes);
  const std::size_t readOnlyBytes = static_cast<std::size_t>(m_header.readOnlyBytes);
  if (readOnlyBytes != 0)
  {
    m_text.Write("\n.rodata\n");
    PrintBytes(image.first(readOnlyBytes));
  }
  if (readOnlyBytes != image.size())
  {
    m_text.Write("\n.data\n");
    PrintBytes(image.subspan(readOnlyBytes));
  }
}

void ComponentPrinter::PrintInstruction(const PCode::FunctionRecord& _function, std::uint64_t _word) noexcept
{
  if (!IsInstruction(_word))
  {
    m_text.Write("    .word ");
    m_text.WriteHex(_word, 16);
    m_text.Write("\n");
    return;
  }
  const PCode::InstructionInfo& info = *PCode::FindInstruction(PCode::OpcodeOf(_word));
  m_text.Write("    ");
  m_text.Write(info.name);
  bool isFirst = true;
  const auto separate = [this, &isFirst]() noexcept
  {
    m_text.Write(isFirst ? " " : ", ");
    isFirst = false;
  };
  const bool hasFields = info.form == PCode::InstructionForm::Fields;
  const std::array<std::pair<PCode::FieldUse, std::uint16_t>, 3> fields{
    {{info.a, PCode::FieldA(_word)},
     {hasFields ? info.b : PCode::FieldUse::Unused, PCode::FieldB(_word)},
     {hasFields ? info.c : PCode::FieldUse::Unused, PCode::FieldC(_word)}}};
  for (const auto& [use, field] : fields)
  {
    switch (use)
    {
    case PCode::FieldUse::Unused:
      break;
    case PCode::FieldUse::Slot:
      separate();
      m_text.Write("s");
      m_text.WriteNumber(field);
      break;
    case PCode::FieldUse::Number:
      separate();
      m_text.WriteNumber(field);
      break;
    case PCode::FieldUse::Function:
      separate();
      PrintFunctionNumber(field);
      break;
    }
  }
  if (hasFields)
  {
    m_text.Write("\n");
    return;
  }

  const std::uint32_t constant = PCode::FieldK(_word);
  separate();
  switch (info.k)
  {
  case PCode::ConstantUse::None:
  case PCode::ConstantUse::Number:
    m_text.WriteSigned32(constant);
    break;
  case PCode::ConstantUse::Jump:
    if (constant < _function.instructionCount)
    {
      m_text.Write("L");
    }
    m_text.WriteNumber(constant);
    break;
  case PCode::ConstantUse::Entry:
    if (m_constantsAreThePool)
    {
      // ConstantsAreThePool saw that this entry is there.
      m_text.Write("=");
      m_text.WriteHex(
        CoreLibrary::LoadLe64(&m_file[static_cast<std::size_t>(m_layout.constantsOffset + constant * PCode::CONSTANT_BYTES)]));
      break;
    }
    m_text.WriteNumber(constant);
    break;
  case PCode::ConstantUse::Operation:
  {
    // By name when the names say which one is meant, and otherwise as the number it is.
    const std::size_t interfaceIndex = constant / INTERFACE_PLACE_FACTOR;
    const std::size_t operationIndex = constant % INTERFACE_PLACE_FACTOR;
    if (interfaceIndex < m_descriptions.size() && operationIndex < m_descriptions[interfaceIndex].operations.size() &&
        m_interfaceNameSaysWhich[interfaceIndex] && m_operationNameSaysWhich[interfaceIndex][operationIndex])
    {
      m_text.Write(AsText(m_descriptions[interfaceIndex].name));
      m_text.Write(".");
      m_text.Write(AsText(m_descriptions[interfaceIndex].operations[operationIndex].name));
      break;
    }
    m_text.WriteNumber(constant);
    break;
  }
  }
  m_text.Write("\n");
}

void ComponentPrinter::PrintFunctions() noexcept
{
  std::vector<bool> isJumpedTo;
  for (std::size_t index = 0; index < m_functions.size() && !m_text.Failed(); ++index)
  {
    const PCode::FunctionRecord& function = m_functions[index];
    m_text.Write("\n.function f");
    m_text.WriteNumber(index + 1);
    m_text.Write(function.returnsValue != 0 ? " returns params " : " params ");
    m_text.WriteNumber(function.parameterCount);
    m_text.Write(" slots ");
    m_text.WriteNumber(function.slotCount);
    m_text.Write("\n");

    // A label goes where a jump of this function lands.
    isJumpedTo.assign(function.instructionCount, false);
    for (std::uint32_t instruction = 0; instruction < function.instructionCount; ++instruction)
    {
      const std::uint64_t word = Word(std::uint64_t{function.firstInstruction} + instruction);
      if (!IsInstruction(word))
      {
        continue;
      }
      const PCode::InstructionInfo& info = *PCode::FindInstruction(PCode::OpcodeOf(word));
      if (info.form == PCode::InstructionForm::Constant && info.k == PCode::ConstantUse::Jump &&
          PCode::FieldK(word) < function.instructionCount)
      {
        isJumpedTo[PCode::FieldK(word)] = true;
      }
    }
    for (std::uint32_t instruction = 0; instruction < function.instructionCount; ++instruction)
    {
      if (isJumpedTo[instruction])
      {
        m_text.Write("L");
        m_text.WriteNumber(instruction);
        m_text.Write(":\n");
      }
      PrintInstruction(function, Word(std::uint64_t{function.firstInstruction} + instruction));
    }
    m_text.Write(".end\n");
  }
}

std::expected<std::string, PrintFault> ComponentPrinter::Run() noexcept
{
  PrintFault fault = ReadFile();
  if (fault == PrintFault::None)
  {
    fault = ReadInterfaces();
  }
  if (fault == PrintFault::None)
  {
    fault = ReadFunctions();
  }
  if (fault != PrintFault::None)
  {
    return std::unexpected(fault);
  }
  m_constantsAreThePool = ConstantsAreThePool();

  m_text.Write(".version ");
  m_text.WriteNumber(m_header.version);
  m_text.Write("\n.memory ");
  m_text.WriteNumber(m_header.memoryBytes);
  m_text.Write("\n.frames ");
  m_text.WriteNumber(m_header.frameSlotCount);
  m_text.Write("\n.callarea ");
  m_text.WriteNumber(m_header.callAreaBytes);
  m_text.Write("\n");
  if (!m_constantsAreThePool)
  {
    m_text.Write("\n");
    for (std::uint64_t index = 0; index < m_header.constantCount; ++index)
    {
      m_text.Write(".constant ");
      m_text.WriteHex(CoreLibrary::LoadLe64(&m_file[static_cast<std::size_t>(m_layout.constantsOffset + index * PCode::CONSTANT_BYTES)]));
      m_text.Write("\n");
    }
  }
  PrintInterfaces();
  PrintData();
  PrintFunctions();
  if (m_text.Failed())
  {
    return std::unexpected(PrintFault::TooLarge);
  }
  return m_text.Take();
}

} // namespace

std::string_view Describe(PrintFault _fault) noexcept
{
  switch (_fault)
  {
  case PrintFault::None:
    return "no fault";
  case PrintFault::TooLarge:
    return "the component, or its text, is larger than the assembler takes";
  case PrintFault::TooShort:
    return "the file is shorter than a component's header";
  case PrintFault::BadMark:
    return "the file does not begin with a component's mark";
  case PrintFault::HeaderZeroNotZero:
    return "the header's field that must be zero is not";
  case PrintFault::SizesOverflow:
    return "the header's sizes describe no file";
  case PrintFault::WrongFileSize:
    return "the file is not as long as its header says";
  case PrintFault::PaddingNotZero:
    return "a byte that only fills up to a multiple of 8 is not zero";
  case PrintFault::ReadOnlyExceedsImage:
    return "there are more read-only bytes than the memory image holds";
  case PrintFault::InterfaceSectionBad:
    return "the interface section can't be split into its entries";
  case PrintFault::InterfaceDescriptionBad:
    return "an interface's description can't be read";
  case PrintFault::NamedInterfaceMissing:
    return "an interface names one that the file does not list";
  case PrintFault::WrongExportCount:
    return "there is not one export for each operation of each exported interface";
  case PrintFault::FunctionsNotInOrder:
    return "the functions do not follow one another through the whole of the code";
  case PrintFault::BadReturnsValue:
    return "a function neither returns a value nor returns none";
  }
  return "a fault this assembler does not know";
}

std::expected<std::string, PrintFault> Print(std::span<const std::uint8_t> _component) noexcept
{
  ComponentPrinter printer(_component);
  return printer.Run();
}

} // namespace Neuron::Assembler
