// Tests/PCodeTests/OutcomeTests.cpp
//
// The numbers of the outcomes, their effects, the details and the kinds of fault, written out a second time from
// Design/Failure.md and Design/Components.md.
#include "pch.h"
#include "PCode/Fault.h"
#include "PCode/Outcome.h"

#include <cstdint>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::PCodeTests
{

namespace
{

void ExpectOutcome(PCode::Outcome _outcome, std::uint32_t _number, PCode::Effect _effect)
{
  Assert::AreEqual<std::uint32_t>(_number, static_cast<std::uint32_t>(_outcome));
  Assert::IsTrue(PCode::EffectOf(_outcome) == _effect);
}

} // namespace

TEST_CLASS(OutcomeTests)
{
public:
  TEST_METHOD(OutcomesAreNumberedInTheOrderOfTheFailureTable)
  {
    using PCode::Effect;
    using PCode::Outcome;
    ExpectOutcome(Outcome::Done, 1, Effect::Done);
    ExpectOutcome(Outcome::NotYetSynced, 2, Effect::Done);
    ExpectOutcome(Outcome::NotConfirmed, 3, Effect::Unknown);
    ExpectOutcome(Outcome::WaitingForApproval, 4, Effect::None);
    ExpectOutcome(Outcome::NotAvailableOffline, 5, Effect::None);
    ExpectOutcome(Outcome::NotCommitted, 6, Effect::None);
    ExpectOutcome(Outcome::Conflict, 7, Effect::None);
    ExpectOutcome(Outcome::Busy, 8, Effect::None);
    ExpectOutcome(Outcome::Unreachable, 9, Effect::None);
    ExpectOutcome(Outcome::Rejected, 10, Effect::None);
    ExpectOutcome(Outcome::UnsupportedVersion, 11, Effect::None);
    ExpectOutcome(Outcome::NotTrusted, 12, Effect::None);
    ExpectOutcome(Outcome::TimedOut, 13, Effect::Unknown);
    ExpectOutcome(Outcome::NeedsChecking, 14, Effect::Unknown);
    Assert::AreEqual<std::uint32_t>(1u, PCode::OUTCOME_FIRST);
    Assert::AreEqual<std::uint32_t>(14u, PCode::OUTCOME_LAST);
  }

  TEST_METHOD(ANumberThatIsNoOutcomePromisesNothing)
  {
    Assert::IsTrue(PCode::EffectOf(static_cast<PCode::Outcome>(0)) == PCode::Effect::Unknown);
    Assert::IsTrue(PCode::EffectOf(static_cast<PCode::Outcome>(15)) == PCode::Effect::Unknown);
  }

  TEST_METHOD(DetailsAreNumberedAsTheDesignListsThem)
  {
    using PCode::Detail;
    Assert::AreEqual<std::uint32_t>(0u, static_cast<std::uint32_t>(Detail::None));
    Assert::AreEqual<std::uint32_t>(1u, static_cast<std::uint32_t>(Detail::NoSuchHandle));
    Assert::AreEqual<std::uint32_t>(2u, static_cast<std::uint32_t>(Detail::WrongInterface));
    Assert::AreEqual<std::uint32_t>(3u, static_cast<std::uint32_t>(Detail::Closed));
    Assert::AreEqual<std::uint32_t>(4u, static_cast<std::uint32_t>(Detail::OutOfOrder));
    Assert::AreEqual<std::uint32_t>(5u, static_cast<std::uint32_t>(Detail::Unresolved));
    Assert::AreEqual<std::uint32_t>(6u, static_cast<std::uint32_t>(Detail::NothingToRetry));
    Assert::AreEqual<std::uint32_t>(7u, static_cast<std::uint32_t>(Detail::RetryDiffers));
    Assert::AreEqual<std::uint32_t>(8u, static_cast<std::uint32_t>(Detail::BadValue));
    Assert::AreEqual<std::uint32_t>(9u, static_cast<std::uint32_t>(Detail::TooLarge));
    Assert::AreEqual<std::uint32_t>(10u, static_cast<std::uint32_t>(Detail::ResultTooLarge));
    Assert::AreEqual<std::uint32_t>(11u, static_cast<std::uint32_t>(Detail::CapabilityInvalid));
    Assert::AreEqual<std::uint32_t>(12u, static_cast<std::uint32_t>(Detail::CapabilityExpired));
    Assert::AreEqual<std::uint32_t>(13u, static_cast<std::uint32_t>(Detail::CapabilityRevoked));
    Assert::AreEqual<std::uint32_t>(14u, static_cast<std::uint32_t>(Detail::Faulted));
    Assert::AreEqual<std::uint32_t>(15u, static_cast<std::uint32_t>(Detail::NotPublished));
    Assert::AreEqual<std::uint32_t>(16u, static_cast<std::uint32_t>(Detail::LinkMismatch));
    Assert::AreEqual<std::uint32_t>(17u, static_cast<std::uint32_t>(Detail::NeverHappened));
    Assert::AreEqual<std::uint32_t>(18u, static_cast<std::uint32_t>(Detail::StillUnknown));
    Assert::AreEqual<std::uint32_t>(19u, static_cast<std::uint32_t>(Detail::RetryAllowed));
    Assert::AreEqual<std::uint32_t>(20u, static_cast<std::uint32_t>(Detail::RestsOnItsWord));
    Assert::AreEqual<std::uint32_t>(256u, PCode::DETAIL_FIRST_OF_AN_INTERFACE);
  }

  TEST_METHOD(AResultWordIsTheOutcomeBelowAndTheDetailAbove)
  {
    Assert::AreEqual<std::uint64_t>(0x0000000000000001u, PCode::MakeResultWord(PCode::Outcome::Done, 0));
    Assert::AreEqual<std::uint64_t>(0x000000040000000Au, PCode::MakeResultWord(PCode::Outcome::Rejected, 4));
    Assert::AreEqual<std::uint64_t>(0xFFFFFFFF0000000Eu, PCode::MakeResultWord(PCode::Outcome::NeedsChecking, 0xFFFFFFFFu));
  }

  TEST_METHOD(FaultKindsAreNumberedAsTheDesignListsThem)
  {
    using PCode::FaultKind;
    Assert::AreEqual<std::uint32_t>(0u, static_cast<std::uint32_t>(FaultKind::None));
    Assert::AreEqual<std::uint32_t>(1u, static_cast<std::uint32_t>(FaultKind::OutsideMemory));
    Assert::AreEqual<std::uint32_t>(2u, static_cast<std::uint32_t>(FaultKind::ReadOnlyMemory));
    Assert::AreEqual<std::uint32_t>(3u, static_cast<std::uint32_t>(FaultKind::DivisionByZero));
    Assert::AreEqual<std::uint32_t>(4u, static_cast<std::uint32_t>(FaultKind::FrameSlotsExceeded));
    Assert::AreEqual<std::uint32_t>(5u, static_cast<std::uint32_t>(FaultKind::BadFunctionPointer));
    Assert::AreEqual<std::uint32_t>(6u, static_cast<std::uint32_t>(FaultKind::CallBack));
    Assert::AreEqual<std::uint32_t>(7u, static_cast<std::uint32_t>(FaultKind::Stopped));
  }
};

} // namespace Neuron::PCodeTests
