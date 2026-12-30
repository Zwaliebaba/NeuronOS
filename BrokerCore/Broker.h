// BrokerCore/Broker.h
//
// The identity broker: the one process of an installation that holds the device's keys (Design/Platform.md; ADR-050).
// It checks who may do what, numbers and signs what this device makes, and is the only way out of the machine.
//
// It does one thing at a time and never waits. Nothing of varying shape is read before it is known who made it, except
// by the readers in Encoding/, which are fuzzed.
//
// On a machine that is no device of anyone's yet the store holds no device keys. Then the broker starts without an
// identity (BrokerCore/Joining.h; ADR-125): it serves nothing, and does the one thing that makes the machine a device.
//
// IN THE FIRST STAGE the keys are fixture keys that lie open in the object store, or keys of its own under a lock that
// anybody opens (BrokerCore/KeyLock.h; ADR-144). The broker says so on the console each time it starts.
#pragma once

#include "BrokerCore/AuditLog.h"
#include "BrokerCore/Backup.h"
#include "BrokerCore/RecoveryKey.h"
#include "BrokerCore/Restoring.h"
#include "BrokerCore/CallReceiving.h"
#include "BrokerCore/CallSending.h"
#include "BrokerCore/EpochKeys.h"
#include "BrokerCore/IdentityDesk.h"
#include "BrokerCore/IdentityReader.h"
#include "BrokerCore/Joining.h"
#include "Encoding/LockDesk.h"
#include "BrokerCore/LiftCarrier.h"
#include "BrokerCore/NewsCarrier.h"
#include "BrokerCore/OwnNews.h"
#include "BrokerCore/ObjectCreations.h"
#include "BrokerCore/OwnerDoor.h"
#include "BrokerCore/Introducing.h"
#include "BrokerCore/OutsideDesk.h"
#include "BrokerCore/OutsideMachines.h"
#include "BrokerCore/PairingDesk.h"
#include "BrokerCore/RuntimeQuestions.h"
#include "BrokerCore/SecurityKeyAsker.h"
#include "BrokerCore/SecurityKeyDesk.h"
#include "BrokerCore/ServingParts.h"
#include "BrokerCore/StoreQuestions.h"
#include "BrokerCore/TaskDecisions.h"
#include "BrokerCore/VersionCommits.h"
#include "BrokerCore/VersionJudging.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/LauncherRecords.h"
#include "Encoding/PeerAddress.h"
#include "Platform/Event.h"
#include "Platform/Port.h"
#include "Platform/Program.h"
#include "Session/SessionEvent.h"

#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

namespace Neuron::BrokerCore
{

// What the process ends with.
inline constexpr std::uint32_t EXIT_STOPPED = 0;     // it was asked to
inline constexpr std::uint32_t EXIT_NOT_STARTED = 1; // its start or its identity is not one it can serve with
inline constexpr std::uint32_t EXIT_LOST = 2;        // it no longer knows where its signing chain ends
inline constexpr std::uint32_t EXIT_RENEWED = 3;     // it has a new working key or has become a device, and starts again to serve as that
/// The device locks, and everything starts again locked (ADR-144): its person said so or left the seat, or it learned
/// that it is suspended or removed.
inline constexpr std::uint32_t EXIT_LOCKED = Encoding::STATUS_DEVICE_LOCKS;

/// How long a device that a person unlocked stays so while the runtime does not say that somebody is at it (ADR-144,
/// "Two layers"). It is kept here, by what holds the keys, so that a screen or a runtime that hangs keeps no device open.
inline constexpr std::uint64_t SEAT_IDLE_NANOSECONDS = 900 * NANOSECONDS_PER_SECOND;
/// The longest that the broker of such a device waits before it looks at that time again.
inline constexpr std::uint64_t SEAT_LOOK_NANOSECONDS = 5 * NANOSECONDS_PER_SECOND;

class Broker final : public Platform::Program
{
public:
  /// The port outlives the broker. A test may give it another way to machines that are not yours (BrokerCore/Outside.h),
  /// which then outlives it too. Without one it reaches those that were written down on this device.
  explicit Broker(Platform::Port& _port, Outside* _outside = nullptr) noexcept;
  ~Broker() override;

  [[nodiscard]] Platform::NextTurn Start() noexcept override;
  [[nodiscard]] Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override;

private:
  /// Everything that needs an identity, in the order it is made.
  struct Service
  {
    Service(Platform::Port& _port, Neighbor& _store, Neighbor& _runtime, Neighbor& _gate, std::unique_ptr<LocalIdentity>&& _identity,
            const std::optional<Encoding::PeerAddress>& _peerAddress, const Encoding::DeviceAddresses& _addresses,
            Outside* _outside) noexcept;

