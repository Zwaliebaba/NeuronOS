// Tests/SystemTests/CrashTests.cpp
//
// Two whole installations in a simulation, of which a process ends, or a machine loses its power, somewhere on the way
// through the demonstrator's steps. Whenever that is, the caller's write is in the end there once at both machines and
// posted once at the center, and nothing is there that was not asked for.
//
// Only the stores are looked at. A line on the console may be lost with the process that wrote it, and the ledger says a
// total again if it ended between saying it and committing it.
#include "pch.h"
#include "Tests/SystemTests/SimulatedPair.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string_view>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SystemTests
{
namespace
{

/// How many steps of the simulation lie between two crashes that are tried. By hand it can be made 1, which tries each.
#if defined(NEURON_SYSTEM_CRASH_STRIDE)
constexpr std::uint64_t CRASH_STRIDE = NEURON_SYSTEM_CRASH_STRIDE;
#elif defined(__SANITIZE_ADDRESS__)
constexpr std::uint64_t CRASH_STRIDE = 1999;
#else
constexpr std::uint64_t CRASH_STRIDE = 499;
#endif
/// Not a multiple of anything, so that each case begins elsewhere and the crashes of all of them spread out.
constexpr std::uint64_t CASE_STRIDE = 37;
#if defined(NEURON_SYSTEM_SEED_FIRST)
constexpr std::uint64_t SEED = NEURON_SYSTEM_SEED_FIRST;
#else
constexpr std::uint64_t SEED = 1;
#endif

constexpr std::uint64_t LINK_CUT_NANOSECONDS = 10 * SECOND;
constexpr std::uint64_t POWER_OFF_NANOSECONDS = SECOND;
/// The restarts, the waits before a retry, and a round of sync a minute after one that failed.
constexpr std::uint64_t SETTLED_NANOSECONDS_MAX = 300 * SECOND;
constexpr std::string_view POWER = ""; // in a program's place: the whole machine

constexpr std::array<std::string_view, 6> ENDED{"ObjectStore", "Gate", "Broker", "Placement", "RuntimeService", POWER};

/// Runs to this step, and makes the link whole again on the way once that is due. Says whether the step came.
bool RunToStep(SimulatedPair& _pair, std::uint64_t _step, bool _isCut)
{
  SimulatedPlatform::Simulation& simulation = _pair.Simulation();
  const std::uint64_t restoredNanoseconds = simulation.NowNanoseconds() + LINK_CUT_NANOSECONDS;
  bool isCut = _isCut;
  for (std::uint64_t step = 0; step < _step; ++step)
  {
    if (isCut && restoredNanoseconds <= simulation.NowNanoseconds())
    {
      _pair.RestoreLink();
      isCut = false;
    }
    if (!simulation.Step())
    {
      return false;
    }
  }
  return true;
}

/// Tries a crash at every CRASH_STRIDE-th step of a run, until the run is over before the crash.
void CrashAlong(bool _isCut, Side _side, std::string_view _ended, std::uint64_t _firstStep)
{
  for (std::uint64_t step = _firstStep;; step += CRASH_STRIDE)
  {
    SimulatedPair pair(SEED);
    if (_isCut)
    {
      pair.CutLink();
    }
    const std::uint64_t startNanoseconds = pair.Simulation().NowNanoseconds();
    pair.LaunchBoth();
    if (!RunToStep(pair, step, _isCut))
    {
      return;
    }
    if (pair.HasSaid(Side::Edge, "program 1 ended with status"))
    {
      return; // everything there is to interrupt has happened
    }
    if (_ended == POWER)
    {
      pair.CutPower(_side);
      pair.Simulation().RunFor(POWER_OFF_NANOSECONDS);
      pair.Launch(_side);
    }
    else if (!pair.Crash(_side, _ended))
    {
      continue; // it had not started yet
    }
    const std::uint64_t goneNanoseconds = pair.Simulation().NowNanoseconds() - startNanoseconds;
    if (_isCut && goneNanoseconds < LINK_CUT_NANOSECONDS)
    {
      pair.Simulation().RunFor(LINK_CUT_NANOSECONDS - goneNanoseconds);
    }
    pair.RestoreLink();

    bool isReconciled = false;
    for (std::uint64_t waited = 0; !isReconciled && waited < SETTLED_NANOSECONDS_MAX; waited += SECOND)
    {
      pair.Simulation().RunFor(SECOND);
      isReconciled = pair.IsReconciled();
    }
    // Then nothing more comes of it.
    pair.Simulation().RunFor(60 * SECOND);
    if (!isReconciled || !pair.IsReconciled())
    {
      pair.Fail(std::format("seed {}, {} of the {} ended at step {}, link {}: the writes are not there once", SEED,
                            _ended == POWER ? "the power" : _ended, _side == Side::Center ? "center" : "edge", step,
                            _isCut ? "cut" : "whole"));
    }
  }
}

void CrashEach(bool _isCut)
{
  std::uint64_t firstStep = 1;
  for (const Side side : BOTH_SIDES)
  {
    for (const std::string_view ended : ENDED)
    {
      CrashAlong(_isCut, side, ended, firstStep);
      firstStep = firstStep % CRASH_STRIDE + CASE_STRIDE;
    }
  }
}

} // namespace

TEST_CLASS(CrashTests)
{
public:
  TEST_METHOD(AnEndOfAnyServiceLosesNothingAndDoesNothingTwice)
  {
    CrashEach(false);
  }

  TEST_METHOD(AnEndOfAnyServiceAroundACutLinkLosesNothingAndDoesNothingTwice)
  {
    CrashEach(true);
  }
};

} // namespace Neuron::SystemTests
