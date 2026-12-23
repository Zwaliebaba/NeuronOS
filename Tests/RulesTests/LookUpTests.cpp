// Tests/RulesTests/LookUpTests.cpp: what a receiver says became of an intent (ADR-116).
#include "pch.h"
#include "Rules/LookUp.h"

#include <cstdint>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RulesTests
{

namespace
{

using Rules::LookUpDecision;
using Rules::ReceiverRole;

constexpr std::uint64_t END = 1000;
constexpr std::uint64_t SKEW = 50;
constexpr std::uint64_t LONGEST_END = 500;
constexpr std::uint64_t PAST_BOTH = END + SKEW + 1;

[[nodiscard]] Crypto::Hash256 Contents(std::uint8_t _fill)
{
  Crypto::Hash256 hash{};
  hash.fill(_fill);
  return hash;
}

/// A receiver that may say that the intent never happens. Each test takes one thing away.
struct Asked
{
  Rules::LookUpRequest request{.fingerprint = Contents(1), .endSeconds = END};
  Rules::IntentTrace trace;
  ReceiverRole role = ReceiverRole::Bound;
  bool isCallerAllowed = true;
  Rules::ReceiverTime time{.nowSeconds = PAST_BOTH, .longestEndSeconds = LONGEST_END, .forgottenThroughSeconds = END - 1};
};

void Expect(LookUpDecision _decision, const Asked& _asked)
{
  Assert::AreEqual(static_cast<int>(_decision), static_cast<int>(Rules::JudgeLookUp(_asked.request, _asked.trace, _asked.role,
                                                                                    _asked.isCallerAllowed, _asked.time, SKEW)));
}

} // namespace

TEST_CLASS(LookUpTests)
{
public:
  TEST_METHOD(ItNeverHappensWhenEveryConditionHolds)
  {
    Expect(LookUpDecision::CloseThenNever, {});
  }

  TEST_METHOD(NotBeforeTheEndAndTheSkewHavePassed)
  {
    for (const std::uint64_t now : {std::uint64_t{0}, END - 1, END, END + 1, END + SKEW})
    {
      Asked asked;
      asked.time.nowSeconds = now;
      Expect(LookUpDecision::StillUnknown, asked);
    }
    // An end so late that the sum has no room is never past.
    Asked asked;
    asked.request.endSeconds = UINT64_MAX - 1;
    asked.time.nowSeconds = UINT64_MAX;
    Expect(LookUpDecision::StillUnknown, asked);
  }

  TEST_METHOD(OnlyFromTheReceiverItIsBoundTo)
  {
    for (const ReceiverRole role : {ReceiverRole::Heir, ReceiverRole::Other})
    {
      Asked asked;
      asked.role = role;
      Expect(LookUpDecision::StillUnknown, asked);
      // Whoever holds the answer can give it.
      asked.trace.record = {.isHeld = true, .fingerprint = Contents(1)};
      Expect(LookUpDecision::AnswerFromRecord, asked);
    }
  }

  TEST_METHOD(NotWhenItMayHaveBeenForgotten)
  {
    for (const std::uint64_t forgotten : {END, END + 1})
    {
      Asked asked;
      asked.time.forgottenThroughSeconds = forgotten;
      Expect(LookUpDecision::StillUnknown, asked);
    }
  }

  TEST_METHOD(NotWhenItWasBegun)
  {
    Asked asked;
    asked.trace.isOpen = true;
    Expect(LookUpDecision::StillUnknown, asked);
    asked.trace.record = {.isHeld = true, .fingerprint = Contents(1)};
    Expect(LookUpDecision::AnswerFromRecord, asked);
  }

  TEST_METHOD(AStoredAnswerIsGivenAtAnyTimeAndForTheSameContentsOnly)
  {
    for (const std::uint64_t now : {std::uint64_t{0}, END, PAST_BOTH})
    {
      Asked asked;
      asked.time.nowSeconds = now;
      asked.trace.record = {.isHeld = true, .fingerprint = Contents(1)};
      Expect(LookUpDecision::AnswerFromRecord, asked);
      asked.trace.record.fingerprint = Contents(2);
      Expect(LookUpDecision::RejectDifferent, asked);
    }
  }

  TEST_METHOD(ACallerThatIsNotAllowedLearnsNothing)
  {
    Asked asked;
    asked.isCallerAllowed = false;
    Expect(LookUpDecision::RejectCaller, asked);
    for (const std::uint8_t contents : {std::uint8_t{1}, std::uint8_t{2}})
    {
      asked.trace.record = {.isHeld = true, .fingerprint = Contents(contents)};
      Expect(LookUpDecision::RejectCaller, asked);
    }
  }
};

} // namespace Neuron::RulesTests
