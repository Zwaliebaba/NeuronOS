// LauncherCore/RestartDelay.h
//
// How long to wait before something that ended is started again (ADR-057): a tenth of a second at first, twice as long
// each time it ends soon after, and at most a minute. It never gives up, because nobody may be there to start a node
// by hand.
#pragma once

#include <algorithm>
#include <cstdint>

namespace Neuron::LauncherCore
{

inline constexpr std::uint64_t RESTART_DELAY_FIRST_NANOSECONDS = 100'000'000;
inline constexpr std::uint64_t RESTART_DELAY_MAX_NANOSECONDS = 60'000'000'000;
/// What ran this long is taken to have worked, and its next end counts as the first.
inline constexpr std::uint64_t RESTART_FORGIVEN_NANOSECONDS = 60'000'000'000;

class RestartDelay
{
public:
  /// The wait after an end, for something that ran this long.
  [[nodiscard]] constexpr std::uint64_t AfterRunning(std::uint64_t _ranNanoseconds) noexcept
  {
    if (_ranNanoseconds >= RESTART_FORGIVEN_NANOSECONDS)
    {
      m_nextNanoseconds = RESTART_DELAY_FIRST_NANOSECONDS;
    }
    const std::uint64_t delayNanoseconds = m_nextNanoseconds;
    m_nextNanoseconds = std::min(2 * m_nextNanoseconds, RESTART_DELAY_MAX_NANOSECONDS);
    return delayNanoseconds;
  }

private:
  std::uint64_t m_nextNanoseconds = RESTART_DELAY_FIRST_NANOSECONDS;
};

} // namespace Neuron::LauncherCore
