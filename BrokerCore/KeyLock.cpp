// BrokerCore/KeyLock.cpp
#include "pch.h"
#include "BrokerCore/KeyLock.h"
#include "Crypto/SigningKey.h"
#include "Encoding/Keys.h"

#include <algorithm>
#include <utility>

namespace Neuron::BrokerCore
{
namespace
{

using Encoding::EncodingFault;

} // namespace

std::optional<Crypto::Hash256> MachineNameOf(std::span<const Encoding::SigningSecret> _signingKeys) noexcept
{
  Encoding::KeyGroup group;
  for (const Encoding::SigningSecret& secret : _signingKeys)
  {
    if (secret.algorithm != static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519) ||
        secret.Bytes().size() != Crypto::ED25519_SEED_BYTES)
    {
      return std::nullopt;
    }
    const Crypto::SigningKey key(secret.Bytes().first<Crypto::ED25519_SEED_BYTES>());
    const Crypto::PublicKeyView made = key.PublicKey();
    group.keys.push_back({.algorithm = secret.algorithm, .bytes = {made.bytes.begin(), made.bytes.end()}});
  }
  const auto name = Encoding::NameOf(group);
  return name ? std::optional<Crypto::Hash256>(*name) : std::nullopt;
}

std::optional<KeyLock> KeyLock::MakeStandIn(Platform::Port& _port, const Encoding::MachineKeys& _keys) noexcept
{
  const auto machine = MachineNameOf(_keys.signingKeys);
  KeyLock lock;
  Crypto::Hash256 salt{};
  if (!machine || !_port.FillRandom(lock.m_recordKey.Fill()) || !_port.FillRandom(salt))
  {
    return std::nullopt;
  }
  auto wayIn =
    Encoding::MakeDeviceLock(*machine, Encoding::DeviceLockKind::StandIn, salt, {}, Encoding::StandInLockSecret(), lock.m_recordKey);
  if (!wayIn)
  {
    return std::nullopt;
  }
  lock.m_isThere = true;
  lock.m_machine = *machine;
  lock.m_locks.push_back(std::move(*wayIn));
  return lock;
}

KeyLock::Taken KeyLock::Take(std::span<const std::uint8_t> _kept) noexcept
{
  *this = KeyLock{};
  if (!Encoding::IsDeviceLockRecord(_kept))
  {
    return Taken::Open;
  }
  auto record = Encoding::ReadDeviceLockRecord(_kept);
  if (!record)
  {
    return Taken::Unreadable;
  }
  // The one lock that opens by itself in this stage. A lock of any other kind waits for whoever has its secret.
  return Open(*record, Encoding::DeviceLockKind::StandIn, Encoding::StandInLockSecret()) ? Taken::Unlocked : Taken::Locked;
}

bool KeyLock::Open(const Encoding::DeviceLockRecord& _record, Encoding::DeviceLockKind _kind,
                   std::span<const std::uint8_t, Encoding::DEVICE_LOCK_SECRET_BYTES> _secret) noexcept
{
  *this = KeyLock{};
  if (!Encoding::OpenDeviceLocks(_record, _kind, _secret, m_recordKey))
  {
    return false;
  }
  m_isThere = true;
  m_machine = _record.machine;
  m_locks = _record.locks;
  return true;
}

std::vector<Encoding::DeviceLockKind> WaysInOf(std::span<const Encoding::DeviceLock> _locks) noexcept
{
  std::vector<Encoding::DeviceLockKind> kinds;
  for (const Encoding::DeviceLock& lock : _locks) // which are in ascending order of kind
  {
    if (kinds.empty() || kinds.back() != lock.kind)
    {
      kinds.push_back(lock.kind);
    }
  }
  return kinds;
}

std::vector<Encoding::DeviceLockKind> KeyLock::WaysIn() const noexcept
{
  return m_isThere ? WaysInOf(m_locks) : std::vector<Encoding::DeviceLockKind>{};
}

bool KeyLock::IsThere() const noexcept
{
  return m_isThere;
}

bool KeyLock::IsStandIn() const noexcept
{
  // One way in that protects nothing is all it takes.
  return m_isThere &&
         std::ranges::any_of(m_locks, [](const Encoding::DeviceLock& _lock) { return _lock.kind == Encoding::DeviceLockKind::StandIn; });
}

std::expected<std::vector<std::uint8_t>, EncodingFault> KeyLock::Write(const Encoding::DeviceKeys& _keys) const noexcept
{
  if (!m_isThere)
  {
    return Encoding::WriteDeviceKeys(_keys);
  }
  if (MachineNameOf(_keys.deviceKeys) != m_machine)
  {
    return std::unexpected(EncodingFault::Contradiction);
  }
  const auto record = Encoding::SealDeviceKeys(m_machine, _keys, m_recordKey, m_locks);
  return record ? Encoding::WriteDeviceLockRecord(*record) : std::unexpected(EncodingFault::Contradiction);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> KeyLock::Write(const Encoding::MachineKeys& _keys) const noexcept
{
  if (!m_isThere)
  {
    return Encoding::WriteMachineKeys(_keys);
  }
  if (MachineNameOf(_keys.signingKeys) != m_machine)
  {
    return std::unexpected(EncodingFault::Contradiction);
  }
  const auto record = Encoding::SealMachineKeys(m_machine, _keys, m_recordKey, m_locks);
  return record ? Encoding::WriteDeviceLockRecord(*record) : std::unexpected(EncodingFault::Contradiction);
}

std::optional<Encoding::DeviceLockRecord> KeyLock::ReadOwn(std::span<const std::uint8_t> _kept) const noexcept
{
  auto record = Encoding::ReadDeviceLockRecord(_kept);
  if (!record || record->machine != m_machine)
  {
    return std::nullopt;
  }
  return std::move(*record);
}

std::expected<Encoding::DeviceKeys, EncodingFault> KeyLock::ReadDeviceKeys(std::span<const std::uint8_t> _kept) const noexcept
{
  if (!m_isThere)
  {
    return Encoding::ReadDeviceKeys(_kept); // which refuses a lock record
  }
  const auto record = ReadOwn(_kept);
  auto keys = record ? Encoding::OpenDeviceKeys(*record, m_recordKey) : std::nullopt;
  if (!keys || MachineNameOf(keys->deviceKeys) != m_machine)
  {
    return std::unexpected(EncodingFault::Contradiction);
  }
  return std::move(*keys);
}

std::expected<Encoding::MachineKeys, EncodingFault> KeyLock::ReadMachineKeys(std::span<const std::uint8_t> _kept) const noexcept
{
  if (!m_isThere)
  {
    return Encoding::ReadMachineKeys(_kept);
  }
  const auto record = ReadOwn(_kept);
  auto keys = record ? Encoding::OpenMachineKeys(*record, m_recordKey) : std::nullopt;
  if (!keys || MachineNameOf(keys->signingKeys) != m_machine)
  {
    return std::unexpected(EncodingFault::Contradiction);
  }
  return std::move(*keys);
}

} // namespace Neuron::BrokerCore
