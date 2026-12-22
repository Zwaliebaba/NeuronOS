// Tests/EncodingTests/CallRecordTests.cpp: calls, answers, and what a receiver keeps of a request.
#include "pch.h"
#include "Encoding/AnswerRecord.h"
#include "Encoding/CallRecord.h"
#include "Tests/EncodingTests/SampleValues.h"
#include "Tests/EncodingTests/Samples.h"

#include <cstdint>
#include <string_view>
#include <variant>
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

[[nodiscard]] CallRecord ChannelRead()
{
  return {.interfaceHash = Name(0x71),
          .operation = 3,
          .purpose = Encoding::ReadPurpose{},
          .evidence = Encoding::EvidencePolicy::Yours,
          .route = Encoding::ChannelRoute{.handle = 1, .passedHandles = {}},
          .values = {5, 0, 0, 0}};
}

[[nodiscard]] Encoding::MachineRoute SampleRoute()
{
  return {.signer = Signer(),
          .place = {},
          .position = Position(),
          .receiver = Name(0x77),
          .signedAtNanoseconds = START_NANOSECONDS,
          .timeLeftNanoseconds = 5'000'000'000u,
          .answerBytesMax = 65536,
          .capability = {.object = Name(0x73), .delegation = {}},
          .passedHandles = {}};
}

[[nodiscard]] CallRecord MachineRead()
{
  CallRecord call = ChannelRead();
  call.route = SampleRoute();
  return call;
}

[[nodiscard]] CallRecord MachineRetry()
{
  CallRecord call = ChannelRead();
  call.purpose = Encoding::Retry{.intent = Name(0x72), .endsAtNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS};
  Encoding::MachineRoute route = SampleRoute();
  route.capability = {.object = Name(0x74), .delegation = Encoding::Delegation{.token = Name(0x75), .hostingDecision = Name(0x76)}};
  route.passedHandles = {{.object = Name(0x73), .delegation = {}}};
  call.route = route;
  return call;
}

[[nodiscard]] CallRecord MachineFirstSend()
{
  CallRecord call = MachineRetry();
  call.purpose = Encoding::FirstSend{.intent = Name(0x72), .endsAtNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS};
  std::get<Encoding::MachineRoute>(call.route).place = Encoding::ChainPlace{.number = 8, .previous = Name(0x61)};
  return call;
}

[[nodiscard]] AnswerRecord Answer(Outcome _outcome)
{
  return {.outcome = _outcome, .detail = 0, .isWorkOwed = false, .results = Encoding::ChannelResults{}, .values = {}};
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
  TEST_METHOD(CallsOnAChannel)
  {
    RequireCall(SAMPLE_CHANNEL_READ, SAMPLE_CHANNEL_READ_HASH, ChannelRead());
    CallRecord call = ChannelRead();
    call.operation = 0;
    call.purpose = Encoding::FirstSend{.intent = Name(0x72), .endsAtNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS};
    call.evidence = Encoding::EvidencePolicy::Signed;
    call.route = Encoding::ChannelRoute{.handle = 2, .passedHandles = {9, 4}};
    call.values.clear();
    RequireCall(SAMPLE_CHANNEL_WRITE, SAMPLE_CHANNEL_WRITE_HASH, call);
  }

  TEST_METHOD(CallsToAnotherMachine)
  {
    RequireCall(SAMPLE_MACHINE_READ, SAMPLE_MACHINE_READ_HASH, MachineRead());
    RequireCall(SAMPLE_MACHINE_FIRST_SEND, SAMPLE_MACHINE_FIRST_SEND_HASH, MachineFirstSend());
    RequireCall(SAMPLE_MACHINE_RETRY, SAMPLE_MACHINE_RETRY_HASH, MachineRetry());
  }

  TEST_METHOD(OnlyTheFirstSendOfAnIntentIsOnTheSignersChain)
  {
    CallRecord call = MachineFirstSend();
    std::get<Encoding::MachineRoute>(call.route).place.reset();
    RequireRefused(EncodingFault::Contradiction, call);
    for (CallRecord other : {MachineRead(), MachineRetry()})
    {
      std::get<Encoding::MachineRoute>(other.route).place = Encoding::ChainPlace{.number = 8, .previous = Name(0x61)};
      RequireRefused(EncodingFault::Contradiction, other);
    }
  }

  TEST_METHOD(ACallLeavesNothingUnsaid)
  {
    CallRecord call = ChannelRead();
    call.route = Encoding::ChannelRoute{.handle = 0, .passedHandles = {}};
    RequireRefused(EncodingFault::NameMissing, call);
    call.route = Encoding::ChannelRoute{.handle = 1, .passedHandles = {0}};
    RequireRefused(EncodingFault::NameMissing, call);
    call = ChannelRead();
    call.evidence = static_cast<Encoding::EvidencePolicy>(0);
    RequireRefused(EncodingFault::UnknownNumber, call);
    call = MachineRead();
    std::get<Encoding::MachineRoute>(call.route).timeLeftNanoseconds = 0;
    RequireRefused(EncodingFault::TimeOutOfRange, call);
    call = MachineRead();
    std::get<Encoding::MachineRoute>(call.route).receiver = {};
    RequireRefused(EncodingFault::NameMissing, call);
  }

  TEST_METHOD(ACallPastItsCeilingIsRefused)
  {
    CallRecord call = ChannelRead();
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
    auto& route = std::get<Encoding::MachineRoute>(retry.route);
    route.signer.certificate = Name(0x13);
    route.position = {Name(0x23)};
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
    std::get<Encoding::MachineRoute>(other.route).passedHandles[0].object = Name(0x79);
    Assert::IsFalse(Encoding::FingerprintOf(other) == fingerprint);
    RequireFault(EncodingFault::Contradiction, Encoding::FingerprintOf(ChannelRead()));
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
    answer.results = Encoding::ChannelResults{.handles = {5}};
    answer.values = {1, 2, 3};
    RequireAnswer(SAMPLE_ANSWER_DONE, answer);

    answer = Answer(Outcome::Done);
    answer.detail = 256;
    answer.isWorkOwed = true;
    answer.results = Encoding::MachineResults{.handles = {{.object = Name(0x73), .delegation = {}}}};
    RequireAnswer(SAMPLE_ANSWER_OWED, answer);

    answer = Answer(Outcome::Rejected);
    answer.detail = static_cast<std::uint32_t>(PCode::Detail::OutOfOrder);
    RequireAnswer(SAMPLE_ANSWER_REJECTED, answer);

    answer = Answer(Outcome::NeedsChecking);
    answer.results = Encoding::MachineResults{};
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
    answer.results = Encoding::ChannelResults{.handles = {1}};
    RequireFault(EncodingFault::Contradiction, Encoding::WriteAnswerRecord(answer));
    answer = Answer(Outcome::NotYetSynced);
    answer.values = {1};
    Assert::IsTrue(Encoding::WriteAnswerRecord(answer).has_value());
    answer.isWorkOwed = true;
    RequireFault(EncodingFault::Contradiction, Encoding::WriteAnswerRecord(answer));
  }
};

} // namespace Neuron::EncodingTests
