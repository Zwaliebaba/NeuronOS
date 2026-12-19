// Tools/ComponentWriter/WriteFault.h
//
// Why the writer wrote nothing. The writer checks only what it must to write the bytes it was asked for: that every
// count fits the field it goes in, that what names another thing names one that is there, and that the result is no
// larger than its ceiling. Whether a component is one the runtime will run is the verifier's to say and nobody
// else's (AGENTS.md R27), so a front can hand the writer parts the verifier refuses and get the bytes of them.
#pragma once

#include <cstdint>

namespace Neuron::ComponentWriter
{

enum class WriteFault : std::uint32_t
{
  None = 0,
  CountOutOfRange,      // a count or a number that does not fit the field it is written in
  NoSuchInterface,      // a handle of an interface that is not among those handed in
  InterfaceNamesItself, // interfaces that pass handles of each other in a circle, which no hash can describe
  TooLarge              // more bytes than the ceiling the caller gave
};

struct WriteError
{
  WriteFault fault = WriteFault::None;
  std::uint32_t interfaceIndex = 0; // which interface it was found in; zero for a fault that belongs to none
};

} // namespace Neuron::ComponentWriter
