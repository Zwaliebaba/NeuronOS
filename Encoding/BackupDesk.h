// Encoding/BackupDesk.h
//
// What the person asks about storage nodes and the backup, and what the broker answers (ADR-082). It is the body of an
// owner's request for the backup desk (Encoding/OwnerRequest.h), and like every such request it gives no authority by
// itself: it says what this machine does, and nothing in it is signed.
//
// The first three are for a storage node, whose broker has no identity: whoever runs the node says which machines it
// serves. The others are for a home device: which nodes its backup goes to, and how that backup stands. Each kind of
// machine refuses what is the other's.
//
// The last four introduce a node and a device to each other by an address and short numbers (ADR-131): two are for
// the node, which takes the approving side, and two for the device.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/BackupBook.h"
#include "Encoding/RecoveryNumbers.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/Keys.h"
#include "Encoding/PeerAddress.h"
#include "Encoding/RecoveryKeyLocks.h"
#include "Encoding/RecoveryNote.h"
#include "Encoding/ServedMachines.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t BACKUP_REQUEST_VERSION = 1;
inline constexpr std::uint16_t BACKUP_RESULT_VERSION = 1;
inline constexpr std::size_t BACKUP_REQUEST_BYTES_MAX = std::size_t{512} * 1024;
inline constexpr std::size_t BACKUP_RESULT_BYTES_MAX = std::size_t{512} * 1024;
/// The numbers of an introduction (ADR-131): eight digits that the node shows first, and six for the code and for the
/// second number. They are as long as a pairing's (Encoding/PeerMessages.h).
inline constexpr std::uint32_t INTRODUCTION_NUMBER_END = 100'000'000;
inline constexpr std::uint32_t INTRODUCTION_CODE_END = 1'000'000;

/// At a storage node: serve this machine, as the entry says. An entry with the same keys is replaced.
struct AskServeMachine
{
  ServedMachine machine;

  bool operator==(const AskServeMachine&) const = default;
};

/// At a storage node: serve the machine with these keys no more. What it stored stays.
struct AskStopServing
{
  Crypto::Hash256 machine{}; // the name of its keys

  bool operator==(const AskStopServing&) const = default;
};

/// At a storage node: which machines it serves, and its own keys, which a device is told to name it.
struct AskServed
{
  bool operator==(const AskServed&) const = default;
};

// ── At a home device: the nodes its backup goes to ──

/// Names a node, or says something else of one that is named. A node of the same role is replaced.
struct AskNameNode
{
  NamedNode node;

  bool operator==(const AskNameNode&) const = default;
};

struct AskForgetNode
{
  Crypto::Hash256 node{}; // the name of its keys

  bool operator==(const AskForgetNode&) const = default;
};

/// How the backup stands, for the screen to show.
struct AskBackupState
{
  bool operator==(const AskBackupState&) const = default;
};

/// Backs up now and does not wait for the hour.
struct AskBackUpNow
{
  bool operator==(const AskBackUpNow&) const = default;
};

// ── Coming back from total loss (ADR-083) ──

/// A storage node as the person wrote it down: where it is, and the number of its keys (ADR-131).
struct SoughtNode
{
  PeerAddress address;
  NodeNumber number;

  bool operator==(const SoughtNode&) const = default;
};

/// At a machine without an identity: begin to come back as a device of the identity of this number, from the nodes at
/// these addresses (ADR-131). The machine looks for each node, takes only one whose keys give the number, shows it that
/// it knows the identity number and is told the name of the identity, which it holds against that number itself. Then
/// it writes a permission for each node, which a root key has to sign before the node shows anything of a backup.
/// Which root key is not asked: the signatures that come back say it.
///
/// The answer comes at once and has no permission while the nodes are looked for. The same request again says how it
/// stands: it has the permissions once every node was found. Where it failed, AskRecoveryState says why, and the same
/// request begins again.
struct AskBeginRecovery
{
  IdentityNumber identity;
  SoughtNode backup;
  std::optional<SoughtNode> checkpoint;

  bool operator==(const AskBeginRecovery&) const = default;
};

/// The permissions with the root key's signatures, in the order they were handed out. Now the nodes are read.
struct AskReadBackup
{
  std::vector<NodeShowPermit> permits;

  bool operator==(const AskReadBackup&) const = default;
};

/// How the recovery stands. At a machine without an identity, and at the device it becomes.
struct AskRecoveryState
{
  bool operator==(const AskRecoveryState&) const = default;
};

