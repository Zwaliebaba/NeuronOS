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

// ── The broker asks the store ──

struct CommitChange
{
  std::vector<std::uint8_t> change;
  std::vector<std::uint8_t> manifest; // empty for the change that creates an object, and for no other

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

using CommitEntry = std::variant<CommitChange, CommitKeyEvent, CommitCredentials, CommitSignatures, CommitLink, CommitServedIntent,
                                 CommitKeptValue, ForgetKeptValue>;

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

  bool operator==(const ServeSync&) const = default;
};

/// The change that created an object. The broker reads from it whose task the object is of and which device decides it,
/// before it gives a change to that object a number. *Rejected* with NotHere where the store does not hold it.
struct ReadCreation
{
  Crypto::Hash256 object{};

  bool operator==(const ReadCreation&) const = default;
};

using BrokerToStore =
  std::variant<CommitEntries, ReadKeyEvents, ReadStoredCredentials, ReadChain, ReadKeptValue, ListKeptValues, ServeSync, ReadCreation>;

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
  std::vector<Crypto::Hash256> objects; // in ascending order
  std::vector<std::uint8_t> message;

  bool operator==(const SyncServed&) const = default;
};

struct CreationRead
{
  std::vector<std::uint8_t> change; // a Change record, whose hash is the object's name

  bool operator==(const CreationRead&) const = default;
};

using BrokerToStoreAnswer = ServiceAnswer<std::variant<EntriesCommitted, KeyEventsRead, StoredCredentialsRead, ChainRead, KeptValueRead,
                                                       KeptValuesListed, SyncServed, CreationRead>>;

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

using StoreToBroker = std::variant<TakeKeyEvents, TakeCredentials, TakeChain, CarrySync>;

/// Whether the broker took a record. It says nothing of whether a key event counts, which later events may change.
enum class RecordVerdict : std::uint8_t
{
  Taken = 1,
  Refused = 2, // it does not read, or its signatures do not hold: it is not to be kept
  NotYet = 3   // it cites something the broker lacks: to be shown again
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

  bool operator==(const SyncCarried&) const = default;
};

using StoreToBrokerAnswer = ServiceAnswer<std::variant<KeyEventsTaken, CredentialsTaken, ChainTaken, SyncCarried>>;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBrokerToStore(const BrokerToStore& _request) noexcept;
[[nodiscard]] std::expected<BrokerToStore, EncodingFault> ReadBrokerToStore(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBrokerToStoreAnswer(const BrokerToStoreAnswer& _answer) noexcept;
[[nodiscard]] std::expected<BrokerToStoreAnswer, EncodingFault> ReadBrokerToStoreAnswer(std::span<const std::uint8_t> _bytes) noexcept;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteStoreToBroker(const StoreToBroker& _request) noexcept;
[[nodiscard]] std::expected<StoreToBroker, EncodingFault> ReadStoreToBroker(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteStoreToBrokerAnswer(const StoreToBrokerAnswer& _answer) noexcept;
[[nodiscard]] std::expected<StoreToBrokerAnswer, EncodingFault> ReadStoreToBrokerAnswer(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
