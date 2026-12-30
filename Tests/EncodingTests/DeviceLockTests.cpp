// Tests/EncodingTests/DeviceLockTests.cpp
//
// A machine's secrets under a lock (ADR-144): what the record refuses, that a lock opens only under its own secret and
// only for the machine, the kind and the detail it was made with, and that the sealed keys open only under the record
// key and only while nothing in the clear was changed.
#include "pch.h"
#include "Encoding/DeviceLock.h"
#include "Encoding/LockDesk.h"
#include "Tests/EncodingTests/SampleValues.h"
#include "Tests/EncodingTests/Samples.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::DeviceLockKind;
using Encoding::EncodingFault;
using Bytes = std::vector<std::uint8_t>;

/// A made-up hash that needs no code to run before the tests: 32 times one byte.
[[nodiscard]] constexpr Crypto::Hash256 Filled(std::uint8_t _fill) noexcept
{
  Crypto::Hash256 name{};
  for (std::uint8_t& byte : name)
  {
    byte = _fill;
  }
  return name;
}

constexpr Crypto::Hash256 MACHINE = Filled(0xD0);
constexpr Crypto::Hash256 SALT = Filled(0x30);

[[nodiscard]] std::array<std::uint8_t, Encoding::DEVICE_LOCK_SECRET_BYTES> Secret(std::uint8_t _fill)
{
  std::array<std::uint8_t, Encoding::DEVICE_LOCK_SECRET_BYTES> secret{};
  secret.fill(_fill);
  return secret;
}

[[nodiscard]] Encoding::RecordKey RecordKeyOf(std::uint8_t _first)
{
  Encoding::RecordKey key;
  std::uint8_t next = _first;
  for (std::uint8_t& byte : key.Fill())
  {
    byte = next++;
  }
  return key;
}

[[nodiscard]] bool IsAllZero(const Encoding::RecordKey& _key)
{
  return std::ranges::all_of(_key.View(), [](std::uint8_t _byte) { return _byte == 0; });
}

[[nodiscard]] bool IsSame(const Encoding::RecordKey& _one, const Encoding::RecordKey& _other)
{
  return std::ranges::equal(_one.View(), _other.View());
}

[[nodiscard]] Encoding::DeviceLock Locked(DeviceLockKind _kind = DeviceLockKind::StandIn, const Bytes& _detail = {},
                                          const Crypto::Hash256& _salt = SALT, std::uint8_t _secret = 0x5E, std::uint8_t _recordKey = 0xA0)
{
  auto lock = Encoding::MakeDeviceLock(MACHINE, _kind, _salt, _detail, Secret(_secret), RecordKeyOf(_recordKey));
  Assert::IsTrue(lock.has_value(), L"no lock was made");
  return std::move(lock).value_or(Encoding::DeviceLock{});
}

/// That the lock does not open, and that nothing of a key is left behind.
void RequireShut(const Crypto::Hash256& _machine, const Encoding::DeviceLock& _lock, std::uint8_t _secret, const wchar_t* _why)
{
  Encoding::RecordKey key;
  std::ranges::fill(key.Fill(), std::uint8_t{0x77});
  Assert::IsFalse(Encoding::OpenDeviceLock(_machine, _lock, Secret(_secret), key), _why);
  Assert::IsTrue(IsAllZero(key), L"bytes were left where the record key would be");
}

[[nodiscard]] Encoding::DeviceKeys KeysOfDevice(std::uint8_t _workingKey = 0xC3)
{
  return {.sealing = Encoding::KeySealing::Open,
          .identity = Name(0xC1),
          .device = Name(0x11),
          .certificate = Name(0x12),
          .deviceKeys = {{1, Bytes(32, 0xC2)}},
          .workingKeys = {{1, Bytes(32, _workingKey)}, {2, Bytes(128, 0xC4)}},
          .unwrappingKeys = {{257, Bytes(32, 0xC5)}}};
}

[[nodiscard]] Encoding::MachineKeys KeysOfMachine()
{
  return {.sealing = Encoding::KeySealing::Open, .signingKeys = {{1, Bytes(32, 0xC6)}}, .unwrappingKeys = {{257, Bytes(32, 0xC7)}}};
}

