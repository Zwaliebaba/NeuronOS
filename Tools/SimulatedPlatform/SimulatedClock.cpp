// Tools/SimulatedPlatform/SimulatedClock.cpp
#include "pch.h"

#include "Tools/SimulatedPlatform/SimulatedClock.h"

#include "Tools/SimulatedPlatform/Schedule.h"

#include <algorithm>

namespace Neuron::SimulatedPlatform
{

namespace
{

// Some 146 years, beyond which a time is out of a simulation's reach and no sum below can overflow.
constexpr std::uint64_t HORIZON_NANOSECONDS = std::uint64_t{1} << 62u;

} // namespace

SimulatedClock::SimulatedClock(std::int64_t _wallClockNanoseconds) noexcept
  : m_wallClockStartNanoseconds(_wallClockNanoseconds)
{
}

std::uint64_t SimulatedClock::CountedNanoseconds(std::uint64_t _trueNanoseconds) const noexcept
{
  const std::uint64_t elapsed = std::max(_trueNanoseconds, m_sinceTrueNanoseconds) - m_sinceTrueNanoseconds;
  // Whole millions first, so that nothing overflows and nothing is lost but the last fraction of a nanosecond.
  return m_sinceCountedNanoseconds + (elapsed / RATE_PARTS * m_rate) + (elapsed % RATE_PARTS * m_rate / RATE_PARTS);
}

std::uint64_t SimulatedClock::TrueNanoseconds(std::uint64_t _countedNanoseconds) const noexcept
{
  if (_countedNanoseconds <= m_sinceCountedNanoseconds)
    return m_sinceTrueNanoseconds;
  const std::uint64_t counted = _countedNanoseconds - m_sinceCountedNanoseconds;
  if (counted > HORIZON_NANOSECONDS)
    return NEVER;
  // The inverse of the above, rounded up: a deadline is never reported before it has passed.
  return m_sinceTrueNanoseconds + (counted / m_rate * RATE_PARTS) + (((counted % m_rate * RATE_PARTS) + m_rate - 1) / m_rate);
}

std::int64_t SimulatedClock::WallClockNanoseconds(std::uint64_t _trueNanoseconds) const noexcept
{
  return m_wallClockStartNanoseconds + static_cast<std::int64_t>(CountedNanoseconds(_trueNanoseconds));
}

void SimulatedClock::SetRateError(std::uint64_t _nowTrueNanoseconds, std::int32_t _perMillion) noexcept
{
  m_sinceCountedNanoseconds = CountedNanoseconds(_nowTrueNanoseconds);
  m_sinceTrueNanoseconds = _nowTrueNanoseconds;
  const std::int32_t error = std::clamp(_perMillion, -RATE_ERROR_PER_MILLION_MAX, RATE_ERROR_PER_MILLION_MAX);
  m_rate = static_cast<std::uint64_t>(static_cast<std::int64_t>(RATE_PARTS) + error);
}

void SimulatedClock::SetWallClock(std::uint64_t _nowTrueNanoseconds, std::int64_t _wallClockNanoseconds) noexcept
{
  m_wallClockStartNanoseconds = _wallClockNanoseconds - static_cast<std::int64_t>(CountedNanoseconds(_nowTrueNanoseconds));
}

} // namespace Neuron::SimulatedPlatform
