// Rules/Freshness.h
//
// Time, where the rules need it (Design/Identity.md, "When a suspension bites"; ADR-032). No function here reads a
// clock: a time is a number its caller hands in, and it is used only where a call is received, never in what every
// replica has to judge alike (AGENTS.md R21, R25). All times are seconds on one scale.
#pragma once

#include "Crypto/Hash256.h"
#include "Rules/KeyEventLog.h"

#include <cstdint>
#include <span>

namespace Neuron::Rules
{

/// What a device takes the time to be: never earlier than its time floor.
[[nodiscard]] std::uint64_t TimeNow(std::uint64_t _floorSeconds, std::uint64_t _ownClockSeconds) noexcept;

/// The floor after the device has made a reading of its own clock durable.
[[nodiscard]] std::uint64_t FloorAfterOwnReading(std::uint64_t _floorSeconds, std::uint64_t _ownClockSeconds) noexcept;

struct FloorStep
{
  /// False when the time was more than the freshness period ahead of the device's own clock: the call that carried it
  /// is rejected, the device that signed it is shown with a wrong clock, and the floor has not moved.
  bool isAccepted = false;
  std::uint64_t floorSeconds = 0;
};

/// The floor after a time that a device of yours signed. A time signed by a machine that is not yours is never
/// handed to this.
[[nodiscard]] FloorStep FloorAfterSignedTime(std::uint64_t _floorSeconds, std::uint64_t _signedSeconds, std::uint64_t _ownClockSeconds,
                                             std::uint64_t _freshnessPeriodSeconds) noexcept;

/// The floor after the device has learned that a root key lowered it: LoweredTimeFloor gives `_loweredToSeconds`.
[[nodiscard]] std::uint64_t FloorAfterLowering(std::uint64_t _floorSeconds, std::uint64_t _loweredToSeconds) noexcept;

/// Whether delegated authority with this expiry has run out, where `_nowSeconds` is the receiver's TimeNow.
[[nodiscard]] bool IsExpired(std::uint64_t _expirySeconds, std::uint64_t _nowSeconds) noexcept;

/// When this device last synced the key-event log with another.
struct LogSync
{
  Crypto::Hash256 device{};
  std::uint64_t atSeconds = 0;
};

/// Whether this device's view of the log is fresh for a call from `_caller`: it has synced the log, within the
/// freshness period, with a device of yours that is neither removed nor suspended and is not the caller. Where the log
/// holds no third device, the caller counts.
[[nodiscard]] bool IsViewFresh(const JudgedLog& _log, const Crypto::Hash256& _self, const Crypto::Hash256& _caller,
                               std::span<const LogSync> _syncs, std::uint64_t _nowSeconds, std::uint64_t _freshnessPeriodSeconds) noexcept;

enum class CallKind : std::uint8_t
{
  Ordinary,
  /// It grows authority or can't be undone: handing over a wrapped key, a hosting or export decision, an effect.
  Privileged
};

/// Whether a call from `_caller` is accepted, as far as who is calling goes. A device that knows of a suspension
/// refuses the suspended device's calls outright, and a privileged call needs a fresh receiver.
[[nodiscard]] bool IsCallerAccepted(const JudgedLog& _log, const Crypto::Hash256& _caller, CallKind _kind, bool _isViewFresh) noexcept;

} // namespace Neuron::Rules
