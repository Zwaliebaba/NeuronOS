// ObjectStoreCore/ObjectStorage.h
//
// The object store's one byte store and the index over it (ADR-054, ADR-055). Whatever is taken is in the index at
// once, so that the next writer is judged against it, and durable only later. Nobody may be told anything, not even
// what a read found, before all that was taken by then is durable: hence the receipts.
//
// There is one way back from a failure, and it is the one from a crash. Once this has failed the process ends, and the
// next one reads what is durable.
//
// The store has two names, and is under one of them (ADR-114). When too much of it is of no use any more it is written
// anew under the other name, from the index and not from the records, and the old one is removed. Only one of the two
// ever takes records: so where both are whole they hold the same, and the one that was written last is the store.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/StoreRecord.h"
#include "ObjectStoreCore/CommitJudge.h"
#include "ObjectStoreCore/DayCount.h"
#include "ObjectStoreCore/IndexRecords.h"
#include "ObjectStoreCore/ItemReading.h"
#include "ObjectStoreCore/StoreIndex.h"
#include "Platform/Event.h"
#include "Platform/Identifiers.h"
#include "Platform/Port.h"
#include "Platform/PortFault.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

namespace Neuron::ObjectStoreCore
{

/// How much may be taken and not yet handed to the port (AGENTS.md R16). It has room for the largest item several
/// times over; what comes on top of it is told Busy.
inline constexpr std::uint64_t WAITING_BYTES_MAX = std::uint64_t{64} << 20u;

/// The heads a broker has stated that are kept at once (AGENTS.md R16). They are forgotten together when there would be
/// more, and a broker states one again when a write of its own is refused for it.
inline constexpr std::size_t STATED_HEADS_MAX = 4096;

/// How old versions go, in numbers (ADR-130).
struct HistoryRule
{
  /// Whether this store notes how versions grow old and gives their content up. While it is off nothing of the kind
  /// is written, and what a store took from others without content is all there is of it.
  /// It says of the whole household whether old versions go. So while it is off a store that comes back from a backup
  /// takes a version whose content the backup lacks as missing, and not as gone.
  /// On in every store since 2026-12-28, by the owner's decision. A store counts from the day it was switched on there,
  /// so nothing goes before the period has run from then.
  bool isDroppingOn = true;
  /// After how many days of the store's own count a version that was replaced goes, and from how many days as the
  /// current one it stays for good.
  std::uint64_t periodDays = 90;

  /// How many changes of such versions sync holds back for one other store, and how large they may be together, until
  /// a later version of their object comes whole. Beyond either, another object's are forgotten and fetched again
  /// later. One object that passes a bound alone is taken as it is, and has no content here until its later version
  /// has come.
  std::size_t heldBackChangesMax = 16384;
  std::size_t heldBackBytesMax = std::size_t{16} << 20u;
};

/// When a store is written anew, in numbers (ADR-114).
struct RewriteRule
{
  /// A store smaller than this is left as it is: there is little to win.
  std::uint64_t storeBytesMin = std::uint64_t{64} << 20u;
  /// How much of the store has to be of no use, in hundredths.
  std::uint32_t deadPercentMin = 50;
  /// After a store was written anew, or could not be, it has to grow by this much before it is tried again.
  std::uint32_t growthPercent = 25;
  /// How long nothing may be taken while the last of it is written. A copy that needs longer is given up.
  std::uint64_t quietNanosecondsMax = 60'000'000'000;
  /// How long a copy may go without a record written. One that stands still longer is given up.
  std::uint64_t stallNanosecondsMax = 120'000'000'000;
  /// How much is copied in one turn before others have theirs.
  std::uint64_t turnBytesMax = std::uint64_t{16} << 20u;
};

/// How writing the store anew went, once it is over.
struct RewriteReport
{
  enum class Outcome : std::uint8_t
  {
    Done,       // the store is the new one
    NoRoom,     // the new one could not be written: the disk, or the port
    TooSlow,    // it stood still, or the last of it took longer than nothing may be taken for
    NotTheSame, // the new one would not have held what the old one holds: nothing was changed
    SpareInUse  // the other name could not be made empty, so nothing is written anew until the next start
  };
  Outcome outcome = Outcome::Done;
  std::uint64_t bytesBefore = 0;
  std::uint64_t bytesAfter = 0;
};

/// An epoch's record or a key grant, with which of the two it is.
using KeyRecord = std::pair<Encoding::ItemKind, std::vector<std::uint8_t>>;

/// Why this can't go on: the port, or what a record that was read says.
using StorageFailure = std::variant<Platform::PortFault, StoreFault>;

class ObjectStorage
{
public:
  /// The port outlives this.
  explicit ObjectStorage(Platform::Port& _port, std::uint64_t _heldBytesMax = HELD_BYTES_MAX, const RewriteRule& _rule = {},
                         const DayCountRule& _days = {}, const HistoryRule& _history = {}) noexcept;
  ~ObjectStorage();

