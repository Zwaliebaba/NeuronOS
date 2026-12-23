// WorkspaceCore/MergeDocument.cpp
#include "pch.h"
#include "WorkspaceCore/MergeDocument.h"

#include "Encoding/Change.h"
#include "Merge/Content.h"

#include <algorithm>
#include <utility>

namespace Neuron::WorkspaceCore
{
namespace
{

/// Stands in for the hash of the change being written. No change is named by it: a hash of all ones is one nobody finds.
[[nodiscard]] constexpr Crypto::Hash256 StandIn() noexcept
{
  Crypto::Hash256 name{};
  name.fill(0xFF);
  return name;
}

} // namespace

void Edit::Put(Merge::Value _key, Merge::Value _value) noexcept
{
  m_changes.insert_or_assign(std::move(_key), std::optional<Merge::Value>(std::move(_value)));
}

void Edit::Remove(Merge::Value _key) noexcept
{
  m_changes.insert_or_assign(std::move(_key), std::nullopt);
}

bool Edit::IsEmpty() const noexcept
{
  return m_changes.empty();
}

MergeDocument::MergeDocument(const Crypto::Hash256& _object) noexcept
  : m_object(_object)
{
  m_heights.emplace(_object, 1);
  m_heads.insert(_object);
}

TakeResult MergeDocument::Take(const Version& _version) noexcept
{
  if (m_heights.contains(_version.change))
  {
    return TakeResult::AlreadyTaken;
  }
  if (m_waiting.contains(_version.change))
  {
    return TakeResult::Waiting;
  }
  if (_version.follows.empty())
  {
    return TakeResult::Refused;
  }
  const std::optional<Crypto::Hash256> missing = TryToTake(_version);
  if (!missing)
  {
    TakeWhatWaitedFor(_version.change);
    return m_unreadable.contains(_version.change) ? TakeResult::Unreadable : TakeResult::Taken;
  }
  if (m_waiting.size() >= WAITING_VERSIONS_MAX || _version.content.size() > WAITING_BYTES_MAX - m_waitingBytes)
  {
    return TakeResult::Full;
  }
  m_waitingBytes += _version.content.size();
  m_waiting.emplace(_version.change, WaitingVersion{.follows = {_version.follows.begin(), _version.follows.end()},
                                                    .content = {_version.content.begin(), _version.content.end()}});
  m_waitsFor.emplace(*missing, _version.change);
  return TakeResult::Waiting;
}

std::optional<Crypto::Hash256> MergeDocument::TryToTake(const Version& _version) noexcept
{
  std::uint64_t height = 0;
  for (const Crypto::Hash256& followed : _version.follows)
  {
    const auto position = m_heights.find(followed);
    if (position == m_heights.end())
    {
      return followed;
    }
    height = std::max(height, position->second);
  }
  ++height;

  std::vector<Merge::MapOperation> operations;
  const bool reads = Merge::ReadContent(_version.content, _version.change, height, operations) == Merge::ContentFault::None;
  if (reads)
  {
    const std::vector<Merge::ChangeId> named = Merge::ChangesWithoutHeight(operations);
    const auto missing = std::ranges::find_if(named, [this](const Merge::ChangeId& _change) { return !m_heights.contains(_change); });
    if (missing != named.end())
    {
      return *missing;
    }
    (void)Merge::SetHeights(operations, m_heights);
    for (const Merge::MapOperation& operation : operations)
    {
      // What the map refuses it refuses on every device, so there is nothing to tell anyone.
      (void)m_map.Apply(operation);
    }
  }
  else
  {
    m_unreadable.insert(_version.change);
  }

  m_heights.emplace(_version.change, height);
  for (const Crypto::Hash256& followed : _version.follows)
  {
    m_heads.erase(followed);
  }
  m_heads.insert(_version.change);
  return std::nullopt;
}

void MergeDocument::TakeWhatWaitedFor(const Crypto::Hash256& _change) noexcept
{
  std::vector<Crypto::Hash256> arrived{_change};
  while (!arrived.empty())
  {
    const Crypto::Hash256 here = arrived.back();
    arrived.pop_back();
    std::vector<Crypto::Hash256> toTry;
    const auto [first, last] = m_waitsFor.equal_range(here);
    for (auto position = first; position != last; ++position)
    {
      toTry.push_back(position->second);
    }
    m_waitsFor.erase(first, last);
    for (const Crypto::Hash256& change : toTry)
    {
      const auto position = m_waiting.find(change);
      if (position == m_waiting.end())
      {
        continue;
      }
      const WaitingVersion& waiting = position->second;
      const auto missing = TryToTake({.change = change, .follows = waiting.follows, .content = waiting.content});
      if (missing)
      {
        m_waitsFor.emplace(*missing, change);
        continue;
      }
      m_waitingBytes -= waiting.content.size();
      m_waiting.erase(position);
      arrived.push_back(change);
    }
  }
}

std::expected<WrittenEdit, EditFault> MergeDocument::Write(const Edit& _edit) const noexcept
{
  if (_edit.m_changes.empty())
  {
    return std::unexpected(EditFault::Empty);
  }
  WrittenEdit written;
  std::uint64_t height = 0;
  for (const Crypto::Hash256& head : m_heads)
  {
    if (written.follows.size() == Encoding::FOLLOWED_CHANGES_MAX)
    {
      break; // the rest are for the next version to follow (Encoding/Change.h)
    }
    written.follows.push_back(head);
    height = std::max(height, m_heights.find(head)->second);
  }
  ++height;

  std::vector<Merge::MapOperation> operations;
  for (const auto& [key, value] : _edit.m_changes)
  {
    if (key.size() > Merge::VALUE_BYTES_MAX || (value && value->size() > Merge::VALUE_BYTES_MAX))
    {
      return std::unexpected(EditFault::TooLarge);
    }
    Merge::MapPut put{.id = {.height = height, .change = StandIn(), .index = static_cast<std::uint32_t>(operations.size())},
                      .key = key,
                      .content = value ? Merge::MapContent(*value) : Merge::MapContent(),
                      .replaces = m_map.Unreplaced(Merge::MAP_ROOT, key)};
    // Where not every head could be followed, a write among the rest can be as high as this one, which then may not name
    // it. It stays shown beside this one until a later edit replaces both.
    std::erase_if(put.replaces, [height](const Merge::OperationId& _id) { return _id.height >= height; });
    if (put.replaces.size() > Merge::NAMED_OPERATIONS_MAX)
    {
      put.replaces.resize(Merge::NAMED_OPERATIONS_MAX);
    }
    operations.push_back({.object = Merge::MAP_ROOT, .body = std::move(put)});
  }
  if (Merge::WriteContent(operations, written.content) != Merge::ContentFault::None)
  {
    return std::unexpected(EditFault::TooLarge);
  }
  return written;
}

void MergeDocument::Hold(const Crypto::Hash256& _change) noexcept
{
  m_held.Hold(_change);
}

void MergeDocument::Accept(const Crypto::Hash256& _change) noexcept
{
  m_held.Accept(_change);
}

std::vector<Merge::ValueView> MergeDocument::ValuesAt(Merge::ValueView _key) const noexcept
{
  std::vector<Merge::ValueView> values;
  for (const Merge::MapEntry& entry : m_map.Entries(Merge::MAP_ROOT, _key, m_held))
  {
    if (!entry.kind) // a nested object under a flat key is nothing this library knows
    {
      values.push_back(entry.value);
    }
  }
  return values;
}

std::vector<Merge::ValueView> MergeDocument::KeysFrom(std::uint8_t _first) const noexcept
{
  std::vector<Merge::ValueView> keys = m_map.Keys(Merge::MAP_ROOT, m_held);
  std::erase_if(keys, [_first](Merge::ValueView _key) { return _key.empty() || _key.front() != _first; });
  return keys;
}

std::vector<Crypto::Hash256> MergeDocument::Heads() const noexcept
{
  return {m_heads.begin(), m_heads.end()};
}

} // namespace Neuron::WorkspaceCore
