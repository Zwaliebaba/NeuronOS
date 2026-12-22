// Tests/EncodingTests/RuntimePlacementCallsTests.cpp: the call between the runtime and the placement scheduler.
#include "pch.h"
#include "Encoding/RuntimePlacementCalls.h"
#include "Tests/EncodingTests/ServiceSamples.h"
#include "Tests/EncodingTests/ServiceSampleValues.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::EncodingFault;

using Encoding::PlacementReason;

} // namespace

TEST_CLASS(RuntimePlacementCallsTests)
{
public:
  TEST_METHOD(TheCallAndItsAnswerAreTheKnownBytes)
  {
    RequireSample(SAMPLE_RANK_HOSTS, Encoding::RuntimeToPlacement{Encoding::RankHosts{.object = Name(0x73), .hosts = TwoHosts()}},
                  Encoding::WriteRuntimeToPlacement, Encoding::ReadRuntimeToPlacement);
    const Encoding::HostsRanked ranked{.hosts = {{.device = Name(0x11), .reason = PlacementReason::ThisDevice},
                                                 {.device = Name(0x14), .reason = PlacementReason::NotReachable}}};
    RequireSample(SAMPLE_HOSTS_RANKED, Done<Encoding::RuntimeToPlacementAnswer>(ranked), Encoding::WriteRuntimeToPlacementAnswer,
                  Encoding::ReadRuntimeToPlacementAnswer);
  }

  TEST_METHOD(ThereIsAMachineToRank)
  {
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteRuntimeToPlacement(Encoding::RankHosts{.object = Name(0x73), .hosts = {}}));
  }

  TEST_METHOD(AReasonOutsideTheListIsRefused)
  {
    const Encoding::HostsRanked ranked{.hosts = {{.device = Name(0x11), .reason = static_cast<PlacementReason>(4)}}};
    RequireFault(EncodingFault::UnknownNumber, Encoding::WriteRuntimeToPlacementAnswer(Done<Encoding::RuntimeToPlacementAnswer>(ranked)));
  }
};

} // namespace Neuron::EncodingTests
