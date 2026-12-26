// Tests/SystemTests/LookUpTests.cpp
//
// The demonstrator's caller looks up what became of its record (Design/Failure.md, "Looking an outcome up"; ADR-116).
// The edge loses its power while the caller records its amount, and is started again two days later. Nothing may start
// the record then, because its end has passed. Whether it was made before is known to the edge alone, and the caller asks.
#include "pch.h"
#include "Tests/SystemTests/SimulatedPair.h"

#include <cstdint>
#include <format>
#include <string_view>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SystemTests
{
namespace
{

/// At how many places between the caller's first line and its second the power is cut. The record is lost on its way
/// in a short stretch of those steps only, about a tenth of them when this was measured with a device's keys under a
/// lock (ADR-144). Six places, which the build under AddressSanitizer had to save time, all fell beside it.
constexpr std::uint64_t CUT_COUNT = 24;

/// Past the end of a program's writes, and past the skew that two of your devices may have: a day each.
constexpr std::uint64_t OFF_SECONDS = std::uint64_t{49} * 3600;
constexpr std::uint64_t WALL_START_SECONDS = 1'800'000'000;
constexpr std::uint64_t CALLER_NANOSECONDS_MAX = 200 * SECOND;
constexpr std::string_view HAS_READ = "caller: read: done";
constexpr std::string_view HAS_RECORDED = "caller: record: done";

/// How many steps it takes until the edge has said this.
[[nodiscard]] std::uint64_t StepsUntil(std::string_view _said)
{
  SimulatedPair pair(1);
  pair.LaunchBoth();
  std::uint64_t steps = 0;
  while (!pair.HasSaid(Side::Edge, _said) && pair.Simulation().Step())
  {
    ++steps;
  }
  return steps;
}

} // namespace

TEST_CLASS(LookUpTests)
{
public:
  TEST_METHOD(TheCallerLearnsWhatBecameOfItsRecordAndRecordsOnce)
  {
    const std::uint64_t firstStep = StepsUntil(HAS_READ);
    const std::uint64_t lastStep = StepsUntil(HAS_RECORDED);
    Assert::IsTrue(lastStep > firstStep + CUT_COUNT, L"the caller reads and then records");
    std::uint64_t neverCount = 0;
    std::uint64_t unknownCount = 0;
    for (std::uint64_t cut = 0; cut < CUT_COUNT; ++cut)
    {
      const std::uint64_t step = firstStep + (lastStep - firstStep) * cut / CUT_COUNT;
      SimulatedPair pair(1);
      pair.LaunchBoth();
      for (std::uint64_t taken = 0; taken < step; ++taken)
      {
        Assert::IsTrue(pair.Simulation().Step());
      }
      pair.CutPower(Side::Edge);
      for (const Side side : BOTH_SIDES)
      {
        pair.SetWallClock(side, WALL_START_SECONDS + OFF_SECONDS);
      }
      pair.Simulation().RunFor(SECOND);
      pair.Launch(Side::Edge);
      pair.RequireSaid(Side::Edge, "program 1 ended with status ", CALLER_NANOSECONDS_MAX);
      pair.Simulation().RunFor(60 * SECOND);
      if (pair.HasSaid(Side::Edge, "caller: record: needs checking (detail 18)"))
      {
        // The power went after the tally had sent its post on and before it had answered. What was sent may have been
        // carried out, so nobody can say that nothing happened, and the caller must not record again.
        ++unknownCount;
        if (pair.HasSaid(Side::Edge, HAS_RECORDED) || pair.PostCount() > 1 || !pair.HasSaid(Side::Edge, "program 1 ended with status 1"))
        {
          pair.Fail(std::format("the power was cut at step {}: the caller recorded again what may have happened", step));
        }
        continue;
      }
      if (!pair.IsReconciled())
      {
        pair.Fail(std::format("the power was cut at step {}: the writes are not there once", step));
      }
      if (pair.HasSaid(Side::Edge, "caller: record: not committed (detail 17)"))
      {
        ++neverCount;
        if (!pair.HasSaid(Side::Edge, "caller: record: needs checking") || !pair.HasSaid(Side::Edge, HAS_RECORDED))
        {
          pair.Fail("the caller looks up only what needs checking, and then makes the record anew");
        }
      }
    }
    Assert::IsTrue(neverCount != 0 && unknownCount != 0, L"in no run was the record lost on its way, or in none half made");
  }
};

} // namespace Neuron::SystemTests
