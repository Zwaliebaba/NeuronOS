// Encoding/BrokerStoreCalls.h
//
// The calls between the identity broker and the object store (ADR-111).
//
// The broker commits here whatever it has numbered on this device's chain, and one commit is one durable step. So a
// number and the item that has it become durable together: none is used twice, and none is lost. A commit that is
// refused has used no number.
//
// The store reaches other devices through the broker, which holds the session and makes the egress check. What it
// says to another store is opaque here (it is sync's own), but it names the objects concerned, because a node may be
// sent only what is hosted on it. Key events, credentials and chains that arrive that way are shown to the broker,
// which judges them, before the store commits them.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/KeptCalls.h"
#include "Encoding/ServiceAnswer.h"
#include "Encoding/ServiceParts.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::size_t COMMIT_ENTRIES_MAX = 64;
inline constexpr std::size_t SYNC_BYTES_MAX = std::size_t{8} * 1024 * 1024;
inline constexpr std::size_t SYNC_SCOPE_OBJECTS_MAX = 4096;

// ── What two stores may both have ──

/// How far an object is shared with another device.
enum class ScopeReach : std::uint8_t
{
  Content = 1,  // its changes and what they lead to may be sent to that device
  Withheld = 2, // that device was given it once and is not now: what it holds of it is taken from it, and nothing of it is sent
  Described = 3 // its creation alone may be sent: it says of what task the object is and which device decides it
};

struct ScopedObject
{
  Crypto::Hash256 object{};
  ScopeReach reach = ScopeReach::Content;

  bool operator==(const ScopedObject&) const = default;
};

struct NamedObjects
{
  std::vector<ScopedObject> objects; // in ascending order of their names, each once

  bool operator==(const NamedObjects&) const = default;
};

struct EveryObject
{
  bool operator==(const EveryObject&) const = default;
};

/// What this device and another share: everything between two home devices, and otherwise what the one that is a
/// node hosts or once hosted, and the objects it has to know the creation of. The broker says it, and the store goes
/// by it in what it offers the other device's store and in what it states of itself (ADR-118).
///
/// It is good for the one round, or the one message, it was given for: a hosting decision can end at any time. One
/// that nobody filled in names no object, and so allows nothing.
///
/// It does not stand in for the egress check. The broker still checks the objects named beside every sync message
/// that leaves, since a store that was taken over goes by no scope. A device that shares more objects than
/// SYNC_SCOPE_OBJECTS_MAX is not told a part of them: the broker refuses the call.
using SyncScope = std::variant<NamedObjects, EveryObject>;

// ── The broker asks the store ──

struct CommitChange
{
  std::vector<std::uint8_t> change;
  std::vector<std::uint8_t> manifest; // empty for the change that creates an object, and for no other
  /// Said of a write to an object that one device decides or writes, by a device that the object did not name when it
  /// was created: this device decides it now, as the heir of the one before it, and this is the last entry of the
  /// object's order as the broker judges it (ADR-077). The write has to follow that entry and no other, and no write of
  /// this device's may follow it already. Without it such a write is *rejected* with NotDecidedHere.
  std::optional<Crypto::Hash256> inheritedHead;

  bool operator==(const CommitChange&) const = default;
};
struct CommitKeyEvent
{
  std::vector<std::uint8_t> event;

  bool operator==(const CommitKeyEvent&) const = default;
};
struct CommitCredentials
{
  std::vector<std::uint8_t> credentials; // a Credentials record

  bool operator==(const CommitCredentials&) const = default;
};
struct CommitSignatures
{
  std::vector<std::uint8_t> signatures; // a SignatureRecord

  bool operator==(const CommitSignatures&) const = default;
};
/// An item of this device's chain that the store does not hold: the first send of an intent.
struct CommitLink
{
  Crypto::Hash256 device{}; // this one, which nothing else in a commit of a link alone says
  ChainEntry entry;

  bool operator==(const CommitLink&) const = default;
};
struct CommitServedIntent
{
  ServedIntent served;

  bool operator==(const CommitServedIntent&) const = default;
};

