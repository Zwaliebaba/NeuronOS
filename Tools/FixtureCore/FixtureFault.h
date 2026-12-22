// Tools/FixtureCore/FixtureFault.h
//
// Why the fixture tool could not do what it was asked.
#pragma once

#include <cstdint>

namespace Neuron::FixtureCore
{

enum class FixtureFault : std::uint32_t
{
  /// A component is not a component file, or does not export exactly one interface.
  ComponentRefused,
  /// A record could not be written in its encoding. A defect of the tool, or a time past what a record can say.
  NotEncoded,
  /// The installation's object store holds records already. The tool only ever makes a starting state.
  StoreNotEmpty,
  /// The store could not be opened or written, or did not answer in time.
  StoreNotWritten
};

} // namespace Neuron::FixtureCore