[[nodiscard]] Encoding::DeviceLockRecord SealedDevice(std::uint8_t _workingKey = 0xC3)
{
  auto record = Encoding::SealDeviceKeys(MACHINE, KeysOfDevice(_workingKey), RecordKeyOf(0xA0), {Locked()});
  Assert::IsTrue(record.has_value(), L"no record was sealed");
  return std::move(record).value_or(Encoding::DeviceLockRecord{});
}

[[nodiscard]] bool Contains(const Bytes& _bytes, const Bytes& _part)
{
  return !std::ranges::search(_bytes, _part).empty();
}

} // namespace

TEST_CLASS(DeviceLockTests)
{
public:
  TEST_METHOD(TheRecordsOfADeviceAndOfAMachine)
  {
    Bytes first(64);
    Bytes second(64);
    Bytes sealed(48);
    for (std::size_t at = 0; at < 64; ++at)
    {
      first[at] = static_cast<std::uint8_t>(at);
      second[at] = static_cast<std::uint8_t>(64 + at);
    }
    for (std::size_t at = 0; at < sealed.size(); ++at)
    {
      sealed[at] = static_cast<std::uint8_t>(at);
    }
    const Encoding::DeviceLockRecord device{
      .holds = Encoding::LockedKeys::Device,
      .machine = MACHINE,
      .identity = Name(0xC1),
      .device = Name(0x11),
      .certificate = Name(0x12),
      .locks = {{.kind = DeviceLockKind::PinAndChip, .salt = Name(0x31), .detail = {}, .sealedKey = first},
                {.kind = DeviceLockKind::SecurityKeyAfterPin, .salt = SALT, .detail = {1, 2, 3}, .sealedKey = second}},
      .sealed = sealed};
    RequireSample(SAMPLE_LOCKED_KEYS_OF_DEVICE, device, Encoding::WriteDeviceLockRecord, Encoding::ReadDeviceLockRecord);
    const Encoding::DeviceLockRecord machine{.holds = Encoding::LockedKeys::Machine,
                                             .machine = MACHINE,
                                             .locks = {{.kind = DeviceLockKind::StandIn, .salt = SALT, .detail = {}, .sealedKey = first}},
                                             .sealed = Bytes(sealed.begin(), sealed.begin() + 33)};
    RequireSample(SAMPLE_LOCKED_KEYS_OF_MACHINE, machine, Encoding::WriteDeviceLockRecord, Encoding::ReadDeviceLockRecord);
  }

  TEST_METHOD(ALockRecordAndAnOpenRecordAreNeverReadAsEachOther)
  {
    Assert::IsTrue(Encoding::IsDeviceLockRecord(BytesOf(SAMPLE_LOCKED_KEYS_OF_DEVICE)));
    Assert::IsTrue(Encoding::IsDeviceLockRecord(BytesOf(SAMPLE_LOCKED_KEYS_OF_MACHINE)));
    Assert::IsFalse(Encoding::IsDeviceLockRecord(BytesOf(SAMPLE_KEYS_OF_DEVICE)));
    Assert::IsFalse(Encoding::IsDeviceLockRecord(BytesOf(SAMPLE_KEYS_OF_MACHINE)));
    Assert::IsFalse(Encoding::IsDeviceLockRecord(Bytes{3}));
    Assert::IsFalse(Encoding::ReadDeviceKeys(BytesOf(SAMPLE_LOCKED_KEYS_OF_DEVICE)).has_value());
    Assert::IsFalse(Encoding::ReadMachineKeys(BytesOf(SAMPLE_LOCKED_KEYS_OF_MACHINE)).has_value());
    Assert::IsFalse(Encoding::ReadDeviceLockRecord(BytesOf(SAMPLE_KEYS_OF_DEVICE)).has_value());
    Assert::IsFalse(Encoding::ReadDeviceLockRecord(BytesOf(SAMPLE_KEYS_OF_MACHINE)).has_value());
  }

  TEST_METHOD(WhatTheRecordRefuses)
  {
    const Encoding::DeviceLockRecord good = SealedDevice();
    Assert::IsTrue(Encoding::WriteDeviceLockRecord(good).has_value());

    Encoding::DeviceLockRecord record = SealedDevice();
    record.locks.clear(); // a record nobody can open
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteDeviceLockRecord(record));

    record = SealedDevice();
    record.locks.push_back(record.locks.front()); // one lock twice
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteDeviceLockRecord(record));

    record = SealedDevice();
    record.locks.insert(record.locks.begin(), Locked(DeviceLockKind::StandIn, {}, Name(0x31)));
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteDeviceLockRecord(record));

    record = SealedDevice();
    const Encoding::DeviceLock one = record.locks.front(); // a copy: nothing is assigned from inside what is assigned to
    record.locks.assign(Encoding::DEVICE_LOCKS_MAX + 1, one);
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteDeviceLockRecord(record));

    record = SealedDevice();
    record.machine = {};
    RequireFault(EncodingFault::NameMissing, Encoding::WriteDeviceLockRecord(record));

    record = SealedDevice();
    record.device = {}; // a device's record says which device
    RequireFault(EncodingFault::NameMissing, Encoding::WriteDeviceLockRecord(record));

    record = SealedDevice();
    record.holds = Encoding::LockedKeys::Machine; // and a machine's names none
    RequireFault(EncodingFault::Contradiction, Encoding::WriteDeviceLockRecord(record));

    record = SealedDevice();
    record.locks.front().sealedKey.pop_back();
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteDeviceLockRecord(record));

    record = SealedDevice();
    record.locks.front().detail.assign(Encoding::DEVICE_LOCK_DETAIL_BYTES_MAX + 1, 0);
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteDeviceLockRecord(record));

    record = SealedDevice();
    record.sealed.resize(Crypto::CONTENT_TAG_BYTES); // a tag over nothing
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteDeviceLockRecord(record));

    Bytes bytes = BytesOf(SAMPLE_LOCKED_KEYS_OF_DEVICE);
    bytes[2] = 3; // whose keys: a number nobody gave out
    RequireFault(EncodingFault::UnknownNumber, Encoding::ReadDeviceLockRecord(bytes));
    bytes = BytesOf(SAMPLE_LOCKED_KEYS_OF_MACHINE);
    bytes[2 + 1 + (4 * Crypto::HASH256_BYTES) + 4] = 5; // the kind of its one lock
    RequireFault(EncodingFault::UnknownNumber, Encoding::ReadDeviceLockRecord(bytes));
  }

  TEST_METHOD(ALockOpensUnderItsSecretAndNoOther)
  {
    for (const DeviceLockKind kind :
         {DeviceLockKind::PinAndChip, DeviceLockKind::SecurityKeyAfterPin, DeviceLockKind::ByItself, DeviceLockKind::StandIn})
    {
      const Encoding::DeviceLock lock = Locked(kind, {9, 8, 7});
      Encoding::RecordKey key;
      Assert::IsTrue(Encoding::OpenDeviceLock(MACHINE, lock, Secret(0x5E), key));
      Assert::IsTrue(IsSame(key, RecordKeyOf(0xA0)), L"another key came out than went in");
      RequireShut(MACHINE, lock, 0x5F, L"a lock opened under another secret");
    }
    Assert::IsFalse(Encoding::MakeDeviceLock(MACHINE, DeviceLockKind::StandIn, SALT, Bytes(Encoding::DEVICE_LOCK_DETAIL_BYTES_MAX + 1),
                                             Secret(0x5E), RecordKeyOf(0xA0))
                      .has_value());
  }

  TEST_METHOD(ALockOpensOnlyAsWhatItWasMadeAs)
  {
    const Encoding::DeviceLock lock = Locked(DeviceLockKind::PinAndChip, {9, 8, 7});
    RequireShut(Name(0xD1), lock, 0x5E, L"a lock opened on another machine");

    // The kind says where the secret comes from: a lock moved to a weaker kind must not open under the same secret.
    Encoding::DeviceLock changed = lock;
    changed.kind = DeviceLockKind::ByItself;
    RequireShut(MACHINE, changed, 0x5E, L"a lock opened as another kind");

    changed = lock;
    changed.salt = Name(0x31);
    RequireShut(MACHINE, changed, 0x5E, L"a lock opened under another salt");

    // What a way in says of itself is what the broker asks a chip or a security key with.
    changed = lock;
    changed.detail.back() ^= 1u;
    RequireShut(MACHINE, changed, 0x5E, L"a lock opened with its detail changed");
    changed = lock;
    changed.detail.pop_back();
    RequireShut(MACHINE, changed, 0x5E, L"a lock opened with its detail cut");
    changed = lock;
    changed.detail.push_back(0);
    RequireShut(MACHINE, changed, 0x5E, L"a lock opened with its detail made longer");

    for (std::size_t at = 0; at < lock.sealedKey.size(); ++at)
    {
      changed = lock;
      changed.sealedKey[at] ^= 0x80u;
      RequireShut(MACHINE, changed, 0x5E, L"a lock opened with a byte of it changed");
    }
    changed = lock;
    changed.sealedKey.pop_back();
    RequireShut(MACHINE, changed, 0x5E, L"a lock opened that was cut short");
  }

  TEST_METHOD(TwoLocksOfOneRecordKeyShowNothingInCommon)
  {
    // Every lock has a salt of its own, so two locks over one record key and even one secret share no bytes a reader
    // could compare.
    const Encoding::DeviceLock first = Locked(DeviceLockKind::StandIn, {}, Name(0x30));
    const Encoding::DeviceLock second = Locked(DeviceLockKind::StandIn, {}, Name(0x31));
    Assert::IsFalse(first.sealedKey == second.sealedKey);
    Assert::IsFalse(std::ranges::equal(std::span{first.sealedKey}.first(Crypto::CONTENT_TAG_BYTES),
                                       std::span{second.sealedKey}.first(Crypto::CONTENT_TAG_BYTES)));
    Assert::IsFalse(std::ranges::equal(std::span{first.sealedKey}.last(Encoding::RECORD_KEY_BYTES),
                                       std::span{second.sealedKey}.last(Encoding::RECORD_KEY_BYTES)));
    // And the same lock made again is the same lock: nothing in it is drawn while it is made.
    Assert::IsTrue(first == Locked(DeviceLockKind::StandIn, {}, Name(0x30)));
  }

  TEST_METHOD(ADevicesKeysComeBackUnderTheRecordKey)
  {
    const Encoding::DeviceLockRecord record = SealedDevice();
    Assert::IsTrue(record.holds == Encoding::LockedKeys::Device);
    Assert::IsTrue(record.identity == Name(0xC1) && record.device == Name(0x11) && record.certificate == Name(0x12));
    const auto written = Encoding::WriteDeviceLockRecord(record);
    Assert::IsTrue(written.has_value());
    // Nothing of a secret stands in what is written.
    for (const std::uint8_t fill : std::array<std::uint8_t, 4>{0xC2, 0xC3, 0xC4, 0xC5})
    {
      Assert::IsFalse(Contains(*written, Bytes(16, fill)), L"a secret key stands in the record");
    }
    const auto read = Encoding::ReadDeviceLockRecord(*written);
    Assert::IsTrue(read.has_value() && *read == record);

    Encoding::RecordKey key;
    Assert::IsTrue(Encoding::OpenDeviceLock(read->machine, read->locks.front(), Secret(0x5E), key));
    const auto keys = Encoding::OpenDeviceKeys(*read, key);
    Assert::IsTrue(keys.has_value());
    if (!keys)
    {
      return;
    }
    const auto again = Encoding::WriteDeviceKeys(*keys);
    const auto first = Encoding::WriteDeviceKeys(KeysOfDevice());
    Assert::IsTrue(again.has_value() && first.has_value() && *again == *first, L"other keys came out than went in");

    Assert::IsFalse(Encoding::OpenDeviceKeys(*read, RecordKeyOf(0xA1)).has_value(), L"opened under another key");
    Assert::IsFalse(Encoding::OpenMachineKeys(*read, key).has_value(), L"a device's keys opened as a machine's");
  }

  TEST_METHOD(AMachinesKeysComeBackUnderTheRecordKey)
  {
    const auto record = Encoding::SealMachineKeys(MACHINE, KeysOfMachine(), RecordKeyOf(0xA0), {Locked()});
    Assert::IsTrue(record.has_value());
    if (!record)
    {
      return;
    }
    Assert::IsTrue(record->holds == Encoding::LockedKeys::Machine && record->identity == Crypto::Hash256{});
    const auto written = Encoding::WriteDeviceLockRecord(*record);
    Assert::IsTrue(written.has_value());
    Assert::IsFalse(Contains(*written, Bytes(16, 0xC6)) || Contains(*written, Bytes(16, 0xC7)), L"a secret key stands in the record");

    const auto keys = Encoding::OpenMachineKeys(*record, RecordKeyOf(0xA0));
    Assert::IsTrue(keys.has_value());
    if (!keys)
    {
      return;
    }
    const auto again = Encoding::WriteMachineKeys(*keys);
    const auto first = Encoding::WriteMachineKeys(KeysOfMachine());
    Assert::IsTrue(again.has_value() && first.has_value() && *again == *first);
    Assert::IsFalse(Encoding::OpenMachineKeys(*record, RecordKeyOf(0xA1)).has_value());
    Assert::IsFalse(Encoding::OpenDeviceKeys(*record, RecordKeyOf(0xA0)).has_value());
  }

  TEST_METHOD(NothingInTheClearCanBeChanged)
  {
    const Encoding::DeviceLockRecord record = SealedDevice();
    const Encoding::RecordKey key = RecordKeyOf(0xA0);
    Assert::IsTrue(Encoding::OpenDeviceKeys(record, key).has_value());

    // A locked broker judges the log by these three, so a record moved to another device must not open as that one.
    Encoding::DeviceLockRecord changed = record;
    changed.identity = Name(0xC9);
    Assert::IsFalse(Encoding::OpenDeviceKeys(changed, key).has_value(), L"opened with another identity");
    changed = record;
    changed.device = Name(0x19);
    Assert::IsFalse(Encoding::OpenDeviceKeys(changed, key).has_value(), L"opened with another device");
    changed = record;
    changed.certificate = Name(0x19);
    Assert::IsFalse(Encoding::OpenDeviceKeys(changed, key).has_value(), L"opened with another certificate");
    changed = record;
    changed.machine = Name(0xD1);
    Assert::IsFalse(Encoding::OpenDeviceKeys(changed, key).has_value(), L"opened on another machine");

    for (std::size_t at = 0; at < record.sealed.size(); at += 7)
    {
      changed = record;
      changed.sealed[at] ^= 1u;
      Assert::IsFalse(Encoding::OpenDeviceKeys(changed, key).has_value(), L"opened with a sealed byte changed");
    }
    changed = record;
    changed.sealed.pop_back();
    Assert::IsFalse(Encoding::OpenDeviceKeys(changed, key).has_value(), L"opened when cut short");

    // A machine's record that was sealed as a machine's does not become a device's by saying so.
    const auto machine = Encoding::SealMachineKeys(MACHINE, KeysOfMachine(), key, {Locked()});
    Assert::IsTrue(machine.has_value());
    if (!machine)
    {
      return;
    }
    changed = *machine;
    changed.holds = Encoding::LockedKeys::Device;
    changed.identity = Name(0xC1);
    changed.device = Name(0x11);
    changed.certificate = Name(0x12);
    Assert::IsFalse(Encoding::OpenDeviceKeys(changed, key).has_value());
    Assert::IsFalse(Encoding::OpenMachineKeys(changed, key).has_value());
  }

  TEST_METHOD(ARecordWrittenAgainUnderOneKeyGivesNothingAway)
  {
    // The record is written again whenever a secret in it changes, and the old one stays on the disk (ADR-144, the
    // review's finding 13). The same keys give the same record, and other keys one that shares neither tag nor stream.
    const Encoding::DeviceLockRecord first = SealedDevice();
    Assert::IsTrue(first == SealedDevice());
    const Encoding::DeviceLockRecord second = SealedDevice(0xD3);
    Assert::IsFalse(std::ranges::equal(std::span{first.sealed}.first(Crypto::CONTENT_TAG_BYTES),
                                       std::span{second.sealed}.first(Crypto::CONTENT_TAG_BYTES)));
    // Were both encrypted under one key stream, they would differ only where the working key stands: in 32 bytes.
    std::size_t differing = 0;
    Assert::AreEqual(first.sealed.size(), second.sealed.size());
    for (std::size_t at = Crypto::CONTENT_TAG_BYTES; at < first.sealed.size(); ++at)
    {
      differing += first.sealed[at] != second.sealed[at] ? 1 : 0;
    }
    Assert::IsTrue(differing > (first.sealed.size() - Crypto::CONTENT_TAG_BYTES) * 3 / 4, L"two records share a key stream");
  }

  TEST_METHOD(SealingPutsTheLocksInOrderAndRefusesWhatWouldNotReadBack)
  {
    const Encoding::RecordKey key = RecordKeyOf(0xA0);
    const auto record = Encoding::SealDeviceKeys(
      MACHINE, KeysOfDevice(), key,
      {Locked(DeviceLockKind::ByItself, {}, Name(0x31)), Locked(DeviceLockKind::ByItself), Locked(DeviceLockKind::PinAndChip)});
    Assert::IsTrue(record.has_value());
    if (!record)
    {
      return;
    }
    Assert::IsTrue(record->locks.size() == 3 && std::ranges::is_sorted(record->locks, Encoding::IsDeviceLockBefore));
    Assert::IsTrue(record->locks.front().kind == DeviceLockKind::PinAndChip);

    Assert::IsFalse(Encoding::SealDeviceKeys(MACHINE, KeysOfDevice(), key, {}).has_value(), L"sealed with no way in");
    Assert::IsFalse(Encoding::SealDeviceKeys(MACHINE, KeysOfDevice(), key, {Locked(), Locked()}).has_value(), L"one lock twice");
    Assert::IsFalse(Encoding::SealDeviceKeys(Crypto::Hash256{}, KeysOfDevice(), key, {Locked()}).has_value(), L"no machine");
    Encoding::DeviceKeys keys = KeysOfDevice();
    keys.workingKeys.clear();
    Assert::IsFalse(Encoding::SealDeviceKeys(MACHINE, keys, key, {Locked()}).has_value(), L"keys no record holds");
  }

  TEST_METHOD(TheListOfLocksIsUnderTheRecordsSeal)
  {
    // Whoever writes to the disk of a locked device has no key, and can still write a lock: one that opens for nobody,
    // or one around a key of their own. Either would say something of the device that is not so, such as that its lock
    // is a test's (the review's finding 17). So a record whose list of locks is not the one it was sealed with does not
    // open, under the right record key either.
    const Encoding::RecordKey key = RecordKeyOf(0xA0);
    const auto sealed = Encoding::SealDeviceKeys(MACHINE, KeysOfDevice(), key,
                                                 {Locked(DeviceLockKind::PinAndChip), Locked(DeviceLockKind::SecurityKeyAfterPin)});
    Assert::IsTrue(sealed.has_value() && Encoding::OpenDeviceKeys(*sealed, key).has_value());
    if (!sealed)
    {
      return;
    }

    Encoding::DeviceLockRecord changed = *sealed;
    changed.locks.push_back(Locked(DeviceLockKind::ByItself));
    Assert::IsFalse(Encoding::OpenDeviceKeys(changed, key).has_value(), L"opened with a lock that was added");
    changed = *sealed;
    changed.locks.pop_back();
    Assert::IsFalse(Encoding::OpenDeviceKeys(changed, key).has_value(), L"opened with a lock taken away");
    changed = *sealed;
    changed.locks.back().kind = DeviceLockKind::ByItself;
    Assert::IsFalse(Encoding::OpenDeviceKeys(changed, key).has_value(), L"opened with a lock of another kind");
    changed = *sealed;
    changed.locks.front().salt[0] ^= 1u;
    Assert::IsFalse(Encoding::OpenDeviceKeys(changed, key).has_value(), L"opened with another salt");
    changed = *sealed;
    changed.locks.front().detail.push_back(1);
    Assert::IsFalse(Encoding::OpenDeviceKeys(changed, key).has_value(), L"opened with another detail");
    changed = *sealed;
    changed.locks.front().sealedKey[5] ^= 1u;
    Assert::IsFalse(Encoding::OpenDeviceKeys(changed, key).has_value(), L"opened with another sealed key");
    // The same for a machine's record.
    const auto machine = Encoding::SealMachineKeys(MACHINE, KeysOfMachine(), key, {Locked(DeviceLockKind::PinAndChip)});
    Assert::IsTrue(machine.has_value() && Encoding::OpenMachineKeys(*machine, key).has_value());
    if (!machine)
    {
      return;
    }
    changed = *machine;
    changed.locks.push_back(Locked(DeviceLockKind::SecurityKeyAfterPin));
    Assert::IsFalse(Encoding::OpenMachineKeys(changed, key).has_value());
  }

  TEST_METHOD(ARecordHasTheLocksOfATestAloneOrNoneOfThem)
  {
    // A record key that ever stood under a stand-in's lock is known to whoever kept a copy (the review's finding 18).
    const Encoding::RecordKey key = RecordKeyOf(0xA0);
    Assert::IsTrue(Encoding::SealDeviceKeys(MACHINE, KeysOfDevice(), key,
                                            {Locked(DeviceLockKind::StandIn), Locked(DeviceLockKind::StandIn, {}, Name(0x31))})
                     .has_value());
    for (const DeviceLockKind kind : {DeviceLockKind::PinAndChip, DeviceLockKind::SecurityKeyAfterPin, DeviceLockKind::ByItself})
    {
      Assert::IsFalse(Encoding::SealDeviceKeys(MACHINE, KeysOfDevice(), key, {Locked(DeviceLockKind::StandIn), Locked(kind)}).has_value(),
                      L"a real lock beside a stand-in's");
    }
    Encoding::DeviceLockRecord mixed = SealedDevice();
    mixed.locks.insert(mixed.locks.begin(), Locked(DeviceLockKind::PinAndChip));
    RequireFault(EncodingFault::Contradiction, Encoding::WriteDeviceLockRecord(mixed));
  }

  TEST_METHOD(TheDeskWhereADeviceIsUnlocked)
  {
    RequireSample(SAMPLE_ASK_HOW_THE_LOCK_STANDS, Encoding::LockRequest{Encoding::AskLockState{}}, Encoding::WriteLockRequest,
                  Encoding::ReadLockRequest);
    RequireSample(SAMPLE_ASK_TO_UNLOCK,
                  Encoding::LockRequest{Encoding::AskUnlock{.kind = DeviceLockKind::StandIn, .typed = {'4', '8', '2', '9', '1', '3'}}},
                  Encoding::WriteLockRequest, Encoding::ReadLockRequest);
    RequireSample(SAMPLE_ASK_TO_UNLOCK_WITH_NOTHING_TYPED,
                  Encoding::LockRequest{Encoding::AskUnlock{.kind = DeviceLockKind::SecurityKeyAfterPin, .typed = {}}},
                  Encoding::WriteLockRequest, Encoding::ReadLockRequest);
    RequireSample(
      SAMPLE_LOCK_IS_SHUT,
      Encoding::LockResult{Encoding::LockStateShown{.standing = Encoding::LockStanding::Locked,
                                                    .waysIn = {DeviceLockKind::PinAndChip, DeviceLockKind::SecurityKeyAfterPin}}},
      Encoding::WriteLockResult, Encoding::ReadLockResult);
    RequireSample(SAMPLE_NO_LOCK_AT_ALL,
                  Encoding::LockResult{Encoding::LockStateShown{.standing = Encoding::LockStanding::NoLock, .waysIn = {}}},
                  Encoding::WriteLockResult, Encoding::ReadLockResult);
    RequireSample(SAMPLE_LOCK_OPENED, Encoding::LockResult{Encoding::DeviceUnlocked{}}, Encoding::WriteLockResult,
                  Encoding::ReadLockResult);

    // What was typed is nothing, or six bytes to sixty-four. A kind nobody gave out is none.
    for (const std::size_t byteCount : {std::size_t{1}, std::size_t{5}, std::size_t{65}})
    {
      RequireFault(EncodingFault::SizeOutOfRange,
                   Encoding::WriteLockRequest(Encoding::AskUnlock{.kind = DeviceLockKind::StandIn, .typed = Bytes(byteCount, 0x35)}));
    }
    Assert::IsTrue(Encoding::WriteLockRequest(Encoding::AskUnlock{.kind = DeviceLockKind::StandIn, .typed = Bytes(64, 0x35)}).has_value());
    Bytes bytes = BytesOf(SAMPLE_ASK_TO_UNLOCK);
    bytes[3] = 5;
    RequireFault(EncodingFault::UnknownNumber, Encoding::ReadLockRequest(bytes));
    // A lock has ways in, each kind once and in order, and where there is no lock there are none.
    RequireFault(EncodingFault::Contradiction,
                 Encoding::WriteLockResult(Encoding::LockStateShown{.standing = Encoding::LockStanding::Locked, .waysIn = {}}));
    RequireFault(EncodingFault::Contradiction, Encoding::WriteLockResult(Encoding::LockStateShown{
                                                 .standing = Encoding::LockStanding::NoLock, .waysIn = {DeviceLockKind::StandIn}}));
    RequireFault(EncodingFault::NotInOrder,
                 Encoding::WriteLockResult(Encoding::LockStateShown{.standing = Encoding::LockStanding::Unlocked,
                                                                    .waysIn = {DeviceLockKind::StandIn, DeviceLockKind::StandIn}}));
  }

  TEST_METHOD(ALockOfASecurityKeySaysWhichCredentialOpensIt)
  {
    const Encoding::SecurityKeyLockDetail detail{.rootKey = Name(0xB1), .credentialId = Bytes(16, 0x52), .publicKey = Bytes(97, 0x53)};
    Encoding::SecurityKeyLockDetail sample = detail;
    sample.publicKey[0] = 0x04;
    RequireSample(SAMPLE_LOCK_OF_A_SECURITY_KEY, sample, Encoding::WriteSecurityKeyLockDetail, Encoding::ReadSecurityKeyLockDetail);

    Encoding::SecurityKeyLockDetail nameless = detail;
    nameless.rootKey = {};
    RequireFault(EncodingFault::NameMissing, Encoding::WriteSecurityKeyLockDetail(nameless));
    Encoding::SecurityKeyLockDetail withoutId = detail;
    withoutId.credentialId.clear();
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteSecurityKeyLockDetail(withoutId));
    Encoding::SecurityKeyLockDetail longId = detail;
    longId.credentialId.assign(256, 0x52);
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteSecurityKeyLockDetail(longId));
    longId.credentialId.assign(255, 0x52);
    const auto longest = Encoding::WriteSecurityKeyLockDetail(longId);
    Assert::IsTrue(longest.has_value() && longest->size() <= Encoding::DEVICE_LOCK_DETAIL_BYTES_MAX,
                   L"the longest ID a security key may have does not fit into a lock");
    Encoding::SecurityKeyLockDetail shortKey = detail;
    shortKey.publicKey.pop_back();
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteSecurityKeyLockDetail(shortKey));

    // It is bound into the lock: with another credential in it, the lock does not open.
    const auto secret = Secret(0x77);
    const Encoding::RecordKey recordKey = RecordKeyOf(0x21);
    const auto written = Encoding::WriteSecurityKeyLockDetail(detail);
    Assert::IsTrue(written.has_value());
    auto made = Encoding::MakeDeviceLock(MACHINE, DeviceLockKind::SecurityKeyAfterPin, SALT, *written, secret, recordKey);
    if (!made)
    {
      Assert::Fail(L"no lock was made");
      return;
    }
    Encoding::DeviceLock lock = std::move(*made);
    Encoding::RecordKey opened;
    Assert::IsTrue(Encoding::OpenDeviceLock(MACHINE, lock, secret, opened));
    Encoding::SecurityKeyLockDetail other = detail;
    other.credentialId[0] ^= 1u;
    lock.detail = *Encoding::WriteSecurityKeyLockDetail(other);
    Assert::IsFalse(Encoding::OpenDeviceLock(MACHINE, lock, secret, opened), L"a lock opened whose credential was changed");
  }

  TEST_METHOD(TheSaltASecurityKeyIsAskedWithIsThisDevicesAndThisLocks)
  {
    const Crypto::Hash256 identity = Name(0x11);
    const Crypto::Hash256 rootKey = Name(0xB1);
    const Crypto::Hash256 salt = Encoding::SecurityKeyLockSaltOf(identity, MACHINE, rootKey, SALT);
    Bytes bytes;
    for (const Crypto::Hash256& name : {identity, MACHINE, rootKey, SALT})
    {
      bytes.insert(bytes.end(), name.begin(), name.end());
    }
    Assert::IsTrue(salt == Crypto::HashOf(Crypto::HashKind::DeviceLockSecretSalt, bytes));
    // Another identity, machine, root key or lock is asked with another salt, and so is every other use of a hash.
    Assert::IsTrue(salt != Encoding::SecurityKeyLockSaltOf(Name(0x12), MACHINE, rootKey, SALT));
    Assert::IsTrue(salt != Encoding::SecurityKeyLockSaltOf(identity, Name(0xD1), rootKey, SALT));
    Assert::IsTrue(salt != Encoding::SecurityKeyLockSaltOf(identity, MACHINE, Name(0xB2), SALT));
    Assert::IsTrue(salt != Encoding::SecurityKeyLockSaltOf(identity, MACHINE, rootKey, Name(0x31)));
    Assert::IsTrue(salt != Encoding::SecurityKeyLockSaltOf(MACHINE, identity, rootKey, SALT));
    Assert::IsTrue(salt != Crypto::HashOf(Crypto::HashKind::RecoveryProof, bytes));
  }
};

} // namespace Neuron::EncodingTests
