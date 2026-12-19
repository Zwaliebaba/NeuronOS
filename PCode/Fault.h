// PCode/Fault.h
//
// The kinds of fault that stop an instance (Design/Components.md, "The instructions"). The list is fixed and is part
// of this version of P-code.
#pragma once

#include <cstdint>

namespace Neuron::PCode
{

enum class FaultKind : std::uint32_t
{
  None = 0,
  OutsideMemory = 1,      // an access outside the memory
  ReadOnlyMemory = 2,     // a write to the part of the memory that can't be written
  DivisionByZero = 3,     // a division by zero
  FrameSlotsExceeded = 4, // a call whose frame did not fit in the frame slots
  BadFunctionPointer = 5, // a call through a pointer that names no function, or one that takes or returns something else
  CallBack = 6,           // a call back, across a fused link, into a component that was waiting
  Stopped = 7,            // the app stopped itself with `stop`
  BadAnswer = 8           // an answer, across a fused link, that is not the operation's results
};

} // namespace Neuron::PCode