/// Whose a kept value in the broker's commit is: what the runtime sent along with a call or a version stays its own.
enum class KeptValueOwner : std::uint8_t
{
  Broker = 1,
  Runtime = 2
};
struct CommitKeptValue
{
  KeptValueOwner owner = KeptValueOwner::Broker;
  KeptValue value;

  bool operator==(const CommitKeptValue&) const = default;
};
struct ForgetKeptValue
{
  Crypto::Hash256 name{}; // of the broker's own

  bool operator==(const ForgetKeptValue&) const = default;
};

/// Key events that the rules leave out (ADR-033), which the store then holds no longer. It is the only entry of its commit.
/// A name in `names` that is not held is passed over. The commit is *rejected* with NotHere while one in `after` is not
/// held: those are the events the broker has judged by, and a crash may not keep the drop without its cause. It is
/// *rejected* with PCode::Detail::BadValue if an event that stays rests on one that would go.
struct DropKeyEvents
{
  std::vector<Crypto::Hash256> after; // both in ascending order, and either may be empty
  std::vector<Crypto::Hash256> names;

  bool operator==(const DropKeyEvents&) const = default;
};

/// Which record carries a key to its readers (Encoding/EpochRecord.h).
enum class KeyRecordKind : std::uint8_t
{
  Epoch = 1,
  Grant = 2
};

/// An epoch's record or a key grant that this device has made (ADR-072). It is an item of this device's chain at the place
/// the record itself states, and the store keeps it whole: it writes the record down before the commit, as it does a
/// manifest, and puts the link on the chain with the commit. The signature over that link follows in the same commit.
/// A grant is *rejected* with NotHere where the store does not hold the epoch it names.
struct CommitKeyRecord
{
  KeyRecordKind kind = KeyRecordKind::Epoch;
  std::vector<std::uint8_t> record;

  bool operator==(const CommitKeyRecord&) const = default;
};

using CommitEntry = std::variant<CommitChange, CommitKeyEvent, CommitCredentials, CommitSignatures, CommitLink, CommitServedIntent,
                                 CommitKeptValue, ForgetKeptValue, DropKeyEvents, CommitKeyRecord>;

/// All of it, or none. The store writes a commit as one record of its file, which is what makes it so, and a record
/// holds 4 MiB. Manifests do not count, since they are stored before it. A commit that is larger is *rejected* with
/// PCode::Detail::TooLarge, and uses no number.
struct CommitEntries
{
  std::vector<CommitEntry> entries;

  bool operator==(const CommitEntries&) const = default;
};

/// The key events, each after those it had seen, in this store's own order, which never changes.
struct ReadKeyEvents
{
  std::uint64_t start = 0; // how many to pass over

  bool operator==(const ReadKeyEvents&) const = default;
};

struct ReadStoredCredentials
{
  std::uint64_t start = 0;

  bool operator==(const ReadStoredCredentials&) const = default;
};

struct ReadChain
{
  Crypto::Hash256 device{};
  std::uint64_t after = 0; // the items above this number

  bool operator==(const ReadChain&) const = default;
};

/// Another device's store asks something of this one.
struct ServeSync
{
  Crypto::Hash256 device{};
  std::vector<std::uint8_t> message;
  SyncScope scope; // what the two may both have, as the broker sees it now
  /// Whether what the device states of itself in the message counts here. It does for a device that proved a working
  /// key. A locked device proved a standing key, which whoever has the machine has too (ADR-144): its question is
  /// answered, and nothing is kept of what it says it holds. One that nobody filled in is not believed.
  bool isBelieved = false;

  bool operator==(const ServeSync&) const = default;
};

/// The change that created an object. The broker reads from it whose task the object is of and which device decides it,
/// before it gives a change to that object a number. *Rejected* with NotHere where the store does not hold it.
struct ReadCreation
{
  Crypto::Hash256 object{};

  bool operator==(const ReadCreation&) const = default;
};

