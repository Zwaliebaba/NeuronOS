// BrokerCore/IdentityReader.h
//
// What the broker does before anything else: it reads its keys, the key-event log, the credentials and the signing chains
// from the object store, and checks them like anything that came from outside (ADR-050). Nothing is served and nothing
// is signed until all of it holds.
//
// A store that holds no device keys is that of a machine that is no device yet (ADR-125). Then there is no identity to
// read, and the reader says so, with the machine's own keys where the store holds them.
#pragma once

#include "BrokerCore/KeyLock.h"
#include "BrokerCore/LocalIdentity.h"
#include "BrokerCore/Neighbor.h"
#include "Crypto/Hash256.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/Credentials.h"
#include "Encoding/DeviceAddresses.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/KnownMachines.h"
#include "Encoding/RecoveryNote.h"
#include "Encoding/ServiceParts.h"
#include "Platform/Port.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace Neuron::BrokerCore
{

class IdentityReader
{
public:
  /// The identity, or none with the reason, which is for the person.
  using OnRead = std::function<void(std::unique_ptr<LocalIdentity>&&, std::string_view)>;

  /// The port and the store outlive the reader.
  IdentityReader(Platform::Port& _port, Neighbor& _store, OnRead&& _onRead) noexcept;

  IdentityReader(const IdentityReader&) = delete;
  IdentityReader& operator=(const IdentityReader&) = delete;

  /// Everything follows from here, and ends in one call of what the reader was given.
  void Start() noexcept;

  /// The machines the store keeps as known by their keys (ADR-124). Read before anything else, so it is there either way.
  [[nodiscard]] const Encoding::KnownMachines& Machines() const noexcept;
  /// Where the device came back from a backup: the note of it (Encoding/RecoveryNote.h). Once.
  [[nodiscard]] std::optional<Encoding::RecoveryNote> TakeRecoveryNote() noexcept;
  /// Where the devices were when the store last kept it (ADR-140). Hints, so one that can't be read is none.
  [[nodiscard]] const Encoding::DeviceAddresses& Addresses() const noexcept;
  /// Whether reading ended because the store holds no device keys: this machine is no device of anyone's yet.
  [[nodiscard]] bool HasNoDeviceKeys() const noexcept;
  /// Where it has none: the machine's own keys, if the store holds them. Once.
  [[nodiscard]] std::optional<Encoding::MachineKeys> TakeMachineKeys() noexcept;
  /// And the lock they are kept under, or no lock where they lie open. Once.
  [[nodiscard]] KeyLock TakeLock() noexcept;

private:
  void ReadMachines() noexcept;
  void ReadWithheld() noexcept;
  void ReadRecoveryNote() noexcept;
  void ReadAddresses() noexcept;
  void ReadKeys() noexcept;
  void ReadMachineKeys() noexcept;
  void ReadFloor() noexcept;
  void ReadEvents(std::uint64_t _start) noexcept;
  void ReadCredentials(std::uint64_t _start) noexcept;
  void SettleLog() noexcept;
  void ReadChains() noexcept;
  void ReadChain(std::uint64_t _after) noexcept;
  void FinishChain() noexcept;

  void Fail(std::string_view _reason) noexcept;
  /// Takes the kept value of the machine's keys for the lock. False, after the reading has failed, where it holds a
  /// lock record that can't be read or that nothing here opens.
  [[nodiscard]] bool TakeForLock(std::span<const std::uint8_t> _kept) noexcept;

  /// Asks the store, and goes on with the result of the kind that was asked for. Anything else ends the reading.
  template <class Result, class Request, class Fn> void Ask(const Request& _request, Fn&& _goOn) noexcept;

  Platform::Port& m_port;
  Neighbor& m_store;
  OnRead m_onRead;
  std::optional<Encoding::DeviceKeys> m_keys;
  KeyLock m_lock;
  Encoding::KnownMachines m_machines;
  std::optional<Encoding::RecoveryNote> m_recoveryNote;
  Encoding::DeviceAddresses m_addresses;
  Crypto::Hash256 m_withheldBy{};
  std::vector<Crypto::Hash256> m_withheld; // devices that this one was told are suspended when it joined
  std::optional<Encoding::MachineKeys> m_machineKeys;
  bool m_hasNoDeviceKeys = false;
  std::unique_ptr<LocalIdentity> m_identity;
  std::uint64_t m_eventCount = 0;
  std::vector<Encoding::SignedRecord> m_waitingEvents; // that cite something not read yet
  Encoding::Credentials m_waitingCredentials;
  std::vector<Crypto::Hash256> m_chainsToRead;
  Encoding::ChainStretch m_stretch;
  std::vector<std::vector<std::uint8_t>> m_chainSignatures;
};

} // namespace Neuron::BrokerCore
