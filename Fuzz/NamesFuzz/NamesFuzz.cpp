// Fuzz/NamesFuzz/NamesFuzz.cpp
//
// The fuzz target of the object of names and source lines (AGENTS.md §3; ADR-022, ADR-098). Every input is bytes
// handed to the reader. What is held of one it accepts:
//
//   - writing what was read gives the input again;
//   - every instruction of every function has a place, which names that function and a file of the object or none, and
//     no instruction past the end of a function has one.
//
// Anything else stops the process, and libFuzzer keeps the input that did it.
#include "pch.h"
#include "PCode/NameObject.h"
#include "Tools/ComponentWriter/NameWriter.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>

namespace Neuron::NamesFuzz
{
namespace
{

/// Stops the process when a promise does not hold: libFuzzer reports it and keeps the input.
void Require(bool _holds) noexcept
{
  if (!_holds)
  {
    std::abort();
  }
}

void Look(const PCode::NameObject& _names, std::uint32_t _number, std::uint32_t _instruction) noexcept
{
  const PCode::NamedFunction& function = _names.functions[_number - 1];
  PCode::SourceLine line;
  const bool isFound = PCode::FindSourceLine(_names, _number, _instruction, line);
  Require(isFound == (_instruction < function.instructionCount));
  if (isFound)
  {
    Require(line.function == function.name && line.file.empty() == (line.line == 0));
  }
}

void Check(std::span<const std::uint8_t> _input)
{
  const auto names = PCode::ReadNameObject(_input);
  if (!names.has_value())
  {
    return;
  }
  const auto written = ComponentWriter::WriteNameObject(*names, PCode::NAME_OBJECT_BYTES_MAX);
  Require(written.has_value() && std::ranges::equal(*written, _input));
  for (std::uint32_t number = 1; number <= names->functions.size(); ++number)
  {
    // The ends of each run and the two places either side of the function's end: a count of instructions is a number
    // from the input, and is not walked.
    const PCode::NamedFunction& function = names->functions[number - 1];
    for (const PCode::LineRun& run : function.runs)
    {
      Look(*names, number, run.firstInstruction);
      Look(*names, number, run.firstInstruction == 0 ? 0 : run.firstInstruction - 1);
    }
    Look(*names, number, function.instructionCount);
    Look(*names, number, function.instructionCount == 0 ? 0 : function.instructionCount - 1);
  }
  PCode::SourceLine line;
  Require(!PCode::FindSourceLine(*names, 0, 0, line));
}

} // namespace
} // namespace Neuron::NamesFuzz

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* _data, std::size_t _size)
{
  Neuron::NamesFuzz::Check(std::span<const std::uint8_t>(_data, _size));
  return 0;
}