/// The event that adds this machine as a home device, with the root key's signature. The machine becomes that device.
struct AskRecover
{
  SignedRecord addDevice;

  bool operator==(const AskRecover&) const = default;
};

/// At a device that came back and only reads: go on from the backup as it is. The person decides this, nothing else.
struct AskContinueFromBackup
{
  bool operator==(const AskContinueFromBackup&) const = default;
};

// ── The recovery key (ADR-136) ──

/// Which locks this device holds of the recovery key's private half, and whether it is open here now.
struct AskRecoveryKeyState
{
  bool operator==(const AskRecoveryKeyState&) const = default;
};

/// Opens the private half with the secret of one root key. It stays in this broker's memory, for at most an hour and
/// never over a restart, and what was encrypted for devices that are gone opens through it.
struct AskUnlockRecoveryKey
{
  Crypto::Hash256 rootKey{}; // NameOf the root key
  LockSecretKind kind = LockSecretKind::SecurityKeyAfterPin;
  std::vector<std::uint8_t> secret; // LOCK_SECRET_BYTES: what that root security key gave for the lock's salt

  bool operator==(const AskUnlockRecoveryKey&) const = default;
};

/// While it is open: locks it for one more root key, as when a root key was replaced. The locks of keys that are no
/// root keys any more are left out from then on.
struct AskLockRecoveryKey
{
  Crypto::Hash256 rootKey{}; // NameOf a root key that stands
  LockSecretKind kind = LockSecretKind::SecurityKeyAfterPin;
  Crypto::Hash256 salt{};           // what the security key was given; from the platform's generator, for this lock alone
  std::vector<std::uint8_t> secret; // LOCK_SECRET_BYTES: what it gave for that salt

  bool operator==(const AskLockRecoveryKey&) const = default;
};

/// Wipes the open private half from this broker's memory now.
struct AskForgetRecoveryKey
{
  bool operator==(const AskForgetRecoveryKey&) const = default;
};

/// The first three are for a storage node's own desk, the next four for a home device's, the next five for a recovery,
/// the rest for the recovery key. A request's kind is its place in this list, counted from 1.
// ── A node and a device are introduced by a code (ADR-131) ──

/// At a storage node, or a machine that is to become one: lets one device introduce itself, for five minutes. The answer
/// is a number of eight digits for the person to type at the device. An introduction that was open ends.
struct AskOpenIntroduction
{
  bool operator==(const AskOpenIntroduction&) const = default;
};

/// At the node: the code the device shows. Without room it is compared, and where it matches the answer says what asked.
/// With room, and only after a code matched in a request before, the device is put on the node's list with that much
/// room: so what asked was shown before anybody said how much it gets.
struct AskTypeIntroductionCode
{
  std::uint32_t code = 0; // six digits
  std::optional<std::uint64_t> roomBytes;

  bool operator==(const AskTypeIntroductionCode&) const = default;
};

/// At a home device: asks the machine at that address to store for this device, with the number its screen shows. The
/// same again asks how it stands, and gives the code once the node has answered. Anything else begins anew.
struct AskIntroduceNode
{
  PeerAddress address;
  std::uint32_t number = 0; // eight digits
  NodeRole use = NodeRole::Backup;

  bool operator==(const AskIntroduceNode&) const = default;
};

/// At the device: the second number, which the node shows once the device is on its list. Only the right one puts the
/// node in the device's book.
///
/// A right number stays right. When the book can't be written then, because a backup runs, the answer is busy, and the
/// device writes the book by itself when it can. To learn that it did, ask this again with the same number: it answers
/// added, once. Don't ask with AskIntroduceNode after the number was typed: the same values there begin a new asking,
/// and what waited to be told is gone.
struct AskConfirmNode
{
  std::uint32_t confirmation = 0; // six digits

  bool operator==(const AskConfirmNode&) const = default;
};

/// Ends a recovery the person does not go on with, at a machine without an identity: whatever was found, read or
/// waited for is forgotten, and the machine is free to begin again, to join or to serve. Answered with RecoveryState.
/// Once the machine is keeping what makes it a device, nothing stops it and the answer is busy.
struct AskStopRecovery
{
  bool operator==(const AskStopRecovery&) const = default;
};

