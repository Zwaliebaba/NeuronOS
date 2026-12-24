// Tests/PlacementCoreTests/ConstraintsTests.cpp: each hard constraint by itself, and that the unknown never passes.
#include "pch.h"
#include "PlacementCore/Constraints.h"
#include "Tests/PlacementCoreTests/Candidates.h"

#include <initializer_list>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::PlacementCoreTests
{
namespace
{

using Encoding::DeviceRole;
using Encoding::Fact;
using Encoding::HardwareKind;
using Encoding::NodePlace;
using Encoding::PlacementCandidate;
using Encoding::PlacementConstraint;
using Encoding::WorkNeeds;

[[nodiscard]] Encoding::RegionName Region(std::string_view _name)
{
  return {_name.begin(), _name.end()};
}

/// The constraint fails or passes as said, and no other one has anything to say.
void ExpectOnly(PlacementConstraint _constraint, bool _passes, const WorkNeeds& _needs, const PlacementCandidate& _machine)
{
  const std::vector<PlacementConstraint> expected = _passes ? std::vector<PlacementConstraint>{} : std::vector{_constraint};
  Assert::IsTrue(PlacementCore::FailedConstraints(_needs, _machine) == expected);
}

} // namespace

TEST_CLASS(ConstraintsTests)
{
public:
  TEST_METHOD(WhatIsSensitiveNeverGoesToARentedNode)
  {
    // Work that is not known to be free of it is sensitive.
    for (const Fact isSensitive : {Fact::Yes, Fact::Unknown})
    {
      WorkNeeds needs = PlainNeeds();
      needs.isSensitive = isSensitive;
      PlacementCandidate cache = Candidate(2, false, true);
      cache.host.role = DeviceRole::Cache;
      ExpectOnly(PlacementConstraint::Sensitivity, true, needs, Candidate(1, false, true));
      ExpectOnly(PlacementConstraint::Sensitivity, true, needs, cache);
      ExpectOnly(PlacementConstraint::Sensitivity, true, needs, Node(3, NodePlace::OnPremises));
      ExpectOnly(PlacementConstraint::Sensitivity, false, needs, Node(4, NodePlace::Rented));
      PlacementCandidate somewhere = Node(5, NodePlace::Rented);
      somewhere.host.nodePlace.reset();
      ExpectOnly(PlacementConstraint::Sensitivity, false, needs, somewhere);
    }
    ExpectOnly(PlacementConstraint::Sensitivity, true, PlainNeeds(), Node(4, NodePlace::Rented));
  }

  TEST_METHOD(AMachineOfNoKnownKindIsNotTrusted)
  {
    PlacementCandidate stranger = Candidate(1, false, true);
    stranger.host.role = static_cast<DeviceRole>(9);
    WorkNeeds needs = PlainNeeds();
    needs.isSensitive = Fact::Yes;
    Assert::IsTrue(PlacementCore::FailedConstraints(needs, stranger) ==
                   std::vector{PlacementConstraint::Sensitivity, PlacementConstraint::Clearance});
  }

  /// Whatever a machine is said to be, sensitive work goes to none that is not known to be yours (ADR-093).
  TEST_METHOD(AMachineThatIsNotYoursGetsOnlyWhatMayLeave)
  {
    for (PlacementCandidate machine : {Candidate(1, false, true), Node(2, NodePlace::OnPremises), Node(3, NodePlace::Rented)})
    {
      for (const Fact isYours : {Fact::Unknown, Fact::No})
      {
        machine.isYours = isYours;
        for (const Fact isSensitive : {Fact::Unknown, Fact::Yes})
        {
          WorkNeeds needs = PlainNeeds();
          needs.isSensitive = isSensitive;
          ExpectOnly(PlacementConstraint::Sensitivity, false, needs, machine);
        }
        for (const Fact isCleared : {Fact::Unknown, Fact::No, Fact::Yes})
        {
          PlacementCandidate asked = machine;
          asked.isCleared = isCleared;
          ExpectOnly(PlacementConstraint::Clearance, isCleared == Fact::Yes, PlainNeeds(), asked);
        }
      }
    }
  }

  TEST_METHOD(LimitedWorkStaysInItsRegions)
  {
    WorkNeeds needs = PlainNeeds();
    needs.isRegionLimited = Fact::Yes;
    needs.regions = {Region("eu-north"), Region("eu-west")};
    PlacementCandidate machine = Candidate(1, false, true);
    ExpectOnly(PlacementConstraint::Region, false, needs, machine); // nobody said where it is
    machine.measured.region = Region("eu-west");
    ExpectOnly(PlacementConstraint::Region, true, needs, machine);
    machine.measured.region = Region("eu-wes");
    ExpectOnly(PlacementConstraint::Region, false, needs, machine);
    machine.measured.region = Region("us-east");
    ExpectOnly(PlacementConstraint::Region, false, needs, machine);
    ExpectOnly(PlacementConstraint::Region, true, PlainNeeds(), machine);
    // This device is no exception.
    machine.host.isThisDevice = true;
    ExpectOnly(PlacementConstraint::Region, false, needs, machine);
  }

  TEST_METHOD(WorkNotKnownToBeFreeOfRegionsGoesNowhere)
  {
    WorkNeeds needs = PlainNeeds();
    needs.isRegionLimited = Fact::Unknown;
    PlacementCandidate machine = Candidate(1, false, true);
    machine.measured.region = Region("eu-west");
    ExpectOnly(PlacementConstraint::Region, false, needs, machine);
  }

  TEST_METHOD(TheMachineReachesTheObjects)
  {
    PlacementCandidate machine = Candidate(1, false, true);
    for (const Fact fact : {Fact::Unknown, Fact::No, Fact::Yes})
    {
      machine.reachesObjects = fact;
      ExpectOnly(PlacementConstraint::Reach, fact == Fact::Yes, PlainNeeds(), machine);
    }
  }

  TEST_METHOD(ANodeIsClearedOnlyForWhatWasPlacedOnIt)
  {
    PlacementCandidate node = Node(1, NodePlace::OnPremises);
    PlacementCandidate home = Candidate(2, false, true);
    for (const Fact fact : {Fact::Unknown, Fact::No, Fact::Yes})
    {
      node.isCleared = fact;
      ExpectOnly(PlacementConstraint::Clearance, fact == Fact::Yes, PlainNeeds(), node);
      home.isCleared = fact;
      ExpectOnly(PlacementConstraint::Clearance, true, PlainNeeds(), home); // it may read everything of yours
    }
  }

  TEST_METHOD(TheMachineHasTheHardware)
  {
    WorkNeeds needs = PlainNeeds();
    needs.hardware = {HardwareKind::Gpu};
    PlacementCandidate machine = Candidate(1, false, true);
    ExpectOnly(PlacementConstraint::Hardware, false, needs, machine);
    machine.measured.hardware = {HardwareKind::Gpu};
    ExpectOnly(PlacementConstraint::Hardware, true, needs, machine);
    needs.memoryBytes = 4096;
    ExpectOnly(PlacementConstraint::Hardware, false, needs, machine); // nobody said how much it has
    machine.measured.memoryBytes = 4095;
    ExpectOnly(PlacementConstraint::Hardware, false, needs, machine);
    machine.measured.memoryBytes = 4096;
    ExpectOnly(PlacementConstraint::Hardware, true, needs, machine);
  }

  TEST_METHOD(TheCapabilitiesAreValidThere)
  {
    PlacementCandidate machine = Candidate(1, false, true);
    for (const Fact fact : {Fact::Unknown, Fact::No, Fact::Yes})
    {
      machine.hasCapabilities = fact;
      ExpectOnly(PlacementConstraint::Capabilities, fact == Fact::Yes, PlainNeeds(), machine);
    }
  }

  TEST_METHOD(WhereNothingIsKnownEverythingFails)
  {
    PlacementCandidate node;
    node.host.role = DeviceRole::Node;
    WorkNeeds needs;
    needs.hardware = {HardwareKind::Gpu};
    using enum PlacementConstraint;
    Assert::IsTrue(PlacementCore::FailedConstraints(needs, node) ==
                   std::vector{Sensitivity, PlacementConstraint::Region, Reach, Clearance, Hardware, Capabilities});
  }
};

} // namespace Neuron::PlacementCoreTests
