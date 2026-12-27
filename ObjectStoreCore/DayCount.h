// ObjectStoreCore/DayCount.h
//
// The days a store has counted itself, by which it says how old something is (ADR-130). Nothing signed carries a time, and
// the wall clock can be wrong or set: so time is counted by the steady clock, added up across starts, and the wall clock
// only says how long the device was away, within a bound. Every way of being wrong counts too few days, never too many.
#pragma once

#include "Encoding/StoreRecord.h"

#include <cstdint>
#include <optional>

namespace Neuron::ObjectStoreCore
{

inline constexpr std::uint64_t DAY_NANOSECONDS = Encoding::DAY_PART_NANOSECONDS_END;

/// How days are counted, in numbers. Chosen, not measured.
struct DayCountRule
{
  /// How many days of being away are credited at most for each start, when the first day after it is counted.
  std::uint64_t awayDaysMax = 7;
  /// How much counted time may be lost when the process ends: the state is kept again once it has moved by this much.
  std::uint64_t keepEveryNanoseconds = std::uint64_t{60} * 60 * 1'000'000'000;
  /// How long a day is. Shorter only where a test plays many days, and never longer.
  std::uint64_t dayNanoseconds = DAY_NANOSECONDS;
};

/// What is kept durably. A store that never kept one starts with none.
struct DayCountState
{
  std::uint64_t dayCount = 0;
  /// Counted time that is not a whole day yet.
  std::uint64_t partNanoseconds = 0;
  /// The wall clock when a day was last counted, and never less than a day more for each day counted since: the time
  /// up to which nothing more can be credited as time away.
  std::uint64_t wallAtDayNanoseconds = 0;
  /// The highest wall clock ever seen. A clock that shows less was set back, and says nothing about time away.
  std::uint64_t wallHighestNanoseconds = 0;

  bool operator==(const DayCountState&) const = default;
};

class DayCount
{
public:
  /// `_kept` is the state as it was last made durable. The clocks are the port's, as they are now.
  DayCount(const DayCountRule& _rule, const std::optional<DayCountState>& _kept, std::uint64_t _steadyNanoseconds,
           std::int64_t _wallNanoseconds) noexcept;

  /// Takes the clocks as they are now. Time that the steady clock says has passed is counted, whatever the wall clock shows.
  void Advance(std::uint64_t _steadyNanoseconds, std::int64_t _wallNanoseconds) noexcept;

  [[nodiscard]] std::uint64_t Days() const noexcept;

  /// When the state will next be due, on the steady clock, if nothing but time passes.
  [[nodiscard]] std::uint64_t NextDueNanoseconds() const noexcept;

  /// The state to make durable, when it has moved enough since the last one that was: a day more, or the rule's time.
  [[nodiscard]] std::optional<DayCountState> StateToKeep() const noexcept;
  void OnKept(const DayCountState& _state) noexcept;

private:
  DayCountRule m_rule;
  DayCountState m_state;
  DayCountState m_kept;
  std::uint64_t m_steadyNanoseconds = 0; // when time was last counted
  bool m_isAwayOpen = true;              // no day was counted since this process started, so time away may still be credited
};

} // namespace Neuron::ObjectStoreCore