using BackupRequest = std::variant<AskServeMachine, AskStopServing, AskServed, AskNameNode, AskForgetNode, AskBackupState, AskBackUpNow,
                                   AskBeginRecovery, AskReadBackup, AskRecoveryState, AskRecover, AskContinueFromBackup,
                                   AskRecoveryKeyState, AskUnlockRecoveryKey, AskLockRecoveryKey, AskForgetRecoveryKey, AskOpenIntroduction,
                                   AskTypeIntroductionCode, AskIntroduceNode, AskConfirmNode, AskStopRecovery>;

struct ServingChanged
{
  bool operator==(const ServingChanged&) const = default;
};

struct ServedListed
{
  KeyGroup nodeKeys;
  ServedMachines served;
  /// How many bytes of its room each machine has used, in the order of `served.machines`. A machine that never stored
  /// anything has none: it may be one whose introduction was not finished, and can be taken off the list (ADR-131).
  /// Empty beside a list that is not: the node's store could not say just now, and nothing is known of any machine.
  std::vector<std::uint64_t> usedBytes;

  bool operator==(const ServedListed&) const = default;
};

/// A result's kind is its place in this list, counted from 1.
struct NodesChanged
{
  bool operator==(const NodesChanged&) const = default;
};

enum class BackupStanding : std::uint8_t
{
  NoNode = 1, // no node is named for the backup: nothing leaves this device
  Never,      // a node is named, and no backup was whole on it yet
  Done,       // the last backup is whole on the nodes
  Running,    // one is on its way
  Failed      // the last try ended early; it is tried again
};

/// Why the last try ended early.
enum class BackupTrouble : std::uint8_t
{
  None = 1,
  Unreachable, // a node did not answer
  Refused,     // a node does not serve this device: whoever runs it has to put the device on its list
  Full,        // the node has no room: backup is full
  Damaged,     // what the node gave back is not what it was sent
  TooLarge,    // there are more objects than one manifest holds
  StoreFailed, // this device's own store did not answer
  Changing,    // the device wrote while the backup was made: the next one is tried soon
  /// At a recovery: whoever answered at an address is not the node of the number that was typed, or what it named is
  /// not the identity of the number that was typed. Nothing of the person's was sent to it.
  NotYourNode
};

/// What a screen shows of the backup. The age is from `doneAtNanoseconds` to now. A backup holds every object, name and
/// approval; it does not hold intents this device has served, what is running, or drafts.
struct BackupState
{
  /// The name of the identity this device is of. A screen shows its number beside the nodes' (ADR-131).
  Crypto::Hash256 identity{};
  std::vector<NamedNode> nodes;
  BackupStanding standing = BackupStanding::NoNode;
  BackupTrouble trouble = BackupTrouble::None;
  std::uint64_t doneGeneration = 0;
  std::uint64_t doneAtNanoseconds = 0; // 0 for never
  /// How many root keys, as the log stands, have a lock of the recovery key that this device holds and sends with its
  /// backups (ADR-136). With 0, a backup brings everything back and nothing that was encrypted for lost devices opens.
  /// Whether a lock opens is not known here: one that came back from a node and is somebody's forgery counts too.
  std::uint32_t lockedRootKeyCount = 0;

  bool operator==(const BackupState&) const = default;
};

struct BackupBegun
{
  bool operator==(const BackupBegun&) const = default;
};

inline constexpr std::size_t RECOVERY_PERMITS_MAX = 2;
inline constexpr std::size_t RECOVERY_DEVICES_MAX = 64;

/// The permissions to sign: BackupPermit records. The root key signs NameOfBackupPermit of each. None while the nodes
/// are still looked for, or when that failed.
struct RecoveryBegun
{
  std::vector<std::vector<std::uint8_t>> permits;
  /// With the permissions: the public halves of the identity's root keys as the nodes named them, each once, at most
  /// RECOVERY_ROOT_KEYS_MAX for each node. Nothing rests on them. A security key does not say which key it signed with, so whoever
  /// holds its signature tries it against each of these to name the key in the signature's record (ADR-146).
  std::vector<KeyGroup> rootKeys;

  bool operator==(const RecoveryBegun&) const = default;
};

enum class RecoveryStage : std::uint8_t
{
  None = 1,          // no recovery was begun here
  AwaitingPermits,   // the root key has yet to sign the permissions
  Reading,           // the nodes are being read
  AwaitingSignature, // the root key has yet to sign the event that adds this machine
  Adopting,          // the machine is becoming a device, and starts again
  Restoring,         // the device is taking what the backup holds
  Done,              // everything the backup holds is here
  Failed,            // it ended early: `trouble` says why, and it can be begun again
  FindingNodes       // the nodes are looked for by their addresses and numbers (ADR-131); the permissions come after
};

