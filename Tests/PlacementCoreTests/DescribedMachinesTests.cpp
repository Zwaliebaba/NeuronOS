// Tests/PlacementCoreTests/DescribedMachinesTests.cpp
//
// Placement over the shared description of your machines, as the runtime puts the two together: the role and the place
// of a machine from the key-event log, and what was measured from the description.
#include "pch.h"
#include "PlacementCore/HostRanking.h"
#include "Tests/PlacementCoreTests/Candidates.h"
#include "WorkspaceCore/Machines.h"
#include "WorkspaceCore/MergeDocument.h"

#include <cstdint>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::PlacementCoreTests
{
namespace
{

using Encoding::EnergyState;
using Encoding::Fact;
using Encoding::NodePlace;
using Encoding::PlacementConstraint;
using Encoding::PlacementReason;
using PlacementCore::RankHosts;
using WorkspaceCore::Edit;
using WorkspaceCore::MergeDocument;

/// The description with one edit in it.
[[nodiscard]] MergeDocument Described(const Edit& _edit)
{
  MergeDocument machines(Name(100));
  const auto written = machines.Write(_edit);
  if (!written)
  {
    Assert::Fail(L"the edit can't be written");
    return machines;
  }
  Assert::IsTrue(machines.Take({.change = Name(101), .follows = written->follows, .content = written->content}) ==
                 WorkspaceCore::TakeResult::Taken);
  return machines;
}

[[nodiscard]] Encoding::PlacementCandidate WithWhatIsDescribed(Encoding::PlacementCandidate _machine, const MergeDocument& _machines)
{
  _machine.measured = WorkspaceCore::MeasurementsOf(_machines, Name(1), _machine.host.device);
  return _machine;
}

} // namespace

TEST_CLASS(DescribedMachinesTests)
{
public:
  TEST_METHOD(TheDescriptionRanksTheMachines)
  {
    Edit edit;
    Assert::IsTrue(WorkspaceCore::SetEnergy(edit, Name(1), EnergyState::Battery));
    Assert::IsTrue(WorkspaceCore::SetCost(edit, Name(1), 0));
    Assert::IsTrue(WorkspaceCore::SetEnergy(edit, Name(2), EnergyState::Mains));
    Assert::IsTrue(WorkspaceCore::SetCost(edit, Name(2), 0));
    Assert::IsTrue(WorkspaceCore::SetLatency(edit, Name(1), Name(2), 2000));
    const MergeDocument machines = Described(edit);
    const auto request =
      Request({WithWhatIsDescribed(Candidate(1, true, true), machines), WithWhatIsDescribed(Candidate(2, false, true), machines)});
    ExpectRanked(RankHosts(request), {{2, PlacementReason::Energy}, {1, PlacementReason::NothingAfter}});
  }

  TEST_METHOD(ADeviceThatWritesTheDescriptionCantPromoteItself)
  {
    // The rented node says the best of itself in every entry there is, and adds entries of every other kind that could
    // be taken for a role or a place.
    constexpr std::uint8_t RENTED = 2;
    Edit edit;
    Assert::IsTrue(WorkspaceCore::SetHardware(edit, Name(RENTED), Encoding::HardwareKind::Gpu, true));
    Assert::IsTrue(WorkspaceCore::SetMemory(edit, Name(RENTED), UINT64_MAX));
    Assert::IsTrue(WorkspaceCore::SetRegion(edit, Name(RENTED), {'h', 'o', 'm', 'e'}));
    Assert::IsTrue(WorkspaceCore::SetCost(edit, Name(RENTED), 0));
    Assert::IsTrue(WorkspaceCore::SetEnergy(edit, Name(RENTED), EnergyState::Mains));
    Assert::IsTrue(WorkspaceCore::SetLatency(edit, Name(1), Name(RENTED), 0));
    for (std::uint8_t entry = 7; entry != 0; ++entry)
    {
      Merge::Value key{entry};
      const auto name = Name(RENTED);
      key.insert(key.end(), name.begin(), name.end());
      edit.Put(std::move(key), {static_cast<std::uint8_t>(Encoding::DeviceRole::Home)});
    }
    const MergeDocument machines = Described(edit);
    const auto node = WithWhatIsDescribed(Node(RENTED, NodePlace::Rented), machines);
    Assert::IsTrue(node.measured.memoryBytes == UINT64_MAX); // it was read
    auto request = Request({WithWhatIsDescribed(Candidate(1, true, true), machines), node});
    request.needs.isSensitive = Fact::Yes;
    request.chosen = Name(RENTED);
    const auto ranked = RankHosts(request);
    ExpectRanked(ranked, {{1, PlacementReason::NothingAfter}});
    Assert::IsTrue(ranked.leftOut ==
                   std::vector{Encoding::LeftOutHost{.device = Name(RENTED), .constraints = {PlacementConstraint::Sensitivity}}});
  }
};

} // namespace Neuron::PlacementCoreTests
