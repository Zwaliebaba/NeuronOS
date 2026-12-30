// Encoding/DeviceLock.cpp
#include "pch.h"
#include "Encoding/DeviceLock.h"
#include "Crypto/HashKind.h"
#include "Crypto/Hkdf.h"
#include "Crypto/SecureWipe.h"
#include "Crypto/SecurityKeyAnswer.h"
#include "Crypto/SecurityKeySignature.h"
#include "Encoding/DeviceLockLayouts.h"
#include "Encoding/SharedLayouts.h"

#include <algorithm>
#include <array>
#include <string_view>
#include <tuple>

namespace Neuron::Encoding
{

template <> struct LastNumber<LockedKeys>
{
  static constexpr LockedKeys VALUE = LockedKeys::Device;
};

namespace
{

/// Labels nothing else in the system derives a key under. Each takes the place of an epoch's name in the cipher's key
/// derivation, and the machine the place of the writer (Crypto/ContentCipher.h).
constexpr std::string_view RECORD_LABEL = "NeuronCore device lock record  1";
constexpr std::string_view LOCK_LABEL = "NeuronCore device lock way in  1";
static_assert(RECORD_LABEL.size() == Crypto::HASH256_BYTES && LOCK_LABEL.size() == Crypto::HASH256_BYTES);

[[nodiscard]] Crypto::Hash256 LabelOf(std::string_view _label) noexcept
{
  Crypto::Hash256 label{};
  std::ranges::copy(_label, label.begin());
  return label;
}

/// What a lock is bound to before its detail: the label, the machine and the salt, then the kind. Fixed sizes in a fixed
/// order, and the detail, whose length varies, comes last and alone, so no two bindings give the same bytes.
inline constexpr std::size_t LOCK_BINDING_BYTES = LOCK_LABEL.size() + (2 * Crypto::HASH256_BYTES) + 1;
using LockBinding = std::array<std::uint8_t, LOCK_BINDING_BYTES>;

[[nodiscard]] LockBinding BindingOf(const Crypto::Hash256& _machine, DeviceLockKind _kind, const Crypto::Hash256& _salt) noexcept
{
  LockBinding binding{};
  auto next = std::copy(LOCK_LABEL.begin(), LOCK_LABEL.end(), binding.begin());
  next = std::copy(_machine.begin(), _machine.end(), next);
  next = std::copy(_salt.begin(), _salt.end(), next);
  *next = static_cast<std::uint8_t>(_kind);
  return binding;
}

/// The key of one lock, which seals the record key and nothing else: the salt is new for each lock.
[[nodiscard]] bool DeriveLockKey(const LockBinding& _binding, const Crypto::Hash256& _salt,
                                 std::span<const std::uint8_t, DEVICE_LOCK_SECRET_BYTES> _secret, RecordKey& _outKey) noexcept
{
  Crypto::SecretBytes<Crypto::HMAC_BYTES> gathered;
  Crypto::HkdfExtract(_salt, _secret, gathered);
  return Crypto::HkdfExpand(gathered.View(), _binding, _outKey.Fill());
}

/// What the cipher is told beside a lock's key: the binding, then the detail.
[[nodiscard]] std::vector<std::uint8_t> AssociatedOf(const LockBinding& _binding, std::span<const std::uint8_t> _detail) noexcept
{
  std::vector<std::uint8_t> associated(_binding.begin(), _binding.end());
  associated.insert(associated.end(), _detail.begin(), _detail.end());
  return associated;
}

/// What the cipher is told beside the record key: everything of the record that stands in the clear, but for its locks.
/// A lock that was changed does not open, and one that was added needs the record key.
inline constexpr std::size_t RECORD_BINDING_BYTES = 2 + 1 + (4 * Crypto::HASH256_BYTES);
using RecordBinding = std::array<std::uint8_t, RECORD_BINDING_BYTES>;

[[nodiscard]] RecordBinding NamesOf(const DeviceLockRecord& _record) noexcept
{
  RecordBinding binding{};
  binding[0] = static_cast<std::uint8_t>(DEVICE_LOCK_VERSION & 0xFFu);
  binding[1] = static_cast<std::uint8_t>(DEVICE_LOCK_VERSION >> 8u);
  binding[2] = static_cast<std::uint8_t>(_record.holds);
  auto next = binding.begin() + 3;
  for (const Crypto::Hash256* part : {&_record.machine, &_record.identity, &_record.device, &_record.certificate})
  {
    next = std::copy(part->begin(), part->end(), next);
  }
  return binding;
}

[[nodiscard]] std::vector<std::uint8_t> BindingOf(const DeviceLockRecord& _record) noexcept
{
  const RecordBinding names = NamesOf(_record);
  std::vector<std::uint8_t> bytes(names.begin(), names.end());
  for (const DeviceLock& lock : _record.locks)
  {
    bytes.push_back(static_cast<std::uint8_t>(lock.kind));
    bytes.insert(bytes.end(), lock.salt.begin(), lock.salt.end());
    bytes.push_back(static_cast<std::uint8_t>(lock.detail.size() & 0xFFu));
    bytes.push_back(static_cast<std::uint8_t>(lock.detail.size() >> 8u));
    bytes.insert(bytes.end(), lock.detail.begin(), lock.detail.end());
    bytes.insert(bytes.end(), lock.sealedKey.begin(), lock.sealedKey.end());
  }
  return bytes;
}

/// A buffer for a record of keys in the clear, which is wiped when it goes.
struct OpenKeys
{
  std::array<std::uint8_t, DEVICE_KEYS_BYTES_MAX> bytes{};

