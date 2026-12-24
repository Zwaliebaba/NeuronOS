// Tests/EncodingTests/RuntimePlacementCallsTests.cpp: the call between the runtime and the placement scheduler.
#include "pch.h"
#include "Encoding/RuntimePlacementCalls.h"
#include "Tests/EncodingTests/ServiceSamples.h"
#include "Tests/EncodingTests/ServiceSampleValues.h"

#include <string_view>
#include <utility>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::EncodingFault;
using Encoding::EnergyState;
using Encoding::Fact;
using Encoding::HardwareKind;
using Encoding::PlacementConstraint;
using Encoding::PlacementReason;

[[nodiscard]] Encoding::RegionName Region(std::string_view _name)
{
  return {_name.begin(), _name.end()};
}

/// This device, of which nothing was measured.
[[nodiscard]] Encoding::PlacementCandidate ThisDevice()
{
  return {.host = TwoHosts().front(),
          .measured = {},
          .reachesObjects = Fact::Yes,
          .isCleared = Fact::Unknown,
          .hasCapabilities = Fact::Yes,
          .holdsData = Fact::No};
}

[[nodiscard]] Encoding::RankHosts OneHost()
{
  Encoding::RankHosts rank;
  rank.object = Name(0x73);
  rank.needs.isRegionLimited = Fact::No;
  rank.hosts = {ThisDevice()};
  return rank;
}

[[nodiscard]] Encoding::RankHosts EverythingSaid()
{
  Encoding::RankHosts rank;
  rank.object = Name(0x73);
  rank.needs = {.isSensitive = Fact::No,
                .isRegionLimited = Fact::Yes,
                .regions = {Region("eu-north"), Region("eu-west")},
                .hardware = {HardwareKind::Gpu},
                .memoryBytes = std::uint64_t{1} << 20U};
  rank.hosts = {ThisDevice(),
                {.host = TwoHosts().back(),
                 .measured = {.hardware = {HardwareKind::Gpu},
                              .memoryBytes = std::uint64_t{1} << 30U,
                              .region = Region("eu-west"),
                              .latencyMicroseconds = 9000,
                              .costMicrocentsPerHour = 5'000'000,
                              .energy = EnergyState::Mains},
                 .reachesObjects = Fact::Yes,
                 .isCleared = Fact::Yes,
                 .hasCapabilities = Fact::Yes,
                 .holdsData = Fact::Yes}};
  rank.weights = Encoding::RankingWeights{.data = 1000, .latency = 2, .cost = 3, .energy = 4};
  rank.energyHere = EnergyState::Battery;
  rank.chosen = Name(0x14);
  return rank;
}

[[nodiscard]] Encoding::HostsRanked SomeRanking()
{
  return {
    .hosts = {{.device = Name(0x14), .reason = PlacementReason::Chosen, .penalties = {.data = 0, .latency = 152, .cost = 333, .energy = 0}},
              {.device = Name(0x15),
               .reason = PlacementReason::NothingAfter,
               .penalties = {.data = 1000, .latency = 1000, .cost = 1000, .energy = 500}}},
    .leftOut = {{.device = Name(0x11), .constraints = {PlacementConstraint::Region, PlacementConstraint::Hardware}}},
    .weights = {.data = 1000, .latency = 2, .cost = 3, .energy = 4}};
}

void ExpectRequestFault(EncodingFault _fault, const Encoding::RankHosts& _rank)
{
  RequireFault(_fault, Encoding::WriteRuntimeToPlacement(_rank));
}

void ExpectAnswerFault(EncodingFault _fault, const Encoding::HostsRanked& _ranked)
{
  RequireFault(_fault, Encoding::WriteRuntimeToPlacementAnswer(Done<Encoding::RuntimeToPlacementAnswer>(_ranked)));
}

} // namespace

