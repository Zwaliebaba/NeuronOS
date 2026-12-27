// Encoding/StoreRecord.h
//
// What the object store's one byte store holds (ADR-054). The port frames and checks each record (ADR-025, ADR-035),
// and after a crash the store holds some number of them, in order, and none after one that is missing. So whatever a
// record needs stands before it, and what has to be there together is one record.
//
// There are two kinds of record. An item is bytes that never change and are named by their hash: a chunk, a manifest,
// a component, an epoch's record or a key grant, in one or more pieces. A commit is a list of entries that are all there after a crash or all
// absent: a change with the signature over it and the intent it carries out, or anything else a service has to know
// again after a restart.
//
// These records are kept, unlike those of the calls between services, some of whose parts they are made of. A change to
// such a part's layout is a new version here.
//
// The fixture tool writes these records and the object store reads them, so they are here and not in either.
#pragma once

#include "Crypto/Hash256.h"
#include "Crypto/HashKind.h"
#include "Encoding/Credentials.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/ServiceAnswer.h"
#include "Encoding/ServiceParts.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

/// The byte store's name on the port. One store, because only within one is an order kept through a crash.
inline constexpr std::string_view OBJECT_STORE_NAME = "Objects";

/// The name the store is written anew under, and the next time under the first again (ADR-114). A port can't give a
/// store another name, so there are two, and at any time one of them holds the store.
inline constexpr std::string_view OBJECT_STORE_OTHER_NAME = "Objects2";

inline constexpr std::uint16_t STORE_RECORD_VERSION = 1;

/// The most a port's byte store takes in one record. Whoever appends one holds the port's own number to this.
inline constexpr std::size_t STORE_RECORD_SIZE_MAX = std::size_t{4} * 1024 * 1024;

/// The largest item, which is what one answer of the object store has room for (Encoding/RuntimeStoreCalls.h).
inline constexpr std::size_t ITEM_BYTES_MAX = SERVICE_RECORD_BYTES_MAX - 1024;

/// What one piece carries. Every piece of an item but the last carries exactly this, so an item has one spelling.
inline constexpr std::size_t ITEM_PIECE_BYTES_MAX = STORE_RECORD_SIZE_MAX - 64;

inline constexpr std::size_t STORE_ENTRIES_MAX = 1024;

inline constexpr std::size_t DROPPED_CHUNKS_MAX = 4096;

inline constexpr std::size_t KEPT_SIGNATURES_MAX = 4096;

/// How many intents, and how many kept values, one entry forgets.
inline constexpr std::size_t FORGOTTEN_NAMES_MAX = 4096;

/// A day, which the part of one in a day count stays below (ADR-130).
inline constexpr std::uint64_t DAY_PART_NANOSECONDS_END = std::uint64_t{24} * 60 * 60 * 1'000'000'000;

/// What an item is, which is also the kind its name is taken with.
enum class ItemKind : std::uint8_t
{
  Chunk = 1,
  Manifest = 2,
  Component = 3,
  EpochRecord = 4, // how an object's key reaches its readers (Encoding/EpochRecord.h, ADR-072)
  KeyGrant = 5     // the same key for one more reader
};

[[nodiscard]] Crypto::HashKind HashKindOf(ItemKind _kind) noexcept;

/// Whether these bytes are an item of the kind as its own reader takes it. Nothing is asked of a component here, which
/// its verifier reads. A chunk of the first stage's null scheme is not a chunk (ADR-073).
[[nodiscard]] bool IsItemWellFormed(ItemKind _kind, std::span<const std::uint8_t> _item) noexcept;

/// The hash an item is named by.
[[nodiscard]] Crypto::Hash256 NameOfItem(ItemKind _kind, std::span<const std::uint8_t> _item) noexcept;

/// A piece of an item. Its pieces follow each other in the store with nothing between them. A first piece where
/// another item's next one was due says that a crash cut that item off: it is not there.
struct ItemPiece
{
  ItemKind kind = ItemKind::Chunk;
  std::uint32_t itemBytes = 0;   // of the whole item, which is never empty
  std::uint32_t offsetBytes = 0; // where this piece begins in it
  std::vector<std::uint8_t> bytes;

  bool operator==(const ItemPiece&) const = default;
};

/// A change, as its own record (Encoding/Change.h). It moves its object's head: that is not said a second time.
struct ChangeEntry
{
  std::vector<std::uint8_t> change;

  bool operator==(const ChangeEntry&) const = default;
};

struct KeyEventEntry
{
  std::vector<std::uint8_t> event;