  OpenKeys() noexcept = default;
  OpenKeys(const OpenKeys&) = delete;
  OpenKeys& operator=(const OpenKeys&) = delete;

  ~OpenKeys()
  {
    Crypto::SecureWipe(bytes.data(), bytes.size());
  }
};

[[nodiscard]] bool SealInto(DeviceLockRecord& _record, const RecordKey& _recordKey, std::vector<std::uint8_t>& _open,
                            std::vector<DeviceLock> _locks) noexcept
{
  std::ranges::sort(_locks, IsDeviceLockBefore);
  _record.locks = std::move(_locks);
  _record.sealed.assign(_open.size() + Crypto::CONTENT_TAG_BYTES, std::uint8_t{0});
  const Crypto::WriterKey key{_recordKey, LabelOf(RECORD_LABEL), _record.machine};
  const bool isSealed = key.Seal(BindingOf(_record), _open, _record.sealed);
  // The writer of a record hands its bytes over in a vector, which frees its storage as it is.
  Crypto::SecureWipe(_open.data(), _open.size());
  // Only a record that reads back is one: a lock twice, none at all or a name missing is found here and not at a start.
  return isSealed && WriteDeviceLockRecord(_record).has_value();
}

/// The sealed keys in the clear, in `_outOpen`. Nothing when the key is not the record's or the clear part was changed.
[[nodiscard]] std::optional<std::span<const std::uint8_t>> OpenInto(const DeviceLockRecord& _record, const RecordKey& _recordKey,
                                                                    OpenKeys& _outOpen) noexcept
{
  if (_record.sealed.size() <= Crypto::CONTENT_TAG_BYTES || _record.sealed.size() - Crypto::CONTENT_TAG_BYTES > _outOpen.bytes.size())
  {
    return std::nullopt;
  }
  const std::span<std::uint8_t> open = std::span{_outOpen.bytes}.first(_record.sealed.size() - Crypto::CONTENT_TAG_BYTES);
  const Crypto::WriterKey key{_recordKey, LabelOf(RECORD_LABEL), _record.machine};
  if (!key.Open(BindingOf(_record), _record.sealed, open))
  {
    return std::nullopt;
  }
  return open;
}

} // namespace

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<DeviceLockRecord>& _record) noexcept
{
  _archive.Enumerated(_record.holds);
  DescribeName(_archive, _record.machine);
  _archive.Hash(_record.identity);
  _archive.Hash(_record.device);
  _archive.Hash(_record.certificate);
  const bool isDevice = _record.holds == LockedKeys::Device;
  for (const Crypto::Hash256* name : {&_record.identity, &_record.device, &_record.certificate})
  {
    _archive.Require(IsZero(*name) != isDevice, isDevice ? EncodingFault::NameMissing : EncodingFault::Contradiction);
  }
  std::optional<std::tuple<DeviceLockKind, Crypto::Hash256>> previous;
  _archive.List(_record.locks, 1, DEVICE_LOCKS_MAX,
                [&_archive, &previous](auto& _lock)
                {
                  _archive.Enumerated(_lock.kind);
                  DescribeName(_archive, _lock.salt);
                  _archive.Bytes(_lock.detail, 0, DEVICE_LOCK_DETAIL_BYTES_MAX);
                  _archive.Bytes(_lock.sealedKey, DEVICE_LOCK_SEALED_KEY_BYTES, DEVICE_LOCK_SEALED_KEY_BYTES);
                  std::tuple place{_lock.kind, _lock.salt};
                  _archive.Require(!previous || *previous < place, EncodingFault::NotInOrder);
                  previous = place;
                });
  // A record key that ever stood under a stand-in's lock is known to whoever has a copy of that record. So a record
  // has stand-in's locks alone or none of them: a real lock is never added to such a record, and its device gets new
  // keys instead.
  const auto standIns = std::ranges::count(_record.locks, DeviceLockKind::StandIn, &DeviceLock::kind);
  _archive.Require(standIns == 0 || static_cast<std::size_t>(standIns) == _record.locks.size(), EncodingFault::Contradiction);
  _archive.Bytes(_record.sealed, Crypto::CONTENT_TAG_BYTES + 1, Crypto::CONTENT_TAG_BYTES + DEVICE_KEYS_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SecurityKeyLockDetail>& _detail) noexcept
{
  DescribeName(_archive, _detail.rootKey);
  _archive.Bytes(_detail.credentialId, 1, Crypto::CREDENTIAL_ID_BYTES_MAX);
  _archive.Bytes(_detail.publicKey, Crypto::SECURITY_KEY_PUBLIC_KEY_BYTES, Crypto::SECURITY_KEY_PUBLIC_KEY_BYTES);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteSecurityKeyLockDetail(const SecurityKeyLockDetail& _detail) noexcept
{
  return WriteRecord(_detail, SECURITY_KEY_LOCK_DETAIL_VERSION, DEVICE_LOCK_DETAIL_BYTES_MAX);
}

std::expected<SecurityKeyLockDetail, EncodingFault> ReadSecurityKeyLockDetail(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<SecurityKeyLockDetail>(_bytes, SECURITY_KEY_LOCK_DETAIL_VERSION, DEVICE_LOCK_DETAIL_BYTES_MAX);
}

Crypto::Hash256 SecurityKeyLockSaltOf(const Crypto::Hash256& _identity, const Crypto::Hash256& _machine, const Crypto::Hash256& _rootKey,
                                      const Crypto::Hash256& _salt) noexcept
{
  // Four names of one length in a fixed order: no two questions give the same bytes.
  std::array<std::uint8_t, 4 * Crypto::HASH256_BYTES> bytes{};
  auto next = bytes.begin();
  for (const Crypto::Hash256* name : {&_identity, &_machine, &_rootKey, &_salt})
  {
    next = std::copy(name->begin(), name->end(), next);
  }
  return Crypto::HashOf(Crypto::HashKind::DeviceLockSecretSalt, bytes);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteDeviceLockRecord(const DeviceLockRecord& _record) noexcept
{
  return WriteRecord(_record, DEVICE_LOCK_VERSION, DEVICE_LOCK_RECORD_BYTES_MAX);
}

std::expected<DeviceLockRecord, EncodingFault> ReadDeviceLockRecord(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<DeviceLockRecord>(_bytes, DEVICE_LOCK_VERSION, DEVICE_LOCK_RECORD_BYTES_MAX);
}

bool IsDeviceLockRecord(std::span<const std::uint8_t> _bytes) noexcept
{
  return _bytes.size() >= 2 && _bytes[0] == (DEVICE_LOCK_VERSION & 0xFFu) && _bytes[1] == (DEVICE_LOCK_VERSION >> 8u);
}

bool IsDeviceLockBefore(const DeviceLock& _one, const DeviceLock& _other) noexcept
{
  return std::tie(_one.kind, _one.salt) < std::tie(_other.kind, _other.salt);
}

std::optional<DeviceLock> MakeDeviceLock(const Crypto::Hash256& _machine, DeviceLockKind _kind, const Crypto::Hash256& _salt,
                                         std::span<const std::uint8_t> _detail,
                                         std::span<const std::uint8_t, DEVICE_LOCK_SECRET_BYTES> _secret,
                                         const RecordKey& _recordKey) noexcept
{
  if (_detail.size() > DEVICE_LOCK_DETAIL_BYTES_MAX)
  {
    return std::nullopt;
  }
  DeviceLock lock{.kind = _kind,
                  .salt = _salt,
                  .detail = std::vector<std::uint8_t>(_detail.begin(), _detail.end()),
                  .sealedKey = std::vector<std::uint8_t>(DEVICE_LOCK_SEALED_KEY_BYTES)};
  const LockBinding binding = BindingOf(_machine, _kind, _salt);
  RecordKey lockKey;
  if (!DeriveLockKey(binding, _salt, _secret, lockKey))
  {
    return std::nullopt;
  }
  const Crypto::WriterKey key{lockKey, LabelOf(LOCK_LABEL), _machine};
  if (!key.Seal(AssociatedOf(binding, _detail), _recordKey.View(), lock.sealedKey))
  {
    return std::nullopt;
  }
  return lock;
}

bool OpenDeviceLock(const Crypto::Hash256& _machine, const DeviceLock& _lock,
                    std::span<const std::uint8_t, DEVICE_LOCK_SECRET_BYTES> _secret, RecordKey& _outRecordKey) noexcept
{
  const std::span<std::uint8_t, RECORD_KEY_BYTES> recordKey = _outRecordKey.Fill();
  std::ranges::fill(recordKey, std::uint8_t{0});
  const LockBinding binding = BindingOf(_machine, _lock.kind, _lock.salt);
  RecordKey lockKey;
  if (_lock.sealedKey.size() != DEVICE_LOCK_SEALED_KEY_BYTES || _lock.detail.size() > DEVICE_LOCK_DETAIL_BYTES_MAX ||
      !DeriveLockKey(binding, _lock.salt, _secret, lockKey))
  {
    return false;
  }
  const Crypto::WriterKey key{lockKey, LabelOf(LOCK_LABEL), _machine};
  return key.Open(AssociatedOf(binding, _lock.detail), _lock.sealedKey, recordKey); // which leaves zeros when it fails
}

std::array<std::uint8_t, DEVICE_LOCK_SECRET_BYTES> StandInLockSecret() noexcept
{
  constexpr std::string_view SECRET = "NeuronCore stand-in lock secret1";
  static_assert(SECRET.size() == DEVICE_LOCK_SECRET_BYTES);
  std::array<std::uint8_t, DEVICE_LOCK_SECRET_BYTES> secret{};
  std::ranges::copy(SECRET, secret.begin());
  return secret;
}

std::array<std::uint8_t, DEVICE_LOCK_SECRET_BYTES> StandInLockSecretOf(std::span<const std::uint8_t> _typed) noexcept
{
  constexpr std::string_view LABEL = "NeuronCore stand-in lock, typed";
  std::array<std::uint8_t, DEVICE_LOCK_SECRET_BYTES> secret{};
  Crypto::SecretBytes<Crypto::HMAC_BYTES> gathered;
  Crypto::HkdfExtract(LabelOf(LABEL), _typed, gathered);
  // 32 bytes are never more than the expansion gives.
  static_cast<void>(Crypto::HkdfExpand(gathered.View(), LabelOf(LABEL), secret));
  return secret;
}

bool OpenDeviceLocks(const DeviceLockRecord& _record, DeviceLockKind _kind, std::span<const std::uint8_t, DEVICE_LOCK_SECRET_BYTES> _secret,
                     RecordKey& _outRecordKey) noexcept
{
  for (const DeviceLock& lock : _record.locks)
  {
    if (lock.kind == _kind && OpenDeviceLock(_record.machine, lock, _secret, _outRecordKey))
    {
      return true;
    }
  }
  std::ranges::fill(_outRecordKey.Fill(), std::uint8_t{0});
  return false;
}

std::optional<DeviceLockRecord> SealMachineKeys(const Crypto::Hash256& _machine, const MachineKeys& _keys, const RecordKey& _recordKey,
                                                std::vector<DeviceLock> _locks) noexcept
{
  auto open = WriteMachineKeys(_keys);
  if (!open)
  {
    return std::nullopt;
  }
  DeviceLockRecord record;
  record.holds = LockedKeys::Machine;
  record.machine = _machine;
  if (!SealInto(record, _recordKey, *open, std::move(_locks)))
  {
    return std::nullopt;
  }
  return record;
}

std::optional<DeviceLockRecord> SealDeviceKeys(const Crypto::Hash256& _machine, const DeviceKeys& _keys, const RecordKey& _recordKey,
                                               std::vector<DeviceLock> _locks) noexcept
{
  auto open = WriteDeviceKeys(_keys);
  if (!open)
  {
    return std::nullopt;
  }
  DeviceLockRecord record;
  record.holds = LockedKeys::Device;
  record.machine = _machine;
  record.identity = _keys.identity;
  record.device = _keys.device;
  record.certificate = _keys.certificate;
  if (!SealInto(record, _recordKey, *open, std::move(_locks)))
  {
    return std::nullopt;
  }
  return record;
}

std::optional<MachineKeys> OpenMachineKeys(const DeviceLockRecord& _record, const RecordKey& _recordKey) noexcept
{
  OpenKeys open;
  if (_record.holds != LockedKeys::Machine)
  {
    return std::nullopt;
  }
  const auto bytes = OpenInto(_record, _recordKey, open);
  if (!bytes)
  {
    return std::nullopt;
  }
  auto keys = ReadMachineKeys(*bytes);
  if (!keys)
  {
    return std::nullopt;
  }
  return std::move(*keys);
}

std::optional<DeviceKeys> OpenDeviceKeys(const DeviceLockRecord& _record, const RecordKey& _recordKey) noexcept
{
  OpenKeys open;
  if (_record.holds != LockedKeys::Device)
  {
    return std::nullopt;
  }
  const auto bytes = OpenInto(_record, _recordKey, open);
  if (!bytes)
  {
    return std::nullopt;
  }
  auto keys = ReadDeviceKeys(*bytes);
  if (!keys || keys->identity != _record.identity || keys->device != _record.device || keys->certificate != _record.certificate)
  {
    return std::nullopt;
  }
  return std::move(*keys);
}

namespace
{

template <class Keys, class Seal>
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault>
WriteUnderStandInWith(const Crypto::Hash256& _machine, const Keys& _keys, const RecordKey& _recordKey, const Crypto::Hash256& _salt,
                      std::span<const std::uint8_t> _typed, Seal _seal) noexcept
{
  auto lock = MakeDeviceLock(_machine, DeviceLockKind::StandIn, _salt, {},
                             _typed.empty() ? StandInLockSecret() : StandInLockSecretOf(_typed), _recordKey);
  if (!lock)
  {
    return std::unexpected(EncodingFault::Contradiction);
  }
  std::vector<DeviceLock> locks;
  locks.push_back(std::move(*lock));
  const auto record = _seal(_machine, _keys, _recordKey, std::move(locks));
  return record ? WriteDeviceLockRecord(*record) : std::unexpected(EncodingFault::Contradiction);
}

} // namespace

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteUnderStandIn(const Crypto::Hash256& _machine, const DeviceKeys& _keys,
                                                                          const RecordKey& _recordKey, const Crypto::Hash256& _salt,
                                                                          std::span<const std::uint8_t> _typed) noexcept
{
  return WriteUnderStandInWith(_machine, _keys, _recordKey, _salt, _typed, SealDeviceKeys);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteUnderStandIn(const Crypto::Hash256& _machine, const MachineKeys& _keys,
                                                                          const RecordKey& _recordKey,
                                                                          const Crypto::Hash256& _salt) noexcept
{
  return WriteUnderStandInWith(_machine, _keys, _recordKey, _salt, {}, SealMachineKeys);
}

std::optional<DeviceKeys> ReadKeptDeviceKeys(std::span<const std::uint8_t> _kept) noexcept
{
  if (!IsDeviceLockRecord(_kept))
  {
    auto keys = ReadDeviceKeys(_kept);
    return keys ? std::optional<DeviceKeys>(std::move(*keys)) : std::nullopt;
  }
  const auto record = ReadDeviceLockRecord(_kept);
  RecordKey recordKey;
  if (!record || !OpenDeviceLocks(*record, DeviceLockKind::StandIn, StandInLockSecret(), recordKey))
  {
    return std::nullopt;
  }
  return OpenDeviceKeys(*record, recordKey);
}

std::optional<MachineKeys> ReadKeptMachineKeys(std::span<const std::uint8_t> _kept) noexcept
{
  if (!IsDeviceLockRecord(_kept))
  {
    auto keys = ReadMachineKeys(_kept);
    return keys ? std::optional<MachineKeys>(std::move(*keys)) : std::nullopt;
  }
  const auto record = ReadDeviceLockRecord(_kept);
  RecordKey recordKey;
  if (!record || !OpenDeviceLocks(*record, DeviceLockKind::StandIn, StandInLockSecret(), recordKey))
  {
    return std::nullopt;
  }
  return OpenMachineKeys(*record, recordKey);
}

} // namespace Neuron::Encoding
