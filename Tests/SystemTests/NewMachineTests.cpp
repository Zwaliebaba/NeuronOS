// Tests/SystemTests/NewMachineTests.cpp
//
// A whole installation on a machine that is no device of anyone's yet (ADR-125): its object store is empty, so its
// identity broker starts without an identity. Every service runs as its own main runs it.
#include "pch.h"
#include "Tests/SystemTests/SimulatedPair.h"

#include "Encoding/DeviceKeys.h"
#include "Encoding/DeviceLock.h"
#include "Encoding/StoreRecord.h"

#include <cstdint>
#include <optional>
#include <string_view>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SystemTests
{
namespace
{

constexpr std::string_view NO_DEVICE_YET = "no device of anyone's yet";

/// Every value the broker has had its store keep under that name, in the order they were kept.
[[nodiscard]] std::vector<std::vector<std::uint8_t>> KeptBy(const SimulatedPair& _pair, Side _side, const Crypto::Hash256& _name)
{
  std::vector<std::vector<std::uint8_t>> values;
  for (const auto& bytes : _pair.StoreRecordsOf(_side))
  {
    const auto record = Encoding::ReadStoreRecord(bytes);
    const auto* commit = record ? std::get_if<Encoding::StoreCommit>(&*record) : nullptr;
    if (commit == nullptr)
    {
      continue;
    }
    for (const Encoding::StoreEntry& entry : commit->entries)
    {
      const auto* kept = std::get_if<Encoding::KeptValueEntry>(&entry);
      if (kept != nullptr && kept->service == Encoding::KeepingService::Broker && kept->name == _name && kept->value)
      {
        values.push_back(*kept->value);
      }
    }
  }
  return values;
}

} // namespace

TEST_CLASS(NewMachineTests)
{
public:
  TEST_METHOD(AnInstallationWithAnEmptyStoreStartsAndStaysTheSameMachine)
  {
    SimulatedPair pair(1);
    pair.Launch(Side::Newcomer);
    pair.RequireSaid(Side::Newcomer, NO_DEVICE_YET, 60 * SECOND);

    // Its keys were made once and are in its store. It has no device keys, and nothing else of an identity.
    const auto keys = KeptBy(pair, Side::Newcomer, Encoding::KEPT_MACHINE_KEYS);
    Assert::AreEqual(std::size_t{1}, keys.size());
    // Under a lock from the first write on: nothing of them was ever in the store in the clear (ADR-144).
    Assert::IsTrue(Encoding::IsDeviceLockRecord(keys[0]), L"a machine's keys lie open in its store");
    Assert::IsTrue(Encoding::ReadKeptMachineKeys(keys[0]).has_value());
    Assert::IsTrue(KeptBy(pair, Side::Newcomer, Encoding::KEPT_DEVICE_KEYS).empty());

    // The installation stays up with a broker that serves nothing, and stops when it is asked.
    static_cast<void>(pair.Simulation().RunUntil([] { return false; }, 30 * SECOND));
    Assert::IsFalse(pair.ExitStatus(Side::Newcomer).has_value(), L"an installation without an identity ended by itself");
    Assert::IsTrue(pair.Stop(Side::Newcomer) == std::optional<std::uint32_t>(0));

    // Started again, and after the power was cut, it has the keys it had.
    pair.Launch(Side::Newcomer);
    static_cast<void>(pair.Simulation().RunUntil([&pair] { return pair.Lines(Side::Newcomer, NO_DEVICE_YET).size() == 2; }, 60 * SECOND));
    pair.CutPower(Side::Newcomer);
    pair.Launch(Side::Newcomer);
    Assert::IsTrue(pair.Simulation().RunUntil([&pair] { return pair.Lines(Side::Newcomer, NO_DEVICE_YET).size() == 3; }, 60 * SECOND));
    Assert::AreEqual(std::size_t{1}, KeptBy(pair, Side::Newcomer, Encoding::KEPT_MACHINE_KEYS).size(), L"it made keys a second time");
  }

  TEST_METHOD(AMachineThatIsNoDeviceYetChangesNothingForTheOthers)
  {
    // It runs beside the two installations of the demonstrator, and they do what they did without it.
    SimulatedPair pair(1);
    pair.Launch(Side::Newcomer);
    pair.LaunchBoth();
    pair.RequireSaid(Side::Edge, "program 1 ended with status 0", 200 * SECOND);
    Assert::IsTrue(pair.IsReconciled());
    Assert::IsTrue(pair.HasSaid(Side::Newcomer, NO_DEVICE_YET));
    Assert::IsFalse(pair.ExitStatus(Side::Newcomer).has_value());
  }
};

} // namespace Neuron::SystemTests
