// Views/ShownWorkspace.h
//
// What there is to show of the workspace, gathered from the store and the broker and in no form of theirs (ADR-107).
// The views draw this and nothing else, so what is on the screen can be tested without either.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/Approval.h"
#include "Encoding/BackupDesk.h"
#include "Encoding/DeviceLock.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/PairingRequest.h"
#include "Encoding/PeerAddress.h"
#include "Encoding/RuntimePlacementCalls.h"
#include "Views/ShownKeyStep.h"
#include "Views/ShownPackage.h"
#include "WorkspaceCore/Machines.h"
#include "WorkspaceCore/WrittenDown.h"

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Neuron::Views
{

/// How something stands that is not as it should be, or not yet (Design/Failure.md, "Showing it to you"). Each is shown
/// on the thing it is about, and there is no list of them anywhere else.
enum class StateKind : std::uint8_t
{
  NotYetSynced = 1,    // `count` changes that some other device of yours lacks
  NotConfirmed,        // it waits for the device that decides it, which is `device`
  WaitingForApproval,  // it waits for you
  NotAvailableOffline, // it is not on this device
  ReadyOffline,
  NotReadyOffline, // `count` pieces are not here
  HeldForReview,   // `count` changes from a device that is suspended or removed
  Suspended,
  Removed,
  Forked, // two links of its chain with one number
  WrongClock,
  Pending,       // `count` intents to complete, which `device` hosts
  NeedsChecking, // `count` intents whose outcome is unknown and that are not sent again by themselves
  Contested,     // your two root keys contradict each other
  BackupAge,     // the last one was made at `timeNanoseconds`; zero for never
  BackupFailed,  // the last try ended early, whatever there is from before
  RestoreVerified,
  RestoreStale,
  RestoreIncomplete,
  RestoreUnknown, // whether it was the latest can't be told
  Unreadable,     // it is here, and this device can't open it
  Last = Unreadable
};

struct ShownState
{
  StateKind kind = StateKind::NotYetSynced;
  std::uint64_t count = 0;
  Crypto::Hash256 device{};
  std::uint64_t timeNanoseconds = 0;

  bool operator==(const ShownState&) const = default;
};

/// A device that may run an active object, by a decision that is in force.
struct ShownHosting
{
  Crypto::Hash256 host{};
  std::uint64_t expiresAtNanoseconds = 0;
  bool isByApproval = false;

  bool operator==(const ShownHosting&) const = default;
};

/// Why the last call from this device to an object went where it did, or nowhere (ADR-094).
struct ShownPlacement
{
  Encoding::HostsRanked ranked;
  bool isDescriptionWhole = true; // else the description of your machines is there, and was not counted
  bool areNeedsKnown = true;      // what its app needs of a machine

  bool operator==(const ShownPlacement&) const = default;
};

struct ShownObject
{
  Crypto::Hash256 object{};
  std::uint32_t objectType = 0;           // zero where the object is not on this device
  bool isActive = false;                  // it answers calls
  bool hasOnePlace = false;               // one device decides it, and it runs there alone
  std::optional<Crypto::Hash256> ownedBy; // another task, where this one only refers to it
  std::vector<ShownHosting> hostings;
  std::vector<Crypto::Hash256> preferred; // the machine you chose for it, or several where devices chose apart
  std::optional<ShownPlacement> placement;
  std::vector<ShownState> states;

  bool operator==(const ShownObject&) const = default;
};

struct ShownTask
{
  Crypto::Hash256 task{};
  std::vector<std::string> goals; // several where devices wrote them apart
  bool isFinished = false;
  bool isSensitive = true;
  bool isDecidedHere = false;
  Crypto::Hash256 decidedBy{};
  std::vector<ShownObject> objects;
  std::vector<Crypto::Hash256> apps;
  std::vector<ShownView> views; // of those that have one
  std::vector<ShownState> states;

  bool operator==(const ShownTask&) const = default;
};

/// What a name leads to. Two devices that gave it apart leave it with several, and nothing picks one.
struct ShownName
{
  std::string name;
  std::vector<Crypto::Hash256> targets;

  bool operator==(const ShownName&) const = default;
};

/// What your devices say of one of your machines (ADR-095). None of it lets a machine run anything.
struct ShownDescription
{
  WorkspaceCore::WrittenOfMachine written;          // by a person
  std::optional<std::uint64_t> latencyMicroseconds; // measured from this device, there and back

  bool operator==(const ShownDescription&) const = default;
};

struct ShownDevice
{
  Crypto::Hash256 device{};
  Encoding::DeviceRole role = Encoding::DeviceRole::Home;
  bool isInteractive = false;
  bool isThisDevice = false;
  bool isRemoved = false;
  bool isSuspended = false;
  ShownDescription description;
  std::vector<ShownState> states;

  bool operator==(const ShownDevice&) const = default;
};

/// A storage node that this device's backup goes to. It is none of your devices, and only this device was told of it.
struct ShownNode
{
  Crypto::Hash256 node{};
  Encoding::NodeRole role = Encoding::NodeRole::Backup;
  Encoding::PeerAddress address;

  bool operator==(const ShownNode&) const = default;
};

/// The backup that this device makes for itself (ADR-083).
struct ShownBackup
{
  Crypto::Hash256 identity{}; // the name of yours, which its number is made from (ADR-131)
  std::vector<ShownNode> nodes;
  Encoding::BackupStanding standing = Encoding::BackupStanding::NoNode;
  Encoding::BackupTrouble trouble = Encoding::BackupTrouble::None;
  std::uint64_t doneAtNanoseconds = 0; // zero for never

  bool operator==(const ShownBackup&) const = default;
};

/// A storage node that is being added here by a code (ADR-131).
struct ShownIntroduction
{
  Encoding::AskIntroduceNode asked;
  Encoding::NodeAsked standing{.stage = Encoding::NodeAskStage::Asking};
  bool isWaiting = false; // the second number was right, and a backup that runs has to end first
  /// On the list when it began: one of them there now is no sign that it was added. None where the list was not known.
  std::optional<std::vector<Crypto::Hash256>> nodesBefore;

  bool operator==(const ShownIntroduction&) const = default;
};

/// A machine that this one stores for.
struct ShownServed
{
  Crypto::Hash256 machine{};  // the name of its keys
  Crypto::Hash256 identity{}; // whose backup it is, by that machine's word
  Encoding::MachineRight right = Encoding::MachineRight::Store;
  std::uint64_t roomBytes = 0;
  std::optional<std::uint64_t> usedBytes; // zero where it never stored anything, nothing where that is not known

  bool operator==(const ShownServed&) const = default;
};

enum class ServingStep : std::uint8_t
{
  Number,  // the number is shown, and the code is to be typed
  Waiting, // the code was typed before the device had sent what it is of
  Asked,   // the code matched, and what asked is shown
  Listed,  // it has its room, and the second number is shown
  Ended,
  Removed // refused: a removed device
};

/// A device that is being introduced to this machine (ADR-131).
struct ShownServing
{
  ServingStep step = ServingStep::Number;
  std::uint32_t number = 0; // eight digits
  std::optional<Encoding::IntroducedDevice> asked;
  std::uint32_t confirmation = 0; // six digits

  bool operator==(const ShownServing&) const = default;
};

enum class PairingStep : std::uint8_t
{
  Number,    // the number is shown, and the code is to be typed
  Waiting,   // the code was typed before the new machine had sent its keys
  Matches,   // the second number is shown, and a root key has not signed yet
  Added,     // it has
  Suspended, // the keys are those of a device that you suspended, and nothing is to be signed
  Removed,   // or of one that you removed
  Ended
};

/// A machine that is being added to your devices by a code (ADR-076).
struct ShownPairing
{
  PairingStep step = PairingStep::Number;
  std::uint32_t number = 0; // eight digits
  std::optional<Encoding::AdmittedKeys> admitted;

  bool operator==(const ShownPairing&) const = default;
};

/// A machine that is becoming a device of an identity whose devices are all lost (ADR-083).
struct ShownComingBack
{
  Encoding::RecoveryStage stage = Encoding::RecoveryStage::None;
  Encoding::BackupTrouble trouble = Encoding::BackupTrouble::None;
  std::optional<Encoding::NodeRole> troubleAt; // the node that was looked for when it failed
  bool hasCheckpoint = false;                  // a node was named that knows which backup was the latest

  bool operator==(const ShownComingBack&) const = default;
};

/// A machine that is no device of anyone's (ADR-125).
struct ShownMachine
{
  std::vector<ShownServed> served;
  std::optional<ShownServing> serving;
  std::optional<Encoding::JoinState> joining; // since a person asked for it here
  std::optional<ShownComingBack> comingBack;  // the same
  std::optional<Crypto::Hash256> node;        // the name of its own keys, where it stores for others

  bool operator==(const ShownMachine&) const = default;
};

/// A device whose keys are under a lock that is shut (ADR-144). The broker has no key then, and nothing else is shown.
struct ShownLock
{
  std::vector<Encoding::DeviceLockKind> waysIn; // none until the broker said which there are
  bool isAsked = false;                         // a way in is being tried
  bool isSecurityKeyAsked = false;              // and it is a root security key's: Windows shows its own window

  bool operator==(const ShownLock&) const = default;
};

// The switch to new root keys (ADR-078), and what it brings back (ADR-148).

enum class SwitchStage : std::uint8_t
{
  Choosing = 1, // which root keys and events were not yours, and which keys stay
  Prepared,     // the broker said what the switch would do
  Taken         // it counts here
};

/// A root key that this device has heard of.
struct ShownSwitchKey
{
  Crypto::Hash256 rootKey{};
  bool counts = false;           // a root key as the log stands
  Crypto::Hash256 namedBy{};     // the replacement that brought it in, or all zeros
  Crypto::Hash256 broughtInBy{}; // and the root key that signed that
  bool isHere = false;           // it can be asked to sign here
  bool isNew = false;            // made for this switch, and nothing knows it yet
  bool isNotYours = false;       // the person said so
  bool isOfNotYours = false;     // nothing that was yours brought it in, so it is none of yours either
  bool stays = false;            // one of the root keys after the switch

  bool operator==(const ShownSwitchKey&) const = default;
};

/// An event that a root key signed and that the switch can leave unnamed. The kind is as in Encoding::KnownEvent.
struct ShownSwitchEvent
{
  Crypto::Hash256 event{};
  std::uint8_t kind = 0;
  Crypto::Hash256 signer{};
  Crypto::Hash256 subject{};
  Crypto::Hash256 added{}; // the root key that a replacement brings in
  bool counts = false;
  bool isKept = false;
  bool isNotYours = false;   // the person said so
  bool isOfNotYours = false; // a key signed it that nothing of yours brought in
  /// A key the person named signed it, and they have not said whose it was. The switch waits for that: the key was
  /// theirs before it was stolen, and a forged event that is taken for theirs stays.
  bool isToBeSaid = false;
  bool isSaid = false; // the person said whose it was, either way

  bool operator==(const ShownSwitchEvent&) const = default;
};

struct ShownSwitch
{
  SwitchStage stage = SwitchStage::Choosing;
  bool isAsking = false; // the broker has not answered yet
  bool isContested = false;
  std::uint32_t keysLeftOut = 0;                      // root keys that the broker has heard of and had no room to tell of
  std::vector<ShownSwitchKey> keys{};                 // in ascending order of their names, and the new ones behind them
  std::vector<ShownSwitchEvent> events{};             // in ascending order of their names
  std::vector<Crypto::Hash256> broughtBack{};         // devices that are to come back although something held them
  std::optional<Encoding::SwitchPrepared> prepared{}; // from Prepared on

  bool operator==(const ShownSwitch&) const = default;
};

/// An object that a node may run by an approval.
struct StoppingRun
{
  Crypto::Hash256 task{};
  Crypto::Hash256 object{};
  Crypto::Hash256 host{};
  bool isHosted = false;                  // else it was approved, and the node was not told to
  std::uint64_t expiresAtNanoseconds = 0; // when the last approval of it ends, as far as the answer names one

  auto operator<=>(const StoppingRun&) const = default;
};
struct StoppingAmount
{
  Crypto::Hash256 task{};
  Encoding::AllowSpending spending;

  bool operator==(const StoppingAmount&) const = default;
};
/// What rests on a root key and stops with it, by what a person knows it as (Views/WhatStops.h).
struct WhatStops
{
  std::vector<Crypto::Hash256> tasks; // that become sensitive again
  std::vector<StoppingRun> runs;
  std::vector<StoppingAmount> amounts;
  std::size_t unlistedCount = 0; // there was no room for them, or their task is not on this device yet

  [[nodiscard]] bool IsNothing() const noexcept;

  bool operator==(const WhatStops&) const = default;
};

/// What rests on one of your root keys, for the page that replaces it.
struct ShownResting
{
  Crypto::Hash256 rootKey{};
  WhatStops stops;

  bool operator==(const ShownResting&) const = default;
};

struct ShownWorkspace
{
  bool isLoaded = false; // all that this device has of it was read once
  std::vector<ShownTask> tasks;
  std::vector<ShownName> names; // in the order of their bytes
  std::vector<ShownDevice> devices;
  std::vector<Encoding::RankingWeights> weights; // yours: none, or several where devices set them apart
  std::vector<Crypto::Hash256> rootKeys;
  std::optional<Crypto::Hash256> newRootKey; // made here, and none of yours yet
  std::optional<ShownKeyStep> keyStep;       // while something waits for a security key
  bool isNewKeyUnsure = false;               // it wasn't made, since it could be on the security key of another one
  std::optional<ShownResting> resting;       // on the key that was looked at last
  std::optional<ShownSwitch> rootKeySwitch;  // while a person is at it here
  WhatStops waiting;                         // for another approval, because its root key counts no more
  std::vector<ShownState> identityStates;
  std::vector<ShownState> states;                      // of the workspace itself
  std::optional<ShownBackup> backup;                   // nothing until it was asked, and where this device keeps none
  std::vector<WorkspaceCore::WrittenDown> writtenDown; // the identity and the storage nodes that you typed back once
  std::optional<ShownIntroduction> introduction;
  std::optional<Encoding::RecoveryState> restore;        // where this device came back from a backup (ADR-083)
  std::optional<Encoding::RecoveryKeyState> recoveryKey; // at a home device (ADR-136)
  std::optional<ShownPairing> pairing;
  std::optional<ShownMachine> machine; // then there is nothing else
  std::optional<ShownLock> lock;       // and the same then
  bool canBeLocked = false;            // a person unlocked this device, so that it can be locked again (ADR-144)
  bool hasLockOfATest = false;         // which protects nothing
  ShownPackage package;                // an app that somebody brings in here (ADR-142)
  std::string packageTrouble;          // why publishing it did not work the last time, in words
  std::vector<ShownApp> apps;          // those whose versions could be read here
  std::vector<KnownInterface> interfaces;

  bool operator==(const ShownWorkspace&) const = default;
};

/// Whether you typed back everything that you need to come back from this device's backup.
[[nodiscard]] bool IsWrittenDown(const ShownWorkspace& _workspace) noexcept;
/// While a decision is renewed there are two in force for the same host. A person sees one, which is the later one.
void AddHosting(ShownObject& _outObject, const ShownHosting& _hosting) noexcept;
/// The first way in that is opened with what a person types here, if this build can try one. The chip and the security
/// keys are asked by a process of their own (ADR-146), which P36 brings.
[[nodiscard]] std::optional<Encoding::DeviceLockKind> FirstTypedWay(const ShownLock& _lock) noexcept;
[[nodiscard]] const ShownTask* FindTask(const ShownWorkspace& _workspace, const Crypto::Hash256& _task) noexcept;
/// How many of the root keys that count have no lock of the recovery key that this device knows of.
[[nodiscard]] std::size_t RootKeysWithoutLock(const ShownWorkspace& _workspace) noexcept;
/// The same of locks that this device made or opened itself: what another one brought may open nothing.
[[nodiscard]] std::size_t RootKeysWithoutSureLock(const ShownWorkspace& _workspace) noexcept;
/// What to say before that root key is replaced, where no other one is known to open the recovery key. Else empty.
[[nodiscard]] std::string_view LastLockWords(const ShownWorkspace& _workspace, const Crypto::Hash256& _replaced) noexcept;
[[nodiscard]] const ShownDevice* FindDevice(const ShownWorkspace& _workspace, const Crypto::Hash256& _device) noexcept;

[[nodiscard]] const ShownApp* FindApp(const ShownWorkspace& _workspace, const Crypto::Hash256& _app) noexcept;
/// Whether an app may be brought in or published at this device: one that keeps all your work and that you sit at.
/// The view of an app in a task, where it has one there.
[[nodiscard]] const ShownView* FindView(const ShownTask& _task, const Crypto::Hash256& _app) noexcept;
/// Whether there is everything that it asks for.
[[nodiscard]] bool CanBeOpened(const ShownView& _view) noexcept;
[[nodiscard]] bool MayPublishHere(const ShownWorkspace& _workspace) noexcept;

// ── In words ──

/// What an app gets with an import that leads out of it. Nothing where it is of an interface of NeuronCore's that this
/// build has no words for.
[[nodiscard]] std::optional<std::string> ImportWords(const PackageImport& _import, const ShownWorkspace& _workspace) noexcept;
/// Why there is no package here, and nothing where there is no reason to say.
[[nodiscard]] std::string_view PackageEndWords(PackageEnd _end) noexcept;

/// The pattern, with the parts where it has {}, in order. What is in a part is only text.
[[nodiscard]] std::string Filled(std::string_view _pattern, std::initializer_list<std::string_view> _parts) noexcept;

/// Eight hexadecimal digits in two groups: enough to tell your own things apart, and too few to go by when someone else
/// made one of them.
[[nodiscard]] std::string ShortWords(const Crypto::Hash256& _name) noexcept;
/// Thirty-two digits in groups of four, for what is about to be signed.
[[nodiscard]] std::string LongWords(const Crypto::Hash256& _name) noexcept;

/// The names that lead to it, each in quotes, or nothing.
[[nodiscard]] std::string NamesOf(const ShownWorkspace& _workspace, const Crypto::Hash256& _target) noexcept;
/// What counts of what is known of a machine, on one line. Empty for nothing.
[[nodiscard]] std::string DescriptionWords(const ShownDescription& _description) noexcept;
/// Its name, or what kind of thing it is with its short words.
[[nodiscard]] std::string DeviceWords(const ShownWorkspace& _workspace, const Crypto::Hash256& _device) noexcept;
[[nodiscard]] std::string ObjectWords(const ShownWorkspace& _workspace, const ShownObject& _object) noexcept;
[[nodiscard]] std::string TaskWords(const ShownTask& _task) noexcept;
[[nodiscard]] std::string KindWords(const ShownObject& _object) noexcept;

/// A storage node by its number: it has no name of yours.
[[nodiscard]] std::string NodeWords(const Crypto::Hash256& _node) noexcept;
/// How room is counted on the screen: in gigabytes as on a disk's box.
inline constexpr std::uint64_t ROOM_UNIT_BYTES = 1'000'000'000;
[[nodiscard]] std::string RoomWords(std::uint64_t _bytes) noexcept;
/// Another machine by the number of its keys: there is no name of yours for it.
[[nodiscard]] std::string MachineWords(const Crypto::Hash256& _machine) noexcept;
/// As it is typed: "10.0.0.4:4400" or "[2001:db8:0:0:0:0:0:4]:4400".
[[nodiscard]] std::string AddressWords(const Encoding::PeerAddress& _address) noexcept;
/// Why a backup ended early, and what a person can do about it.
[[nodiscard]] std::string_view TroubleWords(Encoding::BackupTrouble _trouble) noexcept;

/// "not yet synced", with what a person needs beside it.
[[nodiscard]] std::string StateWords(const ShownWorkspace& _workspace, const ShownState& _state) noexcept;

/// The day and the minute in UTC, since no time zone is known here.
/// What was found of the backup a device came back from. Nothing while it is still being read.
[[nodiscard]] std::optional<StateKind> RestoreStateOf(Encoding::BackupVerdict _verdict) noexcept;

/// That the content of so many old versions was not in the backup this device came back from (ADR-130); not for none.
[[nodiscard]] std::string WithoutContentWords(std::uint32_t _count) noexcept;
[[nodiscard]] std::string TimeWords(std::uint64_t _nanoseconds) noexcept;

} // namespace Neuron::Views
