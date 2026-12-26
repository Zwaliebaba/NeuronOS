// Tests/ObjectStoreCoreTests/DayCountTests.cpp
//
// The days a store counts itself (ADR-130): by the steady clock across starts, with the wall clock saying only how long
// the device was away, within a bound. Every wrong clock here counts too few days and never too many.
#include "pch.h"
#include "ObjectStoreCore/DayCount.h"

#include <cstdint>
#include <optional>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ObjectStoreCoreTests
{
namespace
{

using ObjectStoreCore::DAY_NANOSECONDS;
using ObjectStoreCore::DayCount;
using ObjectStoreCore::DayCountRule;
using ObjectStoreCore::DayCountState;

constexpr std::uint64_t HOUR = DAY_NANOSECONDS / 24;
constexpr std::int64_t WALL_DAY = static_cast<std::int64_t>(DAY_NANOSECONDS);
/// Some day in 2026, as the wall clock has it.
constexpr std::int64_t TODAY = 20'800 * WALL_DAY;

/// One life of the process: it starts with what the one before kept, runs, and keeps what is due as it goes.
class Life
{
public:
  Life(std::optional<DayCountState>& _disk, std::int64_t _wall)
    : m_disk(_disk),
      m_wall(_wall),
      m_count(DayCountRule{}, _disk, m_steady, _wall)
  {
  }

  /// Runs for so long, with both clocks going, and looks at them every quarter of an hour.
  void Run(std::uint64_t _nanoseconds)
  {
    for (std::uint64_t done = 0; done < _nanoseconds; done += HOUR / 4)
    {
      m_steady += HOUR / 4;
      m_wall += static_cast<std::int64_t>(HOUR / 4);
      Look();
    }
  }

  /// The wall clock is set, and the steady clock knows nothing of it.
  void SetWall(std::int64_t _wall)
  {
    m_wall = _wall;
    Look();
  }

  /// Both clocks pass over a sleep in one step.
  void Sleep(std::uint64_t _nanoseconds)
  {
    m_steady += _nanoseconds;
    m_wall += static_cast<std::int64_t>(_nanoseconds);
    Look();
  }

  [[nodiscard]] std::uint64_t Days() const
  {
    return m_count.Days();
  }
  [[nodiscard]] std::int64_t Wall() const
  {
    return m_wall;
  }

private:
  void Look()
  {
    m_count.Advance(m_steady, m_wall);
    if (const auto state = m_count.StateToKeep())
    {
      m_disk = *state;
      m_count.OnKept(*state);
    }
  }

  std::optional<DayCountState>& m_disk;
  std::uint64_t m_steady = 5'000; // a steady clock starts anywhere
  std::int64_t m_wall;
  DayCount m_count;
};

} // namespace

TEST_CLASS(DayCountTests)
{
public:
  TEST_METHOD(AProcessThatRunsCountsEveryDayItRuns)
  {
    std::optional<DayCountState> disk;
    Life life(disk, TODAY);
    life.Run(DAY_NANOSECONDS - HOUR);
    Assert::AreEqual(std::uint64_t{0}, life.Days());
    life.Run(HOUR);
    Assert::AreEqual(std::uint64_t{1}, life.Days());
    life.Run(179 * DAY_NANOSECONDS);
    Assert::AreEqual(std::uint64_t{180}, life.Days(), L"a process that runs for six months counts six months");
    Assert::AreEqual(std::uint64_t{180}, disk.value_or(DayCountState{}).dayCount);
  }

  TEST_METHOD(TimeIsAddedUpAcrossStartsAndWhatWasNotKeptIsLost)
  {
    std::optional<DayCountState> disk;
    std::int64_t wall = TODAY;
    // An hour and a half a day: the hour is kept, the half is lost with the process.
    for (std::uint32_t day = 0; day != 23; ++day)
    {
      Life life(disk, wall);
      life.Run(HOUR + (HOUR / 2));
      Assert::AreEqual(std::uint64_t{0}, life.Days());
      wall += WALL_DAY;
    }
    Life life(disk, wall);
    life.Run(HOUR);
    // 24 hours of running are full after 24 days. The 23 days it was away beyond that one are credited, up to 7.
    Assert::AreEqual(std::uint64_t{8}, life.Days());
  }

  TEST_METHOD(AServiceThatIsStartedAgainAndAgainCountsNothing)
  {
    std::optional<DayCountState> disk;
    {
      Life life(disk, TODAY);
      life.Run(2 * HOUR);
    }
    // The clock is wrong by ten years, and the launcher starts the service a thousand times, each for some minutes.
    for (std::uint32_t start = 0; start != 1'000; ++start)
    {
      Life life(disk, TODAY + (3'650 * WALL_DAY));
      life.Run(HOUR / 2);
      Assert::AreEqual(std::uint64_t{0}, life.Days());
    }
  }

  TEST_METHOD(AClockThatIsPushedAheadWhileTheProcessRunsCreditsNothing)
  {
    std::optional<DayCountState> disk;
    Life life(disk, TODAY);
    life.Run(DAY_NANOSECONDS);
    Assert::AreEqual(std::uint64_t{1}, life.Days());
    life.SetWall(life.Wall() + (3'650 * WALL_DAY));
    Assert::AreEqual(std::uint64_t{1}, life.Days(), L"a wall clock alone counts nothing");
    // The steady clock saw all the time since the start, so none of it was time away.
    life.Run(30 * DAY_NANOSECONDS);
    Assert::AreEqual(std::uint64_t{31}, life.Days());
  }

  TEST_METHOD(AClockThatJumpsAheadCostsSevenDaysForEachStart)
  {
    std::optional<DayCountState> disk;
    std::int64_t wall = TODAY;
    {
      Life life(disk, wall);
      life.Run(DAY_NANOSECONDS);
      Assert::AreEqual(std::uint64_t{1}, life.Days());
      wall = life.Wall();
    }
    {
      // The next start finds the clock ten years ahead.
      Life life(disk, wall + (3'650 * WALL_DAY));
      life.Run(DAY_NANOSECONDS);
      Assert::AreEqual(std::uint64_t{1 + 1 + 7}, life.Days());
      // From there on a day is a day.
      life.Run(2 * DAY_NANOSECONDS);
      Assert::AreEqual(std::uint64_t{11}, life.Days());
      wall = life.Wall();
    }
    // Set right again, it is behind what it showed: nothing is credited until time has caught up, start after start.
    for (std::uint32_t start = 0; start != 5; ++start)
    {
      Life life(disk, TODAY + (4 * WALL_DAY) + (static_cast<std::int64_t>(start) * 3 * WALL_DAY));
      life.Run(DAY_NANOSECONDS);
    }
    Life life(disk, TODAY + (30 * WALL_DAY));
    Assert::AreEqual(std::uint64_t{16}, life.Days());
  }

  TEST_METHOD(AnEmptyClockBatteryCreditsNothing)
  {
    std::optional<DayCountState> disk;
    {
      Life life(disk, TODAY);
      life.Run(2 * DAY_NANOSECONDS);
      Assert::AreEqual(std::uint64_t{2}, life.Days());
    }
    // Each start begins years back until the network sets the time, and a day may be counted in between.
    std::int64_t wall = TODAY + (2 * WALL_DAY);
    for (std::uint32_t start = 0; start != 20; ++start)
    {
      Life life(disk, 18'262 * WALL_DAY);
      life.Run(13 * HOUR);
      life.SetWall(wall);
      life.Run(13 * HOUR);
      wall = life.Wall();
    }
    Life life(disk, wall);
    // 20 starts of 26 hours each: 21 days and some hours were run, and the device was never away.
    Assert::AreEqual(std::uint64_t{2 + 21}, life.Days());
  }

  TEST_METHOD(AClockThatWentBackStopsNothingAndCreditsNothing)
  {
    std::optional<DayCountState> disk;
    {
      Life life(disk, TODAY);
      life.Run(DAY_NANOSECONDS);
    }
    Life life(disk, TODAY - (400 * WALL_DAY));
    life.Run(3 * DAY_NANOSECONDS);
    Assert::AreEqual(std::uint64_t{4}, life.Days());
  }

  TEST_METHOD(TimeAwayIsCreditedOnceADayWasRunAndWithinTheBound)
  {
    std::optional<DayCountState> disk;
    {
      Life life(disk, TODAY);
      life.Run(DAY_NANOSECONDS);
    }
    {
      // Three days later: two days away and the one that is run.
      Life life(disk, TODAY + (3 * WALL_DAY));
      life.Run(DAY_NANOSECONDS - HOUR);
      Assert::AreEqual(std::uint64_t{1}, life.Days(), L"time away was credited before a day was run");
      life.Run(HOUR);
      Assert::AreEqual(std::uint64_t{1 + 1 + 2}, life.Days());
    }
    // A year later.
    Life life(disk, TODAY + (369 * WALL_DAY));
    life.Run(DAY_NANOSECONDS);
    Assert::AreEqual(std::uint64_t{4 + 1 + 7}, life.Days());
  }

  TEST_METHOD(AMachineThatSleptCountsTheSleepOnceAndNotAsTimeAwayToo)
  {
    std::optional<DayCountState> disk;
    Life life(disk, TODAY);
    life.Run(DAY_NANOSECONDS);
    life.Sleep(100 * DAY_NANOSECONDS);
    Assert::AreEqual(std::uint64_t{101}, life.Days());
  }

  TEST_METHOD(TheCountNeverGoesDown)
  {
    std::optional<DayCountState> disk;
    std::uint64_t before = 0;
    std::int64_t wall = TODAY;
    for (std::uint32_t start = 0; start != 200; ++start)
    {
      // Clocks of every kind: ahead, behind, before 1970.
      const std::int64_t shown = start % 5 == 0 ? -WALL_DAY : wall + (static_cast<std::int64_t>(start % 7) - 3) * 40 * WALL_DAY;
      Life life(disk, shown);
      Assert::IsTrue(life.Days() >= before);
      life.Run((1 + (start % 30)) * HOUR);
      Assert::IsTrue(life.Days() >= before);
      before = life.Days();
      wall += WALL_DAY;
    }
    // 200 starts ran 3,035 hours, which is 126 days, and every credit is bounded by the days that were run.
    Assert::IsTrue(before >= 100 && before <= std::uint64_t{126} * 8);
  }
};

} // namespace Neuron::ObjectStoreCoreTests
