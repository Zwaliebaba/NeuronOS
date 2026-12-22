// Rules/Freshness.cpp
#include "pch.h"
#include "Rules/Freshness.h"

namespace Neuron::Rules
{

std::uint64_t TimeNow(std::uint64_t _floorSeconds, std::uint64_t _ownClockSeconds) noexcept
{
  return _floorSeconds > _ownClockSeconds ? _floorSeconds : _ownClockSeconds;
}

std::uint64_t FloorAfterOwnReading(std::uint64_t _floorSeconds, std::uint64_t _ownClockSeconds) noexcept
{
  return TimeNow(_floorSeconds, _ownClockSeconds);
}

FloorStep FloorAfterSignedTime(std::uint64_t _floorSeconds, std::uint64_t _signedSeconds, std::uint64_t _ownClockSeconds,
                               std::uint64_t _freshnessPeriodSeconds) noexcept
{
  FloorStep step;
  step.floorSeconds = _floorSeconds;
  // Written so that nothing overflows: ahead by more than the period, and not "signed > clock + period".
  if (_signedSeconds > _ownClockSeconds && _signedSeconds - _ownClockSeconds > _freshnessPeriodSeconds)
  {
    return step;
  }
  step.isAccepted = true;
  if (_signedSeconds > _floorSeconds)
  {
    step.floorSeconds = _signedSeconds;
  }
  return step;
}

std::uint64_t FloorAfterLowering(std::uint64_t _floorSeconds, std::uint64_t _loweredToSeconds) noexcept
{
  return _loweredToSeconds < _floorSeconds ? _loweredToSeconds : _floorSeconds;
}

bool IsExpired(std::uint64_t _expirySeconds, std::uint64_t _nowSeconds) noexcept
{
  return _nowSeconds >= _expirySeconds;
}

bool IsViewFresh(const JudgedLog& _log, const Crypto::Hash256& _self, const Crypto::Hash256& _caller, std::span<const LogSync> _syncs,
                 std::uint64_t _nowSeconds, std::uint64_t _freshnessPeriodSeconds) noexcept
{
  const bool doesCallerCount = MemberCount(_log) <= 2;
  for (const LogSync& sync : _syncs)
  {
    if (sync.device == _self || (sync.device == _caller && !doesCallerCount))
    {
      continue;
    }
    const DeviceStanding witness = StandingOf(_log, sync.device);
    if (!witness.isYours || witness.isRemoved || witness.isSuspended)
    {
      continue;
    }
    // A sync that lies in the future, after the floor was lowered, shows nothing.
    if (sync.atSeconds <= _nowSeconds && _nowSeconds - sync.atSeconds <= _freshnessPeriodSeconds)
    {
      return true;
    }
  }
  return false;
}

bool IsCallerAccepted(const JudgedLog& _log, const Crypto::Hash256& _caller, CallKind _kind, bool _isViewFresh) noexcept
{
  const DeviceStanding caller = StandingOf(_log, _caller);
  if (!caller.isYours || caller.isRemoved || caller.isSuspended)
  {
    return false;
  }
  return _kind == CallKind::Ordinary || _isViewFresh;
}

} // namespace Neuron::Rules
