// BrokerCore/TrustedClock.cpp
#include "pch.h"
#include "BrokerCore/TrustedClock.h"
#include "Rules/Freshness.h"

#include <algorithm>
#include <limits>

namespace Neuron::BrokerCore
{

TrustedClock::TrustedClock(const Platform::Port& _port, const std::optional<Encoding::TimeFloor>& _kept) noexcept
  : m_port(_port),
    m_floor(_kept.value_or(Encoding::TimeFloor{})),
    m_kept(m_floor)
{
}

std::uint64_t TrustedClock::OwnClockNanoseconds() const noexcept
{
  return static_cast<std::uint64_t>(std::max<std::int64_t>(m_port.WallClockNanoseconds(), 0));
}

std::uint64_t TrustedClock::NowNanoseconds() const noexcept
{
  return std::max(m_floor.timeNanoseconds, OwnClockNanoseconds());
}

bool TrustedClock::HasPassed(std::uint64_t _expiryNanoseconds) const noexcept
{
  return Rules::IsExpired(_expiryNanoseconds / NANOSECONDS_PER_SECOND, NowNanoseconds() / NANOSECONDS_PER_SECOND);
}

bool TrustedClock::IsTooFarAhead(std::uint64_t _signedNanoseconds) const noexcept
{
  const std::uint64_t ownSeconds = OwnClockNanoseconds() / NANOSECONDS_PER_SECOND;
  return !Rules::FloorAfterSignedTime(0, _signedNanoseconds / NANOSECONDS_PER_SECOND, ownSeconds,
                                      FRESHNESS_NANOSECONDS / NANOSECONDS_PER_SECOND)
            .isAccepted;
}

bool TrustedClock::TakeSignedTime(std::uint64_t _signedNanoseconds) noexcept
{
  if (IsTooFarAhead(_signedNanoseconds))
  {
    return false;
  }
  m_floor.timeNanoseconds = std::max(m_floor.timeNanoseconds, _signedNanoseconds);
  return true;
}

void TrustedClock::TakeLowering(const Rules::JudgedLog& _log) noexcept
{
  const std::uint64_t loweredSeconds = Rules::LoweredTimeFloor(_log);
  if (loweredSeconds > std::numeric_limits<std::uint64_t>::max() / NANOSECONDS_PER_SECOND)
  {
    return; // no root key has
  }
  const std::uint64_t loweredNanoseconds = loweredSeconds * NANOSECONDS_PER_SECOND;
  if (loweredNanoseconds == m_floor.loweredToNanoseconds)
  {
    return;
  }
  m_floor.timeNanoseconds = std::min(m_floor.timeNanoseconds, loweredNanoseconds);
  m_floor.loweredToNanoseconds = loweredNanoseconds;
}

std::optional<Encoding::TimeFloor> TrustedClock::FloorToKeep() const noexcept
{
  const Encoding::TimeFloor floor{.timeNanoseconds = NowNanoseconds(), .loweredToNanoseconds = m_floor.loweredToNanoseconds};
  const bool hasMoved =
    floor.timeNanoseconds >= m_kept.timeNanoseconds + FLOOR_STEP_NANOSECONDS || floor.loweredToNanoseconds != m_kept.loweredToNanoseconds;
  return hasMoved && floor.timeNanoseconds != 0 ? std::optional(floor) : std::nullopt;
}

void TrustedClock::OnKept(const Encoding::TimeFloor& _floor) noexcept
{
  // The floor is the latest reading that is durable, so it moves here and not when the reading was made.
  m_kept = _floor;
  if (m_floor.loweredToNanoseconds == _floor.loweredToNanoseconds)
  {
    m_floor.timeNanoseconds = std::max(m_floor.timeNanoseconds, _floor.timeNanoseconds);
  }
}

} // namespace Neuron::BrokerCore