    void OnRequest(Session::RequestArrived&& _request) noexcept;

    std::unique_ptr<LocalIdentity> identity;
    Committer committer;
    CheckRunner checks;
    PeerSessions sessions;
    OutsideMachines outsideMachines;
    DeviceWatch watch;
    IdentityView view;
    ServingParts parts;
    EpochKeys epochs;
    AuditLog audit;
    RuntimeQuestions runtimeQuestions;
    VersionCommits versions;
    ObjectCreations newObjects;
    CallReceiving receiving;
    CallSending sending;
    StoreQuestions storeQuestions;
    VersionJudging versionJudging;
    OwnerDoor door;
    PairingDesk pairing;
    Backup backup;
    Restoring restoring;
    RecoveryKey recoveryKey;
    DeviceIntroduction introduction;
    LiftCarrier lifts;
    NewsCarrier news;
    OwnNews ownNews;
    TaskDecisions tasks;
    OutsideDesk outsideDesk;
  };

  /// What a device does while it is locked and has a standing key (ADR-144): it syncs with your other devices, as a
  /// peer of the locked kind, and judges what that brings by its log. It has no key that signs or opens anything.
  struct LockedService
  {
    LockedService(Platform::Port& _port, Neighbor& _store, Neighbor& _runtime, Neighbor& _gate, std::unique_ptr<LocalIdentity>&& _identity,
                  Encoding::StandingKeys&& _standing, const std::optional<Encoding::PeerAddress>& _peerAddress,
                  const Encoding::DeviceAddresses& _addresses) noexcept;

    void OnRequest(Session::RequestArrived&& _request) noexcept;

    std::unique_ptr<LocalIdentity> identity;
    Encoding::StandingKeys standing;
    Committer committer;
    CheckRunner checks;
    PeerSessions sessions;
    DeviceWatch watch;
    IdentityView view; // told to nobody: the runtime of a locked device is asked nothing
    ServingParts parts;
    StoreQuestions storeQuestions;
    IdentityDesk desk;        // of which a locked device serves one ask: an event that a root key signed is handed in
    LiftCarrier lifts;        // which only receives here: what a device tells is taken as if it were handed in at the desk
    bool hasSaidNews = false; // that it is suspended or removed, which it was told while locked
  };

  void TakeChannel(const Platform::ChannelHandedIn& _handed) noexcept;
  void OnIdentityRead(std::unique_ptr<LocalIdentity>&& _identity, std::string_view _reason) noexcept;
  void StartWithoutIdentity() noexcept;
  void BeginJoining(const Encoding::MachineKeys& _keys, KeyLock&& _lock) noexcept;
  void FailToStart(std::string_view _reason) noexcept;
  void OpenRootKeysDesk() noexcept;
  void RefuseWithoutIdentity(Neighbor& _neighbor, Ipc::CallArrived& _call) noexcept;
  void RefuseWithoutIdentity(Neighbor& _neighbor, Ipc::IncomingCallId _call) noexcept;
  void TakeLockedCall(Neighbor& _neighbor, Ipc::CallArrived&& _call) noexcept;
  /// Serves what the person asks at the desk where the device is unlocked (ADR-144), which is served in every state.
  /// False, and nothing was answered, where the request is for another desk.
  [[nodiscard]] bool ServeLockDesk(Ipc::IncomingCallId _call, std::span<const std::uint8_t> _ownerRequest,
                                   std::uint64_t _deadlineNanoseconds) noexcept;
  /// Tries a way in against the lock that is shut. True when it opened, and the reader then reads on.
  [[nodiscard]] bool OpenLock(const Encoding::AskUnlock& _asked) noexcept;
  /// What follows a lock that opened: what the device did while it was locked ends, and it counts as unlocked by a
  /// person from here on.
  void OnLockOpened() noexcept;
  /// Asks a security key for the secret of a lock of kind 2, one lock after another until one opens (ADR-144). The
  /// call is answered when that has ended, and the question is given up when the call's deadline passes first. False,
  /// and nothing was asked, where the lock has no such way in.
  [[nodiscard]] bool BeginSecurityKeyUnlock(Ipc::IncomingCallId _call, std::uint64_t _deadlineNanoseconds) noexcept;
  void AskSecurityKeyForNextLock() noexcept;
  void OnSecurityKeyForLock(SecurityKeyResult&& _result) noexcept;
  void EndSecurityKeyUnlock(bool _isOpen) noexcept;
  void BeginNextTryAfterThisLock() noexcept;
  /// A key event with its signatures, handed in at a locked device that reads its log. False when it is not that.
  [[nodiscard]] bool ServeLockedIdentityDesk(Ipc::IncomingCallId _call, std::span<const std::uint8_t> _ownerRequest) noexcept;
  void AnswerOwner(Ipc::IncomingCallId _call, const Encoding::OwnerAnswer& _answer) noexcept;
  [[nodiscard]] Encoding::LockStateShown LockState() const noexcept;
  /// What the runtime says of the seat (ADR-144). Only a device that a person unlocked has anything to lock with.
  void ServeSeat(Ipc::IncomingCallId _call, const Encoding::TellSeat& _tell) noexcept;
  [[nodiscard]] Platform::NextTurn EndTurn() noexcept;
  void TakeCalls() noexcept;
  void TakeLauncherCall(const Ipc::CallArrived& _call) noexcept;
  void TakeGateCall(const Ipc::CallArrived& _call) noexcept;
  void TakeRuntimeCall(Ipc::CallArrived&& _call) noexcept;
  void TakeStoreCall(Ipc::CallArrived&& _call, StoreQuestions& _questions) noexcept;
  void Maintain() noexcept;
  void KeepFloor() noexcept;
  void KeepAddresses() noexcept;
  [[nodiscard]] std::uint64_t NextWakeNanoseconds() noexcept;
  void Say(std::string_view _line) noexcept;

