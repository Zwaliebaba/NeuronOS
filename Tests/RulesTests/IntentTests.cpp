// Tests/RulesTests/IntentTests.cpp
//
// Known answers for an intent at its receiver and at its caller (Design/Failure.md, "Intents"; ADR-032).
#include "pch.h"
#include "Tests/RulesTests/LogWorld.h"
#include "Rules/Intent.h"

#include <cstdint>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RulesTests
{

namespace
{

using Rules::IntentDecision;
using Rules::ReceiverRole;

constexpr Rules::ReceiverTime AT_100{100, 1000, 0};

[[nodiscard]] Rules::IntentRequest Request(std::uint32_t _fingerprint, std::uint64_t _endSeconds, bool _isMarkedRetry = false) noexcept
{
  return Rules::IntentRequest{Id(_fingerprint), _endSeconds, _isMarkedRetry};
}

} // namespace

TEST_CLASS(IntentTests)
{
public:
  TEST_METHOD(TheBoundReceiverStartsARequestItHasNoRecordOf)
  {
    Assert::IsTrue(Rules::JudgeRequest(Request(1, 200), {}, ReceiverRole::Bound, true, AT_100) == IntentDecision::Start);
    // A retry too: the first copy may never have arrived.
    Assert::IsTrue(Rules::JudgeRequest(Request(1, 200, true), {}, ReceiverRole::Bound, true, AT_100) == IntentDecision::Start);
    // The end is included.
    Assert::IsTrue(Rules::JudgeRequest(Request(1, 100), {}, ReceiverRole::Bound, true, AT_100) == IntentDecision::Start);
  }

  TEST_METHOD(ARecordAnswersTheSameRequestAndRejectsADifferentOne)
  {
    const Rules::IntentRecord record{true, Id(1)};
    Assert::IsTrue(Rules::JudgeRequest(Request(1, 200), record, ReceiverRole::Bound, true, AT_100) == IntentDecision::AnswerFromRecord);
    Assert::IsTrue(Rules::JudgeRequest(Request(2, 200), record, ReceiverRole::Bound, true, AT_100) == IntentDecision::RejectDifferent);
    // The record answers after the end as well, for as long as it is kept.
    Assert::IsTrue(Rules::JudgeRequest(Request(1, 50), record, ReceiverRole::Bound, true, AT_100) == IntentDecision::AnswerFromRecord);
    // And it answers nobody who may not ask.
    Assert::IsTrue(Rules::JudgeRequest(Request(1, 200), record, ReceiverRole::Bound, false, AT_100) == IntentDecision::RejectCaller);
  }

  TEST_METHOD(ARequestPastItsEndIsNotStarted)
  {
    Assert::IsTrue(Rules::JudgeRequest(Request(1, 99), {}, ReceiverRole::Bound, true, AT_100) == IntentDecision::NeedsChecking);
  }

  TEST_METHOD(AnEndFurtherAheadThanTheReceiverKeepsRecordsIsRejected)
  {
    Assert::IsTrue(Rules::JudgeRequest(Request(1, 1100), {}, ReceiverRole::Bound, true, AT_100) == IntentDecision::Start);
    Assert::IsTrue(Rules::JudgeRequest(Request(1, 1101), {}, ReceiverRole::Bound, true, AT_100) == IntentDecision::RejectEnd);
  }

  TEST_METHOD(AReceiverTheIntentIsNotBoundToNeverRunsARetry)
  {
    Assert::IsTrue(Rules::JudgeRequest(Request(1, 200), {}, ReceiverRole::Heir, true, AT_100) == IntentDecision::Start);
    Assert::IsTrue(Rules::JudgeRequest(Request(1, 200, true), {}, ReceiverRole::Heir, true, AT_100) == IntentDecision::NeedsChecking);
    Assert::IsTrue(Rules::JudgeRequest(Request(1, 200), {}, ReceiverRole::Other, true, AT_100) == IntentDecision::RejectReceiver);
    Assert::IsTrue(Rules::JudgeRequest(Request(1, 200, true), {}, ReceiverRole::Other, true, AT_100) == IntentDecision::NeedsChecking);
  }

  TEST_METHOD(ARecordIsForgottenOnlyOnceItsEndAndTheSkewHavePassed)
  {
    Assert::IsFalse(Rules::MayForget(200, 230, 30));
    Assert::IsTrue(Rules::MayForget(200, 231, 30));
    Assert::IsFalse(Rules::MayForget(200, 100, 30));
  }

  TEST_METHOD(WhatWasForgottenIsNotStartedAgainWhenTimeMovesBack)
  {
    // The receiver forgot a record that ended at 200. A lowering of the time floor then takes its time back to 150.
    // Without the mark the request would look new and inside its end.
    const std::uint64_t mark = Rules::ForgottenThroughAfter(0, 200);
    Assert::IsTrue(mark == 200 && Rules::ForgottenThroughAfter(mark, 120) == 200);
    const Rules::ReceiverTime after{150, 1000, mark};
    Assert::IsTrue(Rules::JudgeRequest(Request(1, 200, true), {}, ReceiverRole::Bound, true, after) == IntentDecision::NeedsChecking);
    Assert::IsTrue(Rules::JudgeRequest(Request(1, 180), {}, ReceiverRole::Bound, true, after) == IntentDecision::NeedsChecking);
    Assert::IsTrue(Rules::JudgeRequest(Request(2, 201), {}, ReceiverRole::Bound, true, after) == IntentDecision::Start);
  }

  TEST_METHOD(TheCallerRetriesUntilTheEndAndNeverGuessesAfterIt)
  {
    using Rules::AttemptEnd;
    using Rules::CallerStep;
    Rules::IntentProgress progress;
    Assert::IsTrue(Rules::NextStep(progress, 100, 200) == CallerStep::SendFirst);
    // Nothing left the device: it is still a first attempt, and after the end it is safe to give up.
    progress = Rules::AfterAttempt(progress, AttemptEnd::Unreachable);
    Assert::IsTrue(Rules::NextStep(progress, 150, 200) == CallerStep::SendFirst);
    Assert::IsTrue(Rules::NextStep(progress, 201, 200) == CallerStep::GiveUp);
    // Something may have left: every later attempt is a retry, and after the end the outcome needs checking.
    progress = Rules::AfterAttempt(progress, AttemptEnd::TimedOut);
    Assert::IsTrue(Rules::NextStep(progress, 200, 200) == CallerStep::SendRetry);
    Assert::IsTrue(Rules::NextStep(progress, 201, 200) == CallerStep::NeedsChecking);
    progress = Rules::AfterAttempt(progress, AttemptEnd::Unreachable);
    Assert::IsTrue(Rules::NextStep(progress, 150, 200) == CallerStep::SendRetry);
    // A caller that restarted does not know what it sent.
    Assert::IsTrue(Rules::NextStep(Rules::AfterRestart({}), 150, 200) == CallerStep::SendRetry);
    Assert::IsTrue(Rules::NextStep(Rules::AfterRestart({}), 201, 200) == CallerStep::NeedsChecking);
  }
};

} // namespace Neuron::RulesTests
