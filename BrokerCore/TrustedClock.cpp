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
  // A lowering says what the time is when a root key signs it. The one that counts and that no other such lowering had
  // seen is the last word; of several, which were signed without knowledge of each other, the one that states the
  // latest time, as every device chooses alike. It is carried out once: what is kept is the time it states, and the
  // same last word lowers nothing again. So a lowering that was signed while the clock was still wrong is put right
  // by a later one, whichever way that one moves the time (ADR-050).
  std::optional<std::uint64_t> lastSeconds;
  for (std::size_t index = 0; index < _log.events.size(); ++index)
  {
    const auto isLowering = [&_log](std::size_t _event)
    { return _log.events[_event].kind == Rules::KeyEventKind::LowerTimeFloor && _log.standings[_event] == Rules::EventStanding::Counts; };
    if (!isLowering(index))
    {
      continue;
    }
    bool isSeen = false;
    for (std::size_t later = 0; later < _log.events.size() && !isSeen; ++later)
    {
      isSeen = later != index && isLowering(later) && Rules::HasSeen(_log, later, index);
    }
    if (!isSeen)
    {
      lastSeconds = std::max(lastSeconds.value_or(0), _log.events[index].timeSeconds);
    }
  }
  if (!lastSeconds || *lastSeconds == 0 || *lastSeconds > std::numeric_limits<std::uint64_t>::max() / NANOSECONDS_PER_SECOND)
  {
    return; // no root key has
  }
  const std::uint64_t loweredNanoseconds = *lastSeconds * NANOSECONDS_PER_SECOND;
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
