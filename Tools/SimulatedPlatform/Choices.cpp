// Tools/SimulatedPlatform/Choices.cpp
#include "pch.h"

#include "Tools/SimulatedPlatform/Choices.h"

#include <algorithm>
#include <limits>

namespace Neuron::SimulatedPlatform
{

SeededNumbers::SeededNumbers(std::uint64_t _seed) noexcept
  : m_state(_seed)
{
}

std::uint64_t SeededNumbers::Next() noexcept
{
  // SplitMix64: Steele, Lea and Flood, "Fast Splittable Pseudorandom Number Generators", 2014.
  m_state += 0x9E37'79B9'7F4A'7C15u;
  std::uint64_t mixed = m_state;
  mixed = (mixed ^ (mixed >> 30u)) * 0xBF58'476D'1CE4'E5B9u;
  mixed = (mixed ^ (mixed >> 27u)) * 0x94D0'49BB'1331'11EBu;
  return mixed ^ (mixed >> 31u);
}

Choices::~Choices() = default;

SeededChoices::SeededChoices(std::uint64_t _seed) noexcept
  : m_seed(_seed),
    m_numbers(_seed)
{
}

std::uint64_t SeededChoices::Pick(std::uint64_t _count) noexcept
{
  // The remainder favors small answers by at most _count in 2^64, which no test can see.
  return _count <= 1 ? 0 : m_numbers.Next() % _count;
}

bool SeededChoices::Happens(std::uint32_t _perMillion) noexcept
{
  if (_perMillion == 0 || _perMillion >= CERTAIN_PER_MILLION)
    return _perMillion != 0;
  return m_numbers.Next() % CERTAIN_PER_MILLION < _perMillion;
}

std::uint64_t SeededChoices::Between(std::uint64_t _first, std::uint64_t _last) noexcept
{
  if (_last <= _first)
    return _first;
  const std::uint64_t span = _last - _first;
  return span == std::numeric_limits<std::uint64_t>::max() ? m_numbers.Next() : _first + (m_numbers.Next() % (span + 1));
}

std::uint64_t SeededChoices::Seed() const noexcept
{
  return m_seed;
}

ExploredChoices::ExploredChoices(std::size_t _decisionCountMax) noexcept
  : m_decisionCountMax(_decisionCountMax)
{
}

std::uint64_t ExploredChoices::Pick(std::uint64_t _count) noexcept
{
  if (_count <= 1)
    return 0;
  if (m_next < m_decisions.size())
  {
    const Decision& decision = m_decisions[m_next++];
    m_diverged = m_diverged || decision.count != _count;
    return std::min(decision.answer, _count - 1);
  }
  if (m_decisions.size() >= m_decisionCountMax)
  {
    m_truncated = true;
    return 0;
  }
  m_decisions.push_back({0, _count});
  ++m_next;
  return 0;
}

bool ExploredChoices::Happens(std::uint32_t _perMillion) noexcept
{
  if (_perMillion == 0 || _perMillion >= CERTAIN_PER_MILLION)
    return _perMillion != 0;
  return Pick(2) != 0;
}

std::uint64_t ExploredChoices::Between(std::uint64_t _first, std::uint64_t _last) noexcept
{
  if (_last <= _first)
    return _first;
  return Pick(2) == 0 ? _first : _last;
}

std::uint64_t ExploredChoices::Seed() const noexcept
{
  return 0;
}

bool ExploredChoices::NextRun() noexcept
{
  // A run that ended before it repeated every decision was not the run it was meant to be.
  m_diverged = m_diverged || m_next < m_decisions.size();
  m_next = 0;
  while (!m_decisions.empty() && m_decisions.back().answer + 1 >= m_decisions.back().count)
    m_decisions.pop_back();
  if (m_decisions.empty())
    return false;
  ++m_decisions.back().answer;
  ++m_runCount;
  return true;
}

std::uint64_t ExploredChoices::RunCount() const noexcept
{
  return m_runCount;
}

bool ExploredChoices::Truncated() const noexcept
{
  return m_truncated;
}

bool ExploredChoices::Diverged() const noexcept
{
  return m_diverged;
}

} // namespace Neuron::SimulatedPlatform
