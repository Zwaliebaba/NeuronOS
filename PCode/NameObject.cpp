// PCode/NameObject.cpp
#include "pch.h"
#include "PCode/NameObject.h"

#include "CoreLibrary/ByteReader.h"

#include <algorithm>

namespace Neuron::PCode
{
namespace
{

using CoreLibrary::ByteReader;

// The fewest bytes one of each takes, which is what a count is held to before room is made for it.
constexpr std::size_t FILE_BYTES_MIN = 4;
constexpr std::size_t FUNCTION_BYTES_MIN = 16;
constexpr std::size_t RUN_BYTES = 12;
constexpr std::size_t DATUM_BYTES_MIN = 20;

// The next `_byteCount` bytes as a name: not empty, and with no control character of ASCII or of Latin-1, whose
// second set is the two bytes C2 80 to C2 9F in UTF-8.
[[nodiscard]] NameObjectFault ReadName(ByteReader& _reader, std::uint32_t _byteCount, std::string_view& _outName) noexcept
{
  std::span<const std::uint8_t> bytes;
  if (!_reader.ReadBytes(_byteCount, bytes))
  {
    return NameObjectFault::Truncated;
  }
  if (bytes.empty())
  {
    return NameObjectFault::BadName;
  }
  std::uint8_t previous = 0;
  for (const std::uint8_t byte : bytes)
  {
    if (byte < 0x20u || byte == 0x7Fu || (previous == 0xC2u && byte >= 0x80u && byte <= 0x9Fu))
    {
      return NameObjectFault::BadName;
    }
    previous = byte;
  }
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): bytes read as the characters they are
  _outName = std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size());
  return NameObjectFault::None;
}

[[nodiscard]] NameObjectFault ReadFunction(ByteReader& _reader, std::size_t _fileCount, NamedFunction& _outFunction) noexcept
{
  std::uint32_t nameBytes = 0;
  std::uint32_t isExportEntry = 0;
  std::uint32_t runCount = 0;
  if (!_reader.ReadU32(nameBytes) || !_reader.ReadU32(isExportEntry) || !_reader.ReadU32(_outFunction.instructionCount) ||
      !_reader.ReadU32(runCount))
  {
    return NameObjectFault::Truncated;
  }
  if (isExportEntry > 1)
  {
    return NameObjectFault::NotZero;
  }
  _outFunction.isExportEntry = isExportEntry == 1;
  if (const NameObjectFault fault = ReadName(_reader, nameBytes, _outFunction.name); fault != NameObjectFault::None)
  {
    return fault;
  }
  if (runCount > _reader.RemainingBytes() / RUN_BYTES)
  {
    return NameObjectFault::Truncated;
  }
  if ((runCount == 0) != (_outFunction.instructionCount == 0))
  {
    return NameObjectFault::BadRuns;
  }
  _outFunction.runs.reserve(runCount);
  for (std::uint32_t index = 0; index < runCount; ++index)
  {
    LineRun run;
    if (!_reader.ReadU32(run.firstInstruction) || !_reader.ReadU32(run.file) || !_reader.ReadU32(run.line))
    {
      return NameObjectFault::Truncated;
    }
    const bool hasFile = run.file != NO_SOURCE_FILE;
    if ((hasFile && run.file >= _fileCount) || hasFile != (run.line != 0) || run.firstInstruction >= _outFunction.instructionCount)
    {
      return NameObjectFault::BadRuns;
    }
    if (_outFunction.runs.empty())
    {
      if (run.firstInstruction != 0)
      {
        return NameObjectFault::BadRuns;
      }
    }
    else
    {
      // Two runs of one line side by side are one run.
      const LineRun& before = _outFunction.runs.back();
      if (run.firstInstruction <= before.firstInstruction || (run.file == before.file && run.line == before.line))
      {
        return NameObjectFault::BadRuns;
      }
    }
    _outFunction.runs.push_back(run);
  }
  return NameObjectFault::None;
}

} // namespace

