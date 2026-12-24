// Tests/EncodingTests/RecoveryKeyLocksTests.cpp
//
// The locked private half of the recovery key (ADR-136): what the record refuses, and that a lock opens only under
// its own secret and only for what it was made for.
#include "pch.h"
#include "Encoding/RecoveryKeyLocks.h"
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

using Encoding::EncodingFault;
using Encoding::LockSecretKind;
using Bytes = std::vector<std::uint8_t>;
using Seed = Crypto::SecretBytes<Crypto::XWING_SEED_BYTES>;

[[nodiscard]] constexpr Crypto::Hash256 Filled(std::uint8_t _fill) noexcept
{
  Crypto::Hash256 name{};
  for (std::uint8_t& byte : name)
  {
    byte = _fill;
  }
  return name;
}

constexpr Crypto::Hash256 IDENTITY = Filled(0x61);
constexpr Crypto::Hash256 RECOVERY_KEY = Filled(0x62);
constexpr Crypto::Hash256 ROOT_KEY = Filled(0x63);
constexpr Crypto::Hash256 SALT = Filled(0x64);

[[nodiscard]] std::array<std::uint8_t, Encoding::LOCK_SECRET_BYTES> Secret(std::uint8_t _fill)
{
  std::array<std::uint8_t, Encoding::LOCK_SECRET_BYTES> secret{};
  secret.fill(_fill);
  return secret;
}

[[nodiscard]] std::array<std::uint8_t, Crypto::XWING_SEED_BYTES> SeedOfTheTests()
{
  std::array<std::uint8_t, Crypto::XWING_SEED_BYTES> seed{};
  for (std::size_t at = 0; at < seed.size(); ++at)
  {
    seed[at] = static_cast<std::uint8_t>(0xA0 + at);
  }
  return seed;
}

[[nodiscard]] Encoding::RecoveryKeyLock Locked(LockSecretKind _kind = LockSecretKind::SecurityKeyAfterPin)
{
  auto lock = Encoding::LockRecoveryKey(IDENTITY, RECOVERY_KEY, ROOT_KEY, _kind, SALT, Secret(0x5E), SeedOfTheTests());
  Assert::IsTrue(lock.has_value(), L"no lock was made");
  return std::move(lock).value_or(Encoding::RecoveryKeyLock{});
}

[[nodiscard]] bool IsAllZero(const Seed& _seed)
{
  return std::ranges::all_of(_seed.View(), [](std::uint8_t _byte) { return _byte == 0; });
}

/// That the lock does not open, and that nothing of a seed is left behind.
void RequireShut(const Crypto::Hash256& _identity, const Crypto::Hash256& _recoveryKey, const Encoding::RecoveryKeyLock& _lock,
                 std::uint8_t _secret, const wchar_t* _why)
{
  Seed seed;
  std::ranges::fill(seed.Fill(), std::uint8_t{0x77});
  Assert::IsFalse(Encoding::UnlockRecoveryKey(_identity, _recoveryKey, _lock, Secret(_secret), seed), _why);
  Assert::IsTrue(IsAllZero(seed), L"bytes were left where the seed would be");
}

} // namespace