/// A device whose backup was found.
struct RecoveredDevice
{
  Crypto::Hash256 device{};
  std::uint64_t generation = 0;         // of the manifest that is used
  std::uint64_t takenAtNanoseconds = 0; // when that backup was made, by that device's time
  bool isProven = false;                // the manifest is a signed link of the device's chain, at or below any cut
  /// How many records of the recovery key's locks that manifest names (ADR-137). None: this device backed up no lock,
  /// and if no other did, what was encrypted for the lost devices alone does not open again.
  std::uint32_t lockRecordCount = 0;

  bool operator==(const RecoveredDevice&) const = default;
};

struct RecoveryState
{
  RecoveryStage stage = RecoveryStage::None;
  BackupTrouble trouble = BackupTrouble::None;
  BackupVerdict verdict = BackupVerdict::NotYet;
  bool isReadOnly = false;
  std::vector<std::uint8_t> addDevice;  // while AwaitingSignature: the KeyEvent to sign; else empty
  std::vector<RecoveredDevice> devices; // in ascending order
  /// The devices of the identity other than this one that are not removed. They are lost, and the root key removes
  /// each at the identity desk with this device as its heir, once the stage is Done.
  std::vector<Crypto::Hash256> toRemove;
  /// Of those, the devices that another device suspended and no root key removed, in ascending order. What such a device
  /// backed up above the suspension is not read, and the backup is not called verified while one of them has more there:
  /// a suspension is any device's word, and the person lifts it or goes on without.
  std::vector<Crypto::Hash256> suspended;
  /// How many records of the recovery key's locks came with backups that are proven, once there is a verdict
  /// (ADR-137). None: no lost device backed up a lock, or none of those backups is proven, and the recovery key does
  /// not open here.
  std::uint32_t lockRecordCount = 0;
  /// More such records came than this device keeps: the lock that opens may be among those left out. It takes more
  /// lost devices with locks than a household has.
  bool areLocksCut = false;
  /// Once there is a verdict: of how many old versions the content was not in the backup, at most
  /// RESTORED_WITHOUT_CONTENT_MAX. A later version of each came back whole, so these are not missing, and the lost
  /// device may have let them go by itself (ADR-130). But whoever runs the node can take such content away as well, and
  /// nobody can tell the one from the other: so the person is told, also where the backup is verified.
  std::uint32_t withoutContentCount = 0;
  /// Where the nodes were looked for and that failed: which of the two it was. A page that offers to leave the
  /// checkpoint out says at that moment what that means: nobody then notices when the backup is an old one, and whoever
  /// stands between this machine and the checkpoint can bring that about (ADR-131).
  std::optional<NodeRole> troubleAt;

  bool operator==(const RecoveryState&) const = default;
};

/// A lock as the screen needs it to ask the right security key for the right secret. The sealed bytes stay here.
struct ShownLock
{
  Crypto::Hash256 rootKey{};
  LockSecretKind kind = LockSecretKind::SecurityKeyAfterPin;
  Crypto::Hash256 salt{};
  bool isOfRootKey = false; // the key is a root key as the log stands
  /// The device whose record the lock is in (ADR-137): another home device that told this one its locks, or on a
  /// device that came back a lost device whose backup brought it. None for a lock this device made or opened itself.
  /// Another device's locks are that device's word and nobody else's: a device in other hands can bring locks that open
  /// nothing.
  std::optional<Crypto::Hash256> ofDevice;

  bool operator==(const ShownLock&) const = default;
};

/// The device's own locks, all that other home devices told and all that the lost devices' backups brought: room for
/// every one, so that none is hidden behind those of a device in other hands.
inline constexpr std::size_t SHOWN_LOCKS_MAX = RECOVERY_KEY_LOCKS_MAX * (1 + TOLD_LOCKS_DEVICES_MAX + RESTORED_LOCK_RECORDS_MAX);

/// How many of the epochs that are left are named to the person. The count is of all of them.
inline constexpr std::size_t EPOCHS_LEFT_SHOWN_MAX = 16;

/// An epoch whose key this device has not: content under it does not open here (ADR-137).
struct EpochLeft
{
  Crypto::Hash256 object{};
  Crypto::Hash256 epoch{};

  bool operator==(const EpochLeft&) const = default;
};

