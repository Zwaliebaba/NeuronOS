// Merge/Set.cpp
#include "pch.h"
#include "Merge/Set.h"

#include <algorithm>
#include <set>

namespace Neuron::Merge
{

namespace
{
/// The adds that a remove that counts names.
[[nodiscard]] std::set<OperationId> RemovedAdds(const std::map<OperationId, std::vector<OperationId>>& _removes,
                                                const HeldChanges& _held) noexcept
{
  std::set<OperationId> removed;
  for (const auto& [id, names] : _removes)
  {
    if (_held.Counts(id))
    {
      removed.insert(names.begin(), names.end());
    }
  }
  return removed;
}
} // namespace

ApplyResult Set::Apply(const SetAdd& _operation) noexcept
{
  if (_operation.id.height == 0 || _operation.element.size() > VALUE_BYTES_MAX)
  {
    return ApplyResult::Refused;
  }
  if (m_removes.contains(_operation.id))
  {
    return ApplyResult::Mismatch;
  }
  const auto [position, inserted] = m_adds.try_emplace(_operation.id, _operation.element);
  if (inserted)
  {
    return ApplyResult::Applied;
  }
  return position->second == _operation.element ? ApplyResult::AlreadyApplied : ApplyResult::Mismatch;
}

ApplyResult Set::Apply(const SetRemove& _operation) noexcept
{
  if (_operation.id.height == 0 || !MayNameAll(_operation.id, _operation.removes))
  {
    return ApplyResult::Refused;
  }
  if (m_adds.contains(_operation.id))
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

std::vector<ValueView> Set::Elements(const HeldChanges& _held) const noexcept
{
  const std::set<OperationId> removed = RemovedAdds(m_removes, _held);
  std::vector<ValueView> elements;
  for (const auto& [id, element] : m_adds)
  {
    if (_held.Counts(id) && !removed.contains(id))
    {
      elements.emplace_back(element);
    }
  }
  // By bytes, and then each once. Two elements that compare equal are the same bytes, so it does not matter which of
  // them the sort puts first.
  const auto isBefore = [](ValueView _left, ValueView _right) { return std::ranges::lexicographical_compare(_left, _right); };
  const auto isSame = [](ValueView _left, ValueView _right) { return std::ranges::equal(_left, _right); };
  std::sort(elements.begin(), elements.end(), isBefore);
  elements.erase(std::unique(elements.begin(), elements.end(), isSame), elements.end());
  return elements;
}

bool Set::Contains(ValueView _element, const HeldChanges& _held) const noexcept
{
  const std::set<OperationId> removed = RemovedAdds(m_removes, _held);
  for (const auto& [id, element] : m_adds)
  {
    if (_held.Counts(id) && !removed.contains(id) && std::ranges::equal(element, _element))
    {
      return true;
    }
  }
  return false;
}

std::vector<OperationId> Set::AddsOf(ValueView _element) const noexcept
{
  std::vector<OperationId> adds;
  for (const auto& [id, element] : m_adds)
  {
    if (std::ranges::equal(element, _element))
    {
      adds.push_back(id);
    }
  }
  return adds;
}

std::size_t Set::OperationCount() const noexcept
{
  return m_adds.size() + m_removes.size();
}

} // namespace Neuron::Merge
