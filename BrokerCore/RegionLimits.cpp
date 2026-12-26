// BrokerCore/RegionLimits.cpp
#include "pch.h"
#include "BrokerCore/RegionLimits.h"
#include "Encoding/TaskRegions.h"

#include <algorithm>
#include <iterator>
#include <set>

namespace Neuron::BrokerCore
{

std::vector<Crypto::Hash256> StandingLimitsOf(LocalIdentity& _identity, const Crypto::Hash256& _task) noexcept
{
  const auto* held = _identity.credentials.FindTaskRegions(_task);
  if (held == nullptr)
  {
    return {};
  }
  const Encoding::CreateObject* task = _identity.creations.Find(_task);
  // An object that several devices write is decided by none, and MayDecide says yes to all of them.
  const bool isDecided = task != nullptr && DeciderOf(*task) != nullptr;
  std::set<Crypto::Hash256> replaced;
  for (const auto& [name, limit] : *held)
  {
    // It takes the place of others also when a third has taken its own, or an older one would come back.
    if (isDecided && _identity.authority.MayDecide(*task, limit.signer.device))
    {
      replaced.insert(limit.replaces.begin(), limit.replaces.end());
    }
  }
  std::vector<Crypto::Hash256> standing;
  for (const auto& [name, limit] : *held)
  {
    // A node decides nothing about a task, and so limits none.
    if (!replaced.contains(name) && _identity.credentials.MayWithdraw(limit.signer.device))
    {
      standing.push_back(name);
    }
  }
  return standing;
}

Encoding::RegionLimit LimitOf(LocalIdentity& _identity, const Crypto::Hash256& _task) noexcept
{
  Encoding::RegionLimit together;
  const auto* held = _identity.credentials.FindTaskRegions(_task);
  for (const Crypto::Hash256& name : StandingLimitsOf(_identity, _task))
  {
    const Encoding::TaskRegions& limit = held->at(name);
    together = BothOf(together, {.isLimited = limit.isLimited, .regions = limit.regions});
  }
  return together;
}

Encoding::RegionLimit BothOf(const Encoding::RegionLimit& _one, const Encoding::RegionLimit& _other) noexcept
{
  if (!_one.isLimited || !_other.isLimited)
  {
    return _one.isLimited ? _one : _other;
  }
  Encoding::RegionLimit both{.isLimited = true, .regions = {}};
  std::ranges::set_intersection(_one.regions, _other.regions, std::back_inserter(both.regions));
  return both;
}

bool IsWider(const Encoding::RegionLimit& _before, const Encoding::RegionLimit& _after) noexcept
{
  return _before.isLimited && (!_after.isLimited || !std::ranges::includes(_before.regions, _after.regions));
}

} // namespace Neuron::BrokerCore
