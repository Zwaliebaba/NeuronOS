// ObjectStoreCore/ChainShape.cpp
#include "pch.h"
#include "ObjectStoreCore/ChainShape.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <utility>

namespace Neuron::ObjectStoreCore
{
namespace
{

[[nodiscard]] bool IsZero(const Crypto::Hash256& _hash) noexcept
{
  return _hash == Crypto::Hash256{};
}

[[nodiscard]] std::size_t EntryCountOf(const HeldChain& _chain) noexcept
{
  std::size_t count = 0;
  for (const auto& [number, sameNumber] : _chain.entries)
  {
    count += sameNumber.size();
  }
  return count;
}

/// The places a statement names on a path: its end, and then ever further back.
[[nodiscard]] std::vector<Sync::StatedPlace> PlacesOn(const StoreIndex& _index, const Crypto::Hash256& _device, ChainPath _path,
                                                      const SharedObjects& _shared) noexcept
{
  const std::vector<Sync::RecordDigest> digests = ItemDigests(_index, _path, _shared);
  std::vector<Sync::StatedPlace> places;
  for (const std::uint64_t number : Sync::PlacesToState(_path.size()))
  {
    const auto place = static_cast<std::size_t>(number - 1);
    places.push_back({.number = number, .link = LinkAt(_device, _path, place).hash, .items = digests[place]});
  }
  return places;
}

} // namespace

SharedObjects::SharedObjects(const Encoding::SyncScope& _scope) noexcept
{
  if (const auto* named = std::get_if<Encoding::NamedObjects>(&_scope))
  {
    for (const Encoding::ScopedObject& object : named->objects)
    {
      m_objects.emplace(object.object, object.reach);
    }
    return;
  }
  m_isEverything = true;
}

SharedObjects SharedObjects::Everything() noexcept
{
  return SharedObjects(Encoding::SyncScope{Encoding::EveryObject{}});
}

bool SharedObjects::Counts(const Crypto::Hash256& _name, const HeldChange& _change) const noexcept
{
  if (m_isEverything)
  {
    return true;
  }
  const auto found = m_objects.find(_change.object);
  // An object is named by its creation.
  return found != m_objects.end() && (found->second != Encoding::ScopeReach::Described || _name == _change.object);
}

bool SharedObjects::MayBeSent(const Crypto::Hash256& _name, const HeldChange& _change) const noexcept
{
  if (m_isEverything)
  {
    return true;
  }
  const auto found = m_objects.find(_change.object);
  if (found == m_objects.end() || found->second == Encoding::ScopeReach::Withheld)
  {
    return false;
  }
  return found->second == Encoding::ScopeReach::Content || _name == _change.object;
}

bool SharedObjects::IsOnlyDescribed(const Crypto::Hash256& _object) const noexcept
{
  const auto found = m_objects.find(_object);
  return !m_isEverything && found != m_objects.end() && found->second == Encoding::ScopeReach::Described;
}

bool HoldsItemOf(const StoreIndex& _index, const Encoding::ChainEntry& _entry) noexcept
{
  return _index.FindChange(_entry.item) != nullptr || _index.HoldsRecord(_entry.item);
}

Encoding::ItemLink LinkAt(const Crypto::Hash256& _device, ChainPath _path, std::size_t _place) noexcept
{
  // Every entry but the last has its link written down in the one that follows it.
  const Crypto::Hash256 hash = _place + 1 < _path.size() ? _path[_place + 1].previous : LinkOf(_device, _path[_place]);
  return {.number = _path[_place].number, .hash = hash};
}

std::vector<Sync::RecordDigest> ItemDigests(const StoreIndex& _index, ChainPath _path, const SharedObjects& _shared) noexcept
{
  std::vector<Sync::RecordDigest> digests;
  digests.reserve(_path.size());
  Sync::RecordDigest digest;
  for (const Encoding::ChainEntry& entry : _path)
  {
    const HeldChange* change = _index.FindChange(entry.item);
    // Key events are not counted: which of them a store keeps is the rules' to say, and two stores that hold the same
    // log may have dropped different ones for a while (ADR-033). They travel with the log, and not by this.
    if (change != nullptr && _shared.Counts(entry.item, *change))
    {
      Sync::AddToDigest(digest, entry.item);
    }
    digests.push_back(digest);
  }
  return digests;
}

std::vector<std::vector<Encoding::ChainEntry>> SideBranches(const Crypto::Hash256& _device, const HeldChain& _chain,
                                                            std::size_t _countMax) noexcept
{
  std::vector<std::vector<Encoding::ChainEntry>> branches;
  if (EntryCountOf(_chain) == _chain.line.size())
  {
    return branches;
  }
  // Every entry that is reached from the chain's beginning, by its link. The numbers ascend, so an entry is met after
  // the one it follows.
  std::map<Crypto::Hash256, const Encoding::ChainEntry*> reached;
  std::set<Crypto::Hash256> followed;
  for (const auto& [number, sameNumber] : _chain.entries)
  {
    for (const Encoding::ChainEntry& entry : sameNumber)
    {
      const auto before = reached.find(entry.previous);
      const bool isFirst = number == 1 && IsZero(entry.previous);
      if (isFirst || (before != reached.end() && before->second->number + 1 == number))
      {
        reached.emplace(LinkOf(_device, entry), &entry);
        followed.insert(entry.previous);
      }
    }
  }
  for (const auto& [link, last] : reached)
  {
    if (branches.size() == _countMax)
    {
      break;
    }
    if (followed.contains(link) || link == _chain.end.hash)
    {
      continue;
    }
    std::vector<Encoding::ChainEntry> branch;
    for (const Encoding::ChainEntry* entry = last; entry != nullptr;)
    {
      branch.push_back(*entry);
      const auto before = reached.find(entry->previous);
      entry = before == reached.end() ? nullptr : before->second;
    }
    std::ranges::reverse(branch);
    branches.push_back(std::move(branch));
  }
  return branches;
}

std::map<Crypto::Hash256, std::vector<Sync::NumberSpan>> SpansWithoutContent(const StoreIndex& _index) noexcept
{
  std::map<Crypto::Hash256, std::set<std::uint64_t>> numbers;
  for (const auto& [version, noted] : _index.VersionNotes())
  {
    const HeldChange* change =
      noted.content == VersionContent::WithoutContent && _index.LacksContent(version) ? _index.FindChange(version) : nullptr;
    if (change != nullptr && change->number != 0)
    {
      numbers[change->device].insert(change->number);
    }
  }
  std::map<Crypto::Hash256, std::vector<Sync::NumberSpan>> spans;
  for (const auto& [device, ofChain] : numbers)
  {
    std::vector<Sync::NumberSpan>& chain = spans[device];
    for (const std::uint64_t number : ofChain)
    {
      if (!chain.empty() && chain.back().last + 1 == number)
      {
        chain.back().last = number;
      }
      else
      {
        chain.push_back({.first = number, .last = number});
      }
    }
    while (chain.size() > Sync::CONTENT_SPANS_MAX)
    {
      // The two with the least between them. That costs a cache device some room and nobody any content.
      std::size_t nearest = 1;
      for (std::size_t place = 2; place != chain.size(); ++place)
      {
        if (chain[place].first - chain[place - 1].last < chain[nearest].first - chain[nearest - 1].last)
        {
          nearest = place;
        }
      }
      chain[nearest - 1].last = chain[nearest].last;
      chain.erase(chain.begin() + static_cast<std::ptrdiff_t>(nearest));
    }
  }
  return spans;
}

std::vector<Sync::ChainStatement> StateChains(const StoreIndex& _index, const std::map<Crypto::Hash256, Encoding::ItemLink>& _examined,
                                              const SharedObjects& _shared) noexcept
{
  std::vector<Sync::ChainStatement> statements;
  std::map<Crypto::Hash256, std::vector<Sync::NumberSpan>> withoutContent = SpansWithoutContent(_index);
  for (const auto& [device, chain] : _index.Chains())
  {
    if (chain.line.empty())
    {
      continue; // nothing of it is reached from its beginning yet
    }
    if (statements.size() == Sync::STATED_CHAINS_MAX)
    {
      break; // the rest is offered whole, and what is held of it is passed over
    }
    const auto examined = _examined.find(device);
    Sync::ChainStatement statement{.device = device,
                                   .from = examined == _examined.end() ? Encoding::ItemLink{} : examined->second,
                                   .line = PlacesOn(_index, device, chain.line, _shared),
                                   .tips = {},
                                   .withoutContent = std::move(withoutContent[device])};
    for (const std::vector<Encoding::ChainEntry>& branch : SideBranches(device, chain, Sync::STATED_TIPS_MAX))
    {
      const std::vector<Sync::RecordDigest> digests = ItemDigests(_index, branch, _shared);
      statement.tips.push_back({.number = branch.size(), .link = LinkAt(device, branch, branch.size() - 1).hash, .items = digests.back()});
    }
    std::ranges::sort(statement.tips, {}, &Sync::StatedPlace::link);
    statements.push_back(std::move(statement));
  }
  return statements;
}

std::uint64_t AgreedNumber(const Crypto::Hash256& _device, ChainPath _path, std::span<const Sync::RecordDigest> _digests,
                           std::span<const Sync::StatedPlace> _places) noexcept
{
  std::uint64_t agreed = 0;
  for (const Sync::StatedPlace& stated : _places)
  {
    if (stated.number <= agreed || stated.number > _path.size())
    {
      continue;
    }
    const auto place = static_cast<std::size_t>(stated.number - 1);
    if (LinkAt(_device, _path, place).hash == stated.link && _digests[place] == stated.items)
    {
      agreed = stated.number;
    }
  }
  return agreed;
}

} // namespace Neuron::ObjectStoreCore
