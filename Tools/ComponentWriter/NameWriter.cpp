// Tools/ComponentWriter/NameWriter.cpp
#include "pch.h"
#include "Tools/ComponentWriter/NameWriter.h"
#include "CoreLibrary/ByteWriter.h"

#include <limits>
#include <string_view>

namespace Neuron::ComponentWriter
{
namespace
{

constexpr std::size_t U32_MAX = std::numeric_limits<std::uint32_t>::max();

[[nodiscard]] std::unexpected<WriteError> Refused(WriteFault _fault) noexcept
{
  return std::unexpected(WriteError{.fault = _fault, .interfaceIndex = 0});
}

void WriteText(CoreLibrary::ByteWriter& _writer, std::string_view _text) noexcept
{
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): characters written as the bytes they are
  _writer.WriteBytes({reinterpret_cast<const std::uint8_t*>(_text.data()), _text.size()});
}

} // namespace

std::expected<std::vector<std::uint8_t>, WriteError> WriteNameObject(const PCode::NameObject& _names, std::size_t _bytesMax) noexcept
{
  if (_names.files.size() > U32_MAX || _names.functions.size() > U32_MAX || _names.data.size() > U32_MAX)
  {
    return Refused(WriteFault::CountOutOfRange);
  }
  CoreLibrary::ByteWriter object(_bytesMax);
  object.WriteBytes(PCode::NAME_OBJECT_MARK);
  object.WriteU32(PCode::NAME_OBJECT_VERSION);
  object.WriteU32(0);
  object.WriteBytes(_names.component);
  object.WriteU32(static_cast<std::uint32_t>(_names.files.size()));
  object.WriteU32(static_cast<std::uint32_t>(_names.functions.size()));
  object.WriteU32(static_cast<std::uint32_t>(_names.data.size()));
  object.WriteU32(0);

  for (const std::string_view file : _names.files)
  {
    if (file.size() > U32_MAX)
    {
      return Refused(WriteFault::CountOutOfRange);
    }
    object.WriteU32(static_cast<std::uint32_t>(file.size()));
    WriteText(object, file);
  }
  for (const PCode::NamedFunction& function : _names.functions)
  {
    if (function.name.size() > U32_MAX || function.runs.size() > U32_MAX)
    {
      return Refused(WriteFault::CountOutOfRange);
    }
    object.WriteU32(static_cast<std::uint32_t>(function.name.size()));
    object.WriteU32(function.isExportEntry ? 1u : 0u);
    object.WriteU32(function.instructionCount);
    object.WriteU32(static_cast<std::uint32_t>(function.runs.size()));
    WriteText(object, function.name);
    for (const PCode::LineRun& run : function.runs)
    {
      object.WriteU32(run.firstInstruction);
      object.WriteU32(run.file);
      object.WriteU32(run.line);
    }
  }
  for (const PCode::NamedData& datum : _names.data)
  {
    if (datum.name.size() > U32_MAX)
    {
      return Refused(WriteFault::CountOutOfRange);
    }
    object.WriteU64(datum.address);
    object.WriteU64(datum.sizeBytes);
    object.WriteU32(static_cast<std::uint32_t>(datum.name.size()));
    WriteText(object, datum.name);
  }

  if (object.Failed())
  {
    return Refused(WriteFault::TooLarge);
  }
  return object.TakeBytes();
}

} // namespace Neuron::ComponentWriter
