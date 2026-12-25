// LauncherCore/SecurityKeyLimit.h
//
// How often the process that asks a security key is started (ADR-146). Whoever has taken over the broker could otherwise
// put Windows's window before the person again and again, until they touch their key to be rid of it. Six in a minute and
// forty in an hour let a first setup with two security keys through, which takes about twenty. After a question that no
// key answered there is a wait, which doubles until one does.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace Neuron::LauncherCore
{

inline constexpr std::size_t SECURITY_KEY_STARTS_A_MINUTE = 6;
inline constexpr std::size_t SECURITY_KEY_STARTS_AN_HOUR = 40;
inline constexpr std::uint64_t SECURITY_KEY_WAIT_FIRST_NANOSECONDS = 5'000'000'000;
inline constexpr std::uint64_t SECURITY_KEY_WAIT_MAX_NANOSECONDS = 300'000'000'000;

class SecurityKeyLimit
{
public:
  [[nodiscard]] constexpr bool MayStart(std::uint64_t _nowNanoseconds) const noexcept
  {
    return m_notBeforeNanoseconds <= _nowNanoseconds && !IsWithin(SECURITY_KEY_STARTS_A_MINUTE, MINUTE_NANOSECONDS, _nowNanoseconds) &&
           !IsWithin(SECURITY_KEY_STARTS_AN_HOUR, HOUR_NANOSECONDS, _nowNanoseconds);
  }

  constexpr void OnStarted(std::uint64_t _nowNanoseconds) noexcept
  {
    m_startsNanoseconds[m_startCount % m_startsNanoseconds.size()] = _nowNanoseconds;
    ++m_startCount;
  }

  constexpr void OnEnded(bool _isAnswered, std::uint64_t _nowNanoseconds) noexcept
  {
    if (_isAnswered)
    {
      m_nextWaitNanoseconds = SECURITY_KEY_WAIT_FIRST_NANOSECONDS;
      return;
    }
    m_notBeforeNanoseconds = _nowNanoseconds + m_nextWaitNanoseconds;
    m_nextWaitNanoseconds = std::min(2 * m_nextWaitNanoseconds, SECURITY_KEY_WAIT_MAX_NANOSECONDS);
  }

private:
  static constexpr std::uint64_t MINUTE_NANOSECONDS = 60'000'000'000;
  static constexpr std::uint64_t HOUR_NANOSECONDS = 60 * MINUTE_NANOSECONDS;

  /// Whether the last so many starts all lie within this time.
  [[nodiscard]] constexpr bool IsWithin(std::size_t _startCount, std::uint64_t _nanoseconds, std::uint64_t _nowNanoseconds) const noexcept
  {
    return m_startCount >= _startCount &&
           _nowNanoseconds - m_startsNanoseconds[(m_startCount - _startCount) % m_startsNanoseconds.size()] < _nanoseconds;
  }

  std::array<std::uint64_t, SECURITY_KEY_STARTS_AN_HOUR> m_startsNanoseconds{}; // the last ones, each over the oldest
  std::size_t m_startCount = 0;
  std::uint64_t m_notBeforeNanoseconds = 0;
  std::uint64_t m_nextWaitNanoseconds = SECURITY_KEY_WAIT_FIRST_NANOSECONDS;
};

} // namespace Neuron::LauncherCore
