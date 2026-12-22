// PlacementCore/HostRanking.cpp
#include "pch.h"
#include "PlacementCore/HostRanking.h"

#include <algorithm>
#include <array>

namespace Neuron::PlacementCore
{

namespace
{

[[nodiscard]] Encoding::PlacementReason StandingOf(const Encoding::HostCandidate& _host) noexcept
{
  if (_host.isThisDevice)
  {
    // This device needs nobody to have heard of it.
    return Encoding::PlacementReason::ThisDevice;
  }
  return _host.isReachable ? Encoding::PlacementReason::Reachable : Encoding::PlacementReason::NotReachable;
}

} // namespace

std::vector<Encoding::RankedHost> RankHosts(std::span<const Encoding::HostCandidate> _hosts) noexcept
{
  constexpr std::array STANDINGS{Encoding::PlacementReason::ThisDevice, Encoding::PlacementReason::Reachable,
                                 Encoding::PlacementReason::NotReachable};
  std::vector<Encoding::RankedHost> ranked;
  ranked.reserve(_hosts.size());
  for (const Encoding::PlacementReason standing : STANDINGS)
  {
    for (const Encoding::HostCandidate& host : _hosts)
    {
      if (StandingOf(host) == standing && !std::ranges::contains(ranked, host.device, &Encoding::RankedHost::device))
      {
        ranked.push_back({.device = host.device, .reason = standing});
      }
    }
  }
  return ranked;
}

} // namespace Neuron::PlacementCore
