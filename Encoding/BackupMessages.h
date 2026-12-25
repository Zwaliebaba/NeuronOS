// Encoding/BackupMessages.h
//
// What a machine says to a storage node, and the node's answer to each (ADR-082). A node keeps items under the hash that
// names them, each for one holding, and a holding's key-event log. Everything is a request to the node: it asks nobody
// anything.
//
// A request names no holding. The node knows it from who asks: a writer's is on the node's list, and a reader's is in
// the permission it showed.
//
// The session carries one of these as the bytes of a PeerBackup (Encoding/PeerMessages.h), and reads none of it.
#pragma once

#include "Crypto/Hash256.h"
#include "Crypto/HashKind.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/Keys.h"
#include "Encoding/ServiceParts.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t BACKUP_MESSAGE_VERSION = 1;
/// The largest request or answer. It has room for a piece and for a full list of names.
inline constexpr std::size_t BACKUP_MESSAGE_BYTES_MAX = std::size_t{4} * 1024 * 1024;
/// The largest item a node keeps: as large as the largest the object store holds.
inline constexpr std::size_t NODE_ITEM_BYTES_MAX = SERVICE_RECORD_BYTES_MAX;
/// What one piece carries. Every piece of an item but the last carries exactly this, so an item is sent in one way.
inline constexpr std::size_t NODE_PIECE_BYTES_MAX = std::size_t{2} * 1024 * 1024;
inline constexpr std::size_t NODE_ASKED_ITEMS_MAX = 1024;
inline constexpr std::size_t NODE_LISTED_NAMES_MAX = 4096;
inline constexpr std::size_t NODE_EVENTS_MAX = 64;
/// How long a permission to read may be good for (ADR-082).
inline constexpr std::uint64_t BACKUP_PERMIT_NANOSECONDS_MAX = std::uint64_t{72} * 3600 * 1'000'000'000;

/// What an item on a node is, which says the kind its name was taken with. The list is closed: a node keeps nothing
/// else, and checks of an item only that its bytes give its name.
enum class NodeItemKind : std::uint8_t
{
  Chunk = 1,
  Manifest = 2,
  Component = 3,
  EpochRecord = 4,
  KeyGrant = 5,
  Record = 6, // a record of a backup (Encoding/BackupRecords.h): what a device signed, with its signatures
  Head = 7,   // the head of a device's chain of backup manifests, which is what a restore begins with
  Change = 8, // a change, under the name it has everywhere (Encoding/Change.h)
  /// The private half of the recovery key, locked (Encoding/RecoveryKeyLocks.h). Only the backup node is sent it.
  RecoveryKeyLocks = 9
};

[[nodiscard]] Crypto::HashKind HashKindOf(NodeItemKind _kind) noexcept;
/// The hash a node keeps an item under.
[[nodiscard]] Crypto::Hash256 NameOfNodeItem(NodeItemKind _kind, std::span<const std::uint8_t> _item) noexcept;

struct NodeItemName
{
  NodeItemKind kind = NodeItemKind::Chunk;
  Crypto::Hash256 name{};

  auto operator<=>(const NodeItemName&) const = default;
};

// ── What is asked ──

/// Whether items are there. A writer is told so only of what it sent itself.
struct NodeHave
{
  std::vector<NodeItemName> items; // at least one, in ascending order, each once

  bool operator==(const NodeHave&) const = default;
};

/// A piece of an item. The pieces of one item come in order, the first at offset zero, and a first piece ends an item
/// of the same sender that was not whole. The item is kept once its last piece has come and its bytes give its name.
struct NodePut
{
  NodeItemName item;
  std::uint32_t itemBytes = 0;   // of the whole item, which is never empty
  std::uint32_t offsetBytes = 0; // where this piece begins in it
  std::vector<std::uint8_t> bytes;

  bool operator==(const NodePut&) const = default;
};

/// A piece of an item, from an offset on. A writer is given only what it sent itself.
struct NodeGet
{
  NodeItemName item;
  std::uint32_t offsetBytes = 0;

  bool operator==(const NodeGet&) const = default;
};

/// The names of a holding's items of one kind, in ascending order. For a reader only.
struct NodeList
{
  NodeItemKind kind = NodeItemKind::Head;
  std::optional<Crypto::Hash256> after; // the names above this one

  bool operator==(const NodeList&) const = default;
};

/// Key events for the holding's log, each after those it rests on. The node takes each as a device does.
struct NodeLogPut
{
  std::vector<SignedRecord> events; // at least one

  bool operator==(const NodeLogPut&) const = default;
};

/// The holding's key events, in the node's own order, each after those it rests on. For a reader only.
struct NodeLogRead
{
  /// The event the answer goes on after: the last one of the part before. A count would pass an event over when the
  /// node dropped one meanwhile. If the node no longer holds it, it says NotThere, and the reader begins again.
  std::optional<Crypto::Hash256> after;

  bool operator==(const NodeLogRead&) const = default;
};

/// A permission to read, with the signatures over it (BackupPermit below). The first thing a machine on no list says.
struct NodeShowPermit
{
  std::vector<std::uint8_t> permit;
  std::vector<std::uint8_t> signatures; // a SignatureRecord over its name

  bool operator==(const NodeShowPermit&) const = default;
};

/// That the machine was given the number of an identity that the node stores for (ADR-131; Encoding/RecoveryNumbers.h,
/// RecoveryProofOf). A machine on no list asks it before it has a permission, to learn the name of the identity. It is
/// answered only where the proof fits a holding, and otherwise as any machine the node does not serve: not at all.
struct NodeShowProof
{
  Crypto::Hash256 proof{};

  bool operator==(const NodeShowProof&) const = default;
};

