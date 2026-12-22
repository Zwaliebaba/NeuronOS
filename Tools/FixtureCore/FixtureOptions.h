// Tools/FixtureCore/FixtureOptions.h
//
// What the fixture tool is asked on its command line:
//
//   Fixture --seed 1 --center <folder> --edge <folder> --merge <component> --central <component>
//           [--caller <component>] [--time <seconds since 1970>]
//
// A value in double quotes runs to the next one, and nothing in it has another meaning, as on the launcher's line
// (ADR-056).
#pragma once

#include "Tools/FixtureCore/FixtureKeys.h"

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

namespace Neuron::FixtureCore
{

/// R8: a public aggregate, so plain fields. The paths are UTF-8.
struct FixtureOptions
{
  FixtureSeed seed = 0;
  std::uint64_t issuedAtSeconds = 0; // zero where none was given: the tool takes its clock's time
  std::string centerFolder;
  std::string edgeFolder;
  std::string mergeComponent;
  std::string centralComponent;
  std::string callerComponent; // empty where none was given
};

/// The options of `_commandLine`, which is without the program's name, or why they can't be taken.
[[nodiscard]] std::expected<FixtureOptions, std::string_view> ReadFixtureOptions(std::string_view _commandLine) noexcept;

} // namespace Neuron::FixtureCore