/// A key grant that another device made for this one, and that the broker has opened. It is on that device's chain, which
/// sync brings, so nothing of it is committed here: the store keeps it beside the epoch it names, and holds nothing by it.
/// From then on the store counts it as a key, for as long as it is open, so one that is held already is said again after a
/// start (ADR-117). *Rejected* with NotHere where the store does not hold that epoch.
struct KeepKeyGrant
{
  std::vector<std::uint8_t> grant;

  bool operator==(const KeepKeyGrant&) const = default;
};

/// The epochs of an object that are held, the one that came last first. That order is this store's own.
struct ListEpochs
{
  Crypto::Hash256 object{};
  std::uint64_t start = 0; // how many to pass over

  bool operator==(const ListEpochs&) const = default;
};

/// An epoch's record, and a grant of its key to a key group where one is held. *Rejected* with NotHere where the record
/// is not held.
struct ReadEpoch
{
  Crypto::Hash256 epoch{};
  Crypto::Hash256 keyGroup{}; // whose grant is wanted: this device's unwrapping group
  /// The device whose grant to that group is wanted first: the one that asks. A store holds one grant for each device
  /// that signed one, so that no other device's grant takes the place of the one a device made for itself (ADR-137).
  /// Where that device signed none, the grant that came last.
  Crypto::Hash256 signedBy{};

  bool operator==(const ReadEpoch&) const = default;
};

/// The writes to an object in the order this store took them, each after what it follows. The creation is not one of
/// them. *Rejected* with NotHere where the store does not hold the object.
struct ReadWrites
{
  Crypto::Hash256 object{};
  std::uint64_t start = 0; // how many to pass over

  bool operator==(const ReadWrites&) const = default;
};

/// How far this store holds what a device signed: the last link of the device's chain, at or below a number, up to
/// which the store holds the item of every link. A link whose item is not held ends it, whatever that item was: a
/// store can't tell a change it lacks from an item that no store keeps (ADR-077).
struct ReadHeldThrough
{
  Crypto::Hash256 device{};
  std::uint64_t upTo = 0;

  bool operator==(const ReadHeldThrough&) const = default;
};

/// Where the order of an object ends that an heir decides, as the broker judges it now (ADR-077). The store says so to
/// whoever reads the object, in place of the changes nothing follows, until it is told again or stops. It keeps no
/// record of it: a broker that is not believed any more states it again when its next write is refused.
struct StateOrderHead
{
  Crypto::Hash256 object{};
  Crypto::Hash256 head{}; // a write of the object, or the object's name while nothing is in order

  bool operator==(const StateOrderHead&) const = default;
};

/// A device that was removed, and the one that decides and writes in its place (ADR-077).
struct DeviceHeir
{
  Crypto::Hash256 device{};
  Crypto::Hash256 heir{};
  std::uint64_t start = 0; // the last number on the removed device's chain whose write still counts

  bool operator==(const DeviceHeir&) const = default;
};

/// Every heir there is, as the broker judges the key-event log now, each removed device once. In an object that one
/// device decides or writes, only the writes of that device and of its heirs, each up to where the next one starts, move
/// the heads (ADR-077). It takes the place of what was stated before. The store keeps no record of it: until it is stated
/// again after a start, only the device counts that the object's creation names.
///
/// With it comes which device this one is. A cache device's store goes by that to keep what is recent and pinned and to
/// leave out other chunks (ADR-117). Where nothing is said the store keeps everything.
struct StateHeirs
{
  std::optional<Crypto::Hash256> self;
  std::vector<DeviceHeir> heirs;

  bool operator==(const StateHeirs&) const = default;
};

/// What the broker of a storage node asks of the node's store (ADR-082): a NodeStoreCall (Encoding/NodeCalls.h), which
/// this record carries and does not read. The store that takes it keeps a node's byte store beside its own, and opens it
/// with the first of these. The answer is that store's, a NodeStoreAnswer, and is given once what it rests on is durable.
struct ServeNode
{
  std::vector<std::uint8_t> call;

  bool operator==(const ServeNode&) const = default;
};

