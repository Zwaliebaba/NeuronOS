// Tests/BrokerCoreTests/KeyLockTests.cpp
//
// What stands between a machine's secrets and its store (BrokerCore/KeyLock.h; ADR-144): keys the broker draws are
// never written open, what is written under a lock is read back only under it and only as the machine's own, and a
// store whose keys lie open is left as it was found.
#include "pch.h"
#include "BrokerCore/KeyLock.h"
#include "BrokerCore/MachineSigner.h"
#include "CppUnitTest.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/DeviceLock.h"
#include "Tests/BrokerCoreTests/Books.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/UnderLock.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using BrokerCore::KeyLock;
using Encoding::EncodingFault;

/// The keys of a machine that is the household's center before it was added, and the lock a broker makes for them.
struct Scene
{
  Scene()
    : books(house),
      device(house.KeysOf(CENTER)),
      machine{.sealing = Encoding::KeySealing::Open, .signingKeys = device.deviceKeys, .unwrappingKeys = device.unwrappingKeys}
  {
    auto made = KeyLock::MakeStandIn(*books.port, machine);
    Assert::IsTrue(made.has_value(), L"no lock was made");
    lock = std::move(Held(made));
  }

  Household house;
  Books books; // for the port
  Encoding::DeviceKeys device;
  Encoding::MachineKeys machine;
  KeyLock lock;
};

[[nodiscard]] bool HoldsASecretOf(std::span<const std::uint8_t> _bytes, const Encoding::DeviceKeys& _keys)
{
  for (const auto* secrets : {&_keys.deviceKeys, &_keys.workingKeys, &_keys.unwrappingKeys})
  {
    for (const Encoding::SigningSecret& secret : *secrets)
    {
      if (!std::ranges::search(_bytes, secret.Bytes().first(16)).empty())
      {
        return true;
      }
    }
  }
  return false;
}

template <class Value> void RequireRefused(const std::expected<Value, EncodingFault>& _read, const wchar_t* _why)
{
  Assert::IsFalse(_read.has_value(), _why);
}

} // namespace

