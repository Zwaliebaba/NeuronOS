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

inline constexpr std::uint16_t STORE_RECORD_VERSION = 1;

/// The most a port's byte store takes in one record. Whoever appends one holds the port's own number to this.
inline constexpr std::size_t STORE_RECORD_SIZE_MAX = std::size_t{4} * 1024 * 1024;

/// The largest item, which is what one answer of the object store has room for (Encoding/RuntimeStoreCalls.h).
inline constexpr std::size_t ITEM_BYTES_MAX = SERVICE_RECORD_BYTES_MAX - 1024;

/// What one piece carries. Every piece of an item but the last carries exactly this, so an item has one spelling.
inline constexpr std::size_t ITEM_PIECE_BYTES_MAX = STORE_RECORD_SIZE_MAX - 64;

inline constexpr std::size_t STORE_ENTRIES_MAX = 1024;

inline constexpr std::size_t DROPPED_CHUNKS_MAX = 4096;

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

/// An entry's kind is its place in this list, counted from 1. A new kind goes at the end, with a new version.
using StoreEntry = std::variant<ChangeEntry, KeyEventEntry, CredentialEntry, SignatureEntry, ChainLinkEntry, ServedIntentEntry,
                                KeptValueEntry, DropKeyEventsEntry, CacheStoreEntry, DropChunksEntry>;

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
