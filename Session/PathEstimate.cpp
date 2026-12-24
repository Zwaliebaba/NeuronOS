// Session/PathEstimate.cpp
#include "pch.h"
#include "Session/PathEstimate.h"
#include "Encoding/Datagram.h"

#include <algorithm>

namespace Neuron::Session
{
namespace
{

constexpr std::uint64_t GRANULARITY_NANOSECONDS = 1'000'000;
constexpr std::size_t WINDOW_BYTES_MIN = 2 * Encoding::DATAGRAM_BYTES_MAX;
// What one connection may have on the way, whatever the way would carry: it bounds what is remembered of it (R16).
constexpr std::size_t WINDOW_BYTES_MAX = std::size_t{4} * 1024 * 1024;

} // namespace

void PathEstimate::OnRoundTrip(std::uint64_t _roundTripNanoseconds) noexcept
{
  m_latestNanoseconds = _roundTripNanoseconds;
  if (!m_hasSample)
  {
    m_hasSample = true;
    m_smoothedNanoseconds = _roundTripNanoseconds;
    m_variationNanoseconds = _roundTripNanoseconds / 2;
    return;
  }
  const std::uint64_t difference = m_smoothedNanoseconds > _roundTripNanoseconds ? m_smoothedNanoseconds - _roundTripNanoseconds
                                                                                 : _roundTripNanoseconds - m_smoothedNanoseconds;
  m_variationNanoseconds = (3 * m_variationNanoseconds + difference) / 4;
  m_smoothedNanoseconds = (7 * m_smoothedNanoseconds + _roundTripNanoseconds) / 8;
}

void PathEstimate::OnArrived(std::uint64_t _sentAtNanoseconds, std::size_t _byteCount) noexcept
{
  if (m_recoveryStartNanoseconds != 0 && _sentAtNanoseconds <= m_recoveryStartNanoseconds)
  {
    return;
  }
  if (m_windowBytes < m_slowStartThresholdBytes)
  {
    m_windowBytes += _byteCount;
  }
  else
  {
    // One datagram more for every window that arrives.
    m_arrivedSinceGrowthBytes += _byteCount;
    if (m_arrivedSinceGrowthBytes >= m_windowBytes)
    {
      m_arrivedSinceGrowthBytes -= m_windowBytes;
      m_windowBytes += Encoding::DATAGRAM_BYTES_MAX;
    }
  }
  m_windowBytes = std::min(m_windowBytes, WINDOW_BYTES_MAX);
}

void PathEstimate::OnLost(std::uint64_t _sentAtNanoseconds, std::uint64_t _nowNanoseconds) noexcept
{
  if (m_recoveryStartNanoseconds != 0 && _sentAtNanoseconds <= m_recoveryStartNanoseconds)
  {
    return;
  }
  m_recoveryStartNanoseconds = _nowNanoseconds;
  m_slowStartThresholdBytes = std::max(m_windowBytes / 2, WINDOW_BYTES_MIN);
  m_windowBytes = m_slowStartThresholdBytes;
  m_arrivedSinceGrowthBytes = 0;
}

std::uint64_t PathEstimate::ProbeTimeoutNanoseconds(std::uint32_t _probeCount) const noexcept
{
  std::uint64_t timeout = m_smoothedNanoseconds + std::max(4 * m_variationNanoseconds, GRANULARITY_NANOSECONDS);
  for (std::uint32_t probe = 0; probe < _probeCount && timeout < PROBE_TIMEOUT_NANOSECONDS_MAX; ++probe)
  {
    timeout *= 2;
  }
  return std::min(timeout, PROBE_TIMEOUT_NANOSECONDS_MAX);
}

std::uint64_t PathEstimate::LossDelayNanoseconds() const noexcept
{
  const std::uint64_t longest = std::max(m_smoothedNanoseconds, m_latestNanoseconds);
  return std::max(longest + longest / 8, GRANULARITY_NANOSECONDS);
}

std::size_t PathEstimate::WindowBytes() const noexcept
{
  return m_windowBytes;
}

std::optional<std::uint64_t> PathEstimate::SmoothedRoundTripNanoseconds() const noexcept
{
  return m_hasSample ? std::optional(m_smoothedNanoseconds) : std::nullopt;
}

} // namespace Neuron::Session
