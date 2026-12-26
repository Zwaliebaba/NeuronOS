// Tests/RuntimeServiceCoreTests/ForgettingTests.cpp
//
// The runtime forgets the records of intents that ended long ago, and what it has forgotten never runs again (ADR-115):
// not after a restart, not after the time floor was lowered, and not when a copy of the request comes late, in any order
// of the three. The store is the world's stand-in, which judges a forgetting as the store does.
#include "pch.h"
#include "Tests/RuntimeServiceCoreTests/Scenario.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeServiceCoreTests
{

namespace
{

constexpr std::uint64_t END_SECONDS = 30;
constexpr std::uint64_t SKEW_SECONDS = 20;
constexpr std::uint64_t KEEP_SECONDS = 40;
constexpr std::uint64_t EVERY_SECONDS = 5;

[[nodiscard]] RuntimeServiceCore::RuntimeSettings ForgetfulSettings() noexcept
{
  RuntimeServiceCore::RuntimeSettings settings;
  settings.skewSeconds = SKEW_SECONDS;
  settings.keepRecordsSeconds = KEEP_SECONDS;
  settings.forgetFirstNanoseconds = ONE_SECOND;
  settings.forgetEveryNanoseconds = EVERY_SECONDS * ONE_SECOND;
  return settings;
}

[[nodiscard]] bool IsStillUnknown(const CallerAnswer& _answer) noexcept
{
  return _answer.outcome == PCode::Outcome::NeedsChecking && _answer.detail == static_cast<std::uint32_t>(PCode::Detail::StillUnknown);
}

/// A receiver, and one intent it is sent.
struct Receiver
{
  World world;
  Rig rig;
  std::uint64_t startedAtNanoseconds;
  std::uint64_t endsAtNanoseconds;

  explicit Receiver(const App& _app = TallyApp)
    : world(),
      rig(world, ForgetfulSettings()),
      startedAtNanoseconds(rig.WallNanoseconds()),
      endsAtNanoseconds(startedAtNanoseconds + END_SECONDS * ONE_SECOND)
  {
    world.tallyApp = _app;
  }

  [[nodiscard]] CallerAnswer Ask(const Encoding::ServeCall& _call)
  {
    const std::uint64_t call = rig.Serve(_call, 10 * ONE_SECOND);
    rig.Run(12 * ONE_SECOND);
    const CallerAnswer* const answer = rig.AnswerOf(call);
    Assert::IsTrue(answer != nullptr, L"every call is answered by its deadline");
    return *answer;
  }
  [[nodiscard]] Encoding::ServeCall Call(const Encoding::CallPurpose& _purpose) const
  {
    return CallFor(TALLY, TALLY_INTERFACE, RECORD, _purpose, Bytes64(static_cast<std::uint64_t>(AMOUNT)));
  }
  [[nodiscard]] Encoding::ServeCall First(const Crypto::Hash256& _intent, std::uint64_t _endsAtNanoseconds) const
  {
    return Call(Encoding::FirstSend{.intent = _intent, .endsAtNanoseconds = _endsAtNanoseconds});
  }
  [[nodiscard]] Encoding::ServeCall First() const
  {
    return First(INTENT, endsAtNanoseconds);
  }
  [[nodiscard]] Encoding::ServeCall Again() const
  {
    return Call(Encoding::Retry{.intent = INTENT, .endsAtNanoseconds = endsAtNanoseconds, .boundTo = EDGE});
  }
  [[nodiscard]] Encoding::ServeCall LookUp() const
  {
    return Call(Encoding::LookUp{.intent = INTENT, .endsAtNanoseconds = endsAtNanoseconds, .boundTo = EDGE});
  }
  /// To this many seconds after the end of the intent.
  void PassTo(std::uint64_t _secondsAfterTheEnd)
  {
    const std::uint64_t until = endsAtNanoseconds + _secondsAfterTheEnd * ONE_SECOND;
    if (rig.WallNanoseconds() < until)
    {
      rig.PassQuietly(until - rig.WallNanoseconds());
    }
  }
  /// Past the end, the skew and the time a record stays, and two looks of the runtime further.
  void PassUntilForgotten()
  {
    PassTo(SKEW_SECONDS + KEEP_SECONDS + 2 * EVERY_SECONDS + 2);
  }
  /// The time floor is lowered, to a second after this receiver started: long before the intent's end.
  void LowerTheFloor()
  {
    if (rig.WallNanoseconds() > startedAtNanoseconds + ONE_SECOND)
    {
      rig.PutClockBack(rig.WallNanoseconds() - startedAtNanoseconds - ONE_SECOND);
    }
  }
  [[nodiscard]] bool HasRecord() const
  {
    return world.kept.contains(RuntimeServiceCore::ActivationRecordName(INTENT));
  }
  [[nodiscard]] std::uint64_t EndSeconds() const
  {
    return endsAtNanoseconds / ONE_SECOND + (endsAtNanoseconds % ONE_SECOND == 0 ? 0 : 1);
  }
};

} // namespace

TEST_CLASS(ForgettingTests)
{
public:
  TEST_METHOD(ARecordStaysForItsTimeAndThenGoesWithTheMarkOverIt)
  {
    Receiver receiver;
    Assert::IsTrue(receiver.Ask(receiver.First()).outcome == PCode::Outcome::Done, L"the write is done");
    Assert::IsTrue(receiver.world.served.contains(INTENT), L"and the store has the served intent");

    // Past the end and the skew a lookup is still told what happened: that is what the record stays for.
    receiver.PassTo(SKEW_SECONDS + KEEP_SECONDS - 2 * EVERY_SECONDS);
    Assert::IsTrue(receiver.world.served.contains(INTENT), L"the record stays for its time");
    Assert::AreEqual(std::uint64_t{0}, receiver.world.forgetCount, L"nothing is forgotten before");
    Assert::IsTrue(receiver.Ask(receiver.LookUp()).outcome == PCode::Outcome::Done, L"a lookup is told what happened");

    receiver.PassUntilForgotten();
    Assert::IsFalse(receiver.world.served.contains(INTENT), L"the served intent is forgotten");
    Assert::IsFalse(receiver.HasRecord(), L"and so is the activation's record");
    Assert::AreEqual(receiver.EndSeconds(), receiver.world.forgottenThroughSeconds, L"the mark is the end of what went");
    Assert::AreEqual(std::uint64_t{1}, receiver.world.forgetCount, L"it went in one record of the store");

    const std::size_t startedBefore = receiver.world.started.size();
    Assert::IsTrue(IsStillUnknown(receiver.Ask(receiver.LookUp())), L"a lookup is told that nobody knows any more");
    Assert::IsTrue(receiver.Ask(receiver.Again()).outcome == PCode::Outcome::NeedsChecking, L"a late copy is not run");
    Assert::AreEqual(startedBefore, receiver.world.started.size(), L"and no instance is started for either");
    // With nothing left to forget, the store is not asked again.
    receiver.rig.PassQuietly(10 * EVERY_SECONDS * ONE_SECOND);
    Assert::AreEqual(std::uint64_t{1}, receiver.world.forgetCount);
  }

  TEST_METHOD(WhatWasForgottenNeverRunsAgainInAnyOrderOfRestartLoweredFloorAndLateCopy)
  {
    // Every sequence of four steps, each a restart, a lowering of the time floor or a copy of the request arriving:
    // 81 of them. A copy is a first send or a retry by turns.
    constexpr std::size_t STEPS = 4;
    constexpr std::size_t SEQUENCES = 81;
    for (std::size_t sequence = 0; sequence < SEQUENCES; ++sequence)
    {
      Receiver receiver;
      Assert::IsTrue(receiver.Ask(receiver.First()).outcome == PCode::Outcome::Done, L"the write is done");
      receiver.PassUntilForgotten();
      Assert::IsFalse(receiver.world.served.contains(INTENT) || receiver.HasRecord(), L"it is forgotten");
      const std::size_t startedBefore = receiver.world.started.size();
      const std::size_t versionsBefore = receiver.world.VersionCount(TALLY);
      const auto totalBefore = receiver.world.ledger.total;
      std::string steps;
      std::size_t rest = sequence;
      std::size_t copyCount = 0;
      for (std::size_t step = 0; step < STEPS; ++step, rest /= 3)
      {
        switch (rest % 3)
        {
        case 0:
          steps += "restart, ";
          receiver.rig.Crash();
          receiver.rig.Run(ONE_SECOND);
          break;
        case 1:
          steps += "lowered floor, ";
          receiver.LowerTheFloor();
          break;
        default:
        {
          steps += "copy, ";
          const CallerAnswer answer = receiver.Ask(copyCount++ % 2 == 0 ? receiver.First() : receiver.Again());
          Assert::IsTrue(answer.outcome == PCode::Outcome::NeedsChecking,
                         std::format(L"a copy was answered {} after: {}", static_cast<std::uint32_t>(answer.outcome),
                                     std::wstring(steps.begin(), steps.end()))
                           .c_str());
          break;
        }
        }
      }
      const std::wstring after(steps.begin(), steps.end());
      Assert::AreEqual(startedBefore, receiver.world.started.size(), (L"an instance was started after: " + after).c_str());
      Assert::AreEqual(versionsBefore, receiver.world.VersionCount(TALLY), (L"a version was written after: " + after).c_str());
      Assert::IsTrue(totalBefore == receiver.world.ledger.total, (L"the ledger was posted to again after: " + after).c_str());
    }
  }

  TEST_METHOD(WithoutTheMarkALoweredFloorWouldRunItAgain)
  {
    // What the test above rests on: the mark is all that holds the copy off, so a store that lost it lets the copy in.
    Receiver receiver;
    Assert::IsTrue(receiver.Ask(receiver.First()).outcome == PCode::Outcome::Done);
    receiver.PassUntilForgotten();
    const std::size_t startedBefore = receiver.world.started.size();
    receiver.world.forgottenThroughSeconds = 0;
    receiver.rig.Crash();
    receiver.rig.Run(ONE_SECOND);
    receiver.LowerTheFloor();
    Assert::IsTrue(receiver.Ask(receiver.First()).outcome == PCode::Outcome::Done, L"nothing tells this copy from a first request");
    Assert::IsTrue(receiver.world.started.size() > startedBefore);
  }

  TEST_METHOD(AnActivationThatSentAWriteAndHasNoAnswerIsNeverForgotten)
  {
    Receiver receiver(FaultAfterPost);
    Assert::IsTrue(receiver.Ask(receiver.First()).outcome == PCode::Outcome::NeedsChecking, L"the post was made and the component faulted");
    Assert::IsTrue(receiver.HasRecord(), L"the activation's record notes the write");
    receiver.PassUntilForgotten();
    receiver.rig.PassQuietly(20 * EVERY_SECONDS * ONE_SECOND);
    Assert::IsTrue(receiver.HasRecord(), L"what it sent may have happened, and the record is all that says so");
    Assert::AreEqual(std::uint64_t{0}, receiver.world.forgetCount);
    Assert::IsTrue(IsStillUnknown(receiver.Ask(receiver.LookUp())));
    receiver.rig.Crash();
    receiver.rig.Run(ONE_SECOND);
    receiver.rig.PassQuietly(4 * EVERY_SECONDS * ONE_SECOND);
    Assert::IsTrue(receiver.HasRecord(), L"also after a start");
  }

  TEST_METHOD(AStoredNeverIsForgottenWithTheMarkOverItToo)
  {
    // Nothing came, and after the end and the skew a lookup is told that it never happens. That answer is a record of the
    // runtime's alone. If it went without the mark, a first send that comes after a lowered floor would run.
    Receiver receiver;
    receiver.PassTo(SKEW_SECONDS + 2);
    const CallerAnswer never = receiver.Ask(receiver.LookUp());
    Assert::IsTrue(never.outcome == PCode::Outcome::NotCommitted &&
                   never.detail == static_cast<std::uint32_t>(PCode::Detail::NeverHappened));
    Assert::IsTrue(receiver.HasRecord(), L"the answer is stored");
    receiver.PassUntilForgotten();
    Assert::IsFalse(receiver.HasRecord(), L"and forgotten after its time");
    Assert::AreEqual(receiver.EndSeconds(), receiver.world.forgottenThroughSeconds, L"with the mark over it");
    receiver.LowerTheFloor();
    Assert::IsTrue(receiver.Ask(receiver.First()).outcome == PCode::Outcome::NeedsChecking,
                   L"what was told never to happen does not happen");
    Assert::IsTrue(receiver.world.started.empty());
  }

  TEST_METHOD(AClockThatWasAheadByLessThanRecordsStayShutsNothingOut)
  {
    // The mark is always further back than the skew and the time records stay. So after a clock that ran ahead by up to
    // that much is put right, every honest request ends after the mark.
    Receiver receiver;
    Assert::IsTrue(receiver.Ask(receiver.First()).outcome == PCode::Outcome::Done);
    receiver.PassUntilForgotten();
    receiver.rig.PutClockBack((SKEW_SECONDS + KEEP_SECONDS) * ONE_SECOND);
    Assert::IsTrue(receiver.rig.WallNanoseconds() / ONE_SECOND >= receiver.world.forgottenThroughSeconds,
                   L"the time is not behind the mark");
    const CallerAnswer honest = receiver.Ask(receiver.First(NameOf(10, 2), receiver.rig.WallNanoseconds() + END_SECONDS * ONE_SECOND));
    Assert::IsTrue(honest.outcome == PCode::Outcome::Done, L"a request that is made now is run");
  }

  TEST_METHOD(AClockThatWasFurtherAheadShutsOutOnlyWhatEndsByTheMark)
  {
    Receiver receiver;
    Assert::IsTrue(receiver.Ask(receiver.First()).outcome == PCode::Outcome::Done);
    receiver.PassUntilForgotten();
    receiver.LowerTheFloor();
    const std::size_t startedBefore = receiver.world.started.size();
    // The mark is the end of the forgotten intent. A request that ends by it is refused, since it may be the forgotten one.
    Assert::IsTrue(receiver.Ask(receiver.First(NameOf(10, 2), receiver.endsAtNanoseconds)).outcome == PCode::Outcome::NeedsChecking);
    Assert::AreEqual(startedBefore, receiver.world.started.size());
    // One that ends a second later is run: the device refuses for no longer than until the mark.
    Assert::IsTrue(receiver.Ask(receiver.First(NameOf(10, 3), receiver.endsAtNanoseconds + ONE_SECOND)).outcome == PCode::Outcome::Done);
  }
};

} // namespace Neuron::RuntimeServiceCoreTests
