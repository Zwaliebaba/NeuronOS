// Merge/WriteHistory.h
//
// The writes to one place, each naming the writes it replaces (ADR-048, "Register"). A register is one of these, and so
// is each key of a map. A write's past is every write it names and every write those name, and so on. What is shown
// is each write that counts and is in the past of no write that counts: a write replaces everything in its past, held
// or not, and a held write is not shown and replaces nothing.
#pragma once

#include "Merge/ApplyResult.h"
#include "Merge/HeldChanges.h"
#include "Merge/OperationId.h"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <map>
#include <set>
#include <span>
#include <vector>

namespace Neuron::Merge
{

/// `Content` is what one write carries. It is copied in, and `IsSame` says whether two are the same content: a call
/// that must not throw.
template <typename Content, typename IsSame = std::equal_to<>> class WriteHistory
{
public:
  /// `Applied`, `AlreadyApplied`, `Mismatch` or `Refused`. The caller has checked the content's own ceilings.
  [[nodiscard]] ApplyResult Apply(const OperationId& _id, const Content& _content, std::span<const OperationId> _replaces) noexcept
  {
    if (_id.height == 0 || !MayNameAll(_id, _replaces))
    {
      return ApplyResult::Refused;
    }
    const auto position = m_writes.find(_id);
    if (position != m_writes.end())
    {
      const bool isSame = IsSame{}(position->second.content, _content) && std::ranges::equal(position->second.replaces, _replaces);
      return isSame ? ApplyResult::AlreadyApplied : ApplyResult::Mismatch;
    }
    m_writes.emplace(_id, Write{_content, std::vector<OperationId>(_replaces.begin(), _replaces.end())});
    return ApplyResult::Applied;
  }

  /// The ids of the writes that are shown, in ascending order.
  [[nodiscard]] std::vector<OperationId> Shown(const HeldChanges& _held) const noexcept
  {
    // Everything in the past of a write that counts. A name is followed through every write that is here, held or
    // not, and each id is looked at once. A named write that is not here yet ends the walk on that side.
    std::set<OperationId> replaced;
    std::vector<OperationId> toVisit;
    for (const auto& [id, write] : m_writes)
    {
      if (_held.Counts(id))
      {
        toVisit.insert(toVisit.end(), write.replaces.begin(), write.replaces.end());
      }
    }
    while (!toVisit.empty())
    {
      const OperationId id = toVisit.back();
      toVisit.pop_back();
      if (!replaced.insert(id).second)
      {
        continue;
      }
      const auto position = m_writes.find(id);
      if (position != m_writes.end())
      {
        toVisit.insert(toVisit.end(), position->second.replaces.begin(), position->second.replaces.end());
      }
    }

    std::vector<OperationId> shown;
    for (const auto& [id, write] : m_writes)
    {
      if (_held.Counts(id) && !replaced.contains(id))
      {
        shown.push_back(id);
      }
    }
    return shown;
  }

  /// The ids a new write names: every write here that no write here names, held or not, in ascending order.
  [[nodiscard]] std::vector<OperationId> Unreplaced() const noexcept
  {
    std::set<OperationId> named;
    for (const auto& [id, write] : m_writes)
    {
      named.insert(write.replaces.begin(), write.replaces.end());
    }
    std::vector<OperationId> unreplaced;
    for (const auto& [id, write] : m_writes)
    {
      if (!named.contains(id))
      {
        unreplaced.push_back(id);
      }
    }
    return unreplaced;
  }

  /// What the write `_id` carries, or null when it is not here.
  [[nodiscard]] const Content* Find(const OperationId& _id) const noexcept
  {
    const auto position = m_writes.find(_id);
    return position == m_writes.end() ? nullptr : &position->second.content;
  }

  [[nodiscard]] std::size_t Count() const noexcept
  {
    return m_writes.size();
  }

private:
  struct Write
  {
    Content content;
    std::vector<OperationId> replaces;
  };

  std::map<OperationId, Write> m_writes;
};

} // namespace Neuron::Merge
