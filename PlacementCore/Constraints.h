// PlacementCore/Constraints.h
//
// The six hard constraints of Design/Execution.md, "Placement", one function each (ADR-094). Each says whether a
// machine may be given the work. **What is unknown never passes**: a constraint holds only if what is known shows it.
//
// A machine's role and place are the key-event log's and come in its HostCandidate. What the shared description says
// of it is in its measurements, and only the region and the hardware are asked of those.
//
// These are a plan and not the protection. What stops data leaving is the egress check (AGENTS.md R23).
#pragma once

#include "Encoding/RuntimePlacementCalls.h"

#include <vector>

namespace Neuron::PlacementCore
{

/// Sensitive work stays on your home and cache devices and the nodes on your premises. Work not known to be free of
/// that is sensitive. A kind of machine that is not one of these is not yours to trust, whatever is added to the list,
/// and one that is not known to be yours is not either, whatever role it is said to have.
[[nodiscard]] bool MaySeeWhatIsSensitive(const Encoding::WorkNeeds& _needs, const Encoding::PlacementCandidate& _machine) noexcept;
/// Work that is limited to regions goes to a machine whose region is one of them.
[[nodiscard]] bool IsInAnAllowedRegion(const Encoding::WorkNeeds& _needs, const Encoding::PlacementCandidate& _machine) noexcept;
/// The machine can reach the objects that the instance needs.
[[nodiscard]] bool ReachesTheObjects(const Encoding::PlacementCandidate& _machine) noexcept;
/// A home or cache device may read everything of yours, a node only what was placed on it, and a machine that is not yours
/// only what an export decision lets leave to it.
[[nodiscard]] bool IsClearedForTheObjects(const Encoding::PlacementCandidate& _machine) noexcept;
/// The machine has every kind of hardware the work requires, and the memory.
[[nodiscard]] bool HasTheHardware(const Encoding::WorkNeeds& _needs, const Encoding::PlacementCandidate& _machine) noexcept;
/// The capabilities that the instance needs are valid on the machine.
[[nodiscard]] bool HasTheCapabilities(const Encoding::PlacementCandidate& _machine) noexcept;

/// Every constraint that rules the machine out, in ascending order. None if it may be given the work.
[[nodiscard]] std::vector<Encoding::PlacementConstraint> FailedConstraints(const Encoding::WorkNeeds& _needs,
                                                                           const Encoding::PlacementCandidate& _machine) noexcept;

} // namespace Neuron::PlacementCore
