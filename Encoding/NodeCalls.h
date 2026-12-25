// Encoding/NodeCalls.h
//
// What the identity broker of a storage node asks of the node's store, and the answer to each (ADR-082). The broker knows
// who asks and what that machine may do. The store knows what is kept. So each call says for which holding it is and,
// where it matters, which machine sent it, and the store decides nothing about either.
//
// One of these is the bytes of a ServeNode call (Encoding/BrokerStoreCalls.h).
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/ServedMachines.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/ServiceParts.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t NODE_CALL_VERSION = 1;
inline constexpr std::size_t NODE_CALL_BYTES_MAX = BACKUP_MESSAGE_BYTES_MAX + 1024;
inline constexpr std::size_t NODE_DROPPED_EVENTS_MAX = 1024;
/// The layers the rules put key events in (Rules/KeyEventLog.h). A node's store gives each its own room, so that events
/// of one layer can't keep out the event of the layer above that ends them.
inline constexpr std::uint8_t NODE_LOG_LAYER_COUNT = 4;

/// Which of these items the holding has and this machine sent.
struct NodeStoreHave
{
  Crypto::Hash256 holding{};
  Crypto::Hash256 sender{};
  std::vector<NodeItemName> items; // as NodeHave has them

  bool operator==(const NodeStoreHave&) const = default;
};

/// A piece from this machine, which may fill its room up to `roomBytes` and no further.
struct NodeStorePut
{
  Crypto::Hash256 holding{};
  Crypto::Hash256 sender{};
  std::uint64_t roomBytes = 0;
  NodePut put;

  bool operator==(const NodeStorePut&) const = default;
};

/// A piece of an item of the holding. With a sender, only of an item that machine sent.
struct NodeStoreGet
{
  Crypto::Hash256 holding{};
  std::optional<Crypto::Hash256> sender;
  NodeGet get;

  bool operator==(const NodeStoreGet&) const = default;
};

struct NodeStoreList
{
  Crypto::Hash256 holding{};
  NodeList list;

  bool operator==(const NodeStoreList&) const = default;
};

/// Key events the broker took into the holding's log, and those the log has no more use for. Either may be empty, not
/// both. They are kept and dropped together.
struct NodeStoreKeepLog
{
  Crypto::Hash256 holding{};
  std::vector<SignedRecord> events;     // each after those it rests on
  std::vector<std::uint8_t> layers;     // of each event, below NODE_LOG_LAYER_COUNT
  std::vector<Crypto::Hash256> dropped; // in ascending order

  bool operator==(const NodeStoreKeepLog&) const = default;
};

struct NodeStoreReadLog
{
  Crypto::Hash256 holding{};
  std::optional<Crypto::Hash256> after; // as NodeLogRead has it

  bool operator==(const NodeStoreReadLog&) const = default;
};

/// How much of a holding's room each of these machines has used, for the node's person to see which never stored
/// anything (ADR-131).
struct NodeStoreUsed
{
  Crypto::Hash256 holding{};
  std::vector<Crypto::Hash256> senders; // in ascending order, at most SERVED_MACHINES_MAX

  bool operator==(const NodeStoreUsed&) const = default;
};

/// A call's kind is its place in this list, counted from 1.
using NodeStoreCall =
  std::variant<NodeStoreHave, NodeStorePut, NodeStoreGet, NodeStoreList, NodeStoreKeepLog, NodeStoreReadLog, NodeStoreUsed>;

struct NodeLogKept
{
  NodeStatus status = NodeStatus::Done; // Done once it is durable, or NoRoom

  bool operator==(const NodeLogKept&) const = default;
};

struct NodeUsedAnswer
{
  NodeStatus status = NodeStatus::Done;
  std::vector<std::uint64_t> usedBytes; // of each sender, in the order they were asked

  bool operator==(const NodeUsedAnswer&) const = default;
};

/// An answer's kind is its place in this list, counted from 1, and is that of its call.
using NodeStoreAnswer =
  std::variant<NodeHaveAnswer, NodePutAnswer, NodeGetAnswer, NodeListAnswer, NodeLogKept, NodeLogReadAnswer, NodeUsedAnswer>;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteNodeStoreCall(const NodeStoreCall& _call) noexcept;
[[nodiscard]] std::expected<NodeStoreCall, EncodingFault> ReadNodeStoreCall(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteNodeStoreAnswer(const NodeStoreAnswer& _answer) noexcept;
[[nodiscard]] std::expected<NodeStoreAnswer, EncodingFault> ReadNodeStoreAnswer(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
