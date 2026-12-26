// Encoding/RuntimeStoreCalls.h
//
// The calls between the runtime and the object store (ADR-111). The store holds ciphertext and signed records, and
// says nothing about whether a change counts: the runtime asks the identity broker that.
//
// Every answer, to a read as well, is given only once what it rests on is durable, so no call asks about that. A write
// to an object is not here. It takes a number on this device's chain, so it goes through the broker.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/KeptCalls.h"
#include "Encoding/ServiceAnswer.h"
#include "Encoding/ServiceParts.h"
#include "Encoding/StoreRecord.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

/// A chunk, a manifest or a component. The largest component a store hands out in one answer is what fits.
inline constexpr std::size_t STORED_ITEM_BYTES_MAX = SERVICE_RECORD_BYTES_MAX - 1024;

/// How many objects one pinned task may name, and how many missing keys one answer.
inline constexpr std::size_t PINNED_OBJECTS_MAX = 16384;
inline constexpr std::size_t MISSING_KEYS_MAX = 64;

// ── The runtime asks the store ──

struct ReadObject
{
  Crypto::Hash256 object{};

  bool operator==(const ReadObject&) const = default;
};

/// The object's writes, in an order in which each comes after those it follows. The order is this store's own and
/// never changes, so a reader that comes back asks from where it stopped.
struct ReadChanges
{
  Crypto::Hash256 object{};
  std::uint64_t start = 0; // how many to pass over

  bool operator==(const ReadChanges&) const = default;
};

enum class StoredItemKind : std::uint8_t
{
  Chunk = 1,
  Manifest = 2,
  Component = 3
};

/// *Not available offline* where neither this store nor a device it reaches within the deadline holds it.
struct ReadItem
{
  StoredItemKind kind = StoredItemKind::Chunk;
  Crypto::Hash256 name{};
  Crypto::Hash256 object{}; // that it is wanted for, which decides what other devices may be asked

  bool operator==(const ReadItem&) const = default;
};

/// Stores a chunk that a version will name.
struct KeepChunk
{
  Crypto::Hash256 object{};
  std::vector<std::uint8_t> chunk; // as it is stored, encrypted

  bool operator==(const KeepChunk&) const = default;
};

/// Sets and forgets values of the runtime's in one durable step, which holds 4 MiB as a commit of the broker's does
/// (Encoding/BrokerStoreCalls.h).
struct CommitKeptValues
{
  std::vector<KeptValue> set;          // in ascending order of their names
  std::vector<Crypto::Hash256> forget; // in ascending order, and none that is set

  bool operator==(const CommitKeptValues&) const = default;
};

/// Whether an intent has been carried out here, and with which reply.
struct ReadServedIntent
{
  Crypto::Hash256 intent{};

  bool operator==(const ReadServedIntent&) const = default;
};

/// How much of an object each of these devices still lacks, as far as this store knows: what an app is shown as *not yet
/// synced*. The store does not know who hosts an object, so the runtime names the devices it cares about.
struct ReadSyncState
{
  Crypto::Hash256 object{};
  std::vector<Crypto::Hash256> devices; // at least one

  bool operator==(const ReadSyncState&) const = default;
};

/// The objects of one type that are here, whoever made them: how the workspace is found, which nothing else names. An
/// object being here says nothing about who may write it.
struct ListObjects
{
  std::uint32_t objectType = 0;
  std::optional<Crypto::Hash256> after; // the last name of the answer before

  bool operator==(const ListObjects&) const = default;
};

/// The objects that one unfinished task needs here: those it owns and the apps it uses.
struct PinnedTask
{
  Crypto::Hash256 task{};
  std::vector<Crypto::Hash256> objects; // in ascending order

  bool operator==(const PinnedTask&) const = default;
};

/// What is to stay on this device for when no other can be reached, in the place of what was stated before (Design/Objects.md,
/// "Where data lives"; ADR-117). The store keeps no record of it. Until it is stated after a start, nothing gives way.
struct StatePinned
{
  std::vector<PinnedTask> tasks;    // each once, the one that matters most first
  std::uint64_t pinnedBytesMax = 0; // of the chunks of all of them, on a cache device
  std::uint64_t recentBytesMax = 0; // of the other chunks there. What was used longest ago gives way

