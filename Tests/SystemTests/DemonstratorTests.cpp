// Tests/SystemTests/DemonstratorTests.cpp
//
// The demonstrator's four steps (Design/ActiveObjects.md, "The demonstrator") between two whole installations on the
// simulated platform, over links that are whole, cut and bad. Only the edge writes to the merge object, so what is shown
// to reconcile is the way from the edge to the center (ADR-070).
#include "pch.h"
#include "Tests/SystemTests/SimulatedPair.h"

#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SystemTests
{
namespace
{

/// More of them by hand: a race between two processes shows in one seed of several. An unoptimized build takes about a second a run.
#if defined(NEURON_SYSTEM_SEED_COUNT)
constexpr std::uint64_t SEED_COUNT = NEURON_SYSTEM_SEED_COUNT;
#elif defined(__SANITIZE_ADDRESS__)
constexpr std::uint64_t SEED_COUNT = 5;
#else
constexpr std::uint64_t SEED_COUNT = 25;
#endif

/// The caller gives a write 5 seconds and tries it again 8 times, and then watches for 2 minutes without a change.
constexpr std::uint64_t CALLER_NANOSECONDS_MAX = 200 * SECOND;
constexpr std::string_view CALLER_IS_DONE = "program 1 ended with status 0";

void RequireLines(const SimulatedPair& _pair, Side _side, std::string_view _part, const std::vector<std::string>& _expected)
{
  if (_pair.Lines(_side, _part) != _expected)
  {
    _pair.Fail(std::format("not the lines that were expected with: {}", _part));
  }
}

/// The demonstrator's installations, but with the caller started on both machines.
const FixtureCore::FixtureState& BothWaysFixture()
{
  static const FixtureCore::FixtureState STATE = []
  {
    const DemonstratorComponents& components = Demonstrator();
    const auto built = FixtureCore::BuildFixture({.seed = 1,
                                                  .issuedAtSeconds = 1'800'000'000,
                                                  .mergeComponent = components.tally,
                                                  .centralComponent = components.ledger,
                                                  .callerComponent = components.caller,
                                                  .helperComponents = {},
                                                  .isBothWays = true});
    Assert::IsTrue(built.has_value(), L"the fixture must build");
    return built ? *built : FixtureCore::FixtureState{};
  }();
  return STATE;
}

void RequireReconciled(const SimulatedPair& _pair)
{
  RequireLines(_pair, Side::Center, "ledger: ", {"ledger: posted 1, total 1"});
  if (!_pair.IsReconciled())
  {
    _pair.Fail("the two stores do not hold the one write each that they should");
  }
}

} // namespace

TEST_CLASS(DemonstratorTests)
{
public:
  TEST_METHOD(ACallAtTheEdgeReachesTheCenterAndBothSyncAgain)
  {
    for (std::uint64_t seed = 1; seed <= SEED_COUNT; ++seed)
    {
      SimulatedPair pair(seed);
      pair.LaunchBoth();
      pair.RequireSaid(Side::Edge, CALLER_IS_DONE, CALLER_NANOSECONDS_MAX);
      RequireLines(pair, Side::Edge, "caller: record", {"caller: record: done, the tally is 1"});
      RequireReconciled(pair);
    }
  }

  TEST_METHOD(TheFourStepsOfTheDemonstrator)
  {
    for (std::uint64_t seed = 1; seed <= SEED_COUNT; ++seed)
    {
      // 1 and 2: the merge object is hosted on both and the central one at the center, and the network is cut.
      SimulatedPair pair(seed);
      pair.CutLink();
      pair.LaunchBoth();

      // 3: the edge keeps answering for the merge object, and says that it is not yet synced and that work is owed.
      pair.RequireSaid(Side::Edge, "caller: the object is ", 30 * SECOND);
      RequireLines(pair, Side::Edge, "caller: ",
                   {"caller: read: done, the tally is 0", "caller: record: done, the tally is 1, the post is owed",
                    "caller: read: done, the tally is 1", "caller: the object is not yet synced, writes owed: 1"});
      pair.Simulation().RunFor(20 * SECOND);
      RequireLines(pair, Side::Center, "ledger: ", {});
      RequireLines(pair, Side::Edge, "tally: ", {});

      // 4: the network returns, the merge object reconciles, and the kept intent completes once.
      pair.RestoreLink();
      pair.RequireSaid(Side::Edge, CALLER_IS_DONE, CALLER_NANOSECONDS_MAX);
      RequireLines(pair, Side::Edge, "tally: ", {"tally: the kept post of 1 ended with outcome 1, detail 0"});
      if (!pair.HasSaid(Side::Edge, "caller: the object is synced, writes owed: 0"))
      {
        pair.Fail("the caller ended without the object being synced and owing nothing");
      }
      // Whatever would send it a second time has had its chance by then.
      pair.Simulation().RunFor(120 * SECOND);
      RequireReconciled(pair);
    }
  }

  TEST_METHOD(AWriteOfEachMachineReachesTheOther)
  {
    for (std::uint64_t seed = 1; seed <= SEED_COUNT; ++seed)
    {
      SimulatedPair pair(seed, {}, BothWaysFixture());
      pair.CutLink();
      pair.LaunchBoth();
      pair.RequireSaid(Side::Edge, "caller: the object is ", 30 * SECOND);
      pair.RequireSaid(Side::Center, CALLER_IS_DONE, 30 * SECOND);
      pair.Simulation().RunFor(20 * SECOND);
      // Cut apart, each has its own write and not the other's.
      RequireLines(pair, Side::Center, "caller: ",
                   {"caller: read: done, the tally is 0", "caller: record: done, the tally is 1", "caller: read: done, the tally is 1"});
      RequireLines(pair, Side::Center, "ledger: ", {"ledger: posted 1, total 1"});
      if (!pair.HasSaid(Side::Edge, "caller: read: done, the tally is 0") || pair.HasSaid(Side::Edge, "the tally is 2"))
      {
        pair.Fail("the edge saw the center's write over a cut link");
      }

      pair.RestoreLink();
      pair.RequireSaid(Side::Edge, CALLER_IS_DONE, CALLER_NANOSECONDS_MAX);
      if (!pair.HasSaid(Side::Edge, "caller: read: done, the tally is 2"))
      {
        pair.Fail("the center's write did not reach the edge");
      }
      pair.Simulation().RunFor(120 * SECOND);
      RequireLines(pair, Side::Center, "ledger: ", {"ledger: posted 1, total 1", "ledger: posted 1, total 2"});
    }
  }

  TEST_METHOD(ALinkThatLosesAndRepeatsChangesNothing)
  {
    for (std::uint64_t seed = 1; seed <= SEED_COUNT; ++seed)
    {
      SimulatedPlatform::SimulationSettings settings;
      settings.link.lostPerMillion = 100'000;
      settings.link.repeatedPerMillion = 100'000;
      SimulatedPair pair(seed, settings);
      pair.LaunchBoth();
      pair.RequireSaid(Side::Edge, CALLER_IS_DONE, CALLER_NANOSECONDS_MAX);
      RequireReconciled(pair);
    }
  }

  TEST_METHOD(InstallationsThatStopAndStartAgainAskForNothingTwice)
  {
    SimulatedPair pair(1);
    pair.LaunchBoth();
    pair.RequireSaid(Side::Edge, CALLER_IS_DONE, CALLER_NANOSECONDS_MAX);
    for (const Side side : BOTH_SIDES)
    {
      Assert::IsTrue(pair.Stop(side) == LauncherCore::EXIT_STOPPED, L"an installation must stop when it is asked");
    }
    const std::size_t callerLineCount = pair.Lines(Side::Edge, "caller: ").size();
    pair.LaunchBoth();
    pair.Simulation().RunFor(120 * SECOND);
    Assert::AreEqual<std::size_t>(2, pair.Lines(Side::Edge, "the installation is running").size());
    Assert::AreEqual(callerLineCount, pair.Lines(Side::Edge, "caller: ").size(), L"a program that has ended is not run again");
    RequireReconciled(pair);
  }

  TEST_METHOD(ARunDependsOnItsSeedAlone)
  {
    const auto fingerprint = []
    {
      SimulatedPair pair(7);
      pair.LaunchBoth();
      pair.Simulation().RunFor(5 * SECOND);
      return pair.Simulation().Fingerprint();
    };
    // A service that read a clock, an address or a random number past its port would differ from one run to the next.
    Assert::IsTrue(fingerprint() == fingerprint());
  }
};

} // namespace Neuron::SystemTests
