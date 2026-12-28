// Sync/SyncMessage.h
//
// What one object store says to another (ADR-062). A store asks, and the other answers: the identity broker carries
// the two as bytes it can't read (Encoding/BrokerStoreCalls.h, CarrySync and ServeSync), over the session between the
// two machines.
//
// Every request is a question about what the answerer holds, and no request changes anything at the answerer. So one
// that arrives twice, late or after a later one does no harm, and an answer that is lost is asked for again. The asker
// believes nothing an answer says: whatever it keeps is named by its own hash, or is on a signing chain whose end the
// identity broker has checked the signature of (ADR-063).
//
// These records leave the machine, so a layout here changes only with a new version.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/Change.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/Keys.h"
#include "Encoding/ServiceAnswer.h"
#include "Encoding/SigningChain.h"
#include "Encoding/StoreRecord.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Sync
{

/// Version 2 (ADR-130) added what a statement says of content that its device does not vouch for, and the versions an
/// answer to a fetch of items says are given up. Version 3 (ADR-130) added the versions an answer says stood long on
/// the answering device. Version 4 (ADR-130) added the question to an object's deciding device of whether versions
/// stood long on it. No device ever ran an earlier version beside it, so only this one is read.
inline constexpr std::uint16_t SYNC_VERSION = 5;

/// The most one message has, which is what the identity broker carries for a store.
inline constexpr std::size_t SYNC_MESSAGE_BYTES_MAX = Encoding::SYNC_BYTES_MAX;

/// How full an answerer makes an answer before it adds nothing more. The last thing added may pass this, by no more
/// than the largest single thing an answer holds, so an answer stays below SYNC_MESSAGE_BYTES_MAX.
inline constexpr std::size_t ANSWER_FILL_BYTES = std::size_t{4} * 1024 * 1024;

/// The most of an item that travels in one answer. A larger item is asked for piece by piece.
inline constexpr std::size_t PIECE_BYTES_MAX = std::size_t{2} * 1024 * 1024;

/// A key event, a certificate, a token or a hosting decision, whichever is largest.
inline constexpr std::size_t RECORD_BYTES_MAX = Encoding::KEY_EVENT_BYTES_MAX;

inline constexpr std::size_t LISTED_NAMES_MAX = 4096;
inline constexpr std::size_t FETCHED_RECORDS_MAX = 64;
inline constexpr std::size_t STATED_CHAINS_MAX = 1024;
/// Enough to halve the way back from any number to 1.
inline constexpr std::size_t STATED_PLACES_MAX = 64;
inline constexpr std::size_t STATED_TIPS_MAX = 8;
inline constexpr std::size_t STRETCHES_MAX = 1024;
/// More than this are joined, two that are nearest first, into one that also covers what lies between (ADR-130).
inline constexpr std::size_t CONTENT_SPANS_MAX = 16;
/// As many as the identity broker takes of a chain at once (Encoding/BrokerStoreCalls.h, TakeChain).
inline constexpr std::size_t STRETCH_ITEMS_MAX = Encoding::SERVICE_LIST_MAX;
inline constexpr std::size_t FETCHED_CHANGES_MAX = 128;
inline constexpr std::size_t WANTED_PIECES_MAX = 64;

static_assert(ANSWER_FILL_BYTES + Encoding::SIGNATURE_RECORD_BYTES_MAX + RECORD_BYTES_MAX + std::size_t{64} * 1024 <
              SYNC_MESSAGE_BYTES_MAX);
static_assert(ANSWER_FILL_BYTES + PIECE_BYTES_MAX + std::size_t{64} * 1024 < SYNC_MESSAGE_BYTES_MAX);

// ── What a store asks ──

/// The two lists a store keeps in the order their records came, which never changes: a record stands after everything
/// it had seen.
enum class RecordList : std::uint8_t
{
  KeyEvents = 1,
  Credentials = 2
};

/// The names of the records in one of the answerer's lists, from a place in it on. The asker remembers how far it has
/// read each store's list. A store can be put back to an earlier state, and its list then has other records at the same
/// places: so the asker names the record it saw before `start`, and an answerer that has another one there, or none,
/// answers from the list's beginning.
struct ListRecords
{
  RecordList list = RecordList::KeyEvents;
  std::uint64_t start = 0;               // how many to pass over
  std::optional<Crypto::Hash256> before; // the record at start - 1 as the asker was told it; none exactly when start is 0

  bool operator==(const ListRecords&) const = default;
};

/// Records of one of the lists by name, with their signatures. The answer has those the answerer holds, in the order
/// they were asked for, as far as they fit.
struct FetchRecords
{
  RecordList list = RecordList::KeyEvents;
  std::vector<Crypto::Hash256> names; // at least one; in the order the asker wants them

  bool operator==(const FetchRecords&) const = default;
};

/// How many records a list has, and all their names folded together bit by bit. Two stores with the same records state
/// the same, in whatever order they came. It proves nothing and decides nothing: it only tells a store that the other
/// one may have something for it.
struct RecordDigest
{
  std::uint64_t count = 0;
  Crypto::Hash256 mix{};

  bool operator==(const RecordDigest&) const = default;
};

/// A place on a device's signing chain that the asker holds, with the items up to it and including it that the asker
/// has stored: a change with its manifest and chunks, or a key event. How many they are, and their names folded
/// together. Two stores that state the same for a place they share hold the same items up to it, so neither has
/// anything there for the other; and one that holds a link without what stands behind it states something else than
/// one that holds both.
struct StatedPlace
{
  std::uint64_t number = 0; // never zero
  Crypto::Hash256 link{};
  RecordDigest items; // at most `number` of them

  bool operator==(const StatedPlace&) const = default;
};

/// Numbers on one device's signing chain, from the first to the last.
struct NumberSpan
{
  std::uint64_t first = 0; // never zero
  std::uint64_t last = 0;  // not below the first

  bool operator==(const NumberSpan&) const = default;
};

/// What the asker holds of one device's signing chain.
struct ChainStatement
{
  Crypto::Hash256 device{};
  /// A link up to which the asker has, in this round, been through what the answerer offered, and wants nothing
  /// again. The answerer goes on after it where it holds that link. Number zero where the asker has none.
  Encoding::ItemLink from;
  /// Places on the one line the asker follows, from its end back: the end, then one, two, four, eight back and so on.
  /// In descending order of their numbers, and never empty.
  std::vector<StatedPlace> line;
  /// The ends of other branches the asker holds, where the device signed two items with one number.
  std::vector<StatedPlace> tips;
  /// Numbers on this chain inside which the asker vouches for no content (ADR-130): it holds a change there without
  /// the chunks of its version, or may. That its statement counts such a change says that the change is held and
  /// nothing more, so nobody lets go of content there on this device's word. In ascending order, and no two touch.
  std::vector<NumberSpan> withoutContent;

  bool operator==(const ChainStatement&) const = default;
};

/// Where the asker stands, and a question: what does the answerer hold of these chains, and of any other, that the
/// asker lacks? The statement is made only from what is durable at the asker.
struct CompareChains
{
  RecordDigest keyEvents;
  RecordDigest credentials;
  std::vector<ChainStatement> chains; // in ascending order of the devices' names, each once

  bool operator==(const CompareChains&) const = default;
};

/// Changes by name.
struct FetchChanges
{
  std::vector<Crypto::Hash256> names; // at least one

  bool operator==(const FetchChanges&) const = default;
};

/// What a change leads to and a store keeps by its hash.
enum class NeededKind : std::uint8_t
{
  Manifest = 1,  // the one a write names
  Chunk = 2,     // one that this manifest names
  Component = 3, // the one the creation of an active object names
  Epoch = 4      // the record of an epoch that this manifest names beside a chunk (ADR-072)
};

/// A piece of an item, asked for by the change that needs it. The answerer gives it only if that change is one it
/// holds and does lead to the item, so that nobody is given an item by guessing its hash, and so that the answerer can
/// say which object the bytes are of.
struct WantedPiece
{
  Crypto::Hash256 change{};
  NeededKind kind = NeededKind::Manifest;
  Crypto::Hash256 name{};
  std::uint32_t offsetBytes = 0;

  bool operator==(const WantedPiece&) const = default;
};

struct FetchItems
{
  std::vector<WantedPiece> wanted; // at least one

  bool operator==(const FetchItems&) const = default;
};

/// The most versions one question to a deciding device names: as many as one entry of a store has notes.
inline constexpr std::size_t ASKED_VERSIONS_MAX = 1024;

/// Asks the device that decides an object whether versions of it were its value there for the period or longer
/// (ADR-130). A device that is not the decider drops a version only on that device's own answer that it was not.
struct AskStood
{
  Crypto::Hash256 object{};
  std::vector<Crypto::Hash256> versions; // at least one, in ascending order, each once

  bool operator==(const AskStood&) const = default;
};

/// A request's kind is its place in this list, counted from 1. A new kind goes at the end, with a new version.
using SyncRequest = std::variant<ListRecords, FetchRecords, CompareChains, FetchChanges, FetchItems, AskStood>;

// ── What it is answered ──

struct RecordsListed
{
  std::uint64_t start = 0; // where these names begin: what was asked for, or zero
  std::vector<Crypto::Hash256> names;
  bool isLast = false; // the list had no more when this was answered

  bool operator==(const RecordsListed&) const = default;
};

enum class RecordKind : std::uint8_t
{
  KeyEvent = 1,
  WorkingKeyCertificate = 2,
  Token = 3,
  HostingDecision = 4,
  Approval = 5,
  Withdrawal = 6,
  TaskRegions = 7,
  AgentDelegation = 8
};

struct FetchedRecord
{
  RecordKind kind = RecordKind::KeyEvent;
  std::vector<std::uint8_t> record;
  std::vector<std::uint8_t> signatures; // the SignatureRecord over it, or empty where the answerer holds none

  bool operator==(const FetchedRecord&) const = default;
};

struct RecordsFetched
{
  std::vector<FetchedRecord> records;

  bool operator==(const RecordsFetched&) const = default;
};

/// One item of a stretch. Its kind is in its link (ADR-129), so an answerer that says another kind than the device
/// signed gives a stretch whose signature does not hold. Whether the answerer gives the item is beside it and proves
/// nothing: it holds the item and may send it to this asker. A change that is not given is still known to be a change,
/// which is what an heir has to know (ADR-077), and which tells a node that there is a change it may not have (ADR-118).
struct StretchItem
{
  Crypto::Hash256 name{};
  Encoding::LinkKind kind = Encoding::LinkKind::None;
  bool isGiven = false;

  bool operator==(const StretchItem&) const = default;
};

/// Items of one device's chain that follow each other, ending at a link the answerer holds a signature over. The
/// links are worked out from the names (Encoding/SigningChain.h, FollowChain), so a stretch that is not the device's
/// ends at a link the signature is not over.
struct Stretch
{
  Crypto::Hash256 device{};
  Encoding::ItemLink start;             // the link the first of them follows
  std::vector<StretchItem> items;       // at least one
  std::vector<std::uint8_t> signatures; // the SignatureRecord over the last one's link

  bool operator==(const Stretch&) const = default;
};

struct ChainsCompared
{
  std::vector<Stretch> stretches;
  bool isLast = false; // nothing was left out for want of room

  bool operator==(const ChainsCompared&) const = default;
};

struct ChangesFetched
{
  std::vector<std::vector<std::uint8_t>> changes; // Change records: those the answerer holds, in the order asked for
  /// Versions that were their object's value on the answering device for the period after which old versions go, by
  /// its own count (ADR-130): each the version that a change of this answer came after. In ascending order, each
  /// once, and no more than there are changes. The asker keeps their content as long as that device's word stands.
  std::vector<Crypto::Hash256> stoodLong;

  bool operator==(const ChangesFetched&) const = default;
};

struct FetchedPiece
{
  Crypto::Hash256 change{};
  NeededKind kind = NeededKind::Manifest;
  Crypto::Hash256 name{};
  std::uint32_t itemBytes = 0;   // of the whole item
  std::uint32_t offsetBytes = 0; // as it was asked for
  std::vector<std::uint8_t> bytes;

  bool operator==(const FetchedPiece&) const = default;
};

/// A change among those asked by, whose version's content the answerer gave up for good (ADR-130), with the later
/// version of the same object that the answerer holds whole in its place. It proves nothing: the asker takes the change
/// without content only once it holds the later version whole itself.
struct GivenUpVersion
{
  Crypto::Hash256 change{};
  Crypto::Hash256 standsFor{}; // another change than this one

  bool operator==(const GivenUpVersion&) const = default;
};

struct ItemsFetched
{
  std::vector<FetchedPiece> pieces;
  std::vector<GivenUpVersion> givenUp; // in ascending order of the changes, each once
  /// Changes asked about whose versions stood long on the answering device, as in ChangesFetched. In ascending
  /// order, each once.
  std::vector<Crypto::Hash256> stoodLong;
  /// Changes asked about, of which a chunk that was asked for is not in the backup that answers in a lost device's place
  /// (ADR-083, ADR-130). A store never says it of itself. In ascending order, each once.
  std::vector<Crypto::Hash256> notInBackup;

  bool operator==(const ItemsFetched&) const = default;
};

/// What a device says of a version it was asked about (ADR-130).
enum class Stood : std::uint8_t
{
  NotKnown = 1, // it does not decide the object, or has no day of its own for this version: no answer
  Long = 2,     // it keeps the version for having been the value there for the period or longer
  NotLong = 3   // it wrote the version and a later one itself, and less than the period lies between the days it did
};

struct StoodAnswered
{
  std::vector<Stood> answers; // one for each version asked about, in their order

  bool operator==(const StoodAnswered&) const = default;
};

/// In the order of the requests.
using SyncAnswer = std::variant<RecordsListed, RecordsFetched, ChainsCompared, ChangesFetched, ItemsFetched, StoodAnswered>;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault> WriteSyncRequest(const SyncRequest& _request) noexcept;
[[nodiscard]] std::expected<SyncRequest, Encoding::EncodingFault> ReadSyncRequest(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault> WriteSyncAnswer(const SyncAnswer& _answer) noexcept;
[[nodiscard]] std::expected<SyncAnswer, Encoding::EncodingFault> ReadSyncAnswer(std::span<const std::uint8_t> _bytes) noexcept;

// ── What both ends work out the same way ──

/// The numbers of the places a statement names on a line that ends at `_lastNumber`: the last, then 1, 2, 4, 8 and so
/// on before it, down to 1. In descending order, and empty for an empty line.
[[nodiscard]] std::vector<std::uint64_t> PlacesToState(std::uint64_t _lastNumber) noexcept;

/// Folds one more record's name into a digest.
void AddToDigest(RecordDigest& _digest, const Crypto::Hash256& _name) noexcept;

/// The links the items of a stretch make, one for each, in order. None if a number would pass what a chain can have.
[[nodiscard]] std::optional<std::vector<Encoding::ItemLink>> LinksOf(const Stretch& _stretch) noexcept;

} // namespace Neuron::Sync