  ObjectStorage(const ObjectStorage&) = delete;
  ObjectStorage& operator=(const ObjectStorage&) = delete;
  ObjectStorage(ObjectStorage&&) = delete;
  ObjectStorage& operator=(ObjectStorage&&) = delete;

  // ── The port's side ──

  /// Asks for the byte store under both its names. Their records follow as events, and then one of the two is the store:
  /// the whole one that was written last. A store that is damaged, or two of which none is whole, is a failure, whatever
  /// the other holds (ADR-112): nothing is fallen back to.
  void Open() noexcept;

  /// Takes an event of the port, whatever it is about.
  void Handle(const Platform::Event& _event) noexcept;

  /// Hands the port what waits, as far as it takes it, and asks for it to be made durable. One request is out at a
  /// time, so whatever is taken meanwhile shares the next.
  void WriteWaiting() noexcept;

  /// Whether every record has been read. Before that the index is not whole, and nothing may be asked of it.
  [[nodiscard]] bool IsOpen() const noexcept;

  [[nodiscard]] const std::optional<StorageFailure>& Failure() const noexcept;
  /// The name of the store that was damaged, if the failure is that, and whether the store under the other name is whole.
  /// By the rule above the whole one then holds everything the damaged one held.
  [[nodiscard]] std::string_view DamagedName() const noexcept;
  [[nodiscard]] bool IsOtherWhole() const noexcept;

  // ── Writing the store anew (ADR-114) ──

  /// Goes on with writing the store anew, or begins if the rule says so. True if there is more to do at once.
  [[nodiscard]] bool AdvanceRewrite(std::uint64_t _nowNanoseconds) noexcept;
  /// When to call AdvanceRewrite again at the latest, though no event came.
  [[nodiscard]] std::uint64_t RewriteWakeNanoseconds() const noexcept;
  /// Whether nothing is taken just now: the last of the new store is being written. KeepItem and Commit say
  /// TooMuchWaiting then, as when the port has no room. Reads go on.
  [[nodiscard]] bool IsQuiet() const noexcept;
  /// Whether the store is being written anew, from the first look at it until the old one or the copy is gone.
  [[nodiscard]] bool IsRewriting() const noexcept;

  /// Which device this store is of, as the broker says it. Until it is known the store counts as the decider of no
  /// object (ADR-130).
  void NoteSelf(const std::optional<Crypto::Hash256>& _self) noexcept;
  [[nodiscard]] const std::optional<Crypto::Hash256>& Self() const noexcept;
  /// How often the store became a new one while this process had it. Whenever it does, every item is in another place:
  /// a reading that was begun is of no use, and nothing of the new store has been read back.
  /// Counts the time that has passed, by the port's clocks as they are now, and keeps the count when that is due (ADR-130).
  /// Nothing is kept while nothing is taken; it is kept the next time.
  void CountDays(std::uint64_t _steadyNanoseconds, std::int64_t _wallNanoseconds) noexcept;
  /// The days counted so far. None before the first call above.
  [[nodiscard]] std::uint64_t Days() const noexcept;
  /// When the count is next to be kept, on the steady clock.
  [[nodiscard]] std::uint64_t DaysWakeNanoseconds() const noexcept;