/// What a device's broker asks its store when it backs up (ADR-083): a BackupQuestion (Encoding/BackupReading.h), which
/// this record carries and does not read. It changes nothing in the store.
/// The epochs of every object here of which no grant to a key group that one device signed is held, in ascending
/// order of their names, from the first above `after` on. The record of one of them may still hold a wrap for the
/// group, and another device's grant may be here: whoever asks reads both and sees whether they open. It is what a
/// device that came back asks, to wrap for itself what was wrapped only for lost devices (ADR-137).
struct ListEpochsWithoutGrant
{
  Crypto::Hash256 keyGroup{};
  Crypto::Hash256 signedBy{}; // the device whose grants count: the one that asks
  Crypto::Hash256 after{};    // all zero for the first part, then `through` of the part before

  bool operator==(const ListEpochsWithoutGrant&) const = default;
};

struct ReadForBackup
{
  std::vector<std::uint8_t> question;

  bool operator==(const ReadForBackup&) const = default;
};

/// A chunk that this device's broker sealed, for a version of its own that it commits next (ADR-091). It is kept as the
/// chunks are that the runtime writes, and the answer comes once it is.
struct KeepLogChunk
{
  std::vector<std::uint8_t> chunk; // a Chunk record

  bool operator==(const KeepLogChunk&) const = default;
};

using BrokerToStore = std::variant<CommitEntries, ReadKeyEvents, ReadStoredCredentials, ReadChain, ReadKeptValue, ListKeptValues, ServeSync,
                                   ReadCreation, KeepKeyGrant, ListEpochs, ReadEpoch, ReadWrites, ReadHeldThrough, StateOrderHead,
                                   StateHeirs, ServeNode, ReadForBackup, ListEpochsWithoutGrant, KeepLogChunk>;

struct EntriesCommitted
{
  CommitRefusal refusal;

  bool operator==(const EntriesCommitted&) const = default;
};

struct KeyEventsRead
{
  std::vector<SignedRecord> events;
  bool isLast = false;

  bool operator==(const KeyEventsRead&) const = default;
};

struct StoredCredentialsRead
{
  std::vector<std::uint8_t> credentials; // a Credentials record
  std::uint64_t next = 0;                // where to start for the rest
  bool isLast = false;

  bool operator==(const StoredCredentialsRead&) const = default;
};

struct ChainRead
{
  ChainStretch stretch;
  std::vector<std::vector<std::uint8_t>> signatures; // SignatureRecords: the latest held for each working key
  bool isLast = false;

  bool operator==(const ChainRead&) const = default;
};

/// What leaves for another device, with the objects it concerns.
struct SyncServed
{
  std::vector<Crypto::Hash256> objects;   // whose changes or items the message carries, in ascending order
  std::vector<Crypto::Hash256> described; // of which it carries the creation and nothing else, in ascending order
  std::vector<std::uint8_t> message;

  bool operator==(const SyncServed&) const = default;
};

struct CreationRead
{
  std::vector<std::uint8_t> change; // a Change record, whose hash is the object's name

  bool operator==(const CreationRead&) const = default;
};

struct KeyGrantKept
{
  bool operator==(const KeyGrantKept&) const = default;
};

struct LogChunkKept
{
  bool operator==(const LogChunkKept&) const = default;
};

struct EpochsListed
{
  std::vector<Crypto::Hash256> epochs; // the names of their records
  bool isLast = false;

  bool operator==(const EpochsListed&) const = default;
};

struct EpochWithoutGrant
{
  Crypto::Hash256 object{};
  Crypto::Hash256 epoch{}; // the name of its record

  bool operator==(const EpochWithoutGrant&) const = default;
};

/// A store looks at a bounded number of epochs for one part, so a part may be empty and not the last.
struct EpochsWithoutGrantListed
{
  std::vector<EpochWithoutGrant> epochs; // in ascending order of the epochs' names
  Crypto::Hash256 through{};             // the last epoch that was looked at: what the next part is asked after
  bool isLast = false;

  bool operator==(const EpochsWithoutGrantListed&) const = default;
};

