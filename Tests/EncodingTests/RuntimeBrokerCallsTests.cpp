// Tests/EncodingTests/RuntimeBrokerCallsTests.cpp: the calls between the runtime and the identity broker.
#include "pch.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Tests/EncodingTests/ServiceSamples.h"
#include "Tests/EncodingTests/ServiceSampleValues.h"

#include <cstdint>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::EncodingFault;
using PCode::Outcome;

void RequireRequest(std::string_view _hex, const Encoding::RuntimeToBroker& _request)
{
  RequireSample(_hex, _request, Encoding::WriteRuntimeToBroker, Encoding::ReadRuntimeToBroker);
}
void RequireAnswer(std::string_view _hex, const Encoding::RuntimeToBrokerAnswer& _answer)
{
  RequireSample(_hex, _answer, Encoding::WriteRuntimeToBrokerAnswer, Encoding::ReadRuntimeToBrokerAnswer);
}

[[nodiscard]] Encoding::SendCall SampleRead()
{
  return {.caller = ThisDevice(),
          .receiver = Name(0x14),
          .capability = PlainCapability(),
          .interfaceHash = Name(0x71),
          .operation = 3,
          .purpose = Encoding::ReadPurpose{},
          .evidence = Encoding::EvidencePolicy::Yours,
          .passedHandles = {},
          .values = SomeValues(),
          .kept = {},
          .task = {}};
}

[[nodiscard]] Encoding::SendCall SampleFirstSend()
{
  Encoding::SendCall call = SampleRead();
  call.capability = DelegatedCapability();
  call.purpose = Encoding::FirstSend{.intent = Name(0x72), .endsAtNanoseconds = LATER_NANOSECONDS};
  call.evidence = Encoding::EvidencePolicy::Signed;
  call.passedHandles = {PlainCapability()};
  call.kept = TwoKeptValues();
  call.task = Name(0x79);
  return call;
}

[[nodiscard]] Encoding::CommitCreation SampleNote()
{
  return {.creation = {.mode = Encoding::MergeMode{}, .objectType = 6, .owningTask = Name(0x73), .binding = {}},
          .kept = {{.name = Name(0x01), .bytes = {0x0a}}, {.name = Name(0x02), .bytes = {}}}};
}

[[nodiscard]] Encoding::CommitVersion PlainVersion()
{
  return {.object = Name(0x68),
          .follows = {Name(0x61), Name(0x62)},
          .delegation = {},
          .intent = {},
          .objectType = 1,
          .contentVersion = 2,
          .chunks = {},
          .served = {},
          .kept = {}};
}

} // namespace

