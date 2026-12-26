// Tests/WorkspaceCoreTests/PlacementChoicesTests.cpp: what you decide about placement, in the workspace.
#include "pch.h"
#include "Tests/WorkspaceCoreTests/Versions.h"
#include "WorkspaceCore/PlacementChoices.h"

#include <array>
#include <optional>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::WorkspaceCoreTests
{
namespace
{

using Encoding::EnergyState;
using Encoding::RankingWeights;

constexpr Hash256 LEDGER = Name(0x60);
constexpr Hash256 PHONE = Name(0x11);
constexpr Hash256 SERVER = Name(0x12);

/// What two devices that each made one edit, apart from the other, both show afterwards.
[[nodiscard]] std::array<MergeDocument, 2> Apart(const Edit& _one, const Edit& _other)
{
  std::array copies{MergeDocument(OBJECT), MergeDocument(OBJECT)};
  const MadeVersion one = MakeVersion(copies[0], Name(2), _one);
  const MadeVersion other = MakeVersion(copies[1], Name(3), _other);
  TakeAll(copies[0], std::vector{other});
  TakeAll(copies[1], std::vector{one});
  return copies;
}

[[nodiscard]] Edit Choice(const Hash256& _machine)
{
  Edit edit;
  Assert::IsTrue(WorkspaceCore::ChooseMachine(edit, LEDGER, _machine));
  return edit;
}

[[nodiscard]] Edit Weights(std::optional<EnergyState> _energyHere, const RankingWeights& _weights)
{
  Edit edit;
  Assert::IsTrue(WorkspaceCore::SetRankingWeights(edit, _energyHere, _weights));
  return edit;
}

[[nodiscard]] Edit MachinesObject(const Hash256& _machines)
{
  Edit edit;
  Assert::IsTrue(WorkspaceCore::SetMachinesObject(edit, _machines));
  return edit;
}

} // namespace

TEST_CLASS(PlacementChoicesTests)
{
public:
  TEST_METHOD(AMachineIsChosenAndLeftToTheRankingAgain)
  {
    MergeDocument workspace(OBJECT);
    Assert::IsTrue(WorkspaceCore::ChosenMachineFor(workspace, LEDGER) == std::nullopt);
    (void)MakeVersion(workspace, Name(1), Choice(SERVER));
    Assert::IsTrue(WorkspaceCore::ChosenMachineFor(workspace, LEDGER) == SERVER);
    Assert::IsTrue(WorkspaceCore::ChosenMachineFor(workspace, Name(0x61)) == std::nullopt);
    Edit removal;
    WorkspaceCore::LeaveToTheRanking(removal, LEDGER);
    (void)MakeVersion(workspace, Name(2), removal);
    Assert::IsTrue(WorkspaceCore::ChosenMachineFor(workspace, LEDGER) == std::nullopt);
  }

  TEST_METHOD(TwoMachinesChosenApartAreBothShownAndNeitherCounts)
  {
    for (const MergeDocument& copy : Apart(Choice(SERVER), Choice(PHONE)))
    {
      Assert::IsTrue(WorkspaceCore::MachinesChosenFor(copy, LEDGER) == std::vector{PHONE, SERVER});
      Assert::IsTrue(WorkspaceCore::ChosenMachineFor(copy, LEDGER) == std::nullopt);
    }
    for (const MergeDocument& copy : Apart(Choice(SERVER), Choice(SERVER)))
    {
      Assert::IsTrue(WorkspaceCore::ChosenMachineFor(copy, LEDGER) == SERVER);
    }
  }

  TEST_METHOD(WeightsGoByTheEnergyStateAndFallBackToTheGeneralOnes)
  {
    MergeDocument workspace(OBJECT);
    const RankingWeights general{.data = 1000, .latency = 2, .cost = 3, .energy = 4};
    const RankingWeights onBattery{.data = 1, .latency = 0, .cost = 0, .energy = 300};
    Assert::IsTrue(WorkspaceCore::RankingWeightsFor(workspace, std::nullopt) == std::nullopt);
    (void)MakeVersion(workspace, Name(1), Weights(EnergyState::Battery, onBattery));
    Assert::IsTrue(WorkspaceCore::RankingWeightsFor(workspace, EnergyState::Mains) == std::nullopt);
    (void)MakeVersion(workspace, Name(2), Weights(std::nullopt, general));
    Assert::IsTrue(WorkspaceCore::RankingWeightsFor(workspace, EnergyState::Battery) == onBattery);
    Assert::IsTrue(WorkspaceCore::RankingWeightsFor(workspace, EnergyState::Mains) == general);
    Assert::IsTrue(WorkspaceCore::RankingWeightsFor(workspace, std::nullopt) == general);
  }

  TEST_METHOD(DifferentWeightsSetApartGiveWayToTheDefault)
  {
    const RankingWeights one{.data = 1, .latency = 2, .cost = 3, .energy = 4};
    const RankingWeights other{.data = 4, .latency = 3, .cost = 2, .energy = 1};
    for (const MergeDocument& copy : Apart(Weights(std::nullopt, one), Weights(std::nullopt, other)))
    {
      Assert::IsTrue(WorkspaceCore::RankingWeightsFor(copy, std::nullopt) == std::nullopt);
      const std::vector<RankingWeights> written = WorkspaceCore::WeightsWritten(copy);
      Assert::IsTrue(written.size() == 2 && std::ranges::contains(written, one) && std::ranges::contains(written, other));
    }
  }

  TEST_METHOD(WeightsAreTakenBack)
  {
    MergeDocument workspace(OBJECT);
    const RankingWeights onBattery{.data = 1, .latency = 0, .cost = 0, .energy = 300};
    (void)MakeVersion(workspace, Name(1), Weights(std::nullopt, {.data = 1, .latency = 2, .cost = 3, .energy = 4}));
    (void)MakeVersion(workspace, Name(2), Weights(EnergyState::Battery, onBattery));
    Assert::AreEqual(std::size_t{1}, WorkspaceCore::WeightsWritten(workspace).size(), L"those for one state are not among them");
    Edit edit;
    WorkspaceCore::LeaveWeightsToTheDefault(edit);
    (void)MakeVersion(workspace, Name(3), edit);
    Assert::IsTrue(WorkspaceCore::WeightsWritten(workspace).empty());
    Assert::IsTrue(WorkspaceCore::RankingWeightsFor(workspace, std::nullopt) == std::nullopt);
    Assert::IsTrue(WorkspaceCore::RankingWeightsFor(workspace, EnergyState::Battery) == onBattery);
  }

  TEST_METHOD(OfTwoDescriptionsMadeApartEveryDeviceReadsTheSame)
  {
    for (const MergeDocument& copy : Apart(MachinesObject(Name(0x81)), MachinesObject(Name(0x80))))
    {
      Assert::IsTrue(WorkspaceCore::MachinesObjectOf(copy) == Name(0x80));
    }
    Assert::IsTrue(WorkspaceCore::MachinesObjectOf(MergeDocument(OBJECT)) == std::nullopt);
  }

  TEST_METHOD(WhatIsNoChoice)
  {
    Edit edit;
    Assert::IsFalse(WorkspaceCore::ChooseMachine(edit, Hash256{}, SERVER));
    Assert::IsFalse(WorkspaceCore::ChooseMachine(edit, LEDGER, Hash256{}));
    Assert::IsFalse(WorkspaceCore::SetMachinesObject(edit, Hash256{}));
    Assert::IsFalse(WorkspaceCore::SetRankingWeights(edit, std::nullopt, {.data = 1001, .latency = 0, .cost = 0, .energy = 0}));
    Assert::IsTrue(edit.IsEmpty());
  }
};

} // namespace Neuron::WorkspaceCoreTests