  bool operator==(const KeyEventEntry&) const = default;
};

/// What a signature or a call names, and a device has to hold to judge it: a certificate, a token or a hosting decision.
struct CredentialEntry
{
  CredentialKind kind = CredentialKind::WorkingKeyCertificate;
  std::vector<std::uint8_t> credential;

  bool operator==(const CredentialEntry&) const = default;
};

/// A signature record. What it is over is in the store already, or earlier in the same commit.
struct SignatureEntry
{
  std::vector<std::uint8_t> signatures;

  bool operator==(const SignatureEntry&) const = default;
};

/// A link of a device's signing chain whose item is not in the store: the first send of a call, or an item of an object
/// this device does not hold.
struct ChainLinkEntry
{
  Crypto::Hash256 device{};
  ChainEntry link;

  bool operator==(const ChainLinkEntry&) const = default;
};

/// An intent this device has carried out, and what it answered.
struct ServedIntentEntry
{
  ServedIntent served;

  bool operator==(const ServedIntentEntry&) const = default;
};

/// Whose values these are. One service never sees another's.
enum class KeepingService : std::uint8_t
{
  Broker = 1,
  Runtime = 2
};

/// Bytes a service has to know again after a restart, under a name it chose. A later value replaces an earlier one, and
/// no value takes it away.
struct KeptValueEntry
{
  KeepingService service = KeepingService::Broker;
  Crypto::Hash256 name{};
  std::optional<std::vector<std::uint8_t>> value;

  bool operator==(const KeptValueEntry&) const = default;
};

/// Key events that are no longer here, with their signatures: the rules leave them out (ADR-033). A link that one had on a
/// chain stays. It is the only entry of its commit, and one of the same name may come again later.
struct DropKeyEventsEntry
{
  std::vector<Crypto::Hash256> names; // in ascending order, at least one

  bool operator==(const DropKeyEventsEntry&) const = default;
};

/// From here on this store may hold a version without its chunks: it is a cache device's (Design/Objects.md, "Where data
/// lives"; ADR-117). It is the only entry of its commit, and nothing takes it back.
struct CacheStoreEntry
{
  bool operator==(const CacheStoreEntry&) const = default;
};

/// Chunks that are no longer here, in a store that may lack them. The versions that name them stay. It is the only entry of
/// its commit, and a chunk of the same name may come again later.
struct DropChunksEntry
{
  std::vector<Crypto::Hash256> names; // in ascending order, at least one

  bool operator==(const DropChunksEntry&) const = default;
};

/// The first record of a store that is being written anew from another one (ADR-114). Until CopyWholeEntry follows, what
/// stands after it is part of a store and not one. It is the only entry of its commit.
struct CopyBegunEntry
{
  std::uint64_t generation = 0; // one more than that of the store it is written from, whose first has none and counts as 0

  bool operator==(const CopyBegunEntry&) const = default;
};

/// Everything the other store held stands before this record. It is the only entry of its commit, and the store goes on
/// after it like any other.
struct CopyWholeEntry
{
  std::uint64_t generation = 0;  // the one its store began with
  std::uint64_t recordCount = 0; // the records before this one

  bool operator==(const CopyWholeEntry&) const = default;
};

/// Signatures over links whose key events are no longer here, kept because nothing later on their chains is signed yet
/// (ADR-054, "Key events are dropped"). Only a store that was written anew says this: the drop that said it before is not
/// copied. It is the only entry of its commit.
struct ChainSignaturesKeptEntry
{
  std::vector<Crypto::Hash256> subjects; // links, in ascending order, at least one

  bool operator==(const ChainSignaturesKeptEntry&) const = default;
};

/// Served intents and kept values of the runtime's that are no longer here, with the latest end of any intent that this
/// device has forgotten (ADR-115). The mark and the forgetting are one entry, so neither is there without the other. The
/// mark never goes down. It is the only entry of its commit.
struct ForgetIntentsEntry
{
  std::uint64_t forgottenThroughSeconds = 0;
  std::vector<Crypto::Hash256> intents; // in ascending order, each ended by the mark
  std::vector<Crypto::Hash256> values;  // names of the runtime's kept values, in ascending order

  bool operator==(const ForgetIntentsEntry&) const = default;
};

