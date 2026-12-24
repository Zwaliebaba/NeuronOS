// Encoding/RecoveryKeyLocks.h
//
// The private half of your recovery key as it is kept and backed up: locked once for each root key, each under a
// secret that only that root security key gives (Design/Objects.md, "Encryption and keys"; ADR-136). Whoever holds
// this record and none of the secrets learns nothing of the private half. It is the broker's kept value 11 on a home
// device, and an item of its own kind on a storage node.
//
// THE FORMAT AND THE CODE HAVE HAD NO INDEPENDENT REVIEW. Until they have, this protects no real secret.
#pragma once

#include "Crypto/ChaCha20Poly1305.h"
#include "Crypto/Hash256.h"
#include "Crypto/SecretBytes.h"
#include "Crypto/XWing.h"
#include "Encoding/EncodingFault.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::Encoding
{

/// The broker's kept value of this name (Encoding/DeviceKeys.h has the others).
inline constexpr Crypto::Hash256 KEPT_RECOVERY_KEY_LOCKS{11};

inline constexpr std::uint16_t RECOVERY_KEY_LOCKS_VERSION = 1;
/// Two root keys, and room for the locks of a key that was replaced and of nodes that hold different copies.
inline constexpr std::size_t RECOVERY_KEY_LOCKS_MAX = 8;
inline constexpr std::size_t RECOVERY_KEY_LOCKS_BYTES_MAX = 2048;
inline constexpr std::size_t LOCK_SECRET_BYTES = 32;
inline constexpr std::size_t LOCK_SEALED_BYTES = Crypto::XWING_SEED_BYTES + Crypto::AEAD_TAG_BYTES;

/// Where the secret of a lock comes from. A lock says it, and is opened only by a secret that is said to be of the
/// same kind, so a stand-in never passes for a security key's.
enum class LockSecretKind : std::uint8_t
{
  /// What a root security key gives for `salt` only after its PIN (Design/Identity.md, "Security-key profile"). Never
  /// the secret it gives on a touch alone, and never asked for together with a signature of an event (ADR-104).
  SecurityKeyAfterPin = 1,
  /// Bytes a test or the fixture tool made up, for an identity whose keys are public. It protects nothing.
  StandIn = 2
};

struct RecoveryKeyLock
{
  Crypto::Hash256 rootKey{}; // NameOf the root key whose secret opens it
  LockSecretKind kind = LockSecretKind::SecurityKeyAfterPin;
  /// New for every lock. What the security key is given to make the secret from is never this salt itself, which after
  /// a recovery is what a node chose, but a hash of a label, the identity, the recovery key, the root key and this salt
  /// (ADR-136; the asking is P36's).
  Crypto::Hash256 salt{};
  std::vector<std::uint8_t> sealed; // LOCK_SEALED_BYTES: the private half's seed and the tag

  bool operator==(const RecoveryKeyLock&) const = default;
};

struct RecoveryKeyLocks
{
  Crypto::Hash256 identity{};
  Crypto::Hash256 recoveryKey{}; // NameOf the public half as a key group, as the key-event log names it
  /// In ascending order of root key, then salt, then sealed bytes; none twice. Two locks may differ in the sealed bytes
  /// alone: nobody signs a lock, so one of them is somebody's forgery, and only the secret tells which.
  std::vector<RecoveryKeyLock> locks;

  bool operator==(const RecoveryKeyLocks&) const = default;
};

/// The broker's kept value of this name: the locks as this identity's other home devices hold them (ADR-137).
inline constexpr Crypto::Hash256 KEPT_TOLD_LOCKS{12};
inline constexpr std::uint16_t TOLD_LOCKS_VERSION = 1;
/// The home devices whose locks one device keeps (AGENTS.md R16).
inline constexpr std::size_t TOLD_LOCKS_DEVICES_MAX = 32;
inline constexpr std::size_t TOLD_LOCKS_BYTES_MAX = TOLD_LOCKS_DEVICES_MAX * (RECOVERY_KEY_LOCKS_BYTES_MAX + 64) + 64;

/// The record of locks one home device told another it holds. It is that device's word and nobody else's: it stays
/// under its name, and takes the place of nothing but what the same device told before.
struct TellersLocks
{
  Crypto::Hash256 device{};
  std::vector<std::uint8_t> record; // a RecoveryKeyLocks record

  bool operator==(const TellersLocks&) const = default;
};

struct ToldLocks
{
  std::vector<TellersLocks> tellers; // in ascending order of the devices, none twice

  bool operator==(const ToldLocks&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteToldLocks(const ToldLocks& _told) noexcept;
[[nodiscard]] std::expected<ToldLocks, EncodingFault> ReadToldLocks(std::span<const std::uint8_t> _bytes) noexcept;

/// The order the locks of a record are in.
[[nodiscard]] bool IsLockBefore(const RecoveryKeyLock& _one, const RecoveryKeyLock& _other) noexcept;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRecoveryKeyLocks(const RecoveryKeyLocks& _locks) noexcept;
[[nodiscard]] std::expected<RecoveryKeyLocks, EncodingFault> ReadRecoveryKeyLocks(std::span<const std::uint8_t> _bytes) noexcept;

/// Locks the private half, whose seed is `_seed`, under `_secret`. The lock is bound to the identity, the recovery key,
/// the root key, the kind and the salt: moved to another of any of them it does not open. `_salt` is new for every
/// lock, from the platform's generator, so no two locks are made under one key.
[[nodiscard]] std::optional<RecoveryKeyLock> LockRecoveryKey(const Crypto::Hash256& _identity, const Crypto::Hash256& _recoveryKey,
                                                             const Crypto::Hash256& _rootKey, LockSecretKind _kind,
                                                             const Crypto::Hash256& _salt,
                                                             std::span<const std::uint8_t, LOCK_SECRET_BYTES> _secret,
                                                             std::span<const std::uint8_t, Crypto::XWING_SEED_BYTES> _seed) noexcept;

/// Gets the seed out of `_lock`. False, with zeros in `_outSeed`, when the secret is not the one the lock was made
/// under, or the lock was made for another identity, recovery key, root key, kind or salt. Whether the seed is that of
/// the recovery key the log names is for the caller to check, by its public half.
[[nodiscard]] bool UnlockRecoveryKey(const Crypto::Hash256& _identity, const Crypto::Hash256& _recoveryKey, const RecoveryKeyLock& _lock,
                                     std::span<const std::uint8_t, LOCK_SECRET_BYTES> _secret,
                                     Crypto::SecretBytes<Crypto::XWING_SEED_BYTES>& _outSeed) noexcept;

} // namespace Neuron::Encoding