struct RecoveryKeyState
{
  bool isOpen = false;
  std::vector<ShownLock> locks; // the device's own in the order it keeps them, then those that backups brought
  /// What the device's last whole look through its store found: the epochs it has no key of, after it wrapped for
  /// itself what the open recovery key let it. Counted anew at a start of a device that came back, and after every
  /// opening. Not counted yet: both false and nothing listed.
  bool areEpochsCounted = false;
  bool isLookingAtEpochs = false;    // a look is under way, and the count is of the one before
  std::uint64_t epochsLeftCount = 0; // of all of them
  std::vector<EpochLeft> epochsLeft; // the first of them, at most EPOCHS_LEFT_SHOWN_MAX

  bool operator==(const RecoveryKeyState&) const = default;
};

/// What the person types at the device, with this node's address.
struct IntroductionIsOpen
{
  std::uint32_t number = 0;

  bool operator==(const IntroductionIsOpen&) const = default;
};

enum class IntroductionVerdict : std::uint8_t
{
  Matches = 1,  // the keys are those of the device that shows this code
  Mismatch = 2, // it is not this introduction's code, and may be typed again
  Waiting = 3,  // the device has not opened its commitment yet: nothing was compared, and nothing counted
  Ended = 4     // too many wrong codes, too late, or no introduction is open: a new one has to be opened
};

/// What the node's log of an identity says of the keys that ask to store for it.
enum class HoldingWord : std::uint8_t
{
  NoLog = 1,      // the node holds no log of that identity: it stores for none of its devices yet, or has not read it
  Names = 2,      // the log names these keys as a device of the identity
  DoesNotName = 3 // it does not. The log may be behind, so this is no proof of anything wrong
};

/// What a matching code showed, for the node's screen to show before anybody says how much room it gets. The identity
/// is the device's word alone (ADR-131).
struct IntroducedDevice
{
  KeyGroup keys;
  Crypto::Hash256 identity{};
  NodeRole use = NodeRole::Backup; // what it asks for; what it gets is the node's person's to say
  /// The machines this node already stores for of that identity, by the names of their keys, in ascending order.
  std::vector<Crypto::Hash256> sameIdentity;
  HoldingWord logSays = HoldingWord::NoLog;

  bool operator==(const IntroducedDevice&) const = default;
};

struct IntroductionCodeTyped
{
  IntroductionVerdict verdict = IntroductionVerdict::Ended;
  std::optional<IntroducedDevice> asked; // there when it matches, and only then
  /// Six digits for the person to type at the device: there once the device is on the list and the store has kept it.
  std::optional<std::uint32_t> confirmation;

  bool operator==(const IntroductionCodeTyped&) const = default;
};

enum class NodeAskStage : std::uint8_t
{
  Asking = 1,    // the node has not answered yet
  CodeShown = 2, // it has: the code is for the person to type at the node
  Refused = 3,   // what answered can't be this device's node, and the detail says why
  Ended = 4      // nobody answered in time, somebody else answered later, or too many wrong numbers
};

/// How the device's asking stands.
struct NodeAsked
{
  NodeAskStage stage = NodeAskStage::Ended;
  std::uint32_t code = 0;   // six digits, and 0 unless the stage is CodeShown
  std::uint32_t detail = 0; // a ServiceDetail, and 0 unless the stage is Refused

  bool operator==(const NodeAsked&) const = default;
};

enum class NodeConfirmation : std::uint8_t
{
  Added = 1, // the number was right, and the node is in this device's book, which is kept
  Wrong = 2, // it was not, and may be typed again
  Ended = 3  // too many wrong numbers, too late, or nothing was asked: it has to begin anew
};

struct NodeConfirmed
{
  NodeConfirmation verdict = NodeConfirmation::Ended;

  bool operator==(const NodeConfirmed&) const = default;
};

using BackupResult = std::variant<ServingChanged, ServedListed, NodesChanged, BackupState, BackupBegun, RecoveryBegun, RecoveryState,
                                  RecoveryKeyState, IntroductionIsOpen, IntroductionCodeTyped, NodeAsked, NodeConfirmed>;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBackupRequest(const BackupRequest& _request) noexcept;
[[nodiscard]] std::expected<BackupRequest, EncodingFault> ReadBackupRequest(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBackupResult(const BackupResult& _result) noexcept;
[[nodiscard]] std::expected<BackupResult, EncodingFault> ReadBackupResult(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
