// Tests/BrokerCoreTests/UnderSecurityKeyLock.h
//
// Puts the device keys that a test's store holds open under locks of security keys alone (ADR-144, kind 2), one for each
// security key that is given: as a device would hold them that was given such locks. Each key gets a credential for
// unlocking, as a root key has one (ADR-146).
#pragma once

#include "BrokerCore/KeyLock.h"
#include "CppUnitTest.h"
#include "Crypto/SecurityKeyQuestion.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/DeviceLock.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/KnownSecurityKey.h"
#include "Tests/BrokerCoreTests/StoreStandIn.h"
#include "Tests/BrokerCoreTests/UnderLock.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace Neuron::BrokerCoreTests
{

/// The root key that the lock of the security key with that place in the list names.
[[nodiscard]] inline Crypto::Hash256 RootKeyOfLock(std::size_t _index)
{
  Crypto::Hash256 name{};
  name.fill(static_cast<std::uint8_t>(0xB1 + _index));
  return name;
}

/// The salt of that lock.
[[nodiscard]] inline Crypto::Hash256 SaltOfLock(std::size_t _index)
{
  Crypto::Hash256 salt{};
  salt.fill(static_cast<std::uint8_t>(0x60 + _index));
  return salt;
}

inline void PutUnderSecurityKeys(StoreStandIn& _store, std::span<KnownSecurityKey* const> _keys)
{
  using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  const auto kept = _store.brokerValues.find(Encoding::KEPT_DEVICE_KEYS);
  Assert::IsTrue(kept != _store.brokerValues.end(), L"the store holds no device keys");
  const auto keys = Encoding::ReadDeviceKeys(kept->second);
  Assert::IsTrue(keys.has_value(), L"the store holds no open device keys");
  const auto machine = BrokerCore::MachineNameOf(Held(keys).deviceKeys);
  Assert::IsTrue(machine.has_value());
  const Encoding::RecordKey recordKey = RecordKeyOfTheTests();
  std::vector<Encoding::DeviceLock> locks;
  for (std::size_t index = 0; index < _keys.size(); ++index)
  {
    KnownSecurityKey& key = *_keys[index];
    std::vector<std::uint8_t> id(16, static_cast<std::uint8_t>(0xA0 + index));
    key.credentials.push_back({.purpose = Crypto::SecurityKeyPurpose::UnlockingSecret, .id = id});
    const auto publicKey = key.PublicKeyFor(Crypto::SecurityKeyPurpose::UnlockingSecret);
    const auto detail = Encoding::WriteSecurityKeyLockDetail(
      {.rootKey = RootKeyOfLock(index), .credentialId = id, .publicKey = std::vector<std::uint8_t>(publicKey.begin(), publicKey.end())});
    Assert::IsTrue(detail.has_value());
    const Crypto::Hash256 salt = SaltOfLock(index);
    const auto secret =
      KnownSecurityKey::SecretOf(id, Encoding::SecurityKeyLockSaltOf(Held(keys).identity, Held(machine), RootKeyOfLock(index), salt));
    auto lock =
      Encoding::MakeDeviceLock(Held(machine), Encoding::DeviceLockKind::SecurityKeyAfterPin, salt, Held(detail), secret, recordKey);
    Assert::IsTrue(lock.has_value(), L"no lock was made");
    locks.push_back(std::move(Held(lock)));
  }
  const auto record = Encoding::SealDeviceKeys(Held(machine), Held(keys), recordKey, std::move(locks));
  Assert::IsTrue(record.has_value(), L"no record was sealed");
  kept->second = *Encoding::WriteDeviceLockRecord(Held(record));
}

} // namespace Neuron::BrokerCoreTests
