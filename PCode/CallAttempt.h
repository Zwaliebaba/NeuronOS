// PCode/CallAttempt.h
//
// Which of the three instructions a call across an interface was made with (Design/Components.md, "Calls across an
// interface"; ADR-047, ADR-116). The numbers are the ones an instance tells the runtime (Encoding/RuntimeInstanceCalls.h).
#pragma once

#include <cstdint>

namespace Neuron::PCode
{

enum class CallAttempt : std::uint8_t
{
  First = 1, // `calli`: a call of its own
  Retry = 2, // `retryi`: the write whose outcome is unknown, asked for again under the intent it has
  LookUp = 3 // `lookupi`: what became of that write. It asks for no work, and never starts any
};

} // namespace Neuron::PCode
