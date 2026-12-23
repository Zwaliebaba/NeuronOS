// Tests/EncodingTests/CallRecordTests.cpp: calls, answers, and what a receiver keeps of a request.
#include "pch.h"
#include "Encoding/AnswerRecord.h"
#include "Encoding/CallRecord.h"
#include "Tests/EncodingTests/SampleValues.h"
#include "Tests/EncodingTests/Samples.h"

#include <cstdint>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::AnswerRecord;
using Encoding::CallRecord;
using Encoding::EncodingFault;
using PCode::Outcome;

[[nodiscard]] Encoding::MachineRoute SampleRoute()
{
  return {.signer = Signer(),
          .place = {},
          .receiver = Name(0x77),
          .signedAtNanoseconds = START_NANOSECONDS,
          .timeLeftNanoseconds = 5'000'000'000u,
          .answerBytesMax = 65536,
          .capability = {.object = Name(0x73), .delegation = {}},
          .passedHandles = {}};
}

[[nodiscard]] CallRecord MachineRead()
{
  return {.interfaceHash = Name(0x71),
          .operation = 3,
          .purpose = Encoding::ReadPurpose{},
          .evidence = Encoding::EvidencePolicy::Yours,
          .route = SampleRoute(),
          .values = {5, 0, 0, 0}};
}

[[nodiscard]] CallRecord MachineRetry()
{
  CallRecord call = MachineRead();
  call.purpose = Encoding::Retry{.intent = Name(0x72), .endsAtNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS, .boundTo = Name(0x77)};
  call.route.capability = {.object = Name(0x74), .delegation = Encoding::Delegation{.token = Name(0x75), .hostingDecision = Name(0x76)}};
  call.route.passedHandles = {{.object = Name(0x73), .delegation = {}}};
  return call;
}

[[nodiscard]] CallRecord MachineLookUp()
{
  CallRecord call = MachineRetry();
  call.purpose = Encoding::LookUp{.intent = Name(0x72), .endsAtNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS, .boundTo = Name(0x77)};
  return call;
}

[[nodiscard]] CallRecord MachineFirstSend()
{
  CallRecord call = MachineRetry();
  call.purpose = Encoding::FirstSend{.intent = Name(0x72), .endsAtNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS};
  call.route.place = Encoding::ChainPlace{.number = 8, .previous = Name(0x61)};
  return call;
}

[[nodiscard]] AnswerRecord Answer(Outcome _outcome)
{
  return {.outcome = _outcome, .detail = 0, .isWorkOwed = false, .handles = {}, .values = {}};
}

void RequireCall(std::string_view _hex, std::string_view _nameHex, const CallRecord& _call)
{
  RequireSample(_hex, _nameHex, Crypto::HashKind::Call, _call, Encoding::WriteCallRecord, Encoding::ReadCallRecord);
}

void RequireAnswer(std::string_view _hex, const AnswerRecord& _answer)
{
  RequireSample(_hex, _answer, Encoding::WriteAnswerRecord, Encoding::ReadAnswerRecord);
}

void RequireRefused(EncodingFault _fault, const CallRecord& _call)
{
  RequireFault(_fault, Encoding::WriteCallRecord(_call));
}

} // namespace

