// BrokerCore/OwnerDoor.h
//
// Where what the person at the screen asks reaches the broker (ADR-076). A request names a desk, and the desk reads the
// rest. The door itself gives no authority and believes nothing: each desk carries out only what any device of yours may
// do alone, or what carries a root key's signature that it checks.
//
// Until a screen is built, a development tool leaves requests in a kept value while the installation is stopped. The
// door carries each out once when the broker starts, and keeps the answers. It looks there only where the device's keys
// lie open in the store or under a stand-in's lock (ADR-144), which is so for fixture keys and for nothing else.
#pragma once

#include "BrokerCore/IdentityDesk.h"
#include "BrokerCore/ServingParts.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Ipc/CallEvent.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::BrokerCore
{

/// Reads one of the broker's kept values. None where there is none, or where the store did not say.
void ReadKept(Neighbor& _store, const Crypto::Hash256& _name,
              std::function<void(std::optional<std::vector<std::uint8_t>>&&)>&& _onRead) noexcept;
/// The same, for whoever must not take a store that did not say for a value that is not there. What reads is told first
/// whether the store said anything: false then, and none.
void ReadKeptOrSilence(Neighbor& _store, const Crypto::Hash256& _name,
                       std::function<void(bool, std::optional<std::vector<std::uint8_t>>&&)>&& _onRead) noexcept;

class OwnerDoor
{
public:
  using OnAnswer = std::function<void(Encoding::OwnerAnswer&&)>;
  /// The desk for tasks (BrokerCore/TaskDecisions.h). Until it is set, what is asked of it is rejected.
  using Desk = std::function<void(std::span<const std::uint8_t>, std::uint64_t, OnAnswer&&)>;

  /// The parts outlive the door.
  explicit OwnerDoor(ServingParts& _parts) noexcept;

  OwnerDoor(const OwnerDoor&) = delete;
  OwnerDoor& operator=(const OwnerDoor&) = delete;

  void SetTasksDesk(Desk&& _desk) noexcept;
  /// The desk for pairing by a code (BrokerCore/PairingDesk.h), set the same way.
  void SetPairingDesk(Desk&& _desk) noexcept;
  /// The desk for root keys on security keys (BrokerCore/SecurityKeyDesk.h), set the same way.
  void SetRootKeysDesk(Desk&& _desk) noexcept;
  /// The desk for storage nodes and the backup (BrokerCore/BackupDesk.h), set the same way.
  void SetBackupDesk(Desk&& _desk) noexcept;
  /// The desk for machines that are not yours and the regions of a task (BrokerCore/OutsideDesk.h), set the same way.
  void SetOutsideDesk(Desk&& _desk) noexcept;

  /// Reads a request and hands it to its desk. The answer is given once.
  void Ask(std::span<const std::uint8_t> _request, std::uint64_t _deadlineNanoseconds, OnAnswer&& _onAnswer) noexcept;
  /// A switch or a replacement of a root key that another device handed over, which the identity desk takes as sync
  /// would bring it (ADR-148).
  void TakeCarried(Encoding::SignedRecord&& _event, std::function<void()>&& _onDone) noexcept;
  /// The same for the runtime, which carries the bytes unread.
  void Serve(Ipc::IncomingCallId _call, const Encoding::OwnerAsks& _asked, std::uint64_t _deadlineNanoseconds) noexcept;

  /// Carries out what a development tool left, where this device's keys are fixture keys. Called once, at the start.
  void ReadInbox() noexcept;

private:
  void TakeInbox(Encoding::OwnerInbox&& _inbox) noexcept;
  void CarryOutNext() noexcept;
  void Keep(Encoding::NumberedRecord&& _answer) noexcept;

  ServingParts& m_parts;
  IdentityDesk m_identity;
  Desk m_tasks;
  Desk m_pairing;
  Desk m_backup;
  Desk m_outside;
  Desk m_rootKeys;
  std::deque<Encoding::NumberedRecord> m_waiting; // of the inbox, not carried out yet
  Encoding::OwnerOutbox m_outbox;
};

} // namespace Neuron::BrokerCore
