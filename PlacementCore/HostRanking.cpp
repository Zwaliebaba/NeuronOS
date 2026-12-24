// PlacementCore/HostRanking.cpp
#include "pch.h"
#include "PlacementCore/HostRanking.h"

#include "PlacementCore/Constraints.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>
#include <vector>

namespace Neuron::PlacementCore
{

namespace
{

using Encoding::Fact;
using Encoding::PlacementReason;
using Encoding::RANKING_PENALTY_MAX;

/// From 0 at nothing, over half at `_middling`, towards the worst. It always grows, so the lower of two never loses.
[[nodiscard]] std::uint16_t PenaltyOf(std::optional<std::uint64_t> _amount, std::uint64_t _middling) noexcept
{
  // Past this the penalty is the worst to the last whole number, and the sum below can't overflow.
  if (!_amount || *_amount / RANKING_PENALTY_MAX >= _middling)
  {
    return RANKING_PENALTY_MAX;
  }
  return static_cast<std::uint16_t>(*_amount * RANKING_PENALTY_MAX / (*_amount + _middling));
}

[[nodiscard]] std::uint16_t PenaltyOf(std::optional<Encoding::EnergyState> _energy) noexcept
{
  if (_energy == Encoding::EnergyState::Mains)
  {
    return 0;
  }
  constexpr std::uint16_t HALF = RANKING_PENALTY_MAX / 2;
  return _energy == Encoding::EnergyState::Battery ? HALF : RANKING_PENALTY_MAX;
}

/// What each criterion adds to what stands against a machine, in the order of their reasons.
struct WeighedCriterion
{
  PlacementReason reason;
  std::uint32_t amount;
};

[[nodiscard]] std::array<WeighedCriterion, 4> Weigh(const Encoding::RankingPenalties& _penalties,
                                                    const Encoding::RankingWeights& _weights) noexcept
{
  const auto weighed = [](std::uint16_t _penalty, std::uint16_t _weight) { return std::uint32_t{_penalty} * _weight; };
  return {{{.reason = PlacementReason::Data, .amount = weighed(_penalties.data, _weights.data)},
           {.reason = PlacementReason::Latency, .amount = weighed(_penalties.latency, _weights.latency)},
           {.reason = PlacementReason::Cost, .amount = weighed(_penalties.cost, _weights.cost)},
           {.reason = PlacementReason::Energy, .amount = weighed(_penalties.energy, _weights.energy)}}};
}

/// A machine that no constraint rules out.
struct Standing
{
  Crypto::Hash256 device{};
  bool isChosen = false;
  bool isReachable = false;
  bool isThisDevice = false;
  Encoding::RankingPenalties penalties;
  std::uint64_t total = 0;
};

/// Whether the first stands above the second. False both ways where they stand alike.
[[nodiscard]] bool StandsAbove(const Standing& _one, const Standing& _other) noexcept
{
  if (_one.isChosen != _other.isChosen)
  {
    return _one.isChosen;
  }
  // What was last heard may be old, so a machine that was not reachable is tried late and not left out.
  if (_one.isReachable != _other.isReachable)
  {
    return _one.isReachable;
  }
  if (_one.total != _other.total)
  {
    return _one.total < _other.total;
  }
  return _one.isThisDevice && !_other.isThisDevice;
}

/// Why `_one` stands above `_next`, which it does.
[[nodiscard]] PlacementReason ReasonFor(const Standing& _one, const Standing& _next, const Encoding::RankingWeights& _weights) noexcept
{
  if (_one.isChosen != _next.isChosen)
  {
    return PlacementReason::Chosen;
  }
  if (_one.isReachable != _next.isReachable)
  {
    return PlacementReason::Reachable;
  }
  if (_one.total == _next.total)
  {
    return _one.isThisDevice != _next.isThisDevice ? PlacementReason::ThisDevice : PlacementReason::HostingOrder;
  }
  PlacementReason reason = PlacementReason::Data;
  std::uint32_t largestGain = 0;
  const auto against = Weigh(_one.penalties, _weights);
  const auto againstNext = Weigh(_next.penalties, _weights);
  for (std::size_t index = 0; index < against.size(); ++index)
  {
    const std::uint32_t before = againstNext[index].amount;
    const std::uint32_t after = against[index].amount;
    if (before > after && before - after > largestGain)
    {
      largestGain = before - after;
      reason = against[index].reason;
    }
  }
  return reason;
}

} // namespace

Encoding::RankingWeights DefaultWeights(std::optional<Encoding::EnergyState> _energyHere) noexcept
{
  const bool isOnBattery = _energyHere == Encoding::EnergyState::Battery || _energyHere == Encoding::EnergyState::BatteryLow;
  return {.data = 6, .latency = 1, .cost = 1, .energy = static_cast<std::uint16_t>(isOnBattery ? 3 : 1)};
}

Encoding::RankingPenalties PenaltiesOf(const Encoding::PlacementCandidate& _machine) noexcept
{
  const Encoding::MachineMeasurements& measured = _machine.measured;
  return {.data = _machine.holdsData == Fact::Yes ? std::uint16_t{0} : RANKING_PENALTY_MAX,
          .latency = _machine.host.isThisDevice ? std::uint16_t{0} : PenaltyOf(measured.latencyMicroseconds, MIDDLING_LATENCY_MICROSECONDS),
          .cost = PenaltyOf(measured.costMicrocentsPerHour, MIDDLING_COST_MICROCENTS_PER_HOUR),
          .energy = PenaltyOf(measured.energy)};
}

Encoding::HostsRanked RankHosts(const Encoding::RankHosts& _request) noexcept
{
  Encoding::HostsRanked answer;
  answer.weights = _request.weights.value_or(DefaultWeights(_request.energyHere));
  for (const Encoding::PlacementCandidate& machine : _request.hosts)
  {
    auto failed = FailedConstraints(_request.needs, machine);
    if (!failed.empty() && !std::ranges::contains(answer.leftOut, machine.host.device, &Encoding::LeftOutHost::device))
    {
      answer.leftOut.push_back({.device = machine.host.device, .constraints = std::move(failed)});
    }
  }
  std::vector<Standing> standings;
  for (const Encoding::PlacementCandidate& machine : _request.hosts)
  {
    if (std::ranges::contains(answer.leftOut, machine.host.device, &Encoding::LeftOutHost::device))
    {
      continue;
    }
    Standing standing{.device = machine.host.device,
                      .isChosen = _request.chosen == machine.host.device,
                      // This device needs nobody to have heard of it.
                      .isReachable = machine.host.isReachable || machine.host.isThisDevice,
                      .isThisDevice = machine.host.isThisDevice,
                      .penalties = PenaltiesOf(machine)};
    for (const WeighedCriterion& criterion : Weigh(standing.penalties, answer.weights))
    {
      standing.total += criterion.amount;
    }
    // After every machine that stands above it or alike, so that those that stand alike keep the order they came in.
    standings.insert(std::ranges::upper_bound(standings, standing, StandsAbove), standing);
  }
  const Standing* above = nullptr;
  for (const Standing& standing : standings)
  {
    if (std::ranges::contains(answer.hosts, standing.device, &Encoding::RankedHost::device))
    {
      continue; // given twice, and it already has the better of its two places
    }
    if (above != nullptr)
    {
      answer.hosts.back().reason = ReasonFor(*above, standing, answer.weights);
    }
    answer.hosts.push_back({.device = standing.device, .reason = PlacementReason::NothingAfter, .penalties = standing.penalties});
    above = &standing;
  }
  return answer;
}

} // namespace Neuron::PlacementCore
