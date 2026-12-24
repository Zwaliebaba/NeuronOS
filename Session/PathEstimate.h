// Session/PathEstimate.h
//
// What a connection has learned about the way to the other end: how long a round trip takes, and how much may be on
// the way at once. The formulas and the constants are those of RFC 9002, "QUIC Loss Detection and Congestion Control":
// section 5 for the round trip, 6.2 for the probe timeout, 7 and appendix B for the window.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

namespace Neuron::Session
{

/// How long to wait before a silent machine is asked again, at most. RFC 9002 has no such ceiling. A caller here
/// always has a deadline, and a link that returns should be noticed well before it.
inline constexpr std::uint64_t PROBE_TIMEOUT_NANOSECONDS_MAX = 2'000'000'000;

class PathEstimate
{
public:
  void OnRoundTrip(std::uint64_t _roundTripNanoseconds) noexcept;
  void OnArrived(std::uint64_t _sentAtNanoseconds, std::size_t _byteCount) noexcept;
  /// Several losses of what was sent before the first of them was noticed count as one.
  void OnLost(std::uint64_t _sentAtNanoseconds, std::uint64_t _nowNanoseconds) noexcept;

  /// How long to wait for a sign of life after `_probeCount` probes went unanswered.
  [[nodiscard]] std::uint64_t ProbeTimeoutNanoseconds(std::uint32_t _probeCount) const noexcept;
  /// How long after a datagram was sent it is lost, when a later one has arrived.
  [[nodiscard]] std::uint64_t LossDelayNanoseconds() const noexcept;
  [[nodiscard]] std::size_t WindowBytes() const noexcept;
  /// How long a round trip takes, evened out over the last ones. None before the first was measured.
  [[nodiscard]] std::optional<std::uint64_t> SmoothedRoundTripNanoseconds() const noexcept;

private:
  std::uint64_t m_smoothedNanoseconds = 333'000'000;
  std::uint64_t m_variationNanoseconds = 333'000'000 / 2;
  std::uint64_t m_latestNanoseconds = 333'000'000;
  bool m_hasSample = false;
  std::size_t m_windowBytes = std::size_t{10} * 1200;
  std::size_t m_slowStartThresholdBytes = SIZE_MAX;
  std::size_t m_arrivedSinceGrowthBytes = 0;
  std::uint64_t m_recoveryStartNanoseconds = 0;
};

} // namespace Neuron::Session
