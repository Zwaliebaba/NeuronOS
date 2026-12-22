// Platform/PortFault.h
//
// The small fixed set of failures the platform contract reports (Design/Platform.md, "The platform contract";
// ADR-025). Nothing of the platform passes upward: no error number, path or handle of the platform is in it. A port
// maps whatever its platform said to one of these, and what the platform said in its own words stays in the port.
#pragma once

#include <cstdint>

namespace Neuron::Platform
{

enum class PortFault : std::uint32_t
{
  /// A bounded queue has no room. Nothing was done, and an event says when there is room again.
  Full = 1,
  /// The other end, or the thing named, is gone: a channel whose peer closed or ended, a store that failed.
  Closed = 2,
  /// The call broke the contract: an id this port did not give, a size above a ceiling, a malformed name. A defect in
  /// the caller, never something the platform did.
  Invalid = 3,
  /// The platform refused because this process was not granted what the call needs. Confinement doing its job.
  Denied = 4,
  /// The platform has no more of something: memory, processes, handles, room on the disk.
  Exhausted = 5,
  /// The platform failed in a way the port cannot place among the kinds above.
  Failed = 6,
  /// What was stored is not there as it was stored, or is not what this build stores. Asking again gives the same
  /// answer, and nothing was changed: it takes a person, or another copy.
  Damaged = 7
};

} // namespace Neuron::Platform
