// Tools/SimulatedPlatform/Schedule.h
//
// The simulation's own time, and what is to happen in it (ADR-045). No process sees this clock: each sees its
// machine's, which may run fast, slow or wrong (SimulatedClock.h).
#pragma once

#include "Tools/SimulatedPlatform/Choices.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <utility>

namespace Neuron::SimulatedPlatform
{

/// No time at all: later than anything that is to happen.
inline constexpr std::uint64_t NEVER = UINT64_MAX;

/// How long something takes: from the first to the last of these, as the simulation's choices have it.
/// R8: a public aggregate, so plain fields.
struct DelayRange
{
  std::uint64_t leastNanoseconds = 0;
  std::uint64_t mostNanoseconds = 0;
};

class Schedule
{
public:
  using Action = std::function<void()>;

  /// Names something that is to happen, so that it can be taken back: when, and the order it was asked for.
  using Ticket = std::pair<std::uint64_t, std::uint64_t>;

  explicit Schedule(Choices& _choices) noexcept;

  [[nodiscard]] std::uint64_t NowNanoseconds() const noexcept;
  [[nodiscard]] Choices& Decisions() const noexcept;

  /// A time this long from now, as the choices have it, and always after _afterNanoseconds. A queue passes the time of
  /// the last thing in it, because two things at one time happen in either order.
  [[nodiscard]] std::uint64_t Later(const DelayRange& _delay, std::uint64_t _afterNanoseconds = 0) noexcept;

  Ticket At(std::uint64_t _timeNanoseconds, Action _action) noexcept;

  /// Takes back what has not happened yet, and does nothing about what has.
  void Cancel(const Ticket& _ticket) noexcept;

  /// When the next thing happens, or NEVER.
  [[nodiscard]] std::uint64_t NextNanoseconds() const noexcept;

  /// How many things happen at exactly this time.
  [[nodiscard]] std::size_t CountAt(std::uint64_t _timeNanoseconds) const noexcept;

  void AdvanceTo(std::uint64_t _timeNanoseconds) noexcept;

  /// Does one of the things that happen now, counted from 0 in the order they were asked for.
  void Run(std::size_t _index) noexcept;

private:
  Choices& m_choices;
  std::uint64_t m_nowNanoseconds = 0;
  std::uint64_t m_lastNumber = 0;
  std::map<Ticket, Action> m_actions;
};

} // namespace Neuron::SimulatedPlatform
