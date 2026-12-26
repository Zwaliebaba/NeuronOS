// Encoding/DeviceLock.h
//
// A machine's secrets as they are kept once it has a lock (ADR-144): one sealed record, the lock record, in place of
// the open one of Encoding/DeviceKeys.h. Its key, the record key, is locked once for each way in. Whoever holds this
// record and none of the secrets of its locks learns nothing of what is sealed in it. It is the broker's kept value 1
// for a device and 5 for a machine that is none yet.
//
// The record is written again whenever a secret in it changes, under the same record key, and old ones stay on the
// disk. So it is sealed with the cipher for what is stored (ADR-038), whose nonce comes from the content: one key over
// two different records gives nothing away, and a machine that was put back and draws the same bytes again writes the
// same record. A lock is sealed the same way.
//
// THE FORMAT AND THE CODE HAVE HAD NO INDEPENDENT REVIEW. Until they have, this protects no real secret.
#pragma once

#include "Crypto/ContentCipher.h"
#include "Crypto/Hash256.h"
#include "Crypto/SecretBytes.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/EncodingFault.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::Encoding
{

/// What a kept value begins with when it is a lock record: the open records of Encoding/DeviceKeys.h begin with 2 and 1.
inline constexpr std::uint16_t DEVICE_LOCK_VERSION = 3;
/// A PIN's lock, one for each of two root keys, and room to change one while the old one still stands.
inline constexpr std::size_t DEVICE_LOCKS_MAX = 8;
inline constexpr std::size_t DEVICE_LOCK_SECRET_BYTES = 32;
inline constexpr std::size_t RECORD_KEY_BYTES = Crypto::CONTENT_KEY_BYTES;
inline constexpr std::size_t DEVICE_LOCK_SEALED_KEY_BYTES = RECORD_KEY_BYTES + Crypto::CONTENT_TAG_BYTES;
/// What a way in has to say beside its salt: for a security key the root key, its credential's ID of up to 255 bytes
/// and that credential's public key of 97 (ADR-146), for a chip the point its lock key agrees with.
inline constexpr std::size_t DEVICE_LOCK_DETAIL_BYTES_MAX = 512;
inline constexpr std::size_t DEVICE_LOCK_RECORD_BYTES_MAX =
  DEVICE_KEYS_BYTES_MAX + Crypto::CONTENT_TAG_BYTES + (DEVICE_LOCKS_MAX * (DEVICE_LOCK_DETAIL_BYTES_MAX + 128)) + 256;

using RecordKey = Crypto::SecretBytes<RECORD_KEY_BYTES>;

/// Where the secret of a lock comes from (ADR-144, "What the secret opens"). A lock says it, the kind is bound into the
/// lock, and a secret is tried only against locks of the kind it is said to be.
enum class DeviceLockKind : std::uint8_t
{
  PinAndChip = 1,          // what the chip's lock key agrees, after a PIN that the chip counts the guesses of
  SecurityKeyAfterPin = 2, // what a root security key gives only after its PIN, for this use and no other
  ByItself = 3,            // what a lock key without an authorization agrees: only where nobody sits (ADR-144)
  StandIn = 4              // bytes a test or the fixture tool made up. It protects nothing, and the screen says so
};

/// Whose secrets the record seals.
enum class LockedKeys : std::uint8_t
{
  Machine = 1, // a MachineKeys record: the machine is no device yet
  Device = 2   // a DeviceKeys record
};

struct DeviceLock
{
  DeviceLockKind kind = DeviceLockKind::StandIn;
  Crypto::Hash256 salt{}; // new for every lock
  /// What this way in needs to be asked, as its kind writes it. It is bound into the lock and read by nobody here.
  std::vector<std::uint8_t> detail;
  std::vector<std::uint8_t> sealedKey; // DEVICE_LOCK_SEALED_KEY_BYTES: the tag and the record key

  bool operator==(const DeviceLock&) const = default;
};

struct DeviceLockRecord
{
  LockedKeys holds = LockedKeys::Machine;
  /// NameOf the keys the machine signs with, which is fixed from its first start. The record and every lock are bound to
  /// it, and not to the identity and the device, which have no name yet when the first lock is made.
  Crypto::Hash256 machine{};
  /// As in the sealed DeviceKeys, where a locked broker can read them: it judges the log by them. All zeros for a
  /// machine. They are part of what the seal covers, so changing one here makes the record one that does not open.
  Crypto::Hash256 identity{};
  Crypto::Hash256 device{};
  Crypto::Hash256 certificate{};
  /// In ascending order of kind, then salt; none twice, and at least one. Stand-in's locks alone, or none of them. The
  /// whole list is part of what the seal covers: a record whose locks were changed, added to or taken from does not
  /// open, so no lock says anything of a device that whoever sealed its record did not say.
  std::vector<DeviceLock> locks;
  std::vector<std::uint8_t> sealed; // the tag and a DeviceKeys or MachineKeys record

  bool operator==(const DeviceLockRecord&) const = default;
};

inline constexpr std::uint16_t SECURITY_KEY_LOCK_DETAIL_VERSION = 1;

/// The detail of a lock of kind 2 (ADR-146): which root key's security key opens it, and that key's credential for
/// unlocking. A locked broker reads it to know what to ask for, and checks the answer against the public key. It is
/// bound into the lock, so one that was changed opens nothing.
struct SecurityKeyLockDetail
{
  Crypto::Hash256 rootKey{};              // the name of the root key's key group
  std::vector<std::uint8_t> credentialId; // 1 to Crypto::CREDENTIAL_ID_BYTES_MAX bytes
  std::vector<std::uint8_t> publicKey;    // Crypto::SECURITY_KEY_PUBLIC_KEY_BYTES

  bool operator==(const SecurityKeyLockDetail&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault>
WriteSecurityKeyLockDetail(const SecurityKeyLockDetail& _detail) noexcept;
[[nodiscard]] std::expected<SecurityKeyLockDetail, EncodingFault> ReadSecurityKeyLockDetail(std::span<const std::uint8_t> _bytes) noexcept;

/// The salt a security key is asked with for the secret of a lock of kind 2: a hash, of a kind of its own, of the
/// identity, the machine, the root key and the lock's salt (ADR-144). So the secret is this device's and this lock's,
/// and no other device, lock or use of the security key is given the same.
[[nodiscard]] Crypto::Hash256 SecurityKeyLockSaltOf(const Crypto::Hash256& _identity, const Crypto::Hash256& _machine,
                                                    const Crypto::Hash256& _rootKey, const Crypto::Hash256& _salt) noexcept;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteDeviceLockRecord(const DeviceLockRecord& _record) noexcept;
[[nodiscard]] std::expected<DeviceLockRecord, EncodingFault> ReadDeviceLockRecord(std::span<const std::uint8_t> _bytes) noexcept;

/// Whether these bytes begin as a lock record does. A kept value that does not is an open record or nothing.
[[nodiscard]] bool IsDeviceLockRecord(std::span<const std::uint8_t> _bytes) noexcept;

/// The order the locks of a record are in.
[[nodiscard]] bool IsDeviceLockBefore(const DeviceLock& _one, const DeviceLock& _other) noexcept;

/// Locks `_recordKey` under `_secret`. The lock is bound to the machine, the kind, the salt and the detail: with another
/// of any of them it does not open. Nothing when the detail is too long.
[[nodiscard]] std::optional<DeviceLock> MakeDeviceLock(const Crypto::Hash256& _machine, DeviceLockKind _kind, const Crypto::Hash256& _salt,
                                                       std::span<const std::uint8_t> _detail,
                                                       std::span<const std::uint8_t, DEVICE_LOCK_SECRET_BYTES> _secret,
                                                       const RecordKey& _recordKey) noexcept;

/// False, with `_outRecordKey` all zeros, when `_secret` is not the lock's.
[[nodiscard]] bool OpenDeviceLock(const Crypto::Hash256& _machine, const DeviceLock& _lock,
                                  std::span<const std::uint8_t, DEVICE_LOCK_SECRET_BYTES> _secret, RecordKey& _outRecordKey) noexcept;

/// The secret of a stand-in's lock where nobody chose another: these bytes, which everybody knows. A lock made with
/// them opens for whoever starts the machine, and a broker opens it by itself. That is the lock of a test, of the
/// fixture tool, and of every machine until the locks of kinds 1 and 3 are built.
[[nodiscard]] std::array<std::uint8_t, DEVICE_LOCK_SECRET_BYTES> StandInLockSecret() noexcept;

/// The secret of a stand-in's lock for which somebody is to type something: these bytes, gathered into 32. It is the
/// way a test and the fixture tool make a device that starts locked, so that the lock page and locking can be tried
/// without a chip. It protects nothing: whoever has the disk tries every text against it, and nothing counts the tries.
[[nodiscard]] std::array<std::uint8_t, DEVICE_LOCK_SECRET_BYTES> StandInLockSecretOf(std::span<const std::uint8_t> _typed) noexcept;

/// Tries `_secret` against each lock of `_kind`, and against no other. False, with `_outRecordKey` all zeros, when none
/// of them opens.
[[nodiscard]] bool OpenDeviceLocks(const DeviceLockRecord& _record, DeviceLockKind _kind,
                                   std::span<const std::uint8_t, DEVICE_LOCK_SECRET_BYTES> _secret, RecordKey& _outRecordKey) noexcept;

/// Seals a machine's keys under `_recordKey`. `_locks` are the ways in, in any order.
[[nodiscard]] std::optional<DeviceLockRecord> SealMachineKeys(const Crypto::Hash256& _machine, const MachineKeys& _keys,
                                                              const RecordKey& _recordKey, std::vector<DeviceLock> _locks) noexcept;

/// Seals a device's keys under `_recordKey`. The identity, the device and the certificate that stand in the clear are
/// those of `_keys`.
[[nodiscard]] std::optional<DeviceLockRecord> SealDeviceKeys(const Crypto::Hash256& _machine, const DeviceKeys& _keys,
                                                             const RecordKey& _recordKey, std::vector<DeviceLock> _locks) noexcept;

/// Nothing when the key is not the record's, when the record seals a device's keys, or when anything in the clear was
/// changed.
[[nodiscard]] std::optional<MachineKeys> OpenMachineKeys(const DeviceLockRecord& _record, const RecordKey& _recordKey) noexcept;

/// Nothing when the key is not the record's, when the record seals a machine's keys, when anything in the clear was
/// changed, or when the sealed keys name another identity, device or certificate than the record does.
[[nodiscard]] std::optional<DeviceKeys> OpenDeviceKeys(const DeviceLockRecord& _record, const RecordKey& _recordKey) noexcept;

/// For a test and for the fixture tool, whose keys are public: the kept value of keys under one stand-in's lock that
/// the secret everybody knows opens. The record key and the salt are the caller's, so that a fixture is the same bytes
/// each time it is made. With `_typed` the lock is opened by that text instead (StandInLockSecretOf), so the broker
/// does not open it by itself and somebody has to type it at the lock page.
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault>
WriteUnderStandIn(const Crypto::Hash256& _machine, const DeviceKeys& _keys, const RecordKey& _recordKey, const Crypto::Hash256& _salt,
                  std::span<const std::uint8_t> _typed = {}) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteUnderStandIn(const Crypto::Hash256& _machine,
                                                                                        const MachineKeys& _keys,
                                                                                        const RecordKey& _recordKey,
                                                                                        const Crypto::Hash256& _salt) noexcept;

/// For a test: the keys of a kept value as a store holds it, whether they lie open or under a stand-in's lock that the
/// secret everybody knows opens.
[[nodiscard]] std::optional<DeviceKeys> ReadKeptDeviceKeys(std::span<const std::uint8_t> _kept) noexcept;
[[nodiscard]] std::optional<MachineKeys> ReadKeptMachineKeys(std::span<const std::uint8_t> _kept) noexcept;

} // namespace Neuron::Encoding