/// The days this store has counted, and what it counts them by (ADR-130). Only the store itself says this, of its own
/// clocks. The count never goes down. It is the only entry of its commit.
struct DayCountEntry
{
  std::uint64_t dayCount = 0;
  std::uint64_t partNanoseconds = 0;        // counted time that is no whole day yet: less than a day
  std::uint64_t wallAtDayNanoseconds = 0;   // up to where nothing more is credited as time away
  std::uint64_t wallHighestNanoseconds = 0; // the highest wall clock the store ever saw

  bool operator==(const DayCountEntry&) const = default;
};

/// What a store notes of a version of an object whose old versions may go (ADR-130).
enum class VersionNoteKind : std::uint8_t
{
  BecameHead = 1,      // on this day of the store's count it took the version as its object's head
  CountBegan = 2,      // on this day the broker first said that the version may grow old; a later note takes this one's place
  CountStopped = 3,    // it no longer grows old: something above it is held or refused, or the head is not one, or not whole
  StoodLong = 4,       // it was current here for the period or longer, so its content stays for good
  StoodLongByWord = 5, // a device that sent it said so, and it is one of the versions kept on that device's word
  WithoutContent = 6,  // the change is taken, or will be, without its chunks: others gave it up, and it is still asked for
  GivenUp = 7,         // its content is given up here, by this store's own count
  WordPutOut = 8,      // a device's word for it no longer keeps it: the same device's later words took its place
  ContentIsHere = 9,   // its chunks have come after all, from a device that kept them: it is a version like any other again
  NotLongByWord = 10,  // the device that decides its object said that it did not stand long there, so it may go here
  WrittenHere = 11     // on this day this device wrote it, and the store took it from its own broker as its object's head
};

struct VersionNote
{
  Crypto::Hash256 version{}; // the change that made it
  VersionNoteKind kind = VersionNoteKind::BecameHead;
  std::uint64_t day = 0;                 // of BecameHead, CountBegan and WrittenHere; zero for every other kind
  std::optional<Crypto::Hash256> device; // of StoodLongByWord, WordPutOut and NotLongByWord, and of no other kind

  bool operator==(const VersionNote&) const = default;
};

inline constexpr std::size_t VERSION_NOTES_MAX = 1024;

/// Notes on versions, made by this device's store alone, of its own count and of what its broker told it (ADR-130).
///
/// `chunks` are no longer here: those that only the versions given up in this entry named. They are written down, so
/// that reading the store again never works out another set than the one that was dropped.
///
/// `identityTurn` is the broker's name for the judged log of key events as it stood (Crypto::HashKind::IdentityTurn),
/// where that is another one than was noted before. It is compared and never looked up: it names no event. With it every count begins again: no note of CountBegan
/// from before it stands.
///
/// It is the only entry of its commit, with one exception: notes that are all WithoutContent, with no chunks and no
/// turn, may stand first in the commit that brings those versions' changes.
struct VersionNotesEntry
{
  std::vector<VersionNote> notes;      // by version, then kind, then device, in ascending order, each once
  std::vector<Crypto::Hash256> chunks; // in ascending order; none unless a note here gives a version up
  std::optional<Crypto::Hash256> identityTurn;

  bool operator==(const VersionNotesEntry&) const = default;
};

/// Whether an entry of notes is one that may come with the changes it is about.
[[nodiscard]] bool ComesWithItsChanges(const VersionNotesEntry& _entry) noexcept;

/// An entry's kind is its place in this list, counted from 1. A new kind goes at the end, with a new version.
using StoreEntry = std::variant<ChangeEntry, KeyEventEntry, CredentialEntry, SignatureEntry, ChainLinkEntry, ServedIntentEntry,
                                KeptValueEntry, DropKeyEventsEntry, CacheStoreEntry, DropChunksEntry, CopyBegunEntry, CopyWholeEntry,
                                ChainSignaturesKeptEntry, ForgetIntentsEntry, DayCountEntry, VersionNotesEntry>;

/// Entries that count together or not at all, each after those it rests on.
struct StoreCommit
{
  std::vector<StoreEntry> entries;

  bool operator==(const StoreCommit&) const = default;
};

using StoreRecord = std::variant<ItemPiece, StoreCommit>;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteStoreRecord(const StoreRecord& _record) noexcept;
[[nodiscard]] std::expected<StoreRecord, EncodingFault> ReadStoreRecord(std::span<const std::uint8_t> _bytes) noexcept;

/// The records an item is stored as, in the order they are appended.
[[nodiscard]] std::expected<std::vector<std::vector<std::uint8_t>>, EncodingFault> WriteItem(ItemKind _kind,
                                                                                             std::span<const std::uint8_t> _item) noexcept;

} // namespace Neuron::Encoding