  bool operator==(const StatePinned&) const = default;
};

/// Whether a pinned task could be gone on with here if no other device were reachable. *Rejected* with NotHere where the
/// task was not stated as pinned.
struct ReadOfflineState
{
  Crypto::Hash256 task{};

  bool operator==(const ReadOfflineState&) const = default;
};

/// The served intents that had ended by a time, in the order of their names, and the mark: the latest end of any intent this
/// device has forgotten (ADR-115). With a time of zero it lists none and tells the mark, which the runtime reads at each
/// start before it serves a call.
struct ListServedIntents
{
  std::uint64_t endedBySeconds = 0;
  std::optional<Crypto::Hash256> after; // the last intent of the answer before

  bool operator==(const ListServedIntents&) const = default;
};

/// Forgets served intents and kept values of the runtime's, and moves the mark, in one record. *Rejected* with
/// IntentNotEnded, and nothing is forgotten, where an intent named ends after the mark given. A name that is not here is
/// passed over.
struct ForgetIntents
{
  std::uint64_t forgottenThroughSeconds = 0;
  std::vector<Crypto::Hash256> intents; // in ascending order
  std::vector<Crypto::Hash256> values;  // in ascending order

  bool operator==(const ForgetIntents&) const = default;
};

using RuntimeToStore =
  std::variant<ReadObject, ReadChanges, ReadItem, KeepChunk, CommitKeptValues, ReadServedIntent, ReadKeptValue, ListKeptValues,
               ReadSyncState, ListObjects, StatePinned, ReadOfflineState, ListServedIntents, ForgetIntents>;

struct ObjectRead
{
  std::vector<std::uint8_t> creation; // the Change that created it
  std::vector<Crypto::Hash256> heads; // the changes nothing follows yet, in ascending order; the creation at first
  std::uint64_t changeCount = 0;      // of its writes

  bool operator==(const ObjectRead&) const = default;
};

struct StoredVersion
{
  std::vector<std::uint8_t> change;
  std::vector<std::uint8_t> manifest;

  bool operator==(const StoredVersion&) const = default;
};

struct ChangesRead
{
  std::vector<StoredVersion> versions;
  bool isLast = false; // there were no more when this was answered

  bool operator==(const ChangesRead&) const = default;
};

struct ItemRead
{
  std::vector<std::uint8_t> bytes;

  bool operator==(const ItemRead&) const = default;
};

struct ChunkKept
{
  Crypto::Hash256 name{};

  bool operator==(const ChunkKept&) const = default;
};

struct KeptValuesCommitted
{
  bool operator==(const KeptValuesCommitted&) const = default;
};

struct ServedIntentRead
{
  std::optional<ServedIntent> served;

  bool operator==(const ServedIntentRead&) const = default;
};

/// A device lacks a change until its own store has said that it holds it. So a count may be too high while a device is
/// away, and is never too low. Zero is *synced*.
struct SyncStateRead
{
  std::uint64_t heldCount = 0;              // of the object's changes here, its creation among them; never zero
  std::vector<std::uint64_t> missingCounts; // of those, for each device in the order they were asked for

  bool operator==(const SyncStateRead&) const = default;
};

struct ObjectsListed
{
  std::vector<Crypto::Hash256> objects; // in ascending order
  bool isLast = false;

  bool operator==(const ObjectsListed&) const = default;
};

struct PinnedStated
{
  bool operator==(const PinnedStated&) const = default;
};

enum class OfflineState : std::uint8_t
{
  Ready = 1,      // everything the task needs is stored here, and was read back and is what its name says
  Arriving = 2,   // something is not here yet, or was not read back yet
  KeyMissing = 3, // everything is here, and the key of something was not handed to this device
  OverBudget = 4, // it does not fit beside the tasks before it, and nothing is fetched for it
  Unknown = 5     // this store has never heard of one of its objects
};

