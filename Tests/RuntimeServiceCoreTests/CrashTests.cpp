// Tests/RuntimeServiceCoreTests/CrashTests.cpp
//
// What the runtime's service promises (Design/Failure.md, "Intents and safe retries"; AGENTS.md R22), tried against
// every fault of a stated set and every pair of them:
//
//   - an intent takes effect at most once, here and on the machine a write was sent on to;
//   - no answer misstates it: *done* only with the effect committed, an answer that says nothing happened only when
//     nothing did, here or there;
//   - work that was owed is done once, and the object is told once.
//
// The faults: the installation ends and starts again before any one record is handed over (the runtime's own crash, and
// the launcher's answer to any other service's), the way to the other machine is closed for one send, and the answer
// to one send is lost after the other machine did the work. The bound: any two of them in one run, at any two places.
// The caller on the other machine asks again, marked, for as long as it is left unsure.
#include "pch.h"

#include "RuntimeServiceCore/RuntimeRecords.h"
#include "Tests/RuntimeServiceCoreTests/Scenario.h"

#include <string>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeServiceCoreTests
{

namespace
{

constexpr std::uint64_t NO_FAULT = 0;

/// One fault: a crash before a step, a send that finds no way, or a send whose answer is lost.
enum class FaultKind : std::uint8_t
{
  Crash,
  LinkDown,
  LostReply
};

struct Fault
{
  FaultKind kind = FaultKind::Crash;
  std::uint64_t place = NO_FAULT; // the step or the send, from 1
};

/// One run of Record(AMOUNT) under these faults, then a long quiet time with the way open, and what held.
[[nodiscard]] Result RunOnce(const App& _app, std::span<const Fault> _faults, bool _isLinkUpAtFirst)
{
  World world;
  world.tallyApp = _app;
  world.isLinkUp = _isLinkUpAtFirst;
  Rig rig(world);
  for (const Fault& fault : _faults)
  {
    switch (fault.kind)
    {
    case FaultKind::Crash:
      rig.crashSteps.insert(fault.place);
      break;
    case FaultKind::LinkDown:
      world.downSends.insert(fault.place);
      break;
    case FaultKind::LostReply:
      world.lostReplies.insert(fault.place);
      break;
    }
  }
  const Settled settled = CallUntilSettled(rig, TALLY, TALLY_INTERFACE, INTENT, Bytes64(static_cast<std::uint64_t>(AMOUNT)));
  world.isLinkUp = true;
  rig.Run(3600 * ONE_SECOND);

  return CheckPromises(world, settled, rig.stepCount);
}

[[nodiscard]] std::wstring Describe(std::span<const Fault> _faults, const Result& _result)
{
  std::wstring text = _result.broken + L" (faults:";
  for (const Fault& fault : _faults)
  {
    text += fault.kind == FaultKind::Crash      ? L" crash before step "
            : fault.kind == FaultKind::LinkDown ? L" no way for send "
                                                : L" lost answer of send ";
    text += std::to_wstring(fault.place);
  }
  return text + L")";
}

/// Every single fault and every pair of them, at every place a run without faults reaches and a few beyond.
/// Under AddressSanitizer a run costs several times what it does without, and the suite has a limit in CI. There every
/// fault is tried alone and with every third of the faults after it, which still puts each fault in both places of a
/// pair. Debug tries every pair, and that is the search that says the promises hold.
#if defined(__SANITIZE_ADDRESS__)
constexpr std::size_t PAIR_STRIDE = 3;
#else
constexpr std::size_t PAIR_STRIDE = 1;
#endif

template <class Expect> void TryEveryPair(const App& _app, bool _isLinkUpAtFirst, Expect _expect)
{
  const Result quiet = RunOnce(_app, {}, _isLinkUpAtFirst);
  Assert::IsTrue(quiet.broken.empty(), quiet.broken.c_str());
  std::vector<Fault> faults;
  // A crash moves what comes after it, so places beyond the quiet run's end are reached too.
  for (std::uint64_t step = 1; step <= quiet.stepCount + 40; ++step)
  {
    faults.push_back({.kind = FaultKind::Crash, .place = step});
  }
  for (std::uint64_t send = 1; send <= quiet.sendCount + 3; ++send)
  {
    faults.push_back({.kind = FaultKind::LinkDown, .place = send});
    faults.push_back({.kind = FaultKind::LostReply, .place = send});
  }
  std::uint64_t runCount = 0;
  for (std::size_t first = 0; first < faults.size(); ++first)
  {
    for (std::size_t second = first; second < faults.size(); second += PAIR_STRIDE)
    {
      // The pair of a fault with itself is that fault alone.
      const std::vector<Fault> pair = first == second ? std::vector{faults[first]} : std::vector{faults[first], faults[second]};
      Result result = RunOnce(_app, pair, _isLinkUpAtFirst);
      _expect(result);
      if (!result.broken.empty())
      {
        Assert::Fail(Describe(pair, result).c_str());
      }
      ++runCount;
    }
  }
  Assert::IsTrue(runCount > 1000, L"the search is as wide as it says");
}

} // namespace

TEST_CLASS(CrashTests)
{
public:
  TEST_METHOD(AnIntentTakesEffectOnceUnderAnyTwoFaults)
  {
    // An app that does not fault is owed *done*: none of these faults leaves the runtime unable to say.
    TryEveryPair(TallyApp, true, [](Result& _result)
                 { Check(_result, _result.answer && _result.answer->outcome == PCode::Outcome::Done, L"the caller was not told done"); });
  }

  TEST_METHOD(AnIntentTakesEffectOnceWhenTheOtherMachineIsAway)
  {
    TryEveryPair(TallyApp, false, [](Result& _result)
                 { Check(_result, _result.answer && _result.answer->outcome == PCode::Outcome::Done, L"the caller was not told done"); });
  }

  TEST_METHOD(AWriteWhoseAnswerComesAfterTheInstancesDeadlineCanBeKept)
  {
    // The post's call ends for the instance at its deadline. The component keeps the post and returns, and only then
    // is the broker's answer here. The keep is taken, and the post, which did go out, takes effect once.
    World world;
    world.tallyApp = TallyApp;
    world.lateSends.insert(1);
    Rig rig(world);
    const Settled settled = CallUntilSettled(rig, TALLY, TALLY_INTERFACE, INTENT, Bytes64(static_cast<std::uint64_t>(AMOUNT)));
    rig.Run(3600 * ONE_SECOND);
    const Result result = CheckPromises(world, settled, rig.stepCount);
    Assert::IsTrue(result.broken.empty(), result.broken.c_str());
    Assert::AreEqual(std::size_t{1}, settled.seen.size(), L"the first answer is one to stop at");
    Assert::IsTrue(settled.answer && settled.answer->outcome == PCode::Outcome::Done && settled.answer->isWorkOwed,
                   L"done, with work owed");
    Assert::AreEqual(AMOUNT, world.ledger.total);
  }

  TEST_METHOD(AnIntentTakesEffectOnceWhenTheComponentKeepsNothing)
  {
    // Whatever the faults, the component is never handed an answer that denies a post the ledger has.
    TryEveryPair(TallyWithoutKeeping, true,
                 [](Result& _result)
                 {
                   Check(_result,
                         !_result.answer || PCode::EffectOf(_result.answer->outcome) != PCode::Effect::None || _result.ledgerTotal == 0,
                         L"the caller was told that nothing happened although the post was made");
                 });
  }

  TEST_METHOD(AFaultedActivationIsAnsweredByWhatItSentUnderAnyTwoFaults)
  {
    // The app faults once the ledger answered it. What it kept or staged is dropped, and the answer says whether a
    // write may have left: *not committed* if none did, and *needs checking* otherwise.
    TryEveryPair(FaultAfterPost, true,
                 [](Result& _result)
                 {
                   const PCode::Outcome owed = _result.ledgerTotal == 0 ? PCode::Outcome::NotCommitted : PCode::Outcome::NeedsChecking;
                   Check(_result, _result.answer && _result.answer->outcome == owed, L"a faulted activation was answered wrongly");
                 });
  }

  TEST_METHOD(AnActivationThatSentNothingIsNotCommittedUnderAnyTwoFaults)
  {
    TryEveryPair(FaultBeforePost, true,
                 [](Result& _result)
                 {
                   Check(_result, _result.answer && _result.answer->outcome == PCode::Outcome::NotCommitted,
                         L"a faulted activation that sent nothing was not answered not committed");
                 });
  }
};

} // namespace Neuron::RuntimeServiceCoreTests
