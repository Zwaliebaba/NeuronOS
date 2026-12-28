// ObjectStoreCore/SyncRound.h
//
// One round in which this store takes from another device's store what it lacks (ADR-063). The round asks, one
// question at a time, and keeps what it is answered only after it has been checked:
//
//   - a key event or a credential is the bytes its name is the hash of, and is kept once the identity broker has
//     taken it;
//   - an item of a device's signing chain is kept once the broker has checked a signature over a link that it leads
//     to, and a change is that item only if it says of itself the place the chain gives it;
//   - before it states anything of its chains, the round asks the broker what the two devices share (ADR-118), and
//     counts only that in what it states;
//   - a manifest, a chunk or a component is the bytes its name is the hash of, and that name comes from a change or a
//     manifest that passed the same checks.
//
// A change goes in after its chunks and its manifest, in the order of ADR-054, and with it the links before it. So
// whatever a crash leaves is a store that a later round goes on from, and the round keeps nothing that has to
// survive it: it is a function of what is in the store and of what the other one answers.
//
// It does no I/O. Whoever runs it sends what Next hands out and brings back the answer.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/Change.h"
#include "Encoding/ServiceParts.h"
#include "ObjectStoreCore/ObjectStorage.h"
#include "ObjectStoreCore/SyncAnswers.h"
#include "Sync/SyncMessage.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::ObjectStoreCore
{

/// How many records the broker refused are remembered for each device, so that they are not fetched again.
inline constexpr std::size_t REFUSED_RECORDS_MAX = 4096;
/// Of an event that waits, so many of the events it rests on are asked for by name (ADR-033), and so many in a round.
inline constexpr std::size_t RESTED_ON_NAMES_MAX = 16;
inline constexpr std::size_t RESTED_ON_ASKS_MAX = 256;
/// How often in a round an event that waits is fetched again together with what it rests on.
inline constexpr std::size_t RESTED_ON_AGAIN_MAX = 2;
/// How many items of a chain are fetched and committed together.
inline constexpr std::size_t ROUND_BATCH_ENTRIES_MAX = 64;
/// How many changes that were held back for versions without content go into one record, by count and by size
/// (ADR-130). More than a record's worth are taken in several, the last of which has the later version that is whole.
inline constexpr std::size_t ROUND_HELD_BACK_RECORD_CHANGES_MAX = 512;
inline constexpr std::size_t ROUND_HELD_BACK_RECORD_BYTES_MAX = std::size_t{1} << 20u;
/// How much of manifests, and of chunks that are not whole yet, a round holds in memory (AGENTS.md R16). One more
/// item may be begun below this, so the most is this and the largest item.
inline constexpr std::uint64_t ROUND_MANIFEST_BYTES_MAX = std::uint64_t{32} << 20u;
inline constexpr std::uint64_t ROUND_ITEM_BYTES_MAX = std::uint64_t{32} << 20u;
/// How often a round asks for the same thing again after it made progress, before it ends and leaves the rest to the
/// next one.
inline constexpr std::uint32_t ROUND_COMPARES_MAX = 4096;
inline constexpr std::uint32_t ROUND_LIST_PAGES_MAX = 4096;
inline constexpr std::uint32_t ROUND_PASSES_MAX = 4;

/// How far this store has read one list of another store.
struct ListCursor
{
  std::uint64_t start = 0;
  std::optional<Crypto::Hash256> before; // the record at start - 1
};

/// A change that sync holds back: of a version whose content the other store gave up. It is taken in the record that
/// takes the next version of its object that comes whole, so that the object goes from a value to a value (ADR-130).
struct HeldBackChange
{
  Crypto::Hash256 name{};
  Crypto::Hash256 object{};
  Crypto::Hash256 link{}; // the link it makes on its signer's chain, which is here before the change is taken
  std::vector<std::uint8_t> bytes;
};

/// What this store remembers of another between rounds. It is forgotten with the process, and then the lists are read
/// again from their beginning, by name.
struct PeerCursors
{
  ListCursor keyEvents;
  ListCursor credentials;
  std::set<Crypto::Hash256> refused;
  /// Key events the broker found spent as the log stood. They are not fetched from this device again until the log
  /// has gained an event that can change that, and then all of them are forgotten (ADR-033).
  std::set<Crypto::Hash256> spent;
  std::uint64_t startOverCount = 0; // how often the key events were to be read from the beginning again
  /// Changes held back, in the order they came. They outlive a round, and a stretch: the version that closes them may
  /// be far along its chain, or on another one, and a link that is often cut would otherwise never get there.
  std::vector<HeldBackChange> heldBack;
  std::size_t heldBackBytes = 0;

  /// The log gained an event that can make a spent one count: every key event is looked at again. So is every
  /// credential, since one whose device or root key the log did not know was set aside as spent too (ADR-076).
  void StartKeyEventsOver() noexcept
  {
    spent.clear();
    keyEvents = {};
    credentials = {};
    ++startOverCount;
  }

  [[nodiscard]] bool IsSetAside(const Crypto::Hash256& _name) const noexcept
  {
    return refused.contains(_name) || spent.contains(_name);
  }
};

/// A question for the other store, with the objects it is about as far as this store knows them.
struct AskPeer
{
  std::vector<Crypto::Hash256> objects; // in ascending order
  Sync::SyncRequest request;
};

using RoundAsk = std::variant<AskPeer, Encoding::TakeKeyEvents, Encoding::TakeCredentials, Encoding::TakeChain, Encoding::ReadSyncScope>;

class SyncRound
{
public:
  /// The round is with the store of `_peer`. The other three outlive it.
  SyncRound(const Crypto::Hash256& _peer, ObjectStorage& _storage, RecordPlaces& _places, PeerCursors& _cursors,
            const HistoryRule& _history = {}) noexcept;

  /// What to ask next. Nothing while an answer is awaited, while the store has no room for what the round holds, and
  /// once the round is over.
  [[nodiscard]] std::optional<RoundAsk> Next() noexcept;

  /// The other store's answer to the last question for it.
  void TakePeerAnswer(Sync::SyncAnswer _answer) noexcept;

  /// The identity broker's answer to the last question for it. One that is not *done* means that the broker vouches
  /// for nothing that was shown to it.
  void TakeBrokerAnswer(const Encoding::StoreToBrokerAnswer& _answer) noexcept;

  [[nodiscard]] bool IsOver() const noexcept;
  [[nodiscard]] bool AwaitsAnswer() const noexcept;
  /// Whether the other store answered what no store that keeps the rules answers.
  [[nodiscard]] bool HasPeerBroken() const noexcept;
  /// Whether anything was kept.
  [[nodiscard]] bool HasMadeProgress() const noexcept;
  /// An answer of this round came from the device while it was locked (ADR-144), or from whoever has its standing
  /// key. From here on the round never says that the other store's log was read to its end.
  void NoteNotBelieved() noexcept;
  /// Whether the store has no room for what the round would keep.
  [[nodiscard]] bool IsStoreFull() const noexcept;

  /// The versions the other device said stood long on it, in the answers taken since this was last called. Each was a
  /// version an answer could speak of; whether the device may speak at all is the caller's to check.
  [[nodiscard]] std::vector<Crypto::Hash256> TakeHeardStoodLong() noexcept;
  /// The objects that have gained changes since this was last asked.
  [[nodiscard]] std::set<Crypto::Hash256> TakeChangedObjects() noexcept;

private:
  enum class Phase : std::uint8_t
  {
    ListRecords,
    AwaitList,
    FetchRecords,
    AwaitRecords,
    JudgeRecords,
    AwaitVerdicts,
    ReadScope,
    AwaitScope,
    Compare,
    AwaitCompare,
    NextStretch,
    AwaitChain,
    StartBatch,
    AwaitChanges,
    FetchItems,
    AwaitItems,
    CommitBatch,
    Over
  };

  /// A change of the batch that is not in the store yet.
  struct BatchChange
  {
    Encoding::Change change;
    std::vector<std::uint8_t> bytes;
    Crypto::Hash256 object{};
    bool isManifestRead = false;
    std::vector<Crypto::Hash256> lackingChunks;
    std::vector<Crypto::Hash256> lackingEpochs; // the records of the epochs its manifest names
    bool isUndeliverable = false;               // the other store did not give what it leads to
    /// The other store gave this version's content up. The later version it named for it proves nothing, and is not kept.
    bool isGivenUp = false;
  };

  struct Assembling
  {
    Crypto::Hash256 change{};
    std::uint32_t itemBytes = 0;
    std::vector<std::uint8_t> bytes;
  };

  struct WholeItem
  {
    Encoding::ItemKind kind = Encoding::ItemKind::Chunk;
    Crypto::Hash256 name{};
    std::vector<std::uint8_t> bytes;
  };

  using ItemKey = std::pair<Sync::NeededKind, Crypto::Hash256>;

  // ── The two lists ──
  void StartList(Sync::RecordList _list) noexcept;
  [[nodiscard]] ListCursor& Cursor() noexcept;
  [[nodiscard]] RoundAsk AskList() noexcept;
  void TakeListed(Sync::RecordsListed& _listed) noexcept;
  [[nodiscard]] std::optional<RoundAsk> AskRecords() noexcept;
  void TakeFetched(Sync::RecordsFetched& _fetched) noexcept;
  [[nodiscard]] std::optional<RoundAsk> AskVerdicts() noexcept;
  void TakeVerdicts(std::span<const Encoding::RecordVerdict> _verdicts) noexcept;
  void AskForWhatItRestsOn(const Sync::FetchedRecord& _waiting) noexcept;
  void KeepRecord(const Sync::FetchedRecord& _record) noexcept;
  void FinishPage() noexcept;

  // ── The chains ──
  [[nodiscard]] RoundAsk AskCompare() noexcept;
  [[nodiscard]] std::optional<RoundAsk> PrepareStretch(const Sync::Stretch& _stretch) noexcept;
  void TakeChainVerdict(std::uint64_t _signedUpTo) noexcept;
  [[nodiscard]] std::optional<RoundAsk> StartBatch() noexcept;
  void TakeChanges(Sync::ChangesFetched& _fetched) noexcept;
  [[nodiscard]] std::optional<RoundAsk> AskItems() noexcept;
  void TakeItems(Sync::ItemsFetched& _fetched) noexcept;
  /// The change of the batch, if this round asked for a chunk by it; else null.
  [[nodiscard]] BatchChange* FindAskedForContent(const Crypto::Hash256& _change) noexcept;
  /// Notes that a version's content does not come. False, and nothing noted, unless each version of the object is its
  /// whole value.
  [[nodiscard]] bool GiveUp(BatchChange& _change) const noexcept;
  /// Whether taking this change leaves the object's value as it is, and that value whole: the change does not count
  /// for the object's order, as that of a removed device above its heir's start, and every head is here with its chunks.
  [[nodiscard]] bool LeavesAWholeValue(const BatchChange& _change) const noexcept;
  [[nodiscard]] bool IsHeldBack(const Crypto::Hash256& _change) const noexcept;
  /// Holds a change of the batch back. Where that takes room, another object's are forgotten, and where there is no
  /// other, this object's are taken as they are with the links in `_unit`. False if the round can't go on with the batch now.
  [[nodiscard]] bool HoldBack(Encoding::StoreCommit& _unit, const Encoding::ChainEntry& _entry, const BatchChange& _change) noexcept;
  /// Takes what was held back of an object, in records that begin with `_unit`, and with the last of them `_change`, a
  /// later version of the object that is whole. With no such change, they are taken as they are.
  [[nodiscard]] bool CommitHeldBack(Encoding::StoreCommit& _unit, const Crypto::Hash256& _object, const BatchChange* _change,
                                    std::vector<std::vector<std::uint8_t>> _manifests) noexcept;
  /// Whether an item that is whole, and is what its name says, is one this store keeps for the change it was asked for.
  [[nodiscard]] bool IsUsable(const ItemKey& _key, const Assembling& _item) const noexcept;
  void TakeWholeItem(const ItemKey& _key, Assembling& _item) noexcept;
  void ReadManifestOf(BatchChange& _change, const HeldManifest& _manifest) noexcept;
  void CutBatchAtUndeliverable() noexcept;
  [[nodiscard]] bool IsWaitingForRoom(Encoding::ItemKind _kind, const Crypto::Hash256& _name) const noexcept;
  /// False while the store has no room yet.
  [[nodiscard]] bool KeepWaitingItems() noexcept;
  void CommitBatch() noexcept;
  [[nodiscard]] bool CommitUnit(Encoding::StoreCommit& _unit, std::vector<std::vector<std::uint8_t>> _manifests) noexcept;
  void NoteExamined(const Crypto::Hash256& _device, const Encoding::ItemLink& _link) noexcept;
  void LeaveStretch() noexcept;
  void AfterStretches() noexcept;

  void NoteKept() noexcept;
  void BreakOff() noexcept;
  [[nodiscard]] const StoreIndex& Index() const noexcept;

  Crypto::Hash256 m_peer{};
  ObjectStorage& m_storage;
  RecordPlaces& m_places;
  PeerCursors& m_cursors;
  Phase m_phase = Phase::ListRecords;
  bool m_hasPeerBroken = false;
  bool m_hasMadeProgress = false;
  bool m_isStoreFull = false;
  bool m_isStalled = false;
  std::set<Crypto::Hash256> m_changedObjects;
  std::uint32_t m_passCount = 1;

  // The list that is being read.
  Sync::RecordList m_list = Sync::RecordList::KeyEvents;
  ListCursor m_listPlace;      // where the next page begins
  bool m_isCursorHeld = false; // a record before the page's end is neither here nor refused: the cursor stays
  bool m_hasNotYet = false;    // in any list of this pass
  std::uint32_t m_pageCount = 0;
  std::uint64_t m_pageStart = 0;
  bool m_isLastPage = false;
  bool m_hasReadLog = false; // the other store's key events, in this pass
  bool m_isBelieved = true;  // no answer of this round came from a locked device
  std::vector<Crypto::Hash256> m_page;
  std::vector<Crypto::Hash256> m_lacking;
  std::size_t m_lackingNext = 0;
  /// One for each name of m_lacking: not 0 where the name is fetched together with those of the same number, an event
  /// that waited and what it rests on, so that the broker is shown them in one question.
  std::vector<std::uint32_t> m_lackingGroups;
  std::uint32_t m_groupCount = 0;
  std::map<Crypto::Hash256, std::size_t> m_askedAgain; // how often an event that waited was asked for again, in this round
  std::size_t m_restedOnAskedCount = 0;                // in this round
  std::uint64_t m_startOverCount = 0;                  // of the cursors, when this list was begun
  std::vector<Crypto::Hash256> m_asked;
  std::vector<std::pair<Crypto::Hash256, Sync::FetchedRecord>> m_fetched;
  std::vector<std::pair<Crypto::Hash256, Sync::FetchedRecord>> m_shown; // to the broker, in the order of its verdicts

  // The chains.
  /// What the two devices share, as the broker said it after this round's credentials. Nothing until then.
  SharedObjects m_shared;
  std::uint32_t m_compareCount = 0;
  bool m_hasProgressSinceCompare = false;
  /// For a chain, the link up to which this round has been through what the other store offered.
  std::map<Crypto::Hash256, Encoding::ItemLink> m_examined;
  bool m_hasExaminedMore = false;
  bool m_hasProgressSinceLists = false;
  std::vector<Sync::Stretch> m_stretches;
  std::size_t m_stretchNext = 0;

  // The stretch that is being taken: the entries that are not whole here, as far as the broker vouches for them.
  Crypto::Hash256 m_device{};
  std::vector<Encoding::ChainEntry> m_entries;
  std::vector<bool> m_isOffered; // one per entry: a change that the other store gives
  std::vector<std::uint8_t> m_signatures;
  bool m_reachesSignature = false; // the entries go up to the link the signatures are over
  std::size_t m_entryNext = 0;
  std::size_t m_batchEnd = 0;
  std::map<Crypto::Hash256, BatchChange> m_changes;
  std::map<Crypto::Hash256, std::vector<std::uint8_t>> m_manifests;
  std::map<ItemKey, Assembling> m_assembling;
  std::vector<WholeItem> m_toKeep; // waiting for room
  std::set<Crypto::Hash256> m_triedComponents;
  std::vector<Sync::WantedPiece> m_wanted;
  /// Versions the other device said stood long on it, in answers taken since they were last asked for. No more than
  /// one answer holds: whoever runs the round takes them after each.
  std::vector<Crypto::Hash256> m_heardStoodLong;
  HistoryRule m_history;
};

} // namespace Neuron::ObjectStoreCore
