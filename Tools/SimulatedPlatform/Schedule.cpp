// Tools/SimulatedPlatform/Schedule.cpp
#include "pch.h"

#include "Tools/SimulatedPlatform/Schedule.h"

#include <algorithm>
#include <iterator>

namespace Neuron::SimulatedPlatform
{

Schedule::Schedule(Choices& _choices) noexcept
  : m_choices(_choices)
{
}

std::uint64_t Schedule::NowNanoseconds() const noexcept
{
  return m_nowNanoseconds;
}

Choices& Schedule::Decisions() const noexcept
{
  return m_choices;
}

std::uint64_t Schedule::Later(const DelayRange& _delay, std::uint64_t _afterNanoseconds) noexcept
{
  const std::uint64_t time = m_nowNanoseconds + m_choices.Between(_delay.leastNanoseconds, _delay.mostNanoseconds);
  return std::max(time, _afterNanoseconds + 1);
}

Schedule::Ticket Schedule::At(std::uint64_t _timeNanoseconds, Action _action) noexcept
{
  const Ticket ticket{std::max(_timeNanoseconds, m_nowNanoseconds), ++m_lastNumber};
  m_actions.emplace(ticket, std::move(_action));
  return ticket;
}

void Schedule::Cancel(const Ticket& _ticket) noexcept
{
  m_actions.erase(_ticket);
}

std::uint64_t Schedule::NextNanoseconds() const noexcept
{
  return m_actions.empty() ? NEVER : m_actions.begin()->first.first;
}

std::size_t Schedule::CountAt(std::uint64_t _timeNanoseconds) const noexcept
{
  const auto first = m_actions.lower_bound({_timeNanoseconds, 0});
  const auto last = m_actions.upper_bound({_timeNanoseconds, UINT64_MAX});
  return static_cast<std::size_t>(std::distance(first, last));
}

void Schedule::AdvanceTo(std::uint64_t _timeNanoseconds) noexcept
{
  m_nowNanoseconds = std::max(m_nowNanoseconds, _timeNanoseconds);
}

void Schedule::Run(std::size_t _index) noexcept
{
  const auto chosen = std::next(m_actions.begin(), static_cast<std::ptrdiff_t>(_index));
  // Out of the schedule before it runs, because what it does may add to the schedule.
  const Action action = std::move(chosen->second);
  m_actions.erase(chosen);
  action();
}

} // namespace Neuron::SimulatedPlatform