/// An epoch's key that this device has not been handed. The broker asks for it (Encoding/RuntimeBrokerCalls.h, FindEpoch).
struct MissingKey
{
  Crypto::Hash256 object{};
  Crypto::Hash256 epoch{};

  bool operator==(const MissingKey&) const = default;
};

/// True when it was made. OfflineStateChanged says when it may be no longer.
struct OfflineStateRead
{
  OfflineState state = OfflineState::Unknown;
  std::uint64_t neededCount = 0;       // manifests, chunks, epochs' records and key grants, as far as they are known
  std::uint64_t readyCount = 0;        // of those, how many are here and read back
  std::vector<MissingKey> missingKeys; // some of them; never empty when the state is KeyMissing

  bool operator==(const OfflineStateRead&) const = default;
};

struct EndedIntent
{
  Crypto::Hash256 intent{};
  std::uint64_t endsAtNanoseconds = 0;

  bool operator==(const EndedIntent&) const = default;
};

struct ServedIntentsListed
{
  std::uint64_t forgottenThroughSeconds = 0;
  std::vector<EndedIntent> intents; // in ascending order of their names
  bool isLast = false;

  bool operator==(const ServedIntentsListed&) const = default;
};

/// The mark as it is now: never lower than the one that was asked for.
struct IntentsForgotten
{
  std::uint64_t forgottenThroughSeconds = 0;

  bool operator==(const IntentsForgotten&) const = default;
};

using RuntimeToStoreAnswer = ServiceAnswer<
  std::variant<ObjectRead, ChangesRead, ItemRead, ChunkKept, KeptValuesCommitted, ServedIntentRead, KeptValueRead, KeptValuesListed,
               SyncStateRead, ObjectsListed, PinnedStated, OfflineStateRead, ServedIntentsListed, IntentsForgotten>>;

// ── The store asks the runtime ──

/// Another device's changes to this object have arrived. Told of every object, whether the runtime has it open or not.
struct ObjectChanged
{
  Crypto::Hash256 object{};
  std::uint64_t changeCount = 0;

  bool operator==(const ObjectChanged&) const = default;
};

/// A device has said that it holds changes to this object that it was not known to hold. Whoever shows the object's sync
/// state reads it again. A write made here is not told of: its commit was the runtime's own.
struct SyncStateChanged
{
  Crypto::Hash256 object{};

  bool operator==(const SyncStateChanged&) const = default;
};

/// A pinned task is ready for when there is no network, or is no longer. Whoever shows it reads its state again.
struct OfflineStateChanged
{
  Crypto::Hash256 task{};

  bool operator==(const OfflineStateChanged&) const = default;
};

using StoreToRuntime = std::variant<ObjectChanged, SyncStateChanged, OfflineStateChanged>;

struct ObjectChangeTaken
{
  bool operator==(const ObjectChangeTaken&) const = default;
};

struct SyncStateChangeTaken
{
  bool operator==(const SyncStateChangeTaken&) const = default;
};

struct OfflineStateChangeTaken
{
  bool operator==(const OfflineStateChangeTaken&) const = default;
};

using StoreToRuntimeAnswer = ServiceAnswer<std::variant<ObjectChangeTaken, SyncStateChangeTaken, OfflineStateChangeTaken>>;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRuntimeToStore(const RuntimeToStore& _request) noexcept;
[[nodiscard]] std::expected<RuntimeToStore, EncodingFault> ReadRuntimeToStore(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault>
WriteRuntimeToStoreAnswer(const RuntimeToStoreAnswer& _answer) noexcept;
[[nodiscard]] std::expected<RuntimeToStoreAnswer, EncodingFault> ReadRuntimeToStoreAnswer(std::span<const std::uint8_t> _bytes) noexcept;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteStoreToRuntime(const StoreToRuntime& _request) noexcept;
[[nodiscard]] std::expected<StoreToRuntime, EncodingFault> ReadStoreToRuntime(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault>
WriteStoreToRuntimeAnswer(const StoreToRuntimeAnswer& _answer) noexcept;
[[nodiscard]] std::expected<StoreToRuntimeAnswer, EncodingFault> ReadStoreToRuntimeAnswer(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