TEST_CLASS(RecoveryKeyLocksTests)
{
public:
  TEST_METHOD(TheRecordOfTwoLocks)
  {
    const auto read = Encoding::ReadRecoveryKeyLocks(BytesOf(SAMPLE_LOCKS_OF_TWO_ROOT_KEYS));
    Assert::IsTrue(read.has_value());
    Assert::IsTrue(read->identity == IDENTITY && read->recoveryKey == RECOVERY_KEY);
    Assert::AreEqual(std::size_t{2}, read->locks.size());
    Assert::IsTrue(read->locks[0].rootKey < read->locks[1].rootKey);
    Assert::IsTrue(read->locks[0].kind == LockSecretKind::SecurityKeyAfterPin && read->locks[1].kind == LockSecretKind::StandIn);
    Assert::IsTrue(read->locks[0].salt == Name(0x31) && read->locks[1].salt == Name(0x32));
    Assert::AreEqual(Encoding::LOCK_SEALED_BYTES, read->locks[0].sealed.size());
    Assert::IsTrue(Encoding::ReadRecoveryKeyLocks(BytesOf(SAMPLE_NO_LOCKS))->locks.empty());
  }

  TEST_METHOD(ARecordOutOfOrderOrTooLongIsRefused)
  {
    Encoding::RecoveryKeyLocks locks = *Encoding::ReadRecoveryKeyLocks(BytesOf(SAMPLE_LOCKS_OF_TWO_ROOT_KEYS));
    const Encoding::RecoveryKeyLocks good = locks;

    std::swap(locks.locks[0], locks.locks[1]);
    Assert::IsTrue(Encoding::WriteRecoveryKeyLocks(locks) == std::unexpected(EncodingFault::NotInOrder));
    locks = good;
    locks.locks[1] = locks.locks[0];
    Assert::IsTrue(Encoding::WriteRecoveryKeyLocks(locks) == std::unexpected(EncodingFault::NotInOrder), L"one lock was written twice");

    // One root key may have more than one lock, by their salts: the old one and the one made after it.
    locks = good;
    locks.locks[1].rootKey = locks.locks[0].rootKey;
    Assert::IsTrue(Encoding::WriteRecoveryKeyLocks(locks).has_value());

    locks = good;
    locks.locks[0].sealed.pop_back();
    Assert::IsFalse(Encoding::WriteRecoveryKeyLocks(locks).has_value(), L"a lock of the wrong size was written");
    locks = good;
    locks.locks[0].kind = static_cast<LockSecretKind>(3);
    Assert::IsFalse(Encoding::WriteRecoveryKeyLocks(locks).has_value(), L"a kind nobody knows was written");

    locks = good;
    locks.locks.clear();
    for (std::uint8_t at = 0; at <= Encoding::RECOVERY_KEY_LOCKS_MAX; ++at)
    {
      locks.locks.push_back(good.locks[0]);
      locks.locks.back().salt = Name(static_cast<std::uint8_t>(0x40 + at));
    }
    Assert::IsFalse(Encoding::WriteRecoveryKeyLocks(locks).has_value(), L"more locks than the limit were written");
    locks.locks.pop_back();
    Assert::IsTrue(Encoding::WriteRecoveryKeyLocks(locks).has_value());

    // Bytes after the record, and a record cut short.
    Bytes bytes = BytesOf(SAMPLE_LOCKS_OF_TWO_ROOT_KEYS);
    bytes.push_back(0);
    Assert::IsFalse(Encoding::ReadRecoveryKeyLocks(bytes).has_value());
    bytes.resize(bytes.size() - 2);
    Assert::IsFalse(Encoding::ReadRecoveryKeyLocks(bytes).has_value());
  }

  TEST_METHOD(ALockOpensUnderItsSecret)
  {
    const Encoding::RecoveryKeyLock lock = Locked();
    Assert::IsTrue(lock.rootKey == ROOT_KEY && lock.salt == SALT && lock.kind == LockSecretKind::SecurityKeyAfterPin);
    Assert::AreEqual(Encoding::LOCK_SEALED_BYTES, lock.sealed.size());
    const auto seed = SeedOfTheTests();
    Assert::IsTrue(std::ranges::search(lock.sealed, seed).empty(), L"the seed is in the lock as it is");

    Seed opened;
    Assert::IsTrue(Encoding::UnlockRecoveryKey(IDENTITY, RECOVERY_KEY, lock, Secret(0x5E), opened));
    Assert::IsTrue(std::ranges::equal(opened.View(), seed));

    // Made again from the same, it is the same lock: nothing in it is random but the salt it was given.
    Assert::IsTrue(Locked() == lock);
  }

  TEST_METHOD(ALockOpensForNothingElse)
  {
    const Encoding::RecoveryKeyLock lock = Locked();
    RequireShut(IDENTITY, RECOVERY_KEY, lock, 0x5F, L"another secret opened it");
    RequireShut(Name(0x71), RECOVERY_KEY, lock, 0x5E, L"it opened for another identity");
    RequireShut(IDENTITY, Name(0x72), lock, 0x5E, L"it opened for another recovery key");

    Encoding::RecoveryKeyLock moved = lock;
    moved.rootKey = Name(0x73);
    RequireShut(IDENTITY, RECOVERY_KEY, moved, 0x5E, L"it opened as the lock of another root key");
    moved = lock;
    moved.salt = Name(0x74);
    RequireShut(IDENTITY, RECOVERY_KEY, moved, 0x5E, L"it opened under another salt");
    // A stand-in's secret never passes for a security key's, nor the other way.
    moved = lock;
    moved.kind = LockSecretKind::StandIn;
    RequireShut(IDENTITY, RECOVERY_KEY, moved, 0x5E, L"it opened as a lock of another kind");
    Assert::IsFalse(Locked(LockSecretKind::StandIn).sealed == lock.sealed);

    for (const std::size_t at : {std::size_t{0}, Crypto::XWING_SEED_BYTES - 1, Crypto::XWING_SEED_BYTES, Encoding::LOCK_SEALED_BYTES - 1})
    {
      moved = lock;
      moved.sealed[at] ^= 0x01U;
      RequireShut(IDENTITY, RECOVERY_KEY, moved, 0x5E, L"a changed lock opened");
    }
    moved = lock;
    moved.sealed.pop_back();
    RequireShut(IDENTITY, RECOVERY_KEY, moved, 0x5E, L"a lock cut short opened");
  }

  TEST_METHOD(ALockOfAnotherSaltSharesNothing)
  {
    const Encoding::RecoveryKeyLock first = Locked();
    const auto second = Encoding::LockRecoveryKey(IDENTITY, RECOVERY_KEY, ROOT_KEY, LockSecretKind::SecurityKeyAfterPin, Name(0x65),
                                                  Secret(0x5E), SeedOfTheTests())
                          .value_or(Encoding::RecoveryKeyLock{});
    Assert::AreEqual(Encoding::LOCK_SEALED_BYTES, second.sealed.size());
    // The same seed under the same secret: were key and nonce the same, the first 32 bytes would be too.
    std::size_t same = 0;
    for (std::size_t at = 0; at < Crypto::XWING_SEED_BYTES; ++at)
    {
      same += first.sealed[at] == second.sealed[at] ? 1 : 0;
    }
    Assert::IsTrue(same < 8, L"two locks were made under one key");
  }
};

} // namespace Neuron::EncodingTests
