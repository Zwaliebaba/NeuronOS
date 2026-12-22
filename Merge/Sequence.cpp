// Merge/Sequence.cpp
#include "pch.h"
#include "Merge/Sequence.h"

namespace Neuron::Merge
{

ApplyResult Sequence::Apply(const SequenceInsert& _operation) noexcept
{
  if (_operation.id.height == 0 || _operation.element.size() > VALUE_BYTES_MAX)
  {
    return ApplyResult::Refused;
  }
  // Height 0 belongs to the start alone, and anything else must be behind this insertion. So no chain of "goes after"
  // comes back to where it began, and the walk in Elements ends.
  const bool isAfterStart = _operation.after == SEQUENCE_START;
  if (!isAfterStart && (_operation.after.height == 0 || !MayName(_operation.id, _operation.after)))
  {
    return ApplyResult::Refused;
  }
  if (m_removes.contains(_operation.id))
  {
    return ApplyResult::Mismatch;
  }
  const auto position = m_insertions.find(_operation.id);
  if (position != m_insertions.end())
  {
    const bool isSame = position->second.after == _operation.after && position->second.element == _operation.element;
    return isSame ? ApplyResult::AlreadyApplied : ApplyResult::Mismatch;
  }
  m_insertions.emplace(_operation.id, Insertion{_operation.after, _operation.element});
  m_followers[_operation.after].insert(_operation.id);
  return ApplyResult::Applied;
}

ApplyResult Sequence::Apply(const SequenceRemove& _operation) noexcept
{
  if (_operation.id.height == 0 || !MayNameAll(_operation.id, _operation.removes))
  {
    return ApplyResult::Refused;
  }
  if (m_insertions.contains(_operation.id))
  {
    return ApplyResult::Mismatch;
  }
  const auto [position, inserted] = m_removes.try_emplace(_operation.id, _operation.removes);
  if (inserted)
  {
    return ApplyResult::Applied;
  }
  return position->second == _operation.removes ? ApplyResult::AlreadyApplied : ApplyResult::Mismatch;
}

std::vector<SequenceElement> Sequence::Elements(const HeldChanges& _held) const noexcept
{
  std::set<OperationId> removed;
  for (const auto& [id, names] : m_removes)
  {
    if (_held.Counts(id))
    {
      removed.insert(names.begin(), names.end());
    }
  }

  // The tree is read with a list of what is still to visit and not by a function that calls itself: text typed
  // forwards is a chain as deep as it is long. What goes after one element is put on the list least id first, so
  // that the greatest is taken off first, and everything below it is visited before the next.
  std::vector<SequenceElement> elements;
  std::vector<OperationId> toVisit;
  const auto addFollowersOf = [&](const OperationId& _id)
  {
    const auto followers = m_followers.find(_id);
    if (followers != m_followers.end())
    {
      toVisit.insert(toVisit.end(), followers->second.rbegin(), followers->second.rend());
    }
  };
  addFollowersOf(SEQUENCE_START);
  while (!toVisit.empty())
  {
    const OperationId id = toVisit.back();
    toVisit.pop_back();
    const auto insertion = m_insertions.find(id);
    if (insertion == m_insertions.end())
    {
      continue;
    }
    if (_held.Counts(id) && !removed.contains(id))
    {
      elements.push_back(SequenceElement{id, ValueView(insertion->second.element)});
    }
    addFollowersOf(id);
  }
  return elements;
}

std::size_t Sequence::OperationCount() const noexcept
{
  return m_insertions.size() + m_removes.size();
}

} // namespace Neuron::Merge