std::expected<NameObject, NameObjectFault> ReadNameObject(std::span<const std::uint8_t> _bytes) noexcept
{
  if (_bytes.size() > NAME_OBJECT_BYTES_MAX)
  {
    return std::unexpected(NameObjectFault::TooLarge);
  }
  ByteReader reader(_bytes);
  std::span<const std::uint8_t> mark;
  if (!reader.ReadBytes(NAME_OBJECT_MARK.size(), mark) || !std::ranges::equal(mark, NAME_OBJECT_MARK))
  {
    return std::unexpected(NameObjectFault::NotANameObject);
  }
  std::uint32_t version = 0;
  if (!reader.ReadU32(version))
  {
    return std::unexpected(NameObjectFault::Truncated);
  }
  if (version != NAME_OBJECT_VERSION)
  {
    return std::unexpected(NameObjectFault::UnsupportedVersion);
  }
  NameObject names;
  std::uint32_t firstZero = 0;
  std::uint32_t secondZero = 0;
  std::uint32_t fileCount = 0;
  std::uint32_t functionCount = 0;
  std::uint32_t dataCount = 0;
  std::span<const std::uint8_t> hash;
  if (!reader.ReadU32(firstZero) || !reader.ReadBytes(NAME_OBJECT_HASH_BYTES, hash) || !reader.ReadU32(fileCount) ||
      !reader.ReadU32(functionCount) || !reader.ReadU32(dataCount) || !reader.ReadU32(secondZero))
  {
    return std::unexpected(NameObjectFault::Truncated);
  }
  if (firstZero != 0 || secondZero != 0)
  {
    return std::unexpected(NameObjectFault::NotZero);
  }
  std::ranges::copy(hash, names.component.begin());

  if (fileCount > reader.RemainingBytes() / FILE_BYTES_MIN)
  {
    return std::unexpected(NameObjectFault::Truncated);
  }
  names.files.reserve(fileCount);
  for (std::uint32_t index = 0; index < fileCount; ++index)
  {
    std::uint32_t nameBytes = 0;
    if (!reader.ReadU32(nameBytes))
    {
      return std::unexpected(NameObjectFault::Truncated);
    }
    std::string_view name;
    if (const NameObjectFault fault = ReadName(reader, nameBytes, name); fault != NameObjectFault::None)
    {
      return std::unexpected(fault);
    }
    names.files.push_back(name);
  }

  if (functionCount > reader.RemainingBytes() / FUNCTION_BYTES_MIN)
  {
    return std::unexpected(NameObjectFault::Truncated);
  }
  names.functions.reserve(functionCount);
  for (std::uint32_t index = 0; index < functionCount; ++index)
  {
    NamedFunction function;
    if (const NameObjectFault fault = ReadFunction(reader, names.files.size(), function); fault != NameObjectFault::None)
    {
      return std::unexpected(fault);
    }
    names.functions.push_back(std::move(function));
  }

  if (dataCount > reader.RemainingBytes() / DATUM_BYTES_MIN)
  {
    return std::unexpected(NameObjectFault::Truncated);
  }
  names.data.reserve(dataCount);
  for (std::uint32_t index = 0; index < dataCount; ++index)
  {
    NamedData datum;
    std::uint32_t nameBytes = 0;
    if (!reader.ReadU64(datum.address) || !reader.ReadU64(datum.sizeBytes) || !reader.ReadU32(nameBytes))
    {
      return std::unexpected(NameObjectFault::Truncated);
    }
    if (const NameObjectFault fault = ReadName(reader, nameBytes, datum.name); fault != NameObjectFault::None)
    {
      return std::unexpected(fault);
    }
    if (!names.data.empty() && datum.address < names.data.back().address)
    {
      return std::unexpected(NameObjectFault::BadData);
    }
    names.data.push_back(datum);
  }

  if (reader.RemainingBytes() != 0)
  {
    return std::unexpected(NameObjectFault::TrailingBytes);
  }
  return names;
}

bool FindSourceLine(const NameObject& _names, std::uint32_t _functionNumber, std::uint32_t _instructionIndex, SourceLine& _outLine) noexcept
{
  if (_functionNumber == 0 || _functionNumber > _names.functions.size())
  {
    return false;
  }
  const NamedFunction& function = _names.functions[_functionNumber - 1];
  if (_instructionIndex >= function.instructionCount)
  {
    return false;
  }
  // The last run that begins at or before the instruction.
  const auto after = std::ranges::upper_bound(function.runs, _instructionIndex, {}, &LineRun::firstInstruction);
  if (after == function.runs.begin())
  {
    return false;
  }
  const LineRun& run = *(after - 1);
  SourceLine found{.function = function.name, .file = {}, .line = run.line, .isExportEntry = function.isExportEntry};
  if (run.file < _names.files.size())
  {
    found.file = _names.files[run.file];
  }
  _outLine = found;
  return true;
}

} // namespace Neuron::PCode
