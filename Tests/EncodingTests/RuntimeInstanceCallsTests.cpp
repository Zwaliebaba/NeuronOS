// Tests/EncodingTests/RuntimeInstanceCallsTests.cpp: the calls between the runtime and an instance.
#include "pch.h"
#include "Encoding/RuntimeInstanceCalls.h"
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

void RequireRequest(std::string_view _hex, const Encoding::RuntimeToInstance& _request)
{
  RequireSample(_hex, _request, Encoding::WriteRuntimeToInstance, Encoding::ReadRuntimeToInstance);
}
void RequireAnswer(std::string_view _hex, const Encoding::RuntimeToInstanceAnswer& _answer)
{
  RequireSample(_hex, _answer, Encoding::WriteRuntimeToInstanceAnswer, Encoding::ReadRuntimeToInstanceAnswer);
}

[[nodiscard]] Encoding::StartInstance SampleStart()
{
  return {.members = {{.component = {1, 2, 3},
                       .shape = {.interfaces = {{.role = PCode::InterfaceRole::Imported,
                                                 .hash = Name(0x73),
                                                 .linkKind = PCode::LinkKind::Fused,
                                                 .operations = {PCode::OperationKind::Write, PCode::OperationKind::Read}}},
                                 .memoryBytes = 4096,
                                 .frameSlotCount = 64},
                       .imports = {Encoding::MemberImport{.memberIndex = 1, .interfaceIndex = 2},
                                   Encoding::ProvidedImport{.providedIndex = 0, .handle = 7}}},
                      {.component = {4}, .shape = {}, .imports = {}}},
          .provided = {{.interfaceHash = Name(0x71), .messageBytesMax = 4096}},
          .memoryBytesMax = std::uint64_t{1} << 26u,
          .frameSlotCountMax = std::uint64_t{1} << 20u,
          .receivedHandleCountMax = 256};
}

[[nodiscard]] std::vector<Encoding::InstanceHandle> OneHandle()
{
  return {{.providedIndex = 0, .handle = 9, .state = 1}};
}

[[nodiscard]] Encoding::OperationReturned SampleReturn()
{
  return {.outcome = Outcome::Done, .detail = 0, .handles = {9}, .values = SomeValues()};
}

[[nodiscard]] Encoding::RuntimeToInstanceAnswer Entered(const Encoding::InstanceEntered& _entered)
{
  return Done<Encoding::RuntimeToInstanceAnswer>(_entered);
}

} // namespace

