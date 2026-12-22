// PlacementCore/HostRanking.h
//
// The first stage's ranking of the machines that may run a piece of work (ADR-064; Design/Platform.md, "What the first
// stage builds"): this device if it is one of them, then the others that were reachable, in the hosting set's order,
// then those that were not. A plan from what it is given alone: it holds nothing, asks nothing and protects nothing.
#pragma once

#include "Encoding/RuntimePlacementCalls.h"
#include "Encoding/ServiceParts.h"

#include <span>
#include <vector>

namespace Neuron::PlacementCore
{

/// Every machine given, each once, the best first, with why it stands there. A device that is given twice takes the
/// better of its two standings. None that was not given is ever named.
[[nodiscard]] std::vector<Encoding::RankedHost> RankHosts(std::span<const Encoding::HostCandidate> _hosts) noexcept;

} // namespace Neuron::PlacementCore