/// A request's kind is its place in this list, counted from 1.
using NodeRequest = std::variant<NodeHave, NodePut, NodeGet, NodeList, NodeLogPut, NodeLogRead, NodeShowPermit, NodeShowProof>;

// ── What is answered ──

enum class NodeStatus : std::uint8_t
{
  Done = 1,
  NotThere,   // no such item, or none that this machine may be given
  NoRoom,     // the sender's room is full, or the node's
  WrongName,  // the bytes do not give the name
  OutOfPlace, // a piece that does not follow the one before it
  Busy,       // more is on its way than the node holds at once: later it will be taken
  NotAllowed, // this machine may not ask this
  TimeWrong,  // a permission whose time is not now by the node's clock
  Contested   // the identity is contested, and a root key is let in only together with the fallback key
};

struct NodeHaveAnswer
{
  std::vector<bool> isThere; // one for each item asked

  bool operator==(const NodeHaveAnswer&) const = default;
};

struct NodePutAnswer
{
  NodeStatus status = NodeStatus::Done;
  /// Where the next piece begins. With Done and the item's size, the item is kept, and durable.
  std::uint32_t nextOffsetBytes = 0;

  bool operator==(const NodePutAnswer&) const = default;
};

struct NodeGetAnswer
{
  NodeStatus status = NodeStatus::Done;
  std::uint32_t itemBytes = 0; // of the whole item
  std::vector<std::uint8_t> bytes;

  bool operator==(const NodeGetAnswer&) const = default;
};

struct NodeListAnswer
{
  NodeStatus status = NodeStatus::Done;
  std::vector<Crypto::Hash256> names; // in ascending order
  bool isLast = false;

  bool operator==(const NodeListAnswer&) const = default;
};

struct NodeLogPutAnswer
{
  NodeStatus status = NodeStatus::Done;
  std::vector<RecordVerdict> verdicts; // one for each event, and none unless Done

  bool operator==(const NodeLogPutAnswer&) const = default;
};

struct NodeLogReadAnswer
{
  NodeStatus status = NodeStatus::Done;
  std::vector<SignedRecord> events;
  bool isLast = false;

  bool operator==(const NodeLogReadAnswer&) const = default;
};

struct NodePermitAnswer
{
  /// Done; TimeWrong, Contested, or NotAllowed for a log the node can't judge whole, once a root key of the identity is
  /// known to have signed; Busy when too many read already. Anybody else is not answered at all.
  NodeStatus status = NodeStatus::Done;
  std::uint64_t nodeTimeNanoseconds = 0; // the node's clock, so that a wrong one can be seen

  bool operator==(const NodePermitAnswer&) const = default;
};

/// The most root keys a node names with an identity: those that stand as its log is judged, and a log names no more
/// than this (Encoding/KeyEvent.h, ROOT_KEYS_MAX).
inline constexpr std::size_t RECOVERY_ROOT_KEYS_MAX = 8;

/// The name of the identity whose number the machine showed that it knows, and the public halves of the root keys that
/// stand in the node's log of it. It lets nobody in: reading takes a permission as before. The machine checks the name
/// against the number itself. The root keys are checked by nobody and need not be: a security key does not say which key
/// it signed with, so whoever holds its signature tries it against each, and a false key fits none (ADR-131, ADR-146).
struct NodeProofAnswer
{
  Crypto::Hash256 identity{};
  std::vector<KeyGroup> rootKeys;

  bool operator==(const NodeProofAnswer&) const = default;
};

/// An answer's kind is its place in this list, counted from 1, and is that of its request.
using NodeAnswer = std::variant<NodeHaveAnswer, NodePutAnswer, NodeGetAnswer, NodeListAnswer, NodeLogPutAnswer, NodeLogReadAnswer,
                                NodePermitAnswer, NodeProofAnswer>;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteNodeRequest(const NodeRequest& _request) noexcept;
[[nodiscard]] std::expected<NodeRequest, EncodingFault> ReadNodeRequest(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteNodeAnswer(const NodeAnswer& _answer) noexcept;
[[nodiscard]] std::expected<NodeAnswer, EncodingFault> ReadNodeAnswer(std::span<const std::uint8_t> _bytes) noexcept;

// ── The permission to read ──

inline constexpr std::uint16_t BACKUP_PERMIT_VERSION = 1;
inline constexpr std::size_t BACKUP_PERMIT_BYTES_MAX = std::size_t{64} * 1024;

/// What a root key signs so that a machine that is no device may read a holding (ADR-082). It is good at one node, for
/// one machine and for a short time. Its name is taken as a BackupPermit, so a signature over it is one over nothing else.
struct BackupPermit
{
  Crypto::Hash256 identity{}; // whose holding
  Crypto::Hash256 node{};     // the name of the node's keys
  Crypto::Hash256 reader{};   // the name of the keys of the machine that may read
  std::uint64_t issuedAtNanoseconds = 0;
  std::uint64_t expiresAtNanoseconds = 0; // after issuedAt, and at most BACKUP_PERMIT_NANOSECONDS_MAX after it
  /// Where the fallback key signs beside a root key, as for a switch: the key itself, which the log has only the name of.
  std::optional<KeyGroup> fallbackKey;

  bool operator==(const BackupPermit&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBackupPermit(const BackupPermit& _permit) noexcept;
[[nodiscard]] std::expected<BackupPermit, EncodingFault> ReadBackupPermit(std::span<const std::uint8_t> _bytes) noexcept;
/// The hash a permission is signed over.
[[nodiscard]] Crypto::Hash256 NameOfBackupPermit(std::span<const std::uint8_t> _permit) noexcept;

} // namespace Neuron::Encoding
