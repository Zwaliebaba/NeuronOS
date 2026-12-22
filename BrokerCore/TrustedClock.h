// BrokerCore/TrustedClock.h
//
// What this device takes the time to be: its wall clock, and never earlier than its time floor (Design/Identity.md,
// "When a suspension bites"; ADR-050). It is for expiries and for calls that are received. Nothing every device has to
// judge alike asks it (AGENTS.md R21, R25).
#pragma once

#include "Encoding/DeviceKeys.h"
#include "Platform/Port.h"
#include "Rules/KeyEventLog.h"

#include <cstdint>
#include <optional>

namespace Neuron::BrokerCore
{

inline constexpr std::uint64_t NANOSECONDS_PER_SECOND = 1'000'000'000;

/// How far ahead of this device's clock a signed time may be. Its value is still open (Design/Identity.md, "Deferred"):
/// long compared with the skew between two clocks, and short compared with a delegation.
inline constexpr std::uint64_t FRESHNESS_NANOSECONDS = 24 * 3600 * NANOSECONDS_PER_SECOND;

/// The floor is written again once it has moved by this much, so a crash loses no more of it.
inline constexpr std::uint64_t FLOOR_STEP_NANOSECONDS = 60 * NANOSECONDS_PER_SECOND;

class TrustedClock
{
public:
  /// `_kept` is the floor as it was last made durable, if it ever was. The port outlives the clock.
  TrustedClock(const Platform::Port& _port, const std::optional<Encoding::TimeFloor>& _kept) noexcept;

  [[nodiscard]] std::uint64_t NowNanoseconds() const noexcept;

  /// Whether an expiry has been reached.
  [[nodiscard]] bool HasPassed(std::uint64_t _expiryNanoseconds) const noexcept;

  /// Takes a time that a device of yours signed. False when it is too far ahead: what carried it is refused, and the floor
  /// has not moved.
  [[nodiscard]] bool TakeSignedTime(std::uint64_t _signedNanoseconds) noexcept;
  /// Whether a time is too far ahead to have been signed by a clock that is right. It moves nothing.
  [[nodiscard]] bool IsTooFarAhead(std::uint64_t _signedNanoseconds) const noexcept;

  /// Lowers the floor when a root key has said so and it was not done yet.
  void TakeLowering(const Rules::JudgedLog& _log) noexcept;

  /// The floor to make durable, when it has moved enough since the last one that was.
  [[nodiscard]] std::optional<Encoding::TimeFloor> FloorToKeep() const noexcept;
  void OnKept(const Encoding::TimeFloor& _floor) noexcept;

private:
  [[nodiscard]] std::uint64_t OwnClockNanoseconds() const noexcept;

  const Platform::Port& m_port;
  Encoding::TimeFloor m_floor;
  Encoding::TimeFloor m_kept;
};

} // namespace Neuron::BrokerCore
