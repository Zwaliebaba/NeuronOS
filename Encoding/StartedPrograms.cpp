// Encoding/StartedPrograms.cpp
#include "pch.h"
#include "Encoding/StartedPrograms.h"
#include "Encoding/CallLayouts.h"

namespace Neuron::Encoding
{

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ActiveObjectImport>& _import) noexcept
{
  Describe(_archive, _import.capability);
  DescribeName(_archive, _import.interfaceHash);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<WatchImport>& _import) noexcept
{
  DescribeName(_archive, _import.object);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<StartedProgram>& _program) noexcept
{
  DescribeName(_archive, _program.component);
  DescribeName(_archive, _program.storedFor);
  Describe(_archive, _program.holder);
  _archive.Bytes(_program.arguments, 0, PROGRAM_ARGUMENTS_BYTES_MAX);
  _archive.List(_program.imports, 0, PROGRAM_IMPORTS_MAX, [&_archive](auto& _import) { DescribeChoice(_archive, _import); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<StartedPrograms>& _programs) noexcept
{
  _archive.List(_programs.programs, 0, STARTED_PROGRAMS_MAX, [&_archive](auto& _program) { Describe(_archive, _program); });
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteStartedPrograms(const StartedPrograms& _programs) noexcept
{
  return WriteRecord(_programs, STARTED_PROGRAMS_VERSION, STARTED_PROGRAMS_BYTES_MAX);
}

std::expected<StartedPrograms, EncodingFault> ReadStartedPrograms(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<StartedPrograms>(_bytes, STARTED_PROGRAMS_VERSION, STARTED_PROGRAMS_BYTES_MAX);
}

} // namespace Neuron::Encoding
