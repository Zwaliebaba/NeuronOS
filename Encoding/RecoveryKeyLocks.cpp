// Encoding/RecoveryKeyLocks.cpp
#include "pch.h"
#include "Encoding/RecoveryKeyLocks.h"
#include "Encoding/PeerMessages.h"
#include "Crypto/Hkdf.h"
#include "Encoding/BackupLayouts.h"

#include <algorithm>
#include <array>
#include <string_view>
#include <tuple>

namespace Neuron::Encoding
{

static_assert(PEER_LOCKS_BYTES_MAX == RECOVERY_KEY_LOCKS_BYTES_MAX);

namespace
{

/// What a lock is bound to: a label that nothing else in the system derives a key under, then the identity, the recovery
/// key, the root key and the salt, then the kind. Fixed sizes in a fixed order, so no two bindings give the same bytes.
constexpr std::string_view LOCK_LABEL = "Neuron recovery key lock 1";
using LockBinding = std::array<std::uint8_t, LOCK_LABEL.size() + (4 * Crypto::HASH256_BYTES) + 1>;

/// The key and the nonce of one lock. The key is used for that lock alone: the salt is new for each.
struct LockKey
{
  Crypto::SecretBytes<Crypto::AEAD_KEY_BYTES + Crypto::AEAD_NONCE_BYTES> bytes;
  LockBinding binding{}; // which is also what the cipher is told beside the seed
};

[[nodiscard]] bool DeriveLockKey(const Crypto::Hash256& _identity, const Crypto::Hash256& _recoveryKey, const Crypto::Hash256& _rootKey,
                                 LockSecretKind _kind, const Crypto::Hash256& _salt,
                                 std::span<const std::uint8_t, LOCK_SECRET_BYTES> _secret, LockKey& _outKey) noexcept
{
  auto next = std::copy(LOCK_LABEL.begin(), LOCK_LABEL.end(), _outKey.binding.begin());
  for (const Crypto::Hash256* part : {&_identity, &_recoveryKey, &_rootKey, &_salt})
  {
    next = std::copy(part->begin(), part->end(), next);
  }
  *next = static_cast<std::uint8_t>(_kind);
  Crypto::SecretBytes<Crypto::HMAC_BYTES> gathered;
  Crypto::HkdfExtract(_salt, _secret, gathered);
  return Crypto::HkdfExpand(gathered.View(), _outKey.binding, _outKey.bytes.Fill());
}

} // namespace

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RecoveryKeyLocks>& _locks) noexcept
{
  DescribeName(_archive, _locks.identity);
  DescribeName(_archive, _locks.recoveryKey);
  std::optional<std::tuple<Crypto::Hash256, Crypto::Hash256, std::vector<std::uint8_t>>> previous;
  _archive.List(_locks.locks, 0, RECOVERY_KEY_LOCKS_MAX,
                [&_archive, &previous](auto& _lock)
                {
                  DescribeName(_archive, _lock.rootKey);
                  _archive.Enumerated(_lock.kind);
                  DescribeName(_archive, _lock.salt);
                  _archive.Bytes(_lock.sealed, LOCK_SEALED_BYTES, LOCK_SEALED_BYTES);
                  std::tuple place{_lock.rootKey, _lock.salt, _lock.sealed};
                  _archive.Require(!previous || *previous < place, EncodingFault::NotInOrder);
                  previous = std::move(place);
                });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ToldLocks>& _told) noexcept
{
  Crypto::Hash256 previous{};
  _archive.List(_told.tellers, 0, TOLD_LOCKS_DEVICES_MAX,
                [&_archive, &previous](auto& _teller)
                {
                  DescribeName(_archive, _teller.device);
                  _archive.Bytes(_teller.record, 1, RECOVERY_KEY_LOCKS_BYTES_MAX);
                  _archive.Require(previous < _teller.device, EncodingFault::NotInOrder);
                  previous = _teller.device;
                });
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteToldLocks(const ToldLocks& _told) noexcept
{
  return WriteRecord(_told, TOLD_LOCKS_VERSION, TOLD_LOCKS_BYTES_MAX);
}

std::expected<ToldLocks, EncodingFault> ReadToldLocks(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<ToldLocks>(_bytes, TOLD_LOCKS_VERSION, TOLD_LOCKS_BYTES_MAX);
}

bool IsLockBefore(const RecoveryKeyLock& _one, const RecoveryKeyLock& _other) noexcept
{
  return std::tie(_one.rootKey, _one.salt, _one.sealed) < std::tie(_other.rootKey, _other.salt, _other.sealed);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRecoveryKeyLocks(const RecoveryKeyLocks& _locks) noexcept
{
  return WriteRecord(_locks, RECOVERY_KEY_LOCKS_VERSION, RECOVERY_KEY_LOCKS_BYTES_MAX);
}

std::expected<RecoveryKeyLocks, EncodingFault> ReadRecoveryKeyLocks(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<RecoveryKeyLocks>(_bytes, RECOVERY_KEY_LOCKS_VERSION, RECOVERY_KEY_LOCKS_BYTES_MAX);
}

std::optional<RecoveryKeyLock> LockRecoveryKey(const Crypto::Hash256& _identity, const Crypto::Hash256& _recoveryKey,
                                               const Crypto::Hash256& _rootKey, LockSecretKind _kind, const Crypto::Hash256& _salt,
                                               std::span<const std::uint8_t, LOCK_SECRET_BYTES> _secret,
                                               std::span<const std::uint8_t, Crypto::XWING_SEED_BYTES> _seed) noexcept
{
  LockKey key;
  RecoveryKeyLock lock{.rootKey = _rootKey, .kind = _kind, .salt = _salt, .sealed = std::vector<std::uint8_t>(LOCK_SEALED_BYTES)};
  const auto bytes = key.bytes.View();
  if (!DeriveLockKey(_identity, _recoveryKey, _rootKey, _kind, _salt, _secret, key) ||
      !Crypto::AeadSeal(bytes.first<Crypto::AEAD_KEY_BYTES>(), bytes.last<Crypto::AEAD_NONCE_BYTES>(), key.binding, _seed, lock.sealed))
  {
    return std::nullopt;
  }
  return lock;
}

bool UnlockRecoveryKey(const Crypto::Hash256& _identity, const Crypto::Hash256& _recoveryKey, const RecoveryKeyLock& _lock,
                       std::span<const std::uint8_t, LOCK_SECRET_BYTES> _secret,
                       Crypto::SecretBytes<Crypto::XWING_SEED_BYTES>& _outSeed) noexcept
{
  LockKey key;
  const auto bytes = key.bytes.View();
  const std::span<std::uint8_t, Crypto::XWING_SEED_BYTES> seed = _outSeed.Fill();
  if (_lock.sealed.size() != LOCK_SEALED_BYTES ||
      !DeriveLockKey(_identity, _recoveryKey, _lock.rootKey, _lock.kind, _lock.salt, _secret, key) ||
      !Crypto::AeadOpen(bytes.first<Crypto::AEAD_KEY_BYTES>(), bytes.last<Crypto::AEAD_NONCE_BYTES>(), key.binding, _lock.sealed, seed))
  {
    std::ranges::fill(seed, std::uint8_t{0});
    return false;
  }
  return true;
}

} // namespace Neuron::Encoding
