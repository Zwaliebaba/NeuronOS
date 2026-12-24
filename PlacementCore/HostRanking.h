// PlacementCore/HostRanking.h
//
// Which of the machines it is given may run a piece of work, in what order, and why (ADR-094; Design/Execution.md,
// "Placement"). The constraints leave machines out, and the rest are ranked by where the data is, latency, cost and
// energy. A plan from what it is given alone: it holds nothing, asks nothing and protects nothing.
//
// It counts in whole numbers, and how two machines stand to each other never depends on a third. So every device that
// asks the same gets the same order.
#pragma once

#include "Encoding/RuntimePlacementCalls.h"

#include <cstdint>
#include <optional>

namespace Neuron::PlacementCore
{

/// A latency, and a cost for an hour, that count half of the worst: 50 ms, and 10 cents.
inline constexpr std::uint64_t MIDDLING_LATENCY_MICROSECONDS = 50'000;
inline constexpr std::uint64_t MIDDLING_COST_MICROCENTS_PER_HOUR = 10'000'000;

/// The weights where you set none: run where the data is. That weighs more than the other three together, so they only
/// decide between machines that both hold the data, or that both don't. On battery, energy weighs more than either of
/// the others.
[[nodiscard]] Encoding::RankingWeights DefaultWeights(std::optional<Encoding::EnergyState> _energyHere) noexcept;

/// What stands against the machine. Something unknown counts as the worst.
[[nodiscard]] Encoding::RankingPenalties PenaltiesOf(const Encoding::PlacementCandidate& _machine) noexcept;

/// Every machine given is ranked or left out, once. None that was not given is ever named, the chosen one included. A
/// device that is given twice is left out if a constraint rules out either, and else takes the better of its two places.
[[nodiscard]] Encoding::HostsRanked RankHosts(const Encoding::RankHosts& _request) noexcept;

} // namespace Neuron::PlacementCore
