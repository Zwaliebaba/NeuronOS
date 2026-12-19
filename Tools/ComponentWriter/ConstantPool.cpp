// Tools/ComponentWriter/ConstantPool.cpp
#include "pch.h"
#include "Tools/ComponentWriter/ConstantPool.h"

#include <algorithm>
#include <limits>

namespace Neuron::ComponentWriter
{

ConstantPool::ConstantPool(std::size_t _entryCountMax) noexcept
  // `constw` names an entry in 32 bits.
  : m_entryCountMax(std::min<std::size_t>(_entryCountMax, std::numeric_limits<std::uint32_t>::max()))
{
}

bool ConstantPool::Add(std::uint64_t _value) noexcept
{
  if (m_entries.size() >= m_entryCountMax)
  {
    return false;
  }
  // The first entry that holds a number is the one a later IndexOf finds.
  (void)m_firstIndex.emplace(_value, static_cast<std::uint32_t>(m_entries.size()));
  m_entries.push_back(_value);
  return true;
}

bool ConstantPool::IndexOf(std::uint64_t _value, std::uint32_t& _outIndex) noexcept
{
  const auto found = m_firstIndex.find(_value);
  if (found != m_firstIndex.end())
  {
    _outIndex = found->second;
    return true;
  }
  if (m_entries.size() >= m_entryCountMax)
  {
    return false;
  }
  _outIndex = static_cast<std::uint32_t>(m_entries.size());
  (void)m_firstIndex.emplace(_value, _outIndex);
  m_entries.push_back(_value);
  return true;
}

std::span<const std::uint64_t> ConstantPool::Entries() const noexcept
{
  return m_entries;
}

} // namespace Neuron::ComponentWriter