TEST_CLASS(KeyLockTests)
{
public:
  TEST_METHOD(KeysThatWereJustDrawnAreWrittenUnderALockAndComeBack)
  {
    Scene scene;
    Assert::IsTrue(scene.lock.IsThere() && scene.lock.IsStandIn());
    const auto written = scene.lock.Write(scene.machine);
    Assert::IsTrue(written.has_value());
    Assert::IsTrue(Encoding::IsDeviceLockRecord(*written));
    Assert::IsFalse(HoldsASecretOf(*written, scene.device), L"a secret stands in what the store is handed");
    // The open record of the same keys does hold them, which is what the search is worth.
    Assert::IsTrue(HoldsASecretOf(*Encoding::WriteMachineKeys(scene.machine), scene.device));

    const auto read = scene.lock.ReadMachineKeys(*written);
    Assert::IsTrue(read.has_value() && read->signingKeys == scene.machine.signingKeys &&
                   read->unwrappingKeys == scene.machine.unwrappingKeys);

    // The next start finds the record and opens it by itself, as a stand-in's lock does.
    KeyLock next;
    Assert::IsTrue(next.Take(*written) == KeyLock::Taken::Unlocked);
    Assert::IsTrue(next.IsThere() && next.IsStandIn());
    const auto again = next.ReadMachineKeys(*written);
    Assert::IsTrue(again.has_value() && again->signingKeys == scene.machine.signingKeys);
    // And what it writes is the record that was there: nothing in a record is drawn when it is written.
    Assert::IsTrue(next.Write(scene.machine) == written);
  }

  TEST_METHOD(AMachineThatBecomesADeviceStaysUnderItsLock)
  {
    Scene scene;
    const auto asMachine = Encoding::ReadDeviceLockRecord(*scene.lock.Write(scene.machine));
    const auto written = scene.lock.Write(scene.device);
    Assert::IsTrue(written.has_value() && Encoding::IsDeviceLockRecord(*written));
    Assert::IsFalse(HoldsASecretOf(*written, scene.device));
    const auto asDevice = Encoding::ReadDeviceLockRecord(*written);
    Assert::IsTrue(asMachine.has_value() && asDevice.has_value());
    // The same ways in and the same machine: whoever could open the one opens the other, and nobody else.
    Assert::IsTrue(asDevice->locks == asMachine->locks && asDevice->machine == asMachine->machine);
    Assert::IsTrue(asDevice->machine == Held(BrokerCore::MachineNameOf(scene.device.deviceKeys)));
    // What a locked broker reads of the device stands in the clear.
    Assert::IsTrue(asDevice->identity == scene.device.identity && asDevice->device == scene.device.device &&
                   asDevice->certificate == scene.device.certificate);

    const auto read = scene.lock.ReadDeviceKeys(*written);
    Assert::IsTrue(read.has_value() && read->workingKeys == scene.device.workingKeys && read->device == scene.device.device);
    RequireRefused(scene.lock.ReadMachineKeys(*written), L"a device's keys were read as a machine's");
    RequireRefused(scene.lock.ReadDeviceKeys(*scene.lock.Write(scene.machine)), L"a machine's keys were read as a device's");

    // A new working key is written under the same record key, and the two records give nothing of each other away
    // (Tests/EncodingTests/DeviceLockTests.cpp has that of the cipher).
    Encoding::DeviceKeys renewed = scene.house.KeysOf(CENTER);
    renewed.workingKeys = scene.house.KeysOf(EDGE).workingKeys;
    const auto second = scene.lock.Write(renewed);
    Assert::IsTrue(second.has_value() && *second != *written);
    Assert::IsTrue(Encoding::ReadDeviceLockRecord(*second)->locks == asDevice->locks);
    Assert::IsTrue(scene.lock.ReadDeviceKeys(*second)->workingKeys == renewed.workingKeys);
  }

  TEST_METHOD(ALockTakesOnlyTheKeysOfItsMachine)
  {
    Scene scene;
    // Keys of another machine are not written under this one's lock: its record is bound to the keys it signs with.
    RequireRefused(scene.lock.Write(scene.house.KeysOf(EDGE)), L"another device's keys were written under this lock");
    Encoding::MachineKeys other = scene.machine;
    other.signingKeys = scene.house.KeysOf(EDGE).deviceKeys;
    RequireRefused(scene.lock.Write(other), L"another machine's keys were written under this lock");

    // And a record of another machine is not read, though it is under the same record key and the same secret.
    const std::vector<std::uint8_t> foreign =
      UnderLock(scene.house.KeysOf(EDGE), scene.house.KeysOf(EDGE).deviceKeys, Encoding::StandInLockSecret());
    RequireRefused(scene.lock.ReadDeviceKeys(foreign), L"another machine's record was read");
  }

  TEST_METHOD(UnderALockNothingThatLiesOpenIsRead)
  {
    // Once a broker has a lock, an open record in the store is not its keys: somebody put it there.
    Scene scene;
    RequireRefused(scene.lock.ReadDeviceKeys(*Encoding::WriteDeviceKeys(scene.device)), L"open device keys were read under a lock");
    RequireRefused(scene.lock.ReadMachineKeys(*Encoding::WriteMachineKeys(scene.machine)), L"open machine keys were read under a lock");
  }

  TEST_METHOD(AStoreWhoseKeysLieOpenIsLeftAsItWasFound)
  {
    // A secret that was written open is not made safe by sealing it afterwards, and a fixture's keys are no secret.
    Scene scene;
    const auto open = Encoding::WriteDeviceKeys(scene.device);
    KeyLock lock;
    Assert::IsTrue(lock.Take(*open) == KeyLock::Taken::Open);
    Assert::IsFalse(lock.IsThere() || lock.IsStandIn());
    Assert::IsTrue(lock.Write(scene.device) == open);
    Assert::IsTrue(lock.ReadDeviceKeys(*open).has_value());
    Assert::IsTrue(lock.Write(scene.machine) == Encoding::WriteMachineKeys(scene.machine));
    RequireRefused(lock.ReadDeviceKeys(*scene.lock.Write(scene.device)), L"a lock record was read without its lock");
  }

  TEST_METHOD(ALockThatNothingHereOpensStaysShut)
  {
    Scene scene;
    std::array<std::uint8_t, Encoding::DEVICE_LOCK_SECRET_BYTES> secret{};
    secret.fill(0x5E);
    const std::vector<std::uint8_t> locked = UnderLock(scene.device, scene.device.deviceKeys, secret);
    KeyLock lock;
    Assert::IsTrue(lock.Take(locked) == KeyLock::Taken::Locked);
    Assert::IsFalse(lock.IsThere());
    RequireRefused(lock.ReadDeviceKeys(locked), L"keys came out of a lock that did not open");

    // A lock of another kind is not tried with the secret everybody knows, whatever it was made with.
    const auto record = Encoding::ReadDeviceLockRecord(UnderLock(scene.device, scene.device.deviceKeys, Encoding::StandInLockSecret()));
    Assert::IsTrue(record.has_value());
    const Encoding::RecordKey recordKey = RecordKeyOfTheTests();
    auto byPin = Encoding::MakeDeviceLock(record->machine, Encoding::DeviceLockKind::PinAndChip, record->locks.front().salt, {},
                                          Encoding::StandInLockSecret(), recordKey);
    Assert::IsTrue(byPin.has_value());
    std::vector<Encoding::DeviceLock> locks;
    locks.push_back(std::move(Held(byPin)));
    const auto sealed = Encoding::SealDeviceKeys(record->machine, scene.device, recordKey, std::move(locks));
    Assert::IsTrue(sealed.has_value());
    Assert::IsTrue(lock.Take(*Encoding::WriteDeviceLockRecord(Held(sealed))) == KeyLock::Taken::Locked);

    // A record that begins as a lock record and does not read is not taken for open keys.
    std::vector<std::uint8_t> cut = locked;
    cut.pop_back();
    Assert::IsTrue(lock.Take(cut) == KeyLock::Taken::Unreadable);
  }
};

} // namespace Neuron::BrokerCoreTests
