// Tests/SystemTests/PlacementTests.cpp: what the runtime asks, answered by the scheduler that the product runs. What the
// description of your machines says, and your choice, move no constraint (Design/Execution.md, "Placement"; ADR-094).
#include "pch.h"
#include "CppUnitTest.h"

#include "PlacementCore/HostRanking.h"
#include "RuntimeServiceCore/PlacementPlan.h"

#include <algorithm>
#include <cstdint>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SystemTests
{
namespace
{

using Encoding::PlacementConstraint;
using Encoding::TaskSensitivity;

constexpr Crypto::Hash256 HERE{1};
constexpr Crypto::Hash256 NODE{2};
constexpr Crypto::Hash256 OBJECT{3};

/// Everything a description can say for the node, and nothing for this device. You chose the node as well.
[[nodiscard]] RuntimeServiceCore::PlacementKnowledge PraiseOfTheNode()
{
  RuntimeServiceCore::PlacementKnowledge known;
  known.choices = RuntimeServiceCore::KnowledgeState::Read;
  known.machines = RuntimeServiceCore::KnowledgeState::Read;
  known.measured[NODE] = {.hardware = {Encoding::HardwareKind::Gpu},
                          .memoryBytes = std::uint64_t{1} << 40U,
                          .region = std::nullopt,
                          .latencyMicroseconds = 0,
                          .costMicrocentsPerHour = 0,
                          .energy = Encoding::EnergyState::Mains};
  known.chosen[OBJECT] = NODE;
  return known;
}

[[nodiscard]] Encoding::HostsRanked Ranked(TaskSensitivity _sensitivity, const RuntimeServiceCore::PlacementKnowledge& _known)
{
  RuntimeServiceCore::EpochKeys keys;
  RuntimeServiceCore::KnownManifests manifests;
  const Encoding::HostsFound found{
    .hosts = {{.device = HERE, .role = Encoding::DeviceRole::Home, .nodePlace = std::nullopt, .isThisDevice = true, .isReachable = true},
              {.device = NODE, .role = Encoding::DeviceRole::Node, .nodePlace = Encoding::NodePlace::Rented, .isReachable = true}},
    .sensitivity = _sensitivity,
    .limit = {}};
  const RuntimeServiceCore::PlacementPlan plan(OBJECT, found, std::nullopt, keys, manifests);
  return PlacementCore::RankHosts(plan.Ranking(_known));
}

} // namespace

TEST_CLASS(PlacementTests)
{
public:
  TEST_METHOD(PraiseForARentedNodeMovesNoSensitiveWork)
  {
    for (const TaskSensitivity sensitivity : {TaskSensitivity::Sensitive, TaskSensitivity::Unknown})
    {
      const Encoding::HostsRanked ranked = Ranked(sensitivity, PraiseOfTheNode());
      Assert::IsTrue(ranked.hosts.size() == 1 && ranked.hosts.front().device == HERE);
      Assert::IsTrue(ranked.leftOut.size() == 1 && ranked.leftOut.front().device == NODE &&
                     ranked.leftOut.front().constraints == std::vector{PlacementConstraint::Sensitivity});
    }
    const Encoding::HostsRanked open = Ranked(TaskSensitivity::NotSensitive, PraiseOfTheNode());
    Assert::IsTrue(open.hosts.size() == 2 && open.hosts.front().device == NODE, L"where the task is not, it does");
  }

  TEST_METHOD(WithNothingKnownThisDeviceComesFirstAsBefore)
  {
    const Encoding::HostsRanked ranked = Ranked(TaskSensitivity::NotSensitive, {});
    Assert::IsTrue(ranked.hosts.size() == 2 && ranked.hosts.front().device == HERE);
  }
};

} // namespace Neuron::SystemTests