struct EpochRead
{
  std::vector<std::uint8_t> record; // an EpochRecord
  std::vector<std::uint8_t> grant;  // a KeyGrant for the key group that was named, or empty where none is held

  bool operator==(const EpochRead&) const = default;
};

struct WritesRead
{
  std::vector<std::vector<std::uint8_t>> changes; // Change records
  std::uint64_t count = 0;                        // how many writes the store holds of the object
  bool isLast = false;

  bool operator==(const WritesRead&) const = default;
};

/// How many later versions an answer names for versions without content (ADR-130). With more, the second place ends
/// before the version that would take one more.
inline constexpr std::size_t HELD_LATER_VERSIONS_MAX = 64;

struct HeldThroughRead
{
  /// The place before the first link whose item is not held, or whose version is here without its content (ADR-130).
  ItemLink through;
  /// The same where a version without content counts as held because a later version of its object, on the same
  /// chain and at or below the number asked for, is here whole. The store can't know whether those are admitted, so
  /// it names them, and the broker takes this place only if it admits each. Equal to `through` where there is none.
  ItemLink throughWithLater;
  std::vector<std::vector<std::uint8_t>> later; // Change records, each once

  bool operator==(const HeldThroughRead&) const = default;
};

struct OrderHeadStated
{
  bool operator==(const OrderHeadStated&) const = default;
};

struct HeirsStated
{
  bool operator==(const HeirsStated&) const = default;
};

struct NodeServed
{
  std::vector<std::uint8_t> answer; // a NodeStoreAnswer

  bool operator==(const NodeServed&) const = default;
};

struct BackupRead
{
  std::vector<std::uint8_t> answer; // a BackupAnswer

  bool operator==(const BackupRead&) const = default;
};

using BrokerToStoreAnswer =
  ServiceAnswer<std::variant<EntriesCommitted, KeyEventsRead, StoredCredentialsRead, ChainRead, KeptValueRead, KeptValuesListed, SyncServed,
                             CreationRead, KeyGrantKept, EpochsListed, EpochRead, WritesRead, HeldThroughRead, OrderHeadStated, HeirsStated,
                             NodeServed, BackupRead, EpochsWithoutGrantListed, LogChunkKept>>;

// ── The store asks the broker ──

struct TakeKeyEvents
{
  std::vector<SignedRecord> events; // each after those it had seen

  bool operator==(const TakeKeyEvents&) const = default;
};

struct TakeCredentials
{
  std::vector<std::uint8_t> credentials; // a Credentials record

  bool operator==(const TakeCredentials&) const = default;
};

/// A stretch of another device's chain, from any link that the broker holds. It may hold some or all of it already.
struct TakeChain
{
  Crypto::Hash256 device{};
  ChainStretch stretch;
  std::vector<std::vector<std::uint8_t>> signatures; // SignatureRecords over links of it

  bool operator==(const TakeChain&) const = default;
};

/// Asks something of another device's store. The answer is that store's. *Unreachable* means that nothing was sent.
struct CarrySync
{
  Crypto::Hash256 device{};
  std::vector<Crypto::Hash256> objects; // that the message concerns, in ascending order
  std::vector<std::uint8_t> message;

  bool operator==(const CarrySync&) const = default;
};

/// What this device and another may both have, asked before a round states anything to that device.
struct ReadSyncScope
{
  Crypto::Hash256 device{};
  /// The round has read that device's list of key events to its end, and this store holds every one of them that the
  /// broker did not have it leave out. It is what the broker counts as having synced the log with that device.
  bool hasReadLog = false;

  bool operator==(const ReadSyncScope&) const = default;
};

/// Whether every version of an object from one of them up to the head is admitted, asked before the store counts a
/// version's days and again before it gives one up (ADR-130). The store can't know: it never hears of a suspension. It
/// names the head it sees, and an answer for another head than the broker finds is no yes.
struct JudgeVersions
{
  Crypto::Hash256 object{};
  Crypto::Hash256 version{};
  Crypto::Hash256 head{};

  bool operator==(const JudgeVersions&) const = default;
};

