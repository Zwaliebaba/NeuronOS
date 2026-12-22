// Tools/SimulatedPlatform/SimulatedClock.h
//
// One machine's clocks (ADR-045): how much time it counted since the simulation began, at a rate that may be wrong and
// may change, and its wall clock, which may be set to anything at any time.
#pragma once

#include <cstdint>

namespace Neuron::SimulatedPlatform
{

inline constexpr std::uint64_t RATE_PARTS = 1'000'000;
/// How far a clock's rate may be from the true one, in parts per million: far beyond any real clock's.
inline constexpr std::int32_t RATE_ERROR_PER_MILLION_MAX = 500'000;

class SimulatedClock
{
public:
  explicit SimulatedClock(std::int64_t _wallClockNanoseconds) noexcept;

  /// What this machine has counted by a true time, which never moves back.
  [[nodiscard]] std::uint64_t CountedNanoseconds(std::uint64_t _trueNanoseconds) const noexcept;

  /// The first true time by which this machine will have counted this much at its present rate, or NEVER if that is out
  /// of reach.
  [[nodiscard]] std::uint64_t TrueNanoseconds(std::uint64_t _countedNanoseconds) const noexcept;

  [[nodiscard]] std::int64_t WallClockNanoseconds(std::uint64_t _trueNanoseconds) const noexcept;

  /// From now on this machine counts this many parts in a million too many, or too few if it is negative.
  void SetRateError(std::uint64_t _nowTrueNanoseconds, std::int32_t _perMillion) noexcept;

  void SetWallClock(std::uint64_t _nowTrueNanoseconds, std::int64_t _wallClockNanoseconds) noexcept;

private:
  // The rate, and the moment it was set: what is counted since then is counted at it.
  std::uint64_t m_rate = RATE_PARTS;
  std::uint64_t m_sinceTrueNanoseconds = 0;
  std::uint64_t m_sinceCountedNanoseconds = 0;
  // The wall clock when this machine had counted nothing.
  std::int64_t m_wallClockStartNanoseconds;
};

} // namespace Neuron::SimulatedPlatform
