// Tests/PlacementCoreTests/HostRankingTests.cpp
#include "pch.h"
#include "PlacementCore/HostRanking.h"
#include "Tests/PlacementCoreTests/Candidates.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <set>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::PlacementCoreTests
{
namespace
{

using Encoding::EnergyState;
using Encoding::Fact;
using Encoding::NodePlace;
using Encoding::PlacementCandidate;
using Encoding::PlacementConstraint;
using Encoding::PlacementReason;
using PlacementCore::PenaltiesOf;
using PlacementCore::RankHosts;

/// A machine that holds the data and of which everything has been measured.
[[nodiscard]] PlacementCandidate Measured(std::uint8_t _number, std::uint64_t _latencyMicroseconds, std::uint64_t _costMicrocentsPerHour,
                                          EnergyState _energy)
{
  PlacementCandidate machine = Candidate(_number, false, true);
  machine.measured.latencyMicroseconds = _latencyMicroseconds;
  machine.measured.costMicrocentsPerHour = _costMicrocentsPerHour;
  machine.measured.energy = _energy;
  return machine;
}

} // namespace

TEST_CLASS(HostRankingTests)
{
public:
  TEST_METHOD(WhereNothingIsMeasuredThisDeviceComesFirst)
  {
    const auto request = Request({Candidate(1, false, true), Candidate(2, false, true), Candidate(3, true, true)});
    ExpectRanked(RankHosts(request),
                 {{3, PlacementReason::Latency}, {1, PlacementReason::HostingOrder}, {2, PlacementReason::NothingAfter}});
  }

  TEST_METHOD(ThisDeviceNeedsNoWordThatItIsReachable)
  {
    const auto request = Request({Candidate(1, false, true), Candidate(2, true, false)});
    ExpectRanked(RankHosts(request), {{2, PlacementReason::Latency}, {1, PlacementReason::NothingAfter}});
  }

  TEST_METHOD(OthersKeepTheHostingSetsOrderAndTheUnreachableComeLast)
  {
    const auto request =
      Request({Candidate(9, false, false), Candidate(5, false, true), Candidate(7, false, false), Candidate(2, false, true)});
    ExpectRanked(RankHosts(request), {{5, PlacementReason::HostingOrder},
                                      {2, PlacementReason::Reachable},
                                      {9, PlacementReason::HostingOrder},
                                      {7, PlacementReason::NothingAfter}});
  }

  TEST_METHOD(TheWorkRunsWhereTheDataIs)
  {
    // Even on the dearest and slowest machine, about which nothing else is known.
    PlacementCandidate here = Measured(1, 0, 0, EnergyState::Mains);
    here.host.isThisDevice = true;
    here.holdsData = Fact::No;
    PlacementCandidate server = Candidate(2, false, true);
    for (const std::optional<EnergyState> energyHere : {std::optional<EnergyState>{}, std::optional(EnergyState::Battery)})
    {
      auto request = Request({here, server});
      request.energyHere = energyHere;
      ExpectRanked(RankHosts(request), {{2, PlacementReason::Data}, {1, PlacementReason::NothingAfter}});
    }
  }

  TEST_METHOD(APhoneOnBatteryLeavesItToTheServer)
  {
    // "Ran on server: the data lives there, and the phone is on battery."
    PlacementCandidate phone = Measured(1, 0, 0, EnergyState::Battery);
    phone.host.isThisDevice = true;
    const PlacementCandidate server = Measured(2, 100'000, 10'000'000, EnergyState::Mains);
    auto request = Request({phone, server});
    // The server's latency and cost weigh as much as the phone's battery, until the phone's own state counts for more.
    request.energyHere = EnergyState::Mains;
    ExpectRanked(RankHosts(request), {{1, PlacementReason::Latency}, {2, PlacementReason::NothingAfter}});
    request.energyHere = EnergyState::Battery;
    ExpectRanked(RankHosts(request), {{2, PlacementReason::Energy}, {1, PlacementReason::NothingAfter}});
  }

  TEST_METHOD(EachCriterionDecidesWhereTheOthersAreAlike)
  {
    const PlacementCandidate best = Measured(1, 1000, 1'000'000, EnergyState::Mains);
    const auto decides = [&best](const PlacementCandidate& _other, PlacementReason _reason)
    { ExpectRanked(RankHosts(Request({_other, best})), {{1, _reason}, {2, PlacementReason::NothingAfter}}); };
    PlacementCandidate withoutData = Measured(2, 1000, 1'000'000, EnergyState::Mains);
    withoutData.holdsData = Fact::Unknown;
    decides(withoutData, PlacementReason::Data);
    decides(Measured(2, 40'000, 1'000'000, EnergyState::Mains), PlacementReason::Latency);
    decides(Measured(2, 1000, 9'000'000, EnergyState::Mains), PlacementReason::Cost);
    decides(Measured(2, 1000, 1'000'000, EnergyState::Battery), PlacementReason::Energy);
  }

  TEST_METHOD(YourWeightsDecide)
  {
    const PlacementCandidate close = Measured(1, 1000, 50'000'000, EnergyState::Mains);
    const PlacementCandidate cheap = Measured(2, 80'000, 0, EnergyState::Mains);
    auto request = Request({close, cheap});
    request.weights = Encoding::RankingWeights{.data = 0, .latency = 10, .cost = 1, .energy = 0};
    Assert::IsTrue(RankHosts(request).weights == *request.weights);
    ExpectRanked(RankHosts(request), {{1, PlacementReason::Latency}, {2, PlacementReason::NothingAfter}});
    request.weights = Encoding::RankingWeights{.data = 0, .latency = 1, .cost = 10, .energy = 0};
    ExpectRanked(RankHosts(request), {{2, PlacementReason::Cost}, {1, PlacementReason::NothingAfter}});
  }

  TEST_METHOD(MachinesThatWeighTheSameAreToldApart)
  {
    PlacementCandidate here = Measured(2, 0, 0, EnergyState::Mains);
    here.host.isThisDevice = true;
    auto request = Request({Measured(1, 0, 0, EnergyState::Mains), here, Measured(3, 0, 0, EnergyState::Mains)});
    ExpectRanked(RankHosts(request),
                 {{2, PlacementReason::ThisDevice}, {1, PlacementReason::HostingOrder}, {3, PlacementReason::NothingAfter}});
  }

  TEST_METHOD(ThePenaltiesGrowAndNeverPassTheWorst)
  {
    std::uint16_t previous = 0;
    for (const std::uint64_t latency : {std::uint64_t{0}, std::uint64_t{1000}, std::uint64_t{50'000}, std::uint64_t{1'000'000},
                                        std::uint64_t{49'999'999}, std::uint64_t{50'000'000}, std::numeric_limits<std::uint64_t>::max()})
    {
      const auto penalties = PenaltiesOf(Measured(1, latency, latency, EnergyState::Mains));
      Assert::IsTrue(penalties.latency >= previous && penalties.latency <= Encoding::RANKING_PENALTY_MAX);
      previous = penalties.latency;
    }
    Assert::IsTrue(PenaltiesOf(Measured(1, 50'000, 10'000'000, EnergyState::Battery)) ==
                   Encoding::RankingPenalties{.data = 0, .latency = 500, .cost = 500, .energy = 500});
    Assert::IsTrue(PenaltiesOf(Candidate(1, false, true)) ==
                   Encoding::RankingPenalties{.data = 0, .latency = 1000, .cost = 1000, .energy = 1000});
  }

  TEST_METHOD(AMachineThatIsRuledOutIsNamedWithEveryReason)
  {
    PlacementCandidate rented = Node(2, NodePlace::Rented);
    rented.hasCapabilities = Fact::No;
    auto request = Request({Candidate(1, false, true), rented});
    request.needs.isSensitive = Fact::Yes;
    const auto ranked = RankHosts(request);
    ExpectRanked(ranked, {{1, PlacementReason::NothingAfter}});
    Assert::IsTrue(ranked.leftOut ==
                   std::vector{Encoding::LeftOutHost{
                     .device = Name(2), .constraints = {PlacementConstraint::Sensitivity, PlacementConstraint::Capabilities}}});
  }

  TEST_METHOD(TheMachineYouChoseComesFirst)
  {
    auto request = Request({Candidate(1, true, true), Candidate(2, false, true), Candidate(3, false, false)});
    request.chosen = Name(3); // also where it was not reachable when last heard of
    ExpectRanked(RankHosts(request), {{3, PlacementReason::Chosen}, {1, PlacementReason::Latency}, {2, PlacementReason::NothingAfter}});
  }

  TEST_METHOD(YourChoiceMovesNoConstraint)
  {
    auto request = Request({Candidate(1, false, true), Node(2, NodePlace::Rented)});
    request.needs.isSensitive = Fact::Yes;
    request.chosen = Name(2);
    const auto ranked = RankHosts(request);
    ExpectRanked(ranked, {{1, PlacementReason::NothingAfter}});
    Assert::IsTrue(ranked.leftOut.size() == 1 && ranked.leftOut.front().device == Name(2));
  }

  TEST_METHOD(AMachineThatWasNotGivenIsNeverNamed)
  {
    auto request = Request({Candidate(1, false, true), Candidate(2, false, true)});
    request.chosen = Name(7);
    ExpectRanked(RankHosts(request), {{1, PlacementReason::HostingOrder}, {2, PlacementReason::NothingAfter}});
  }

  TEST_METHOD(EveryMachineGivenIsInOneListOnceInWhateverOrderTheyCome)
  {
    // Five machines that all stand differently, and one that is ruled out.
    PlacementCandidate withoutData = Measured(3, 1000, 0, EnergyState::Mains);
    withoutData.holdsData = Fact::No;
    PlacementCandidate ruledOut = Measured(6, 0, 0, EnergyState::Mains);
    ruledOut.reachesObjects = Fact::Unknown;
    std::array machines{Measured(1, 1000, 0, EnergyState::Mains),
                        Measured(2, 9000, 0, EnergyState::Mains),
                        withoutData,
                        Candidate(4, false, false),
                        Measured(5, 1000, 0, EnergyState::BatteryLow),
                        ruledOut};
    std::array<std::size_t, 6> order{0, 1, 2, 3, 4, 5};
    const auto expected = RankHosts(Request({machines.begin(), machines.end()}));
    Assert::AreEqual(std::size_t{5}, expected.hosts.size());
    Assert::AreEqual(std::size_t{1}, expected.leftOut.size());
    do
    {
      std::vector<PlacementCandidate> given;
      given.reserve(order.size());
      for (const std::size_t index : order)
      {
        given.push_back(machines[index]);
      }
      Assert::IsTrue(RankHosts(Request(given)) == expected);
    } while (std::ranges::next_permutation(order).found);
  }

  TEST_METHOD(AMachineGivenTwiceIsNamedOnceAtItsBetterStanding)
  {
    auto request = Request({Candidate(1, false, false), Candidate(2, false, true), Candidate(1, false, true)});
    ExpectRanked(RankHosts(request), {{2, PlacementReason::HostingOrder}, {1, PlacementReason::NothingAfter}});
    // And at none of the two where one of them is ruled out.
    request.hosts.front().reachesObjects = Fact::No;
    const auto ranked = RankHosts(request);
    ExpectRanked(ranked, {{2, PlacementReason::NothingAfter}});
    Assert::AreEqual(std::size_t{1}, ranked.leftOut.size());
  }
};

} // namespace Neuron::PlacementCoreTests
