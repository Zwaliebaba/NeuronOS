// Tests/WorkspaceCoreTests/MachinesTests.cpp: the shared description of your machines.
#include "pch.h"
#include "Tests/WorkspaceCoreTests/Versions.h"
#include "WorkspaceCore/Machines.h"

#include <array>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::WorkspaceCoreTests
{
namespace
{

using Encoding::EnergyState;
using Encoding::HardwareKind;
using Encoding::MachineMeasurements;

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

[[nodiscard]] Edit Described(std::string_view _region, std::uint64_t _costMicrocentsPerHour, bool _hasGpu)
{
  Edit edit;
  Assert::IsTrue(WorkspaceCore::SetRegion(edit, SERVER, BytesOf(_region)));
  Assert::IsTrue(WorkspaceCore::SetCost(edit, SERVER, _costMicrocentsPerHour));
  Assert::IsTrue(WorkspaceCore::SetHardware(edit, SERVER, HardwareKind::Gpu, _hasGpu));
  return edit;
}

} // namespace

TEST_CLASS(MachinesTests)
{
public:
  TEST_METHOD(WhatIsWrittenIsRead)
  {
    MergeDocument machines(OBJECT);
    Edit edit = Described("eu-west", 0x0102030405060708, true);
    Assert::IsTrue(WorkspaceCore::SetMemory(edit, SERVER, std::uint64_t{1} << 33U));
    Assert::IsTrue(WorkspaceCore::SetLatency(edit, PHONE, SERVER, 9000));
    Assert::IsTrue(WorkspaceCore::SetEnergy(edit, SERVER, EnergyState::Mains));
    Assert::IsTrue(WorkspaceCore::SetEnergy(edit, PHONE, EnergyState::BatteryLow));
    (void)MakeVersion(machines, Name(1), edit);
    const MachineMeasurements server{.hardware = {HardwareKind::Gpu},
                                     .memoryBytes = std::uint64_t{1} << 33U,
                                     .region = BytesOf("eu-west"),
                                     .latencyMicroseconds = 9000,
                                     .costMicrocentsPerHour = 0x0102030405060708,
                                     .energy = EnergyState::Mains};
    Assert::IsTrue(WorkspaceCore::MeasurementsOf(machines, PHONE, SERVER) == server);
    // A latency is from one machine to another, and nobody has measured the way back.
    MachineMeasurements phone;
    phone.energy = EnergyState::BatteryLow;
    Assert::IsTrue(WorkspaceCore::MeasurementsOf(machines, SERVER, PHONE) == phone);
  }

  TEST_METHOD(WhatWasNotWrittenIsUnknown)
  {
    const MergeDocument machines(OBJECT);
    Assert::IsTrue(WorkspaceCore::MeasurementsOf(machines, PHONE, SERVER) == MachineMeasurements{});
  }

  TEST_METHOD(WhatTwoDevicesWroteApartIsUnknownWhereItDiffers)
  {
    for (const MergeDocument& copy : Apart(Described("eu-west", 5, true), Described("us-east", 5, false)))
    {
      MachineMeasurements agreed;
      agreed.costMicrocentsPerHour = 5;
      Assert::IsTrue(WorkspaceCore::MeasurementsOf(copy, PHONE, SERVER) == agreed);
    }
  }

  TEST_METHOD(WhatWasTypedInApartIsAllShownUntilOneIsTypedAgain)
  {
    MergeDocument machines(OBJECT);
    Assert::IsTrue(WorkspaceCore::WrittenOf(machines, SERVER) == WorkspaceCore::WrittenOfMachine{});
    std::array copies = Apart(Described("us-east", 5, true), Described("eu-west", 5, true));
    for (const MergeDocument& copy : copies)
    {
      const WorkspaceCore::WrittenOfMachine written = WorkspaceCore::WrittenOf(copy, SERVER);
      Assert::AreEqual(std::size_t{2}, written.regions.size());
      Assert::IsTrue(std::ranges::contains(written.regions, BytesOf("eu-west")) &&
                     std::ranges::contains(written.regions, BytesOf("us-east")));
      Assert::IsTrue(written.costsMicrocentsPerHour == std::vector<std::uint64_t>{5} && written.energies.empty());
      Assert::IsTrue(WorkspaceCore::WrittenOf(copy, PHONE) == WorkspaceCore::WrittenOfMachine{});
    }
    Edit edit;
    Assert::IsTrue(WorkspaceCore::SetRegion(edit, SERVER, BytesOf("eu-west")));
    const MadeVersion chosen = MakeVersion(copies[0], Name(4), edit);
    TakeAll(copies[1], std::vector{chosen});
    for (const MergeDocument& copy : copies)
    {
      Assert::IsTrue(WorkspaceCore::WrittenOf(copy, SERVER).regions == std::vector<Encoding::RegionName>{BytesOf("eu-west")});
    }
  }

  TEST_METHOD(WhatDoesNotReadIsUnknown)
  {
    MergeDocument machines(OBJECT);
    Edit edit;
    for (std::uint8_t entry = 1; entry <= 6; ++entry)
    {
      std::vector<std::uint8_t> key{entry};
      key.insert(key.end(), SERVER.begin(), SERVER.end());
      if (entry == 1)
      {
        key.push_back(1);
      }
      if (entry == 4)
      {
        key.insert(key.begin() + 1, PHONE.begin(), PHONE.end());
      }
      edit.Put(std::move(key), {9, 9});
    }
    (void)MakeVersion(machines, Name(1), edit);
    // Two bytes are no number, no energy state and no flag, and 9 is no character of a region's name.
    Assert::IsTrue(WorkspaceCore::MeasurementsOf(machines, PHONE, SERVER) == MachineMeasurements{});
  }

  TEST_METHOD(WhatIsNoMeasurement)
  {
    Edit edit;
    Assert::IsFalse(WorkspaceCore::SetRegion(edit, SERVER, BytesOf("")));
    Assert::IsFalse(WorkspaceCore::SetRegion(edit, SERVER, BytesOf("EU-west")));
    Assert::IsFalse(WorkspaceCore::SetRegion(edit, SERVER, std::vector<std::uint8_t>(Encoding::REGION_NAME_BYTES_MAX + 1, 'a')));
    Assert::IsFalse(WorkspaceCore::SetRegion(edit, Hash256{}, BytesOf("eu-west")));
    Assert::IsFalse(WorkspaceCore::SetHardware(edit, SERVER, static_cast<HardwareKind>(200), true));
    Assert::IsFalse(WorkspaceCore::SetEnergy(edit, SERVER, static_cast<EnergyState>(4)));
    Assert::IsFalse(WorkspaceCore::SetLatency(edit, SERVER, SERVER, 1));
    Assert::IsFalse(WorkspaceCore::SetMemory(edit, Hash256{}, 1));
    Assert::IsTrue(edit.IsEmpty());
  }

  TEST_METHOD(OnlyALatencyThatMovedFarIsWrittenAgain)
  {
    Assert::IsTrue(WorkspaceCore::IsLatencyWorthWriting(std::nullopt, 0));
    Assert::IsFalse(WorkspaceCore::IsLatencyWorthWriting(10'000, 10'000));
    Assert::IsFalse(WorkspaceCore::IsLatencyWorthWriting(10'000, 19'999));
    Assert::IsTrue(WorkspaceCore::IsLatencyWorthWriting(10'000, 20'000));
    Assert::IsFalse(WorkspaceCore::IsLatencyWorthWriting(10'000, 5001));
    Assert::IsTrue(WorkspaceCore::IsLatencyWorthWriting(10'000, 5000));
    Assert::IsFalse(WorkspaceCore::IsLatencyWorthWriting(100, 2000), L"machines beside each other are all alike");
    Assert::IsTrue(WorkspaceCore::IsLatencyWorthWriting(100, 4000));
    Assert::IsTrue(WorkspaceCore::IsLatencyWorthWriting(4000, 0));
  }
};

} // namespace Neuron::WorkspaceCoreTests
