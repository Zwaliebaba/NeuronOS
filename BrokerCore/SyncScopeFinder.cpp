// BrokerCore/SyncScopeFinder.cpp
#include "pch.h"
#include "BrokerCore/SyncScopeFinder.h"

#include <algorithm>
#include <optional>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{

using Encoding::ScopeReach;

SyncScopeFinder::SyncScopeFinder(const LocalIdentity& _identity) noexcept
  : m_identity(_identity)
{
}

std::expected<Encoding::SyncScope, ScopeFault> SyncScopeFinder::Find(const Crypto::Hash256& _device, bool _isLast) const noexcept
{
  const Crypto::Hash256& self = m_identity.Self();
  const bool isSelfNode = IsNode(self);
  const bool isOtherNode = IsNode(_device);
  if (!isSelfNode && !isOtherNode)
  {
    return Encoding::EveryObject{};
  }

  bool isCreationMissing = false;
  Reaches reaches = HostedBy(isOtherNode ? _device : self, isCreationMissing);
  if (!isOtherNode)
  {
    // Nothing is kept from a home device, whatever became of the decision that this node had it by.
    for (auto& [object, reach] : reaches)
    {
      reach = ScopeReach::Content;
    }
  }
  else if (isSelfNode)
  {
    const Reaches own = HostedBy(self, isCreationMissing);
    std::erase_if(reaches, [&own](const auto& _reach) { return !own.contains(_reach.first); });
  }
  Describe(reaches, isCreationMissing);

  if (isCreationMissing && !_isLast)
  {
    return std::unexpected(ScopeFault::CreationMissing);
  }
  return ScopeOf(reaches);
}

std::expected<Encoding::SyncScope, ScopeFault> SyncScopeFinder::ScopeOf(const Reaches& _reaches) noexcept
{
  if (_reaches.size() > Encoding::SYNC_SCOPE_OBJECTS_MAX)
  {
    return std::unexpected(ScopeFault::TooLarge);
  }
  Encoding::NamedObjects named;
  named.objects.reserve(_reaches.size());
  for (const auto& [object, reach] : _reaches)
  {
    named.objects.push_back({.object = object, .reach = reach});
  }
  return named;
}

std::expected<bool, ScopeFault> SyncScopeFinder::MayLeave(const Crypto::Hash256& _device, const SyncLeaving& _leaving,
                                                          bool _isLast) const noexcept
{
  if (m_identity.log.FindDevice(_device) == nullptr || !m_identity.log.IsAccepted(_device))
  {
    return false;
  }
  if (!IsNode(_device) || (_leaving.objects.empty() && _leaving.described.empty()))
  {
    return true;
  }
  const auto scope = Find(_device, _isLast);
  if (!scope)
  {
    return std::unexpected(scope.error());
  }
  const auto* named = std::get_if<Encoding::NamedObjects>(&*scope);
  if (named == nullptr)
  {
    return false; // a node's scope always names its objects
  }
  const auto reachOf = [named](const Crypto::Hash256& _object) -> std::optional<ScopeReach>
  {
    const auto found = std::ranges::lower_bound(named->objects, _object, {}, &Encoding::ScopedObject::object);
    return found == named->objects.end() || found->object != _object ? std::nullopt : std::optional(found->reach);
  };
  return std::ranges::all_of(_leaving.objects,
                             [&reachOf, &_leaving](const Crypto::Hash256& _object)
                             {
                               const auto reach = reachOf(_object);
                               return reach == ScopeReach::Content || (_leaving.isQuestion && reach == ScopeReach::Withheld);
                             }) &&
         std::ranges::all_of(_leaving.described,
                             [&reachOf](const Crypto::Hash256& _object)
                             {
                               const auto reach = reachOf(_object);
                               return reach == ScopeReach::Content || reach == ScopeReach::Described;
                             });
}

bool SyncScopeFinder::IsNode(const Crypto::Hash256& _device) const noexcept
{
  // One that is not known is taken for the kind that is given less.
  const Encoding::AddDevice* device = m_identity.log.FindDevice(_device);
  return device == nullptr || device->role == Encoding::DeviceRole::Node;
}

SyncScopeFinder::Reaches SyncScopeFinder::HostedBy(const Crypto::Hash256& _node, bool& _outIsCreationMissing) const noexcept
{
  Reaches reaches;
  for (const auto& [name, decision] : m_identity.credentials.HostingDecisions())
  {
    if (decision.host != _node)
    {
      continue;
    }
    const auto reach = m_identity.authority.ReachOf(decision);
    if (!reach)
    {
      _outIsCreationMissing = _outIsCreationMissing || reach.error() == Refusal::CreationMissing;
      continue;
    }
    // Of several decisions one that is in force is enough.
    const auto [held, isNew] = reaches.try_emplace(decision.object, *reach);
    if (!isNew && *reach == ScopeReach::Content)
    {
      held->second = ScopeReach::Content;
    }
  }
  return reaches;
}

void SyncScopeFinder::Describe(Reaches& _reaches, bool& _outIsCreationMissing) const noexcept
{
  Reaches described;
  for (const auto& [name, decision] : m_identity.credentials.HostingDecisions())
  {
    // A decision that was checked names the task that the object's creation names.
    if (_reaches.contains(decision.object) && m_identity.authority.ReachOf(decision))
    {
      described.try_emplace(decision.task, ScopeReach::Described);
    }
  }
  for (const auto& [name, token] : m_identity.credentials.Tokens())
  {
    if (token.target.kind != Encoding::TargetKind::Object || token.holder.kind != Encoding::PrincipalKind::ActiveObject ||
        !_reaches.contains(token.holder.name))
    {
      continue;
    }
    // Only one that was given with authority. A node could sign any other for itself, to learn of an object.
    const auto given = m_identity.authority.WasGiven(token);
    if (given)
    {
      described.try_emplace(token.target.name, ScopeReach::Described);
    }
    else
    {
      _outIsCreationMissing = _outIsCreationMissing || given.error() == Refusal::CreationMissing;
    }
  }
  _reaches.merge(described); // what is shared further stays so
}

} // namespace Neuron::BrokerCore