  Platform::Port& m_port;
  Outside* m_outside;
  std::optional<Encoding::PeerAddress> m_peerAddress;
  std::unique_ptr<Neighbor> m_launcher;
  std::unique_ptr<Neighbor> m_gate;
  std::unique_ptr<Neighbor> m_store;
  std::unique_ptr<Neighbor> m_runtime;
  std::unique_ptr<IdentityReader> m_reader;
  std::unique_ptr<Service> m_service;                  // there once the identity has been read
  std::unique_ptr<LockedService> m_lockedService;      // there while a device that kept a standing key is locked
  std::unique_ptr<LockedService> m_endedLockedService; // which answers of the store still find after the unlocking
  std::unique_ptr<Joining> m_joining;                  // in its place where the store holds no identity
  std::unique_ptr<SecurityKeyAsker> m_securityKeys;    // there from the start
  std::unique_ptr<SecurityKeyDesk> m_rootKeys;         // there with a service or a joining, never while locked
  // Locked (ADR-144): the machine's keys are under a lock that waits for a secret. The broker has no key. It signs
  // nothing, reads nothing a session brings, and answers the desk that unlocks it alone.
  bool m_isLocked = false;
  /// A person asked to unlock with a security key, and the key is being asked. Its locks of kind 2 are tried in the
  /// record's order from the one a try begins with, each with a question of its own, because each is asked with its
  /// own salt.
  struct SecurityKeyUnlock
  {
    Ipc::IncomingCallId call{};
    std::uint64_t deadlineNanoseconds = 0;   // of the call: nothing is asked for somebody who waits no longer
    std::vector<Encoding::DeviceLock> locks; // turned so that the one this try begins with is the first
    std::size_t first = 0;                   // which of the record's locks of kind 2 that is
    std::size_t next = 0;
  };
  std::optional<SecurityKeyUnlock> m_securityKeyUnlock;
  std::size_t m_firstSecurityKeyLock = 0;                    // the next try begins with it: the one after the lock a key last refused
  bool m_wasUnlocked = false;                                // a person opened the lock since this start: such a device gets a standing key
  std::uint64_t m_nextStandingKeyNanoseconds = 0;            // when it makes the next one
  std::uint64_t m_lockAtNanoseconds = 0;                     // when it locks, unless it is told before that somebody is at it
  std::deque<std::pair<Neighbor*, Ipc::CallArrived>> m_held; // calls that came before any of the three
  std::uint64_t m_nextMaintenanceNanoseconds = 0;
  std::optional<std::uint64_t> m_nextExpiryNanoseconds; // on the wall clock
  std::uint64_t m_expiryOfView = 0;                     // the view it was looked up for
  std::uint64_t m_nextFloorNanoseconds = 0;
  std::uint64_t m_nextAddressesNanoseconds = 0;
  bool m_isKeepingAddresses = false;
  std::optional<std::uint32_t> m_exitStatus;
};

} // namespace Neuron::BrokerCore
