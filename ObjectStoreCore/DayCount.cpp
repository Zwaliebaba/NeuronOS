// ObjectStoreCore/DayCount.cpp
#include "pch.h"
#include "ObjectStoreCore/DayCount.h"

#include <algorithm>
#include <cstdint>

namespace Neuron::ObjectStoreCore
{
namespace
{

[[nodiscard]] std::uint64_t WallOf(std::int64_t _wallNanoseconds) noexcept
{
  return _wallNanoseconds < 0 ? 0 : static_cast<std::uint64_t>(_wallNanoseconds);
}

} // namespace

DayCount::DayCount(const DayCountRule& _rule, const std::optional<DayCountState>& _kept, std::uint64_t _steadyNanoseconds,
                   std::int64_t _wallNanoseconds) noexcept
  : m_rule(_rule),
    m_steadyNanoseconds(_steadyNanoseconds)
{
  m_rule.dayNanoseconds = std::clamp<std::uint64_t>(m_rule.dayNanoseconds, 1, DAY_NANOSECONDS);
  if (_kept)
  {
    m_state = *_kept;
    m_kept = *_kept;
    // A part that is no part: the record is not this build's, and nothing is made of it.
    m_state.partNanoseconds = std::min(m_state.partNanoseconds, m_rule.dayNanoseconds - 1);
  }
  else
  {
    // Nothing was counted before now, so nothing before now is time away.
    m_state.wallAtDayNanoseconds = WallOf(_wallNanoseconds);
  }
  m_state.wallHighestNanoseconds = std::max(m_state.wallHighestNanoseconds, WallOf(_wallNanoseconds));
}

void DayCount::Advance(std::uint64_t _steadyNanoseconds, std::int64_t _wallNanoseconds) noexcept
{
  const std::uint64_t wall = WallOf(_wallNanoseconds);
  // A steady clock does not go back. One that did counts nothing.
  std::uint64_t passed = _steadyNanoseconds > m_steadyNanoseconds ? _steadyNanoseconds - m_steadyNanoseconds : 0;
  m_steadyNanoseconds = _steadyNanoseconds;
  const bool isWallBehind = wall < m_state.wallHighestNanoseconds;
  m_state.wallHighestNanoseconds = std::max(m_state.wallHighestNanoseconds, wall);
  std::uint64_t counted = 0;
  while (passed >= m_rule.dayNanoseconds - m_state.partNanoseconds)
  {
    passed -= m_rule.dayNanoseconds - m_state.partNanoseconds;
    m_state.partNanoseconds = 0;
    ++counted;
  }
  if (counted != 0)
  {
    m_state.dayCount += counted;
    // The days that were counted have passed on the wall clock too, whatever it showed meanwhile. Time away is what it
    // shows beyond them, within the bound, and only from a clock that is not behind what it showed before.
    const std::uint64_t ran = counted > (UINT64_MAX - m_state.wallAtDayNanoseconds) / m_rule.dayNanoseconds
                                ? UINT64_MAX
                                : m_state.wallAtDayNanoseconds + (counted * m_rule.dayNanoseconds);
    // Only a start can have time away before it: the steady clock saw all the time since, sleep included. So a wall clock
    // that is pushed ahead while the process runs credits nothing.
    if (m_isAwayOpen && !isWallBehind && wall > ran)
    {
      m_state.dayCount += std::min((wall - ran) / m_rule.dayNanoseconds, m_rule.awayDaysMax);
    }
    m_isAwayOpen = false;
    m_state.wallAtDayNanoseconds = std::max(ran, wall);
  }
  m_state.partNanoseconds += passed;
}

std::uint64_t DayCount::Days() const noexcept
{
  return m_state.dayCount;
}

std::uint64_t DayCount::NextDueNanoseconds() const noexcept
{
  // A kept part that is above the present one is of the day before: then the day was counted, and the state is due.
  const std::uint64_t dueAtPart = std::min(m_rule.dayNanoseconds, m_kept.partNanoseconds + m_rule.keepEveryNanoseconds);
  const std::uint64_t left =
    m_state.dayCount != m_kept.dayCount || m_state.partNanoseconds >= dueAtPart ? 0 : dueAtPart - m_state.partNanoseconds;
  return left > UINT64_MAX - m_steadyNanoseconds ? UINT64_MAX : m_steadyNanoseconds + left;
}

std::optional<DayCountState> DayCount::StateToKeep() const noexcept
{
  // A store that never ran for the rule's time keeps nothing: what it loses is less than that, and no time away.
  const bool isDue = m_state.dayCount != m_kept.dayCount || m_state.partNanoseconds >= m_kept.partNanoseconds + m_rule.keepEveryNanoseconds;
  return isDue ? std::optional<DayCountState>(m_state) : std::nullopt;
}

void DayCount::OnKept(const DayCountState& _state) noexcept
{
  m_kept = _state;
}

} // namespace Neuron::ObjectStoreCore