TEST_CLASS(RuntimePlacementCallsTests)
{
public:
  TEST_METHOD(TheCallAndItsAnswerAreTheKnownBytes)
  {
    RequireSample(SAMPLE_RANK_HOSTS, Encoding::RuntimeToPlacement{EverythingSaid()}, Encoding::WriteRuntimeToPlacement,
                  Encoding::ReadRuntimeToPlacement);
    RequireSample(SAMPLE_RANK_ONE_HOST, Encoding::RuntimeToPlacement{OneHost()}, Encoding::WriteRuntimeToPlacement,
                  Encoding::ReadRuntimeToPlacement);
    RequireSample(SAMPLE_HOSTS_RANKED, Done<Encoding::RuntimeToPlacementAnswer>(SomeRanking()), Encoding::WriteRuntimeToPlacementAnswer,
                  Encoding::ReadRuntimeToPlacementAnswer);
    Encoding::RuntimeToPlacementAnswer nothingFits;
    nothingFits.outcome = PCode::Outcome::Rejected;
    nothingFits.detail = static_cast<std::uint32_t>(Encoding::ServiceDetail::NoMachineFits);
    nothingFits.results = Encoding::HostsRanked{.hosts = {},
                                                .leftOut = {{.device = Name(0x11), .constraints = {PlacementConstraint::Sensitivity}}},
                                                .weights = {.data = 6, .latency = 1, .cost = 1, .energy = 1}};
    RequireSample(SAMPLE_NO_MACHINE_FITS, nothingFits, Encoding::WriteRuntimeToPlacementAnswer, Encoding::ReadRuntimeToPlacementAnswer);
  }

  TEST_METHOD(ThereIsAMachineToRank)
  {
    Encoding::RankHosts rank = OneHost();
    rank.hosts.clear();
    ExpectRequestFault(EncodingFault::CountOutOfRange, rank);
  }

  TEST_METHOD(RegionsAreNamedExactlyWhereWorkIsLimitedToThem)
  {
    Encoding::RankHosts rank = OneHost();
    rank.needs.isRegionLimited = Fact::Yes;
    ExpectRequestFault(EncodingFault::Contradiction, rank);
    rank.needs.regions = {Region("eu-west")};
    Assert::IsTrue(Encoding::WriteRuntimeToPlacement(rank).has_value());
    for (const Fact notLimited : {Fact::No, Fact::Unknown})
    {
      rank.needs.isRegionLimited = notLimited;
      ExpectRequestFault(EncodingFault::Contradiction, rank);
    }
  }

  TEST_METHOD(ARegionsNameHasOneSpelling)
  {
    Encoding::RankHosts rank = OneHost();
    rank.needs.isRegionLimited = Fact::Yes;
    rank.needs.regions = {Region("EU-west")};
    ExpectRequestFault(EncodingFault::UnknownNumber, rank);
    rank.needs.regions = {Region("")};
    ExpectRequestFault(EncodingFault::SizeOutOfRange, rank);
    rank.needs.regions = {Region("eu-west"), Region("eu-north")};
    ExpectRequestFault(EncodingFault::NotInOrder, rank);
    rank.needs.regions = {Region("eu-west"), Region("eu-west")};
    ExpectRequestFault(EncodingFault::NotInOrder, rank);
  }

  TEST_METHOD(WhatIsOutsideItsListIsRefused)
  {
    Encoding::RankHosts rank = OneHost();
    rank.hosts.front().holdsData = static_cast<Fact>(4);
    ExpectRequestFault(EncodingFault::UnknownNumber, rank);
    rank = OneHost();
    rank.needs.hardware = {HardwareKind::Gpu, HardwareKind::Gpu};
    ExpectRequestFault(EncodingFault::NotInOrder, rank);
    rank = OneHost();
    rank.weights = Encoding::RankingWeights{.data = 1001, .latency = 0, .cost = 0, .energy = 0};
    ExpectRequestFault(EncodingFault::SizeOutOfRange, rank);
    Encoding::HostsRanked ranked = SomeRanking();
    ranked.hosts.front().reason = static_cast<PlacementReason>(10);
    ExpectAnswerFault(EncodingFault::UnknownNumber, ranked);
  }

  TEST_METHOD(AMachineIsLeftOutForAReason)
  {
    Encoding::HostsRanked ranked = SomeRanking();
    ranked.leftOut.front().constraints.clear();
    ExpectAnswerFault(EncodingFault::CountOutOfRange, ranked);
    ranked.leftOut.front().constraints = {PlacementConstraint::Hardware, PlacementConstraint::Region};
    ExpectAnswerFault(EncodingFault::NotInOrder, ranked);
  }
};

} // namespace Neuron::EncodingTests
