// ObjectStoreCore/StoreIndex.h
//
// What the object store holds, as the records of its byte store add up to it (ADR-054). Of an item, which is a chunk, a
// manifest, a component, an epoch's record or a key grant, it knows where the bytes are and not the bytes (ADR-080). What
// commits brought is here whole. It touches no port: it is handed records in the order they were appended and gives the
// same answers from the same records, whether they are new or are read again after a restart.
//
// A commit is judged whole (ObjectStoreCore/CommitJudge.h) before anything of it is taken, so one that is refused
// leaves nothing behind.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/Change.h"
#include "Encoding/EpochRecord.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/Manifest.h"
#include "Encoding/ServiceParts.h"
#include "Encoding/SigningChain.h"
#include "Encoding/StoreRecord.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::ObjectStoreCore
{

/// How much the index holds before it takes nothing more (AGENTS.md R16). The bytes of items are not in it, so a store
/// may be many times larger (ADR-080).
inline constexpr std::uint64_t HELD_BYTES_MAX = std::uint64_t{1} << 30u;

/// What an item counts for, whatever its size, and what a manifest counts for beside it: about what the maps need.
inline constexpr std::uint64_t ITEM_ENTRY_BYTES = 192;
inline constexpr std::uint64_t MANIFEST_ENTRY_BYTES = 256; // and a hash for each chunk and each epoch it names

/// What a link of a chain counts for. The item it was made with may be dropped while the link stays, so it is counted by
/// itself, at about what the maps need for it.
inline constexpr std::uint64_t LINK_BYTES = 512;

enum class StoreFault : std::uint32_t
{
  Unreadable = 1,     // a record, or one inside it, that its reader refuses
  UnsupportedVersion, // the same, for a version this build does not know
  PieceOutOfPlace,    // a later piece of an item whose earlier ones are not before it
  TooLarge,           // an item or a commit above what a record or an item may have
  NoRoom,             // the index holds as much as it may
  TooMuchWaiting,     // more is taken than the port has room for yet: later it will be taken
  ObjectMissing,      // a write to an object whose creation is not here
  FollowedMissing,    // a write that follows a change that is not here, or is another object's
  ManifestMissing,    // a write whose manifest neither is here nor comes with it
  ManifestDiffers,    // a manifest that is of another object, version or type than its change
  ChunkMissing,       // a manifest that names a chunk that is not here, unless a cache device takes another's version
  NoCacheStore,       // chunks that would be dropped from a store that is to hold every version whole
  KeyEventMissing,    // a key event that had seen one that is not here
  SubjectMissing,     // signatures over something that is not here
  Unsigned,           // a key event or a credential with no signatures beside it
  ChainMoved,         // an item of this device's that does not follow the end of its chain
  HeadsMoved,         // a write by the deciding device that does not follow the object's one head
  NotDecidedHere,     // a write of this device's to an object another device decides or writes
  IntentKnown,        // an intent that has a record already
  RestedOn,           // a key event that would be dropped, and that one which stays rests on
  EpochMissing,       // a manifest that names an epoch whose record is not here, or is another object's; or a grant of one
  IntentForgotten,    // an intent that ends no later than one this device has forgotten
  IntentNotEnded,     // an intent that would be forgotten, and whose end the mark that comes with it does not cover
  CopyOutOfPlace,     // a record that begins a copy of a store or says that it is whole, where none can stand
  NoOldVersions,      // a note on a version that is not here, or of an object whose versions are not each its whole value
  NoteOutOfPlace,     // a note that does not fit what is here: another day than the count's, or a version that may not go
  ChunkNamed          // a chunk that would go with a version, and that a version which stays names, or that is wanted
};

/// The link that an entry of a device's chain makes, which its signature is over and which the next one names.
[[nodiscard]] Crypto::Hash256 LinkOf(const Crypto::Hash256& _device, const Encoding::ChainEntry& _entry) noexcept;

/// The device that alone decides or writes an object, for as long as nobody inherits from it, if there is one.
[[nodiscard]] std::optional<Crypto::Hash256> OnlyWriterOf(const Encoding::ConsistencyMode& _mode) noexcept;

/// What an item of this kind takes of the index's room.
[[nodiscard]] std::uint64_t RoomForItem(Encoding::ItemKind _kind) noexcept;

/// Where an item is: its pieces are whole records, one after another, and each but the last is as large as a piece may be.
/// Records are counted from the store's first, which is number 1.
struct HeldItem
{
  std::uint64_t firstRecord = 0;
  std::uint32_t itemBytes = 0;
  /// Of a chunk: the look that found a change naming it (StoreIndex::MarkNamedChunks), or WANTED_FOR_LIFE. It says nothing
  /// of where the item is, and is not written anywhere.
  std::uint32_t wantedMark = 0;

  bool operator==(const HeldItem& _other) const noexcept
  {
    return firstRecord == _other.firstRecord && itemBytes == _other.itemBytes;
  }
};

/// The mark of a chunk that somebody stored again while this process had the store: a program may be about to name it.
inline constexpr std::uint32_t WANTED_FOR_LIFE = 0xFFFF'FFFF;

/// What a commit that names a manifest is judged by, so that the manifest need not be read again for it.
struct HeldManifest
{
  Crypto::Hash256 object{};
  Crypto::Hash256 device{};
  std::uint64_t number = 0;
  std::uint32_t objectType = 0;
  /// What it names, once each and in ascending order. So whoever wants to know which version needs a chunk, or whether a
  /// version is whole, need not read the manifest.
  std::vector<Crypto::Hash256> chunks;
  std::vector<Crypto::Hash256> epochs;

  bool operator==(const HeldManifest&) const = default;
};

/// A manifest as the index holds it.
[[nodiscard]] HeldManifest ManifestAsHeld(const Encoding::Manifest& _manifest) noexcept;

struct HeldChange
{
  Crypto::Hash256 object{};
  Crypto::Hash256 device{};
  std::uint64_t number = 0;
  std::optional<Crypto::Hash256> intent;
  std::optional<Crypto::Hash256> manifest; // of a write
  std::vector<std::uint8_t> bytes;

  bool operator==(const HeldChange&) const = default;
};

struct HeldObject
{
  Encoding::CreateObject creation;
  std::vector<Crypto::Hash256> writes; // in the order they came, each after those it follows
  /// The changes that nothing here follows. Where one device decides or writes the object, only the writes that count
  /// for its order do so here (StoreIndex::CountsForTheOrder).
  std::set<Crypto::Hash256> heads;

  bool operator==(const HeldObject&) const = default;
};

struct HeldCredential
{
  Encoding::CredentialKind kind = Encoding::CredentialKind::WorkingKeyCertificate;
  Crypto::Hash256 name{};
  std::vector<std::uint8_t> bytes;

  bool operator==(const HeldCredential&) const = default;
};

struct HeldKeyEvent
{
  Crypto::Hash256 name{};
  Crypto::Hash256 subject{};            // of its signatures: its link if it has a place on a chain, and otherwise its name
  std::vector<Crypto::Hash256> restsOn; // the key events that have to be here for as long as this one is
  std::vector<std::uint8_t> bytes;

  bool operator==(const HeldKeyEvent&) const = default;
};

/// What is here of one device's signing chain.
struct HeldChain
{
  /// By number. Two with one number are a fork, and the one held first stands first.
  std::map<std::uint64_t, std::vector<Encoding::ChainEntry>> entries;
  /// The entries from number 1 on without a gap, each following the one before it, along those held first.
  std::vector<Encoding::ChainEntry> line;
  /// The link that the last of the line makes, which a new item of the device's follows.
  Encoding::ItemLink end;
  /// For each key group that signed, the link with the highest number that has its signature.
  std::map<Crypto::Hash256, Encoding::ItemLink> latestSigned;

  bool operator==(const HeldChain&) const = default;
};

/// Where the content of a version is, of an object whose old versions may go (ADR-130).
enum class VersionContent : std::uint8_t
{
  Here = 1,       // as far as any note says: the chunks are held like any other version's
  WithoutContent, // the change is taken, or may be, without its chunks, which are still asked for
  GivenUp         // this store gave the chunks up by its own count
};

/// What the store noted of one version (Encoding::VersionNotesEntry).
struct HeldVersionNotes
{
  std::optional<std::uint64_t> headSinceDay;  // the day of the store's count on which it took the version as a head
  std::optional<std::uint64_t> countBeganDay; // the day on which it began to grow old, while nothing stopped that
  bool hasStoodLong = false;                  // by this store's own count
  std::set<Crypto::Hash256> stoodLongBy;      // the devices on whose word it is kept
  /// The device that decides its object, where that one said that the version did not stand long there. It stands
  /// until the identity turns.
  std::optional<Crypto::Hash256> notLongBy;
  /// The day this device wrote it, noted when the store took the write from its own broker. Only such a day is the
  /// day it happened: a day a look noted, or one for a write that came by sync, is later.
  std::optional<std::uint64_t> writtenDay;
  VersionContent content = VersionContent::Here;

  bool operator==(const HeldVersionNotes&) const = default;
};

/// What the notes of one version count for in the index.
inline constexpr std::uint64_t VERSION_NOTES_BYTES = 192;

// What a judged commit adds, each as its reader read it.

struct NewChange
{
  Crypto::Hash256 name{};
  Encoding::Change change;
  std::vector<std::uint8_t> bytes;
};
struct NewKeyEvent
{
  HeldKeyEvent event;
  std::optional<Encoding::ChainLinkEntry> link; // of an event that a device signed
};
struct NewSignatures
{
  Crypto::Hash256 subject{};
  std::vector<Crypto::Hash256> keyGroups;
  std::vector<std::uint8_t> bytes;
};

struct DroppedKeyEvents
{
  std::set<Crypto::Hash256> names; // each of an event that is here
};

struct CacheStarted
{
};

struct DroppedChunks
{
  std::vector<Crypto::Hash256> names; // each of a chunk that is here
};

/// Signatures over links of key events that are gone, which stay while they are the last on their chains.
struct KeptChainSignatures
{
  std::vector<Crypto::Hash256> subjects; // each a link that is here, with signatures
};

struct ForgottenIntents
{
  std::uint64_t forgottenThroughSeconds = 0;
  std::vector<Crypto::Hash256> intents; // each here
  std::vector<Crypto::Hash256> values;  // of the runtime's, each here
};

struct NotedVersions
{
  std::vector<Encoding::VersionNote> notes;
  std::vector<Crypto::Hash256> chunks; // each of a chunk that is here
  std::optional<Crypto::Hash256> identityTurn;
};

using CommitPart = std::variant<NewChange, NewKeyEvent, HeldCredential, NewSignatures, Encoding::ChainLinkEntry, Encoding::ServedIntent,
                                Encoding::KeptValueEntry, DroppedKeyEvents, CacheStarted, DroppedChunks, KeptChainSignatures,
                                ForgottenIntents, Encoding::DayCountEntry, NotedVersions>;

/// A commit that fits with what is here (ObjectStoreCore/CommitJudge.h), without what is held already. Taking it can't
/// fail, as long as nothing else was taken in between.
struct JudgedCommit
{
  std::vector<CommitPart> parts;
};

class StoreIndex
{
public:
  explicit StoreIndex(std::uint64_t _heldBytesMax = HELD_BYTES_MAX) noexcept;

  // ── Taking records ──

  /// Takes a record of the byte store, as it is read again. A fault means that the store is not one this build wrote,
  /// or not whole, and nothing may be written to it.
  [[nodiscard]] std::expected<void, StoreFault> TakeRecord(std::span<const std::uint8_t> _record) noexcept;

  /// Notes an item, which is named by its own bytes, and the record its first piece is. One that is held already changes
  /// nothing. The bytes are looked at and not kept.
  void TakeItem(Encoding::ItemKind _kind, const Crypto::Hash256& _name, std::span<const std::uint8_t> _item,
                std::uint64_t _firstRecord) noexcept;

  void TakeCommit(JudgedCommit _commit) noexcept;

  /// Notes an item whose records were written without being handed to TakeRecord: `_recordCount` of them, which follow the
  /// records taken so far. It is what TakeRecord comes to for the same pieces, without hashing the item again.
  void TakeCopiedItem(Encoding::ItemKind _kind, const Crypto::Hash256& _name, std::span<const std::uint8_t> _item,
                      std::uint64_t _recordCount) noexcept;

  /// Who decides and writes in the place of which removed device, as the broker judges it (ADR-077). It takes the place of
  /// what was stated before, and the heads of the objects it is about are found anew.
  void StateHeirs(const std::vector<Encoding::DeviceHeir>& _heirs) noexcept;

  // ── A store that was written anew (ADR-114) ──

  /// How often the store was written anew before it came to hold these records. 0 for one that never was.
  [[nodiscard]] std::uint64_t Generation() const noexcept;
  /// Whether the records began a copy of another store and have not said that it is whole. Then this is no store.
  [[nodiscard]] bool IsHalfCopied() const noexcept;
  /// The records TakeRecord and TakeCopiedItem were handed.
  [[nodiscard]] std::uint64_t ReadCount() const noexcept;

  /// Whether this holds what another index holds: every item, change, link, signature, key event, credential, intent and
  /// kept value, each list in the same order. Where the items are is not compared, and neither is what heirs were stated.
  [[nodiscard]] bool HoldsTheSameAs(const StoreIndex& _other) const noexcept;
  /// The same without the chunks: a store that was written anew lacks those that nothing names.
  [[nodiscard]] bool HoldsTheSameBesideChunksAs(const StoreIndex& _other) const noexcept;

  /// Takes over what an index knows that no record says: how often key events were dropped, and that changes mark the
  /// chunks they name. For the index of a store that was written from the other's.
  void CarryOver(const StoreIndex& _other) noexcept;

  // ── Chunks that no change names ──

  /// Marks the chunks that the manifests of changes name, for the changes after `_after` in the order of their names, until
  /// about `_nameCountMax` names were looked at. Gives the last change it looked at, or nothing once it has been through
  /// all. From the first call on, every change that is taken marks its chunks too.
  [[nodiscard]] std::optional<Crypto::Hash256> MarkNamedChunks(std::uint32_t _mark, const std::optional<Crypto::Hash256>& _after,
                                                               std::size_t _nameCountMax) noexcept;
  /// Marks one chunk, if it is here.
  void MarkWanted(const Crypto::Hash256& _chunk, std::uint32_t _mark) noexcept;

  // ── What is here ──

  /// Where an item is, if it is here. ObjectStoreCore/ItemReading.h reads its bytes.
  [[nodiscard]] const HeldItem* FindItem(Encoding::ItemKind _kind, const Crypto::Hash256& _name) const noexcept;
  [[nodiscard]] const HeldManifest* FindManifest(const Crypto::Hash256& _name) const noexcept;
  /// The object an epoch is of, where its record is here.
  [[nodiscard]] const Crypto::Hash256* FindEpochObject(const Crypto::Hash256& _epoch) const noexcept;
  /// The names of the records of an object's epochs, in the order they came, or none.
  [[nodiscard]] const std::vector<Crypto::Hash256>* EpochsOf(const Crypto::Hash256& _object) const noexcept;
  /// Every epoch held, by the name of its record, with its object.
  [[nodiscard]] const std::map<Crypto::Hash256, Crypto::Hash256>& EpochObjects() const noexcept
  {
    return m_epochObjects;
  }
  /// The name of a grant of an epoch's key to a key group: the one that came last.
  [[nodiscard]] const Crypto::Hash256* FindGrant(const Crypto::Hash256& _epoch, const Crypto::Hash256& _keyGroup) const noexcept;
  /// The name of the grant of an epoch's key to a key group that one device signed: the one of its that came last.
  [[nodiscard]] const Crypto::Hash256* FindGrantBy(const Crypto::Hash256& _epoch, const Crypto::Hash256& _keyGroup,
                                                   const Crypto::Hash256& _signer) const noexcept;
  [[nodiscard]] const HeldObject* FindObject(const Crypto::Hash256& _object) const noexcept;
  [[nodiscard]] const HeldChange* FindChange(const Crypto::Hash256& _change) const noexcept;
  /// Whether a write from this place on this device's chain can move the heads of an object that was created so. Any
  /// device's can, unless one device decides or writes the object. Then it is that device's, or its heir's, up to where
  /// the next heir starts. A write that doesn't count is held and handed on like any other.
  [[nodiscard]] bool CountsForTheOrder(const Encoding::CreateObject& _creation, const Crypto::Hash256& _device,
                                       std::uint64_t _number) const noexcept;
  [[nodiscard]] const HeldChain* FindChain(const Crypto::Hash256& _device) const noexcept;
  /// The signature record held over something.
  [[nodiscard]] const std::vector<std::uint8_t>* FindSignatures(const Crypto::Hash256& _subject) const noexcept;
  [[nodiscard]] const Encoding::ServedIntent* FindIntent(const Crypto::Hash256& _intent) const noexcept;
  [[nodiscard]] const std::vector<std::uint8_t>* FindKeptValue(Encoding::KeepingService _service,
                                                               const Crypto::Hash256& _name) const noexcept;

  /// In the order they came, so each after those it rests on. One that is dropped leaves the list, and one that comes again
  /// is at the end.
  [[nodiscard]] const std::vector<HeldKeyEvent>& KeyEvents() const noexcept;
  /// What a device is by the key event that added it, which a root key signed, or nothing where that event is not here.
  /// Goes through the key events.
  [[nodiscard]] std::optional<Encoding::DeviceRole> RoleOf(const Crypto::Hash256& _device) const noexcept;
  /// Rises whenever key events were dropped. While it is the same, the list has only grown at its end.
  [[nodiscard]] std::uint64_t KeyEventDropCount() const noexcept;
  /// In the order they came, which never changes.
  [[nodiscard]] const std::vector<HeldCredential>& CredentialsHeld() const noexcept;

  /// A service's kept values by name, in ascending order.
  [[nodiscard]] const std::map<Crypto::Hash256, std::vector<std::uint8_t>>& KeptValues(Encoding::KeepingService _service) const noexcept;

  /// Whether a key event or a credential is here.
  [[nodiscard]] bool HoldsRecord(const Crypto::Hash256& _name) const noexcept;
  /// Whether a link is on a chain that is here, its item here or not.
  [[nodiscard]] bool HoldsLink(const Crypto::Hash256& _link) const noexcept;
  /// Where a link that is here stands: its device's name and its number.
  [[nodiscard]] const std::pair<Crypto::Hash256, std::uint64_t>* FindLink(const Crypto::Hash256& _link) const noexcept;

  /// What is here of every device's signing chain, by the devices' names.
  [[nodiscard]] const std::map<Crypto::Hash256, HeldChain>& Chains() const noexcept;

  [[nodiscard]] const std::map<Crypto::Hash256, HeldObject>& Objects() const noexcept;
  /// Every item that is here, for whoever lists them all (ObjectStoreCore/BackupReading.h) or writes the store anew
  /// (ObjectStoreCore/IndexRecords.h).
  [[nodiscard]] const std::map<std::pair<Encoding::ItemKind, Crypto::Hash256>, HeldItem>& Items() const noexcept
  {
    return m_items;
  }

  /// Whether this is a cache device's store, which may hold a version and not its chunks (ADR-117).
  [[nodiscard]] bool IsCacheStore() const noexcept;
  /// How large all chunks here are together.
  [[nodiscard]] std::uint64_t ChunkBytes() const noexcept;
  /// How large all items here are together, and about how much of the store the rest of what is here takes.
  [[nodiscard]] std::uint64_t ItemBytes() const noexcept;
  [[nodiscard]] std::uint64_t HeldBytes() const noexcept;

  /// The latest end of any intent that this device has forgotten (ADR-115). It never goes down.
  [[nodiscard]] std::uint64_t ForgottenThroughSeconds() const noexcept;
  /// The days this store has counted as they were last kept, if ever (ADR-130).
  [[nodiscard]] const std::optional<Encoding::DayCountEntry>& DayCountKept() const noexcept;

  /// What is noted of a version, if anything is (ADR-130).
  [[nodiscard]] const HeldVersionNotes* FindVersionNotes(const Crypto::Hash256& _version) const noexcept;
  /// Every version with a note, by the name of its change.
  [[nodiscard]] const std::map<Crypto::Hash256, HeldVersionNotes>& VersionNotes() const noexcept;
  /// The last event that ended a contest of the identity or switched its root keys, as the broker last named it.
  [[nodiscard]] const std::optional<Crypto::Hash256>& IdentityTurn() const noexcept;
  /// Whether a version is here without its content: it is noted as given up or as taken without content, and a chunk
  /// it names is not here. The note alone does not say so: the chunks may have come since, from a device that kept
  /// them, before anything wrote that down.
  [[nodiscard]] bool LacksContent(const Crypto::Hash256& _version) const noexcept;
  /// For each write of an object, in their order: the earliest day on which a write after it was noted as the
  /// object's head, if one was. One pass over the writes.
  [[nodiscard]] std::vector<std::optional<std::uint64_t>> LaterHeadDays(const HeldObject& _object) const;
  /// The versions of an object that were its value here for `_periodDays` days of this store's own count (ADR-130),
  /// as two days work it out: the day a version was noted as the head, and the earliest day a later one was, or today
  /// where the one that replaced it is not noted yet. Never by another device's word, and not the head this store
  /// found when it first looked, of which nobody saw here how long it stood. One pass over the writes.
  [[nodiscard]] std::set<Crypto::Hash256> StoodLongHere(const HeldObject& _object, std::uint64_t _periodDays) const;
  /// Whether a chunk that is not here is one that this store gave up: a version given up here names it. It may still
  /// be on another device or on the node, so whoever reads it asks them as for any item that is not here.
  [[nodiscard]] bool IsGivenUpChunk(const Crypto::Hash256& _chunk) const noexcept;
  /// Every manifest that is here, with its change or without, by its name.
  [[nodiscard]] const std::map<Crypto::Hash256, HeldManifest>& Manifests() const noexcept;

  // What whoever writes the store anew goes through (ObjectStoreCore/IndexRecords.h).
  [[nodiscard]] const std::map<Crypto::Hash256, HeldChange>& Changes() const noexcept;
  [[nodiscard]] const std::map<Crypto::Hash256, std::vector<std::uint8_t>>& Signatures() const noexcept;
  [[nodiscard]] const std::set<Crypto::Hash256>& SignaturesKeptForChains() const noexcept;
  [[nodiscard]] const std::map<Crypto::Hash256, Encoding::ServedIntent>& Intents() const noexcept;
  [[nodiscard]] std::vector<Encoding::DeviceHeir> Heirs() const noexcept;

  /// Whether this much more may be held.
  [[nodiscard]] bool HasRoomFor(std::uint64_t _bytes) const noexcept;

private:
  /// An item's pieces so far, while its last has not come.
  struct UnfinishedItem
  {
    Encoding::ItemKind kind = Encoding::ItemKind::Chunk;
    std::uint32_t itemBytes = 0;
    std::uint64_t firstRecord = 0;
    std::vector<std::uint8_t> bytes;
  };

  [[nodiscard]] std::expected<void, StoreFault> TakePiece(const Encoding::ItemPiece& _piece) noexcept;
  /// Takes a record that begins a copy or says that it is whole. Nothing if the commit is neither.
  [[nodiscard]] std::optional<std::expected<void, StoreFault>> TakeCopyMark(const Encoding::StoreCommit& _commit) noexcept;

  void TakePart(NewChange& _part) noexcept;
  void TakePart(NewKeyEvent& _part) noexcept;
  void TakePart(HeldCredential& _part) noexcept;
  void TakePart(NewSignatures& _part) noexcept;
  void TakePart(Encoding::ChainLinkEntry& _part) noexcept;
  void TakePart(Encoding::ServedIntent& _part) noexcept;
  void TakePart(Encoding::KeptValueEntry& _part) noexcept;
  void TakePart(DroppedKeyEvents& _part) noexcept;
  void TakePart(CacheStarted& _part) noexcept;
  void TakePart(DroppedChunks& _part) noexcept;
  void TakePart(KeptChainSignatures& _part) noexcept;
  void TakePart(ForgottenIntents& _part) noexcept;
  void TakePart(Encoding::DayCountEntry& _part) noexcept;
  void TakePart(NotedVersions& _part) noexcept;
  void DropChunk(const Crypto::Hash256& _name) noexcept;
  void MarkChunksOf(const HeldChange& _change) noexcept;

  /// Moves an object's heads by a write to it, if the write counts.
  void MoveHeads(HeldObject& _object, const Crypto::Hash256& _name, const Encoding::Change& _change,
                 const Encoding::WriteObject& _write) const noexcept;

  /// Whether this is over the last link of a chain that some key group signed, and so vouches for all before it.
  [[nodiscard]] bool IsLatestSigned(const Crypto::Hash256& _link) const noexcept;
  void DropSignatures(const Crypto::Hash256& _subject) noexcept;

  /// Puts an entry on its device's chain, and makes the chain's line as long as it now goes.
  void TakeLink(const Crypto::Hash256& _device, const Encoding::ChainEntry& _entry) noexcept;

  void Hold(std::uint64_t _bytes) noexcept;
  void LetGo(std::uint64_t _bytes) noexcept;

  /// Whether a record that was let in once is let in again. What a commit brings may count for a little more than it
  /// was asked room for, and a store that this process filled must not be one the next can't open.
  [[nodiscard]] bool HasRoomToReadAgain(std::uint64_t _bytes) const noexcept;

  std::uint64_t m_heldBytesMax;
  std::uint64_t m_readCount = 0; // the records TakeRecord was handed
  std::map<std::pair<Encoding::ItemKind, Crypto::Hash256>, HeldItem> m_items;
  std::map<Crypto::Hash256, HeldManifest> m_manifests;
  // What the epochs' records and the grants among the items say, so that none is read again to be found.
  std::map<Crypto::Hash256, Crypto::Hash256> m_epochObjects;
  std::map<Crypto::Hash256, std::vector<Crypto::Hash256>> m_epochs;
  std::map<std::pair<Crypto::Hash256, Crypto::Hash256>, Crypto::Hash256> m_grants;
  /// By epoch, key group and the device that signed: one device's grant never takes another's place (ADR-137).
  std::map<std::tuple<Crypto::Hash256, Crypto::Hash256, Crypto::Hash256>, Crypto::Hash256> m_grantsBy;
  std::optional<UnfinishedItem> m_unfinished;
  std::map<Crypto::Hash256, HeldObject> m_objects;
  /// By the removed device.
  std::map<Crypto::Hash256, Encoding::DeviceHeir> m_heirs;
  std::map<Crypto::Hash256, HeldChange> m_changes;
  std::map<Crypto::Hash256, HeldChain> m_chains;
  /// Where a link stands: its device's name and its number.
  std::map<Crypto::Hash256, std::pair<Crypto::Hash256, std::uint64_t>> m_links;
  std::map<Crypto::Hash256, std::vector<std::uint8_t>> m_signatures;
  std::vector<HeldKeyEvent> m_keyEvents;
  std::uint64_t m_keyEventDropCount = 0;
  /// Links of dropped key events whose signatures are still needed for the chain.
  std::set<Crypto::Hash256> m_signedForTheChain;
  std::vector<HeldCredential> m_credentials;
  /// The key events and the credentials, for asking whether one is here.
  std::set<Crypto::Hash256> m_names;
  std::map<Crypto::Hash256, Encoding::ServedIntent> m_intents;
  std::map<Crypto::Hash256, std::vector<std::uint8_t>> m_brokerValues;
  std::map<Crypto::Hash256, std::vector<std::uint8_t>> m_runtimeValues;
  std::uint64_t m_heldBytes = 0;
  std::uint64_t m_chunkBytes = 0;
  std::uint64_t m_itemBytes = 0;
  bool m_isCacheStore = false;
  std::uint64_t m_forgottenThroughSeconds = 0;
  std::optional<Encoding::DayCountEntry> m_dayCount;
  std::map<Crypto::Hash256, HeldVersionNotes> m_versionNotes;
  std::optional<Crypto::Hash256> m_identityTurn;
  std::uint64_t m_generation = 0;
  bool m_isHalfCopied = false;
  std::uint32_t m_marking = 0; // the mark that a change that is taken gives its chunks, or 0
};

} // namespace Neuron::ObjectStoreCore