  [[nodiscard]] std::uint64_t RewriteCount() const noexcept;

  // ── Grants that open ──

  /// The broker opened this grant, which is held. Known for as long as this process has the store, and not written: the
  /// broker opens it again after a start (ADR-117).
  void NoteOpenedGrant(const Crypto::Hash256& _grant, const Crypto::Hash256& _epoch, const Crypto::Hash256& _keyGroup) noexcept;
  /// How many were noted, so that whoever goes by them sees that there is another.
  [[nodiscard]] std::size_t OpenedGrantCount() const noexcept;
  /// A grant that gives this device the key: one it signed itself, or else one its broker opened. That a grant is held says
  /// nothing: whoever signed it may have wrapped anything (finding 46).
  [[nodiscard]] const Crypto::Hash256* FindGrantThatOpens(const Crypto::Hash256& _epoch, const Crypto::Hash256& _keyGroup,
                                                          const Crypto::Hash256& _self) const noexcept;

  /// How the last try went, once.
  [[nodiscard]] std::optional<RewriteReport> TakeRewriteReport() noexcept;
  /// What the records of the store come to, the ones not yet handed to the port among them.
  [[nodiscard]] std::uint64_t StoreBytes() const noexcept;

  // ── Taking ──

  /// Stores an item under the name its own bytes give it.
  [[nodiscard]] std::expected<Crypto::Hash256, Refusal> KeepItem(Encoding::ItemKind _kind, std::vector<std::uint8_t> _item) noexcept;

  /// Stores the manifests and then the commit, or nothing. What this device makes now is Own. What another device made
  /// and sync brought is Settled: it may stand anywhere on its signer's chain, and whatever of it is here already is
  /// passed over.
  ///
  /// `_keyRecords` are epochs' records and key grants that the commit puts on this device's chain. They are stored before
  /// it, as the manifests are, and each is one its reader takes.
  [[nodiscard]] std::expected<void, Refusal> Commit(const Encoding::StoreCommit& _commit, std::vector<std::vector<std::uint8_t>> _manifests,
                                                    CommitOrigin _origin, std::vector<KeyRecord> _keyRecords = {},
                                                    const InheritedHeads& _inheritedHeads = {}) noexcept;

  /// Where the order of an object ends that an heir decides, as this device's broker judges it (ADR-077). It is kept in
  /// memory alone, and a write that an heir makes here moves it. Nothing is checked of it: a head that the object has no
  /// such write for is not given to anybody.
  void StateOrderHead(const Crypto::Hash256& _object, const Crypto::Hash256& _head) noexcept;
  /// Who inherits from whom, which says whose writes move the heads (StoreIndex::StateHeirs).
  void StateHeirs(const std::vector<Encoding::DeviceHeir>& _heirs) noexcept;
  /// The changes of an object that nothing follows, or the one a broker stated in their place. Empty where no such
  /// object is held.
  [[nodiscard]] std::vector<Crypto::Hash256> HeadsFor(const Crypto::Hash256& _object) const noexcept;

  // ── Reading back ──

  /// Asks for the records that `_reading` lacks, as many at once as the port takes, and hands them to it as they come.
  /// Asked again for the same one, it goes on. It is one at a time, and outlives its reading or ends it with StopReading.
  void ReadFor(ItemReading& _reading) noexcept;
  void StopReading() noexcept;

  // ── Answering ──

  [[nodiscard]] const StoreIndex& Index() const noexcept;

  /// Everything taken so far. An answer that is made now may be given once IsDurable says so of this. It never goes
  /// down, and is no count of records: a store that was written anew has fewer.
  [[nodiscard]] std::uint64_t Receipt() const noexcept;
  [[nodiscard]] bool IsDurable(std::uint64_t _receipt) const noexcept;
  /// Whether a record of the store is durable, by the number the index has for it.
  [[nodiscard]] bool IsRecordDurable(std::uint64_t _record) const noexcept;
  /// How many of the store's records were read when it was opened, and every item among them held against its name. None
  /// of a store that was written anew since: its records were written and not read.
  [[nodiscard]] std::uint64_t OpenedCount() const noexcept;

