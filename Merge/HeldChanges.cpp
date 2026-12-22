// Merge/HeldChanges.cpp
#include "pch.h"
#include "Merge/HeldChanges.h"

namespace Neuron::Merge
{

void HeldChanges::Hold(const ChangeId& _change) noexcept
{
  m_changes.insert(_change);
}

void HeldChanges::Accept(const ChangeId& _change) noexcept
{
  m_changes.erase(_change);
}

bool HeldChanges::Holds(const ChangeId& _change) const noexcept
{
  return m_changes.contains(_change);
}

bool HeldChanges::Counts(const OperationId& _operation) const noexcept
{
  return !m_changes.contains(_operation.change);
}

std::size_t HeldChanges::Count() const noexcept
{
  return m_changes.size();
}

} // namespace Neuron::Merge
