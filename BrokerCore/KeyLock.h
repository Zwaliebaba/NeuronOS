// BrokerCore/KeyLock.h
//
// What stands between this machine's secrets and its store (ADR-144): the record key of its lock record, held in the
// broker's memory for as long as the machine is unlocked, and written nowhere. Every part of the broker that has the
// store keep the machine's keys, or reads them back from it, goes through this.
//
// A store whose keys lie open has no lock, and its keys are written back as they were found: a secret that was ever
// written open is not made safe by sealing it afterwards. That is the store of a test and of the fixture tool. Keys
// that this broker draws itself are never written open.
//
// IN THIS STAGE the only lock that is made is a stand-in's, under a secret everybody knows, and the broker opens it
// by itself (Encoding/DeviceLock.h). It keeps a secret out of the store's file and protects it from nobody.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/DeviceLock.h"
#include "Encoding/EncodingFault.h"
#include "Platform/Port.h"

#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::BrokerCore
{

/// The name of the keys a machine signs with, which is the machine's (BrokerCore/MachineSigner.h), from their secrets.
/// None when one is of an algorithm this build does not sign with.
[[nodiscard]] std::optional<Crypto::Hash256> MachineNameOf(std::span<const Encoding::SigningSecret> _signingKeys) noexcept;

/// The kinds of a record's ways in, each once, in ascending order.
[[nodiscard]] std::vector<Encoding::DeviceLockKind> WaysInOf(std::span<const Encoding::DeviceLock> _locks) noexcept;

class KeyLock
{
public:
  /// No lock: the store's keys lie open.
  KeyLock() noexcept = default;

  KeyLock(const KeyLock&) = delete;
  KeyLock& operator=(const KeyLock&) = delete;
  KeyLock(KeyLock&&) noexcept = default;
  KeyLock& operator=(KeyLock&&) noexcept = default;

  /// A new lock for keys that were just drawn and that no store has seen: a record key from the platform's generator,
  /// and one way in, a stand-in's. None when the generator gives nothing or the keys have no name.
  [[nodiscard]] static std::optional<KeyLock> MakeStandIn(Platform::Port& _port, const Encoding::MachineKeys& _keys) noexcept;

  enum class Taken : std::uint8_t
  {
    Open,      // the value is no lock record: the keys lie open, and there is no lock
    Unlocked,  // a lock record, and a lock of it opened by itself
    Locked,    // a lock record that nothing here opens
    Unreadable // a lock record that can't be read
  };

  /// Takes the kept value a start found, and opens what opens by itself.
  [[nodiscard]] Taken Take(std::span<const std::uint8_t> _kept) noexcept;

  /// Opens the lock of a record with the secret of one way in, which is tried against the locks of that kind alone.
  /// False, and there is no lock here, when none of them opens.
  [[nodiscard]] bool Open(const Encoding::DeviceLockRecord& _record, Encoding::DeviceLockKind _kind,
                          std::span<const std::uint8_t, Encoding::DEVICE_LOCK_SECRET_BYTES> _secret) noexcept;

  /// The kinds of the ways in, each once, in ascending order. None where there is no lock.
  [[nodiscard]] std::vector<Encoding::DeviceLockKind> WaysIn() const noexcept;

  /// Whether the keys are kept under a lock, and whether that lock is a stand-in's, which protects nothing.
  [[nodiscard]] bool IsThere() const noexcept;
  [[nodiscard]] bool IsStandIn() const noexcept;

  /// The kept value for the keys: a lock record under this lock, or the open record where there is none. Keys that are
  /// not the machine's the lock was made for are refused.
  [[nodiscard]] std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault> Write(const Encoding::DeviceKeys& _keys) const noexcept;
  [[nodiscard]] std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault> Write(const Encoding::MachineKeys& _keys) const noexcept;

  /// The keys of a kept value. Under a lock only a lock record of this machine is read, and the keys that come out
  /// must be the ones the record is bound to; without one, only an open record.
  [[nodiscard]] std::expected<Encoding::DeviceKeys, Encoding::EncodingFault>
  ReadDeviceKeys(std::span<const std::uint8_t> _kept) const noexcept;
  [[nodiscard]] std::expected<Encoding::MachineKeys, Encoding::EncodingFault>
  ReadMachineKeys(std::span<const std::uint8_t> _kept) const noexcept;

private:
  [[nodiscard]] std::optional<Encoding::DeviceLockRecord> ReadOwn(std::span<const std::uint8_t> _kept) const noexcept;

  bool m_isThere = false;
  Crypto::Hash256 m_machine{};
  Encoding::RecordKey m_recordKey;
  std::vector<Encoding::DeviceLock> m_locks; // the ways in, which every record written under this lock carries
};

} // namespace Neuron::BrokerCore