  /// Ends this as for a record that can't be read: an item was read back and is not what its name says.
  void FailForItem() noexcept;

private:
  using Records = std::vector<std::vector<std::uint8_t>>;

  /// One of the two names while both are read.
  struct OpeningSide
  {
    std::string_view name;
    std::optional<Platform::StoreId> store;
    StoreIndex index;
    std::vector<Platform::RecordPlace> places;
    std::uint64_t bytes = 0;
    std::optional<std::uint64_t> recordCount; // once it was read to its end
    bool isDamaged = false;
  };

  enum class Rewriting : std::uint8_t
  {
    No,
    Marking,   // finding the chunks that changes name
    Opening,   // the other name is being opened, and has to be empty
    Items,     // items are copied while commits go on
    LastItems, // quiet: the items that came meanwhile
    Index,     // quiet: what the index holds beside items
    Closing,   // quiet: the last record is written and has to be durable. From here on there is no way back
    Removing,  // quiet: the new store is the store, and the old one has to be gone before it takes a record
    GivingUp   // what was written of the new one is being removed
  };

  /// How far a part of the copy got in a turn.
  enum class Step : std::uint8_t
  {
    Done,
    More,   // there is more to do at once, after others had their turn
    Waiting // for an event: a record that was asked for, or room at the port
  };

  /// A store that is being written, and the index of what it holds so far.
  struct Copy
  {
    explicit Copy(std::uint64_t _heldBytesMax) noexcept
      : index(_heldBytesMax)
    {
    }

    std::optional<Platform::StoreId> store;
    StoreIndex index;
    std::vector<Platform::RecordPlace> places;
    std::uint64_t bytes = 0;
    std::deque<std::vector<std::uint8_t>> waiting; // records the index has, which the port has not been handed
    std::uint64_t waitingBytes = 0;
    bool isFull = false;
    bool isFlushing = false;
    bool isFound = false; // a record was there when it was opened
    // Items. They are copied in the order they stand in the store: an object's epochs are listed as their records came,
    // and of two grants of one key the later one counts.
    std::vector<std::pair<std::uint64_t, std::pair<Encoding::ItemKind, Crypto::Hash256>>> pass; // by first record
    bool isPassMade = false;
    std::size_t passNext = 0;
    std::optional<std::pair<Encoding::ItemKind, Crypto::Hash256>> item; // the one that is being read
    ItemReading reading;
    std::uint64_t passCopiedCount = 0;
    std::uint32_t passCount = 0;
    // Index.
    bool isIndexBegun = false;
    std::optional<IndexRecords> records;
  };

  void Fail(const StorageFailure& _failure) noexcept;
  /// Whether the records may be queued, and whether what they bring, `_heldBytes`, may be held.
  [[nodiscard]] std::expected<void, StoreFault> CheckRoom(const Records& _records, std::uint64_t _heldBytes) const noexcept;
  void TakeReadRecord(std::uint64_t _record, bool _isForCopy, std::span<const std::uint8_t> _bytes) noexcept;
  void Queue(Records _records) noexcept;
  /// Asks for what a reading lacks, as far as the port takes it. Of `_askCountMax` asked at once it asks no more.
  void AskFor(ItemReading& _reading, bool _isForCopy, std::size_t _askCountMax) noexcept;

  // Opening (ObjectStorage.cpp).
  void HandleOpening(const Platform::Event& _event) noexcept;
  void Choose() noexcept;