TEST_CLASS(CallRecordTests)
{
public:
  TEST_METHOD(CallsToAnotherMachine)
  {
    RequireCall(SAMPLE_MACHINE_READ, SAMPLE_MACHINE_READ_HASH, MachineRead());
    RequireCall(SAMPLE_MACHINE_FIRST_SEND, SAMPLE_MACHINE_FIRST_SEND_HASH, MachineFirstSend());
    RequireCall(SAMPLE_MACHINE_RETRY, SAMPLE_MACHINE_RETRY_HASH, MachineRetry());
    RequireCall(SAMPLE_MACHINE_LOOK_UP, SAMPLE_MACHINE_LOOK_UP_HASH, MachineLookUp());
  }

  TEST_METHOD(OnlyTheFirstSendOfAnIntentIsOnTheSignersChain)
  {
    CallRecord call = MachineFirstSend();
    call.route.place.reset();
    RequireRefused(EncodingFault::Contradiction, call);
    for (CallRecord other : {MachineRead(), MachineRetry(), MachineLookUp()})
    {
      other.route.place = Encoding::ChainPlace{.number = 8, .previous = Name(0x61)};
      RequireRefused(EncodingFault::Contradiction, other);
    }
  }

  TEST_METHOD(ACallLeavesNothingUnsaid)
  {
    CallRecord call = MachineRead();
    call.route.capability.object = {};
    RequireRefused(EncodingFault::NameMissing, call);
    call = MachineRetry();
    call.route.passedHandles[0].object = {};
    RequireRefused(EncodingFault::NameMissing, call);
    call = MachineRead();
    call.evidence = static_cast<Encoding::EvidencePolicy>(0);
    RequireRefused(EncodingFault::UnknownNumber, call);
    call = MachineRead();
    call.route.timeLeftNanoseconds = 0;
    RequireRefused(EncodingFault::TimeOutOfRange, call);
    call = MachineRead();
    call.route.receiver = {};
    RequireRefused(EncodingFault::NameMissing, call);
  }

  TEST_METHOD(ALookUpNamesWhoTheIntentIsBoundTo)
  {
    CallRecord call = MachineLookUp();
    call.purpose = Encoding::LookUp{.intent = Name(0x72), .endsAtNanoseconds = START_NANOSECONDS, .boundTo = {}};
    RequireRefused(EncodingFault::NameMissing, call);
    // Another device may be asked than the one the intent is bound to, such as an heir.
    call.purpose = Encoding::LookUp{.intent = Name(0x72), .endsAtNanoseconds = START_NANOSECONDS, .boundTo = Name(0x79)};
    Assert::IsTrue(Encoding::WriteCallRecord(call).has_value());
    // It asks about the request that was sent, and says so by the same fingerprint.
    Assert::IsTrue(Encoding::FingerprintOf(call) == Encoding::FingerprintOf(MachineFirstSend()));
  }

  TEST_METHOD(ACallPastItsCeilingIsRefused)
  {
    CallRecord call = MachineRead();
    call.values.assign(Encoding::CALL_RECORD_BYTES_MAX, 0);
    RequireRefused(EncodingFault::TooLarge, call);
    const std::vector<std::uint8_t> bytes(Encoding::CALL_RECORD_BYTES_MAX + 1, 0);
    RequireFault(EncodingFault::TooLarge, Encoding::ReadCallRecord(bytes));
  }

  TEST_METHOD(ARetryHasTheFingerprintOfItsFirstSend)
  {
    const auto fingerprint = Encoding::FingerprintOf(MachineFirstSend());
    Assert::IsTrue(fingerprint.has_value());
    RequireSameName(SAMPLE_REQUEST_FINGERPRINT, *fingerprint);

    CallRecord retry = MachineRetry();
    Encoding::MachineRoute& route = retry.route;
    route.signer.certificate = Name(0x13);
    route.signedAtNanoseconds += 1;
    route.timeLeftNanoseconds -= 1;
    route.capability.delegation = Encoding::Delegation{.token = Name(0x78), .hostingDecision = Name(0x76)};
    Assert::IsTrue(Encoding::FingerprintOf(retry) == fingerprint);
  }

  TEST_METHOD(AnotherRequestHasAnotherFingerprint)
  {
    const auto fingerprint = Encoding::FingerprintOf(MachineRetry());
    CallRecord other = MachineRetry();
    other.values[0] = 6;
    Assert::IsFalse(Encoding::FingerprintOf(other) == fingerprint);
    other = MachineRetry();
    other.operation = 4;
    Assert::IsFalse(Encoding::FingerprintOf(other) == fingerprint);
    other = MachineRetry();
    other.route.passedHandles[0].object = Name(0x79);
    Assert::IsFalse(Encoding::FingerprintOf(other) == fingerprint);
  }

  TEST_METHOD(AnIntentMadeWhileServingAnotherIsDerivedFromIt)
  {
    RequireSameName(SAMPLE_DERIVED_INTENT, Encoding::DeriveIntent(Name(0x72), 3));
    Assert::IsFalse(Encoding::DeriveIntent(Name(0x72), 3) == Encoding::DeriveIntent(Name(0x72), 4));
    Assert::IsFalse(Encoding::DeriveIntent(Name(0x72), 3) == Encoding::DeriveIntent(Name(0x73), 3));
  }

  TEST_METHOD(Answers)
  {
    AnswerRecord answer = Answer(Outcome::Done);
    answer.handles = {{.object = Name(0x73), .delegation = {}}};
    answer.values = {1, 2, 3};
    RequireAnswer(SAMPLE_ANSWER_DONE, answer);

    answer = Answer(Outcome::Done);
    answer.detail = 256;
    answer.isWorkOwed = true;
    answer.handles = {{.object = Name(0x73), .delegation = {}}};
    RequireAnswer(SAMPLE_ANSWER_OWED, answer);

    answer = Answer(Outcome::Rejected);
    answer.detail = static_cast<std::uint32_t>(PCode::Detail::OutOfOrder);
    RequireAnswer(SAMPLE_ANSWER_REJECTED, answer);

    answer = Answer(Outcome::NeedsChecking);
    RequireAnswer(SAMPLE_ANSWER_NEEDS_CHECKING, answer);
  }

  TEST_METHOD(EveryOutcomeStandsBesideItsOwnEffectAndNoOther)
  {
    for (std::uint32_t number = PCode::OUTCOME_FIRST; number <= PCode::OUTCOME_LAST; ++number)
    {
      auto bytes = Encoding::WriteAnswerRecord(Answer(static_cast<Outcome>(number)));
      Assert::IsTrue(bytes.has_value());
      std::uint32_t acceptedCount = 0;
      for (std::uint8_t effect = 0; effect < 5; ++effect)
      {
        // The effect is the byte after the outcome, which is the byte after the version.
        (*bytes)[3] = effect;
        const auto read = Encoding::ReadAnswerRecord(*bytes);
        acceptedCount += read.has_value() ? 1u : 0u;
        if (!read)
        {
          RequireFault(EncodingFault::Contradiction, read);
        }
      }
      Assert::AreEqual(std::uint32_t{1}, acceptedCount);
    }
    RequireFault(EncodingFault::UnknownNumber, Encoding::WriteAnswerRecord(Answer(static_cast<Outcome>(15))));
    RequireFault(EncodingFault::UnknownNumber, Encoding::WriteAnswerRecord(Answer(static_cast<Outcome>(257))));
  }

  TEST_METHOD(OnlyWhatWasDoneBringsSomethingBackOrIsOwed)
  {
    AnswerRecord answer = Answer(Outcome::Rejected);
    answer.values = {1};
    RequireFault(EncodingFault::Contradiction, Encoding::WriteAnswerRecord(answer));
    answer = Answer(Outcome::TimedOut);
    answer.handles = {{.object = Name(0x73), .delegation = {}}};
    RequireFault(EncodingFault::Contradiction, Encoding::WriteAnswerRecord(answer));
    answer = Answer(Outcome::NotYetSynced);
    answer.values = {1};
    Assert::IsTrue(Encoding::WriteAnswerRecord(answer).has_value());
    answer.isWorkOwed = true;
    RequireFault(EncodingFault::Contradiction, Encoding::WriteAnswerRecord(answer));
  }
};

} // namespace Neuron::EncodingTests