TEST_CLASS(RuntimeInstanceCallsTests)
{
public:
  TEST_METHOD(TheRequestsAreTheKnownBytes)
  {
    RequireRequest(SAMPLE_START_INSTANCE, SampleStart());
    RequireRequest(
      SAMPLE_ENTER_INSTANCE,
      Encoding::EnterInstance{.memberIndex = 1, .interfaceIndex = 2, .operation = 3, .handles = OneHandle(), .values = SomeValues()});
    RequireSample(SAMPLE_CALL_OUT,
                  Encoding::InstanceToRuntime{Encoding::CallOut{.handle = 7,
                                                                .operation = 3,
                                                                .attempt = PCode::CallAttempt::Retry,
                                                                .entryNumber = 2,
                                                                .callNumber = 5,
                                                                .passedHandles = {9, 4},
                                                                .values = SomeValues()}},
                  Encoding::WriteInstanceToRuntime, Encoding::ReadInstanceToRuntime);
    RequireSample(SAMPLE_CALL_OUT_TO_LOOK_UP,
                  Encoding::InstanceToRuntime{Encoding::CallOut{.handle = 7,
                                                                .operation = 3,
                                                                .attempt = PCode::CallAttempt::LookUp,
                                                                .entryNumber = 2,
                                                                .callNumber = 5,
                                                                .passedHandles = {},
                                                                .values = SomeValues()}},
                  Encoding::WriteInstanceToRuntime, Encoding::ReadInstanceToRuntime);
  }

  TEST_METHOD(TheAnswersAreTheKnownBytes)
  {
    RequireAnswer(SAMPLE_INSTANCE_STARTED, Done<Encoding::RuntimeToInstanceAnswer>(Encoding::InstanceStarted{}));
    RequireAnswer(SAMPLE_INSTANCE_NOT_STARTED, NotDone<Encoding::RuntimeToInstanceAnswer>(Outcome::Rejected, 0));
    RequireAnswer(SAMPLE_ENTERED_AND_RETURNED, Entered({.end = SampleReturn()}));
    RequireAnswer(SAMPLE_ENTERED_AND_CONFLICTED,
                  Entered({.end = Encoding::OperationReturned{.outcome = Outcome::Conflict, .detail = 256, .handles = {}, .values = {}}}));
    RequireAnswer(SAMPLE_ENTERED_AND_ENDED, Entered({.end = Encoding::InstanceEnded{.number = 3}}));
    RequireAnswer(SAMPLE_ENTERED_AND_FAULTED,
                  Entered({.end = Encoding::InstanceFaulted{
                             .kind = 5, .memberIndex = 1, .functionNumber = 12, .instructionIndex = 34, .stopNumber = 0}}));
    RequireSample(SAMPLE_CALL_OUT_DONE,
                  Done<Encoding::InstanceToRuntimeAnswer>(Encoding::CallOutResults{.handles = OneHandle(), .values = SomeValues()}),
                  Encoding::WriteInstanceToRuntimeAnswer, Encoding::ReadInstanceToRuntimeAnswer);
    RequireSample(SAMPLE_CALL_OUT_REFUSED, NotDone<Encoding::InstanceToRuntimeAnswer>(Outcome::Rejected, 256),
                  Encoding::WriteInstanceToRuntimeAnswer, Encoding::ReadInstanceToRuntimeAnswer);
  }

  TEST_METHOD(AnInstanceHasOneToSixteenMembers)
  {
    Encoding::StartInstance start = SampleStart();
    start.members.clear();
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteRuntimeToInstance(start));
    start.members.resize(Encoding::INSTANCE_MEMBERS_MAX + 1, {.component = {1}, .shape = {}, .imports = {}});
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteRuntimeToInstance(start));
    start.members.pop_back();
    Assert::IsTrue(Encoding::WriteRuntimeToInstance(start).has_value());
  }

  TEST_METHOD(AMemberHasAComponent)
  {
    Encoding::StartInstance start = SampleStart();
    start.members[0].component.clear();
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteRuntimeToInstance(start));
  }

  TEST_METHOD(AHandleIsNeverZero)
  {
    Encoding::StartInstance start = SampleStart();
    start.members[0].imports[1] = Encoding::ProvidedImport{.providedIndex = 0, .handle = 0};
    RequireFault(EncodingFault::NameMissing, Encoding::WriteRuntimeToInstance(start));
    RequireFault(EncodingFault::NameMissing, Encoding::WriteInstanceToRuntime(Encoding::CallOut{}));
    const Encoding::CallOut passesNothing{.handle = 7, .passedHandles = {0}, .values = {}};
    RequireFault(EncodingFault::NameMissing, Encoding::WriteInstanceToRuntime(passesNothing));
  }

  TEST_METHOD(AnOperationHandsNothingOverUnlessItIsDone)
  {
    Encoding::OperationReturned returned = SampleReturn();
    returned.outcome = Outcome::NotYetSynced;
    Assert::IsTrue(Encoding::WriteRuntimeToInstanceAnswer(Entered({.end = returned})).has_value());
    returned.outcome = Outcome::TimedOut;
    RequireFault(EncodingFault::Contradiction, Encoding::WriteRuntimeToInstanceAnswer(Entered({.end = returned})));
    returned.handles.clear();
    RequireFault(EncodingFault::Contradiction, Encoding::WriteRuntimeToInstanceAnswer(Entered({.end = returned})));
    returned.values.clear();
    Assert::IsTrue(Encoding::WriteRuntimeToInstanceAnswer(Entered({.end = returned})).has_value());
  }

  TEST_METHOD(AFaultHasAKind)
  {
    RequireFault(EncodingFault::UnknownNumber, Encoding::WriteRuntimeToInstanceAnswer(Entered({.end = Encoding::InstanceFaulted{}})));
  }
};

} // namespace Neuron::EncodingTests