  // Writing anew (ObjectStorageRewrite.cpp).
  void HandleCopy(const Platform::Event& _event) noexcept;
  [[nodiscard]] bool IsRewriteDue() const noexcept;
  void BeginCopy() noexcept;
  /// Hands the port what waits for the new store. False if the copy was given up over it.
  [[nodiscard]] bool WriteCopyWaiting() noexcept;
  /// Takes a record into the new store and its index. False if the copy was given up over it.
  [[nodiscard]] bool AddToCopy(const Encoding::StoreCommit& _commit) noexcept;
  [[nodiscard]] bool AddToCopy(std::vector<std::uint8_t> _record) noexcept;
  /// Each goes on with its part, for about `_turnBytes` at most. Waiting also if the copy was given up.
  [[nodiscard]] Step CopyItems(std::uint64_t& _turnBytes) noexcept;
  [[nodiscard]] Step CopyIndex(std::uint64_t& _turnBytes) noexcept;
  [[nodiscard]] bool ShouldCopy(Encoding::ItemKind _kind, const HeldItem& _item) const noexcept;
  void BecomeTheCopy() noexcept;
  void GiveUp(RewriteReport::Outcome _outcome) noexcept;
  void EndRewrite(RewriteReport::Outcome _outcome) noexcept;

  Platform::Port& m_port;
  std::uint64_t m_heldBytesMax;
  RewriteRule m_rule;
  std::optional<Platform::StoreId> m_store;
  std::string_view m_name = Encoding::OBJECT_STORE_NAME;
  std::string_view m_otherName = Encoding::OBJECT_STORE_OTHER_NAME;
  std::optional<StorageFailure> m_failure;
  std::string_view m_damagedName;
  bool m_isOtherWhole = false;
  StoreIndex m_index;
  std::map<Crypto::Hash256, Crypto::Hash256> m_statedHeads;                              // by object
  std::map<std::pair<Crypto::Hash256, Crypto::Hash256>, Crypto::Hash256> m_openedGrants; // by epoch and key group
  /// Both names, until one of them is the store.
  std::unique_ptr<std::array<OpeningSide, 2>> m_opening;
  /// A store that is being removed: the one that lost at opening, the old one, or a copy that was given up.
  std::optional<Platform::StoreId> m_removal;
  bool m_isOpen = false;
  bool m_isFull = false;
  bool m_isFlushing = false;
  std::deque<std::vector<std::uint8_t>> m_waiting;
  std::uint64_t m_waitingBytes = 0;
  // Counts of records from the store's first on: read at opening, taken here, handed to the port, and durable.
  std::uint64_t m_openedCount = 0;
  std::uint64_t m_takenCount = 0;
  std::uint64_t m_writtenCount = 0;
  std::uint64_t m_durableCount = 0;
  /// What a receipt is more than a count of records: what writing the store anew took away.
  std::uint64_t m_receiptBase = 0;
  std::uint64_t m_storeBytes = 0;
  /// Where each record the port was handed is, in their order: record number 1 first.
  std::vector<Platform::RecordPlace> m_places;
  ItemReading* m_reading = nullptr;
  /// The records asked of the port, which gives them in this order, and whether each is for the copy.
  std::deque<std::pair<std::uint64_t, bool>> m_askedRecords;

  // Writing anew.
  Rewriting m_rewriting = Rewriting::No;
  std::unique_ptr<Copy> m_copy;
  std::uint64_t m_rewriteCount = 0;

  // The days this store counts (ADR-130), from the first turn after it opened.
  DayCountRule m_daysRule;
  std::uint64_t m_periodDays; // of HistoryRule: the judge holds it against a version that is given up
  std::optional<Crypto::Hash256> m_self;
  std::optional<DayCount> m_days;
  std::optional<RewriteReport> m_report;
  RewriteReport::Outcome m_givenUpFor = RewriteReport::Outcome::Done;
  bool m_isSpareFree = true;
  bool m_isMarked = false; // every change that is held has marked the chunks it names
  std::optional<Crypto::Hash256> m_markedThrough;
  /// Chunks in later records than this were stored while this process had the store.
  std::uint64_t m_lifeAfter = 0;
  /// The store is not written anew before it is this large.
  std::uint64_t m_rewriteFromBytes = 0;
  std::uint64_t m_bytesBefore = 0;
  std::uint64_t m_nowNanoseconds = 0;
  std::uint64_t m_progressNanoseconds = 0; // when the copy last got a record written
  std::uint64_t m_quietSinceNanoseconds = 0;
};

} // namespace Neuron::ObjectStoreCore
