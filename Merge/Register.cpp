// Merge/Register.cpp
#include "pch.h"
#include "Merge/Register.h"

namespace Neuron::Merge
{

ApplyResult Register::Apply(const RegisterWrite& _operation) noexcept
{
  if (_operation.value.size() > VALUE_BYTES_MAX)
  {
    return ApplyResult::Refused;
  }
  return m_writes.Apply(_operation.id, _operation.value, _operation.replaces);
}

std::vector<RegisterValue> Register::Values(const HeldChanges& _held) const noexcept
{
  std::vector<RegisterValue> values;
  for (const OperationId& id : m_writes.Shown(_held))
  {
    if (const Value* value = m_writes.Find(id))
    {
      values.push_back(RegisterValue{id, ValueView(*value)});
    }
  }
  return values;
}

std::vector<OperationId> Register::Unreplaced() const noexcept
{
  return m_writes.Unreplaced();
}

std::size_t Register::OperationCount() const noexcept
{
  return m_writes.Count();
}

} // namespace Neuron::Merge