TEST_CLASS(RuntimeBrokerCallsTests)
{
public:
  TEST_METHOD(TheRequestsAreTheKnownBytes)
  {
    RequireRequest(SAMPLE_FIND_HOSTS, Encoding::FindHosts{.object = Name(0x73)});
    RequireRequest(SAMPLE_FIND_CAPABILITIES,
                   Encoding::FindCapabilities{.holder = {.kind = Encoding::PrincipalKind::ActiveObject, .name = Name(0x13)}});
    RequireRequest(SAMPLE_CHECK_CAPABILITY, Encoding::CheckCapability{.holder = ThisDevice(), .capability = DelegatedCapability()});
    RequireRequest(SAMPLE_SEND_READ, SampleRead());
    RequireRequest(SAMPLE_SEND_FIRST, SampleFirstSend());
    RequireRequest(SAMPLE_COMMIT_PLAIN_VERSION, PlainVersion());
    Encoding::CommitVersion version = PlainVersion();
    version.delegation = Encoding::Delegation{.token = Name(0x75), .hostingDecision = {}};
    version.intent = Name(0x72);
    version.chunks = {{.address = Name(0xA1), .epoch = Name(0xA2), .writer = Name(0x11)}};
    version.served = Served();
    version.kept = TwoKeptValues();
    RequireRequest(SAMPLE_COMMIT_VERSION, version);
    RequireRequest(SAMPLE_JUDGE_CHANGES, Encoding::JudgeChanges{.changes = {{0x31}, {0x32, 0x33}}});
    RequireRequest(SAMPLE_AWAIT_DEVICE, Encoding::AwaitDevice{.device = Name(0x14)});
    RequireRequest(SAMPLE_FIND_EPOCH, Encoding::FindEpoch{.object = Name(0x68), .epoch = std::nullopt});
    RequireRequest(SAMPLE_FIND_EPOCH_BY_NAME, Encoding::FindEpoch{.object = Name(0x68), .epoch = Name(0xA2)});
    RequireRequest(SAMPLE_FIND_KEEPING_KEY, Encoding::FindKeepingKey{});
    RequireRequest(SAMPLE_OWNER_ASKS, Encoding::OwnerAsks{.request = {0x36, 0x37}});
    RequireRequest(SAMPLE_CREATE_NOTE, SampleNote());
    RequireRequest(SAMPLE_READ_AS_AGENT, Encoding::ReadAsAgent{.agent = Name(0x98), .object = Name(0x91)});
    RequireRequest(SAMPLE_CREATE_TASK, Encoding::CommitCreation{.creation = {.mode = Encoding::DecidedByOneDevice{Name(0x11)},
                                                                             .objectType = Encoding::TASK_OBJECT_TYPE,
                                                                             .owningTask = {},
                                                                             .binding = {}},
                                                                .kept = {}});
    RequireRequest(SAMPLE_SEAT_TAKEN, Encoding::TellSeat{.seat = Encoding::SeatState::Taken});
    RequireRequest(SAMPLE_SEAT_LEFT, Encoding::TellSeat{.seat = Encoding::SeatState::Left});
  }

  TEST_METHOD(ASeatInNoKnownStateIsRefused)
  {
    RequireFault(EncodingFault::UnknownNumber, Encoding::WriteRuntimeToBroker(Encoding::TellSeat{.seat = Encoding::SeatState{0}}));
    RequireFault(EncodingFault::UnknownNumber, Encoding::WriteRuntimeToBroker(Encoding::TellSeat{.seat = Encoding::SeatState{3}}));
  }

  TEST_METHOD(TheAnswersAreTheKnownBytes)
  {
    using Answer = Encoding::RuntimeToBrokerAnswer;
    using Encoding::ChangeVerdict;
    RequireAnswer(SAMPLE_HOSTS_FOUND, Done<Answer>(Encoding::HostsFound{
                                        .hosts = TwoHosts(), .sensitivity = Encoding::TaskSensitivity::Sensitive, .limit = {}}));
    RequireAnswer(SAMPLE_HOSTS_FOUND_IN_REGIONS,
                  Done<Answer>(Encoding::HostsFound{.hosts = {},
                                                    .sensitivity = Encoding::TaskSensitivity::NotSensitive,
                                                    .limit = {.isLimited = true, .regions = {Region("eu-north"), Region("eu-west")}}}));
    RequireAnswer(SAMPLE_CAPABILITIES_FOUND,
                  Done<Answer>(Encoding::CapabilitiesFound{.view = 6, .capabilities = {Granted(), GrantedUntil()}}));
    RequireAnswer(SAMPLE_CAPABILITY_CHECKED, Done<Answer>(Encoding::CapabilityChecked{.view = 6, .granted = GrantedUntil()}));
    RequireAnswer(SAMPLE_CAPABILITY_REFUSED, NotDone<Answer>(Outcome::Rejected, DetailNumber(PCode::Detail::CapabilityRevoked)));
    RequireAnswer(SAMPLE_CALL_ANSWERED,
                  Done<Answer>(Encoding::CallAnswered{.isWorkOwed = true, .handles = {Granted()}, .values = SomeValues()}));
    RequireAnswer(SAMPLE_VERSION_COMMITTED, Done<Answer>(Encoding::VersionCommitted{.change = Link(8, 0x48), .refusal = {}}));
    Answer conflict = NotDone<Answer>(Outcome::Conflict, DetailNumber(Encoding::ServiceDetail::HeadsMoved));
    conflict.results =
      Encoding::VersionCommitted{.change = {}, .refusal = {.heads = {Name(0x61), Name(0x63)}, .knownIntent = {}, .chainEnd = {}}};
    RequireAnswer(SAMPLE_VERSION_CONFLICTED, conflict);
    RequireAnswer(SAMPLE_CHANGES_JUDGED,
                  Done<Answer>(Encoding::ChangesJudged{
                    .view = 6, .verdicts = {ChangeVerdict::Admitted, ChangeVerdict::Held, ChangeVerdict::Refused, ChangeVerdict::NotYet}}));
    RequireAnswer(SAMPLE_DEVICE_REACHED, Done<Answer>(Encoding::DeviceReached{}));
    RequireAnswer(SAMPLE_EPOCH_FOUND, Done<Answer>(Encoding::EpochFound{.epoch = Name(0xA2), .writer = Name(0x11), .key = Name(0xE5)}));
    RequireAnswer(SAMPLE_KEEPING_KEY_FOUND,
                  Done<Answer>(Encoding::KeepingKeyFound{.key = Name(0xE6), .timeNanoseconds = START_NANOSECONDS}));
    RequireAnswer(SAMPLE_OWNER_ANSWERED, Done<Answer>(Encoding::OwnerAnswered{.answer = {0x38}}));
    RequireAnswer(SAMPLE_READ_ALLOWED, Done<Answer>(Encoding::ReadAllowed{}));
    RequireAnswer(SAMPLE_OBJECT_CREATED, Done<Answer>(Encoding::ObjectCreated{.change = Link(8, 0x48), .refusal = {}}));
    RequireAnswer(SAMPLE_SEAT_TOLD, Done<Answer>(Encoding::SeatTold{.isKept = true}));
    RequireAnswer(SAMPLE_NO_WRAP_FOR_THIS_DEVICE, NotDone<Answer>(Outcome::Rejected, DetailNumber(Encoding::ServiceDetail::NoWrap)));
  }

  TEST_METHOD(WhatTheBrokerAsksIsTheKnownBytes)
  {
    const Encoding::ServeCall call{.callerDevice = Name(0x14),
                                   .caller = ThisDevice(),
                                   .capability = GrantedUntil(),
                                   .interfaceHash = Name(0x71),
                                   .operation = 3,
                                   .purpose =
                                     Encoding::Retry{.intent = Name(0x72), .endsAtNanoseconds = LATER_NANOSECONDS, .boundTo = Name(0x14)},
                                   .evidence = Encoding::EvidencePolicy::Yours,
                                   .fingerprint = Name(0x78),
                                   .isBoundHere = true,
                                   .passedHandles = {Granted()},
                                   .values = SomeValues(),
                                   .timeNanoseconds = START_NANOSECONDS};
    RequireSample(SAMPLE_SERVE_CALL, Encoding::BrokerToRuntime{call}, Encoding::WriteBrokerToRuntime, Encoding::ReadBrokerToRuntime);
    Encoding::ServeCall lookUp = call;
    lookUp.purpose = Encoding::LookUp{.intent = Name(0x72), .endsAtNanoseconds = LATER_NANOSECONDS, .boundTo = Name(0x14)};
    lookUp.isBoundHere = false;
    lookUp.passedHandles.clear();
    RequireSample(SAMPLE_SERVE_LOOK_UP, Encoding::BrokerToRuntime{lookUp}, Encoding::WriteBrokerToRuntime, Encoding::ReadBrokerToRuntime);
    // Beside these two, nothing is served by a device the intent is not bound to.
    lookUp.purpose = call.purpose;
    Assert::IsTrue(Encoding::WriteBrokerToRuntime(lookUp).has_value());
    lookUp.purpose = Encoding::FirstSend{.intent = Name(0x72), .endsAtNanoseconds = LATER_NANOSECONDS};
    RequireFault(EncodingFault::Contradiction, Encoding::WriteBrokerToRuntime(lookUp));
    // A call comes with the broker's time: none is not a time before every end.
    Encoding::ServeCall timeless = call;
    timeless.timeNanoseconds = 0;
    RequireFault(EncodingFault::TimeOutOfRange, Encoding::WriteBrokerToRuntime(timeless));
    RequireSample(SAMPLE_VIEW_CHANGED, Encoding::BrokerToRuntime{Encoding::ViewChanged{.view = 7}}, Encoding::WriteBrokerToRuntime,
                  Encoding::ReadBrokerToRuntime);
    const Encoding::CheckResult check{
      .component = {0x51, 0x52},
      .shape = SampleShape(),
      .interfaceHash = Name(0x71),
      .operation = 5,
      .values = SomeValues(),
      .answers = {{.interfaceHash = Name(0x74), .operation = 6, .values = {1}, .outcome = Outcome::Done, .detail = 0, .results = {2}}},
      .outcome = Outcome::Rejected,
      .detail = 256,
      .result = {3}};
    RequireSample(SAMPLE_CHECK_RESULT, Encoding::BrokerToRuntime{check}, Encoding::WriteBrokerToRuntime, Encoding::ReadBrokerToRuntime);
    using Answer = Encoding::BrokerToRuntimeAnswer;
    RequireSample(SAMPLE_RESULT_IS_SAME, Done<Answer>(Encoding::ResultChecked{.isSame = true}), Encoding::WriteBrokerToRuntimeAnswer,
                  Encoding::ReadBrokerToRuntimeAnswer);
    RequireSample(SAMPLE_RESULT_DIFFERS, Done<Answer>(Encoding::ResultChecked{.isSame = false}), Encoding::WriteBrokerToRuntimeAnswer,
                  Encoding::ReadBrokerToRuntimeAnswer);
    RequireSample(SAMPLE_CALL_SERVED,
                  Done<Answer>(Encoding::CallServed{.isWorkOwed = false, .handles = {DelegatedCapability()}, .values = SomeValues()}),
                  Encoding::WriteBrokerToRuntimeAnswer, Encoding::ReadBrokerToRuntimeAnswer);
    RequireSample(SAMPLE_VIEW_TAKEN, Done<Answer>(Encoding::ViewTaken{}), Encoding::WriteBrokerToRuntimeAnswer,
                  Encoding::ReadBrokerToRuntimeAnswer);
  }

  TEST_METHOD(OnlyAFirstSendKeepsSomething)
  {
    Encoding::SendCall call = SampleFirstSend();
    call.purpose = Encoding::Retry{.intent = Name(0x72), .endsAtNanoseconds = LATER_NANOSECONDS, .boundTo = Name(0x14)};
    RequireFault(EncodingFault::Contradiction, Encoding::WriteRuntimeToBroker(call));
    call.purpose = Encoding::LookUp{.intent = Name(0x72), .endsAtNanoseconds = LATER_NANOSECONDS, .boundTo = Name(0x14)};
    RequireFault(EncodingFault::Contradiction, Encoding::WriteRuntimeToBroker(call));
    call.kept.clear();
    Assert::IsTrue(Encoding::WriteRuntimeToBroker(call).has_value());
  }

  TEST_METHOD(KeptValuesAreInOrderAndEachOnce)
  {
    Encoding::SendCall call = SampleFirstSend();
    call.kept[1].name = call.kept[0].name;
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteRuntimeToBroker(call));
    call.kept.assign(Encoding::KEPT_VALUES_PER_COMMIT_MAX + 1, {});
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteRuntimeToBroker(call));
  }

  TEST_METHOD(WhatIsTooLargeForACallIsRefused)
  {
    Encoding::SendCall call = SampleFirstSend();
    call.values.assign(Encoding::REMOTE_VALUES_BYTES_MAX, 0);
    Assert::IsTrue(Encoding::WriteRuntimeToBroker(call).has_value());
    call.values.push_back(0);
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteRuntimeToBroker(call));
    call.values.clear();
    call.kept[0].bytes.assign(Encoding::KEPT_BYTES_MAX + 1, 0);
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteRuntimeToBroker(call));
  }

  TEST_METHOD(WhatThePersonAsksHasASizeOfItsOwn)
  {
    Encoding::CommitCreation note = SampleNote();
    note.creation.binding = Encoding::ActiveBinding{.app = Name(1), .component = Name(2), .exportedInterface = Name(3)};
    Assert::IsTrue(Encoding::WriteRuntimeToBroker(note).has_value());
    note.creation.owningTask.reset();
    RequireFault(EncodingFault::Contradiction, Encoding::WriteRuntimeToBroker(note));
    Encoding::OwnerAsks asks;
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteRuntimeToBroker(asks));
    asks.request.assign(Encoding::OWNER_RECORD_BYTES_MAX, 0);
    Assert::IsTrue(Encoding::WriteRuntimeToBroker(asks).has_value());
    asks.request.push_back(0);
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteRuntimeToBroker(asks));
  }

  TEST_METHOD(AVersionFollowsSomethingAndHasAType)
  {
    Encoding::CommitVersion version = PlainVersion();
    version.follows.clear();
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteRuntimeToBroker(version));
    version = PlainVersion();
    version.objectType = 0;
    RequireFault(EncodingFault::UnknownNumber, Encoding::WriteRuntimeToBroker(version));
    version = PlainVersion();
    version.contentVersion = 0;
    RequireFault(EncodingFault::UnknownNumber, Encoding::WriteRuntimeToBroker(version));
  }

  TEST_METHOD(ACapabilityThatWasFoundAllowsSomethingKnown)
  {
    for (const std::uint32_t rights : {0u, Encoding::RIGHTS_ALL + 1u})
    {
      Encoding::GrantedCapability granted = Granted();
      granted.rights = rights;
      RequireFault(EncodingFault::UnknownNumber, Encoding::WriteRuntimeToBrokerAnswer(Done<Encoding::RuntimeToBrokerAnswer>(
                                                   Encoding::CapabilityChecked{.view = 1, .granted = granted})));
    }
  }

  TEST_METHOD(ATaskThatIsSaidIsNamed)
  {
    Encoding::SendCall call = SampleRead();
    call.task = Crypto::Hash256{};
    RequireFault(EncodingFault::NameMissing, Encoding::WriteRuntimeToBroker(call));
  }

  TEST_METHOD(ASensitivityOutsideTheListIsRefused)
  {
    for (const std::uint8_t number : {std::uint8_t{0}, std::uint8_t{4}})
    {
      const Encoding::HostsFound found{.hosts = {}, .sensitivity = static_cast<Encoding::TaskSensitivity>(number), .limit = {}};
      RequireFault(EncodingFault::UnknownNumber, Encoding::WriteRuntimeToBrokerAnswer(Done<Encoding::RuntimeToBrokerAnswer>(found)));
    }
  }

  TEST_METHOD(OnlyANodeHasAPlace)
  {
    std::vector<Encoding::HostCandidate> hosts = TwoHosts();
    hosts[0].nodePlace = Encoding::NodePlace::Rented;
    RequireFault(EncodingFault::Contradiction, Encoding::WriteRuntimeToBrokerAnswer(
                                                 Done<Encoding::RuntimeToBrokerAnswer>(Encoding::HostsFound{.hosts = hosts, .limit = {}})));
    hosts = TwoHosts();
    hosts[1].nodePlace.reset();
    RequireFault(EncodingFault::Contradiction, Encoding::WriteRuntimeToBrokerAnswer(
                                                 Done<Encoding::RuntimeToBrokerAnswer>(Encoding::HostsFound{.hosts = hosts, .limit = {}})));
  }

  TEST_METHOD(ACommittedChangeHasAPlace)
  {
    const Encoding::VersionCommitted beforeTheFirst{.change = Encoding::ItemLink{}, .refusal = {}};
    RequireFault(EncodingFault::BadLink, Encoding::WriteRuntimeToBrokerAnswer(Done<Encoding::RuntimeToBrokerAnswer>(beforeTheFirst)));
  }
};

} // namespace Neuron::EncodingTests