using StoreToBroker = std::variant<TakeKeyEvents, TakeCredentials, TakeChain, CarrySync, ReadSyncScope, JudgeVersions>;

/// Whether the broker took a record. It says nothing of whether a key event counts, which later events may change.
enum class RecordVerdict : std::uint8_t
{
  Taken = 1,
  Refused = 2, // it does not read, or its signatures do not hold: it is not to be kept
  NotYet = 3,  // it cites something the broker lacks: to be shown again
  Spent = 4    // a key event the log has no use for as it stands, or a credential there is no room for: not to be kept, and to be
               // shown again once the log has changed
};

struct KeyEventsTaken
{
  std::vector<RecordVerdict> verdicts; // one for each event

  bool operator==(const KeyEventsTaken&) const = default;
};

struct CredentialsTaken
{
  std::vector<RecordVerdict> verdicts; // one for each item

  bool operator==(const CredentialsTaken&) const = default;
};

struct ChainTaken
{
  // The last link of the stretch that a signature covers which holds. Zero when the stretch is not on the line that the
  // broker holds: a fork, or one that starts nowhere.
  std::uint64_t signedUpTo = 0;

  bool operator==(const ChainTaken&) const = default;
};

struct SyncCarried
{
  std::vector<std::uint8_t> message;
  /// Whether the answer came over a session that the device proved as itself. One that came from a locked device
  /// (ADR-144) is used for the items in it, and nothing it says of that device's lists is remembered.
  bool isBelieved = false;

  bool operator==(const SyncCarried&) const = default;
};

struct SyncScopeRead
{
  SyncScope scope;

  bool operator==(const SyncScopeRead&) const = default;
};

enum class VersionsVerdict : std::uint8_t
{
  Admitted = 1,    // each of them, on a view of your identity that is fresh and not contested, and the object has one head
  NotAdmitted = 2, // one is held or refused, or the object has another head or several: the count starts again
  NotYet = 3       // it can't be said now: the view is not fresh, the identity is contested, or something is not here
};

struct VersionsJudged
{
  VersionsVerdict verdict = VersionsVerdict::NotYet;
  /// The number of the broker's view of your identity, which grows in this life of the broker whenever it takes
  /// something that it judges by. Two answers with the same number were given on the same log, chains and certificates.
  std::uint64_t view = 0;
  /// The version that is the object's value as the broker judges it, where it can say: the last write in the order of
  /// an object that an heir decides, with any verdict, and else the head, only with *admitted*. Where it is left out,
  /// a store learns that a version it gave up is the value again from the read of its chunk.
  std::optional<Crypto::Hash256> value;
  /// A name for the judged log of key events as it stands (Crypto::HashKind::IdentityTurn): another one after anything
  /// the log took that has an effect and after any standing that changed. Another name than the store kept starts
  /// every count again. It names no event, and nothing is looked up by it.
  std::optional<Crypto::Hash256> identityTurn;

  bool operator==(const VersionsJudged&) const = default;
};

using StoreToBrokerAnswer =
  ServiceAnswer<std::variant<KeyEventsTaken, CredentialsTaken, ChainTaken, SyncCarried, SyncScopeRead, VersionsJudged>>;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBrokerToStore(const BrokerToStore& _request) noexcept;
[[nodiscard]] std::expected<BrokerToStore, EncodingFault> ReadBrokerToStore(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBrokerToStoreAnswer(const BrokerToStoreAnswer& _answer) noexcept;
[[nodiscard]] std::expected<BrokerToStoreAnswer, EncodingFault> ReadBrokerToStoreAnswer(std::span<const std::uint8_t> _bytes) noexcept;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteStoreToBroker(const StoreToBroker& _request) noexcept;
[[nodiscard]] std::expected<StoreToBroker, EncodingFault> ReadStoreToBroker(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteStoreToBrokerAnswer(const StoreToBrokerAnswer& _answer) noexcept;
[[nodiscard]] std::expected<StoreToBrokerAnswer, EncodingFault> ReadStoreToBrokerAnswer(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
