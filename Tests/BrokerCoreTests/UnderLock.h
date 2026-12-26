// Tests/BrokerCoreTests/UnderLock.h
//
// Puts the keys that a test's store holds open under a lock (ADR-144), as a broker that drew them itself would have
// kept them. The lock is a stand-in's, under the secret everybody knows, unless the test gives another.
#pragma once

#include "BrokerCore/KeyLock.h"
#include "CppUnitTest.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/DeviceLock.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/StoreStandIn.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace Neuron::BrokerCoreTests
{

/// What a test types to open the lock it made, and the secret that makes of it.
[[nodiscard]] inline std::vector<std::uint8_t> TypedOfTheTests()
{
  return {'4', '8', '2', '9', '1', '3'};
}

using LockSecret = std::array<std::uint8_t, Encoding::DEVICE_LOCK_SECRET_BYTES>;

[[nodiscard]] inline LockSecret LockSecretOfTheTests()
{
  return Encoding::StandInLockSecretOf(TypedOfTheTests());
}

[[nodiscard]] inline Encoding::RecordKey RecordKeyOfTheTests()
{
  Encoding::RecordKey key;
  std::ranges::fill(key.Fill(), std::uint8_t{0x4B});
  return key;
}

template <class Keys>
[[nodiscard]] std::vector<std::uint8_t> UnderLock(const Keys& _keys, std::span<const Encoding::SigningSecret> _signingKeys,
                                                  std::span<const std::uint8_t, Encoding::DEVICE_LOCK_SECRET_BYTES> _secret)
{
  using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  const auto machine = BrokerCore::MachineNameOf(_signingKeys);
  Crypto::Hash256 salt{};
  salt.fill(0x4C);
  const Encoding::RecordKey recordKey = RecordKeyOfTheTests();
  auto lock = machine ? Encoding::MakeDeviceLock(*machine, Encoding::DeviceLockKind::StandIn, salt, {}, _secret, recordKey) : std::nullopt;
  Assert::IsTrue(lock.has_value(), L"no lock was made");
  std::vector<Encoding::DeviceLock> locks;
  locks.push_back(std::move(Held(lock)));
  std::optional<Encoding::DeviceLockRecord> record;
  if constexpr (std::is_same_v<Keys, Encoding::DeviceKeys>)
  {
    record = Encoding::SealDeviceKeys(Held(machine), _keys, recordKey, std::move(locks));
  }
  else
  {
    record = Encoding::SealMachineKeys(Held(machine), _keys, recordKey, std::move(locks));
  }
  Assert::IsTrue(record.has_value(), L"no record was sealed");
  return *Encoding::WriteDeviceLockRecord(Held(record));
}

/// The store's keys, device's or machine's, go under a lock in place.
inline void PutUnderLock(StoreStandIn& _store, std::span<const std::uint8_t, Encoding::DEVICE_LOCK_SECRET_BYTES> _secret)
{
  using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  if (const auto kept = _store.brokerValues.find(Encoding::KEPT_DEVICE_KEYS); kept != _store.brokerValues.end())
  {
    const auto keys = Encoding::ReadDeviceKeys(kept->second);
    Assert::IsTrue(keys.has_value(), L"the store holds no open device keys");
    kept->second = UnderLock(*keys, keys->deviceKeys, _secret);
  }
  if (const auto kept = _store.brokerValues.find(Encoding::KEPT_MACHINE_KEYS); kept != _store.brokerValues.end())
  {
    const auto keys = Encoding::ReadMachineKeys(kept->second);
    Assert::IsTrue(keys.has_value(), L"the store holds no open machine keys");
    kept->second = UnderLock(*keys, keys->signingKeys, _secret);
  }
}

inline void PutUnderLock(StoreStandIn& _store)
{
  PutUnderLock(_store, Encoding::StandInLockSecret());
}

} // namespace Neuron::BrokerCoreTests
