// Tests/PlacementCoreTests/HostRankingTests.cpp
#include "pch.h"
#include "PlacementCore/HostRanking.h"
#include "Tests/PlacementCoreTests/Candidates.h"

#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::PlacementCoreTests
{

using Encoding::PlacementReason;
using PlacementCore::RankHosts;

TEST_CLASS(HostRankingTests)
{
public:
  TEST_METHOD(ThisDeviceComesFirstWhereverItStands)
  {
    const std::vector hosts{Candidate(1, false, true), Candidate(2, false, true), Candidate(3, true, true)};
    ExpectRanked(RankHosts(hosts), {{3, PlacementReason::ThisDevice}, {1, PlacementReason::Reachable}, {2, PlacementReason::Reachable}});
  }

  TEST_METHOD(ThisDeviceNeedsNoWordThatItIsReachable)
  {
    const std::vector hosts{Candidate(1, false, true), Candidate(2, true, false)};
    ExpectRanked(RankHosts(hosts), {{2, PlacementReason::ThisDevice}, {1, PlacementReason::Reachable}});
  }

  TEST_METHOD(OthersKeepTheHostingSetsOrderAndTheUnreachableComeLast)
  {
    const std::vector hosts{Candidate(9, false, false), Candidate(5, false, true), Candidate(7, false, false), Candidate(2, false, true)};
    ExpectRanked(RankHosts(hosts), {{5, PlacementReason::Reachable},
                                    {2, PlacementReason::Reachable},
                                    {9, PlacementReason::NotReachable},
                                    {7, PlacementReason::NotReachable}});
  }

  TEST_METHOD(AMachineGivenTwiceIsNamedOnceAtItsBetterStanding)
  {
    const std::vector hosts{Candidate(1, false, false), Candidate(2, false, true), Candidate(1, false, true)};
    ExpectRanked(RankHosts(hosts), {{2, PlacementReason::Reachable}, {1, PlacementReason::Reachable}});
  }

  TEST_METHOD(NothingGivenIsNothingRanked)
  {
    Assert::IsTrue(RankHosts({}).empty());
  }
};

} // namespace Neuron::PlacementCoreTests
