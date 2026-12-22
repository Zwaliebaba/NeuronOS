// Runtime/HandleTable.cpp
#include "pch.h"
#include "Runtime/HandleTable.h"

#include <utility>

namespace Neuron::Runtime
{

HandleTable::HandleTable(std::uint32_t _receivedCountMax) noexcept
  : m_receivedCountMax(_receivedCountMax)
{
}

Handle* HandleTable::Find(std::uint64_t _number) noexcept
{
  const auto found = m_handles.find(_number);
  return found == m_handles.end() ? nullptr : &found->second;
}

bool HandleTable::WasHanded(std::uint64_t _number) const noexcept
{
  return _number != 0 && _number < m_nextNumber;
}

bool HandleTable::HasRoomFor(std::uint64_t _count) const noexcept
{
  return _count <= m_receivedCountMax - m_receivedCount;
}

std::uint64_t HandleTable::NextNumber() const noexcept
{
  return m_nextNumber;
}

void HandleTable::Add(Handle _handle) noexcept
{
  if (!_handle.isImport)
  {
    ++m_receivedCount;
  }
  m_handles.emplace_hint(m_handles.end(), m_nextNumber, std::move(_handle));
  ++m_nextNumber;
}

void HandleTable::Remove(std::uint64_t _number) noexcept
{
  const auto found = m_handles.find(_number);
  if (found == m_handles.end())
  {
    return;
  }
  if (!found->second.isImport)
  {
    --m_receivedCount;
  }
  m_handles.erase(found);
}

} // namespace Neuron::Runtime
