// Encoding/NodeRecord.h
//
// What a storage node's byte store holds (ADR-082). It is a store of its own, beside the object store's: a node judges
// nothing of what it keeps, so none of the object store's records fit it. The port frames and checks each record, and
// after a crash the store holds some number of them, in order.
//
// An item's pieces follow each other, and after them comes the record that says which machine sent it. An item that a
// crash cut off before that record is there for nobody.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/ServiceParts.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

/// The byte store's name on the port.
inline constexpr std::string_view NODE_STORE_NAME = "Node";
inline constexpr std::uint16_t NODE_RECORD_VERSION = 1;
inline constexpr std::size_t NODE_RECORD_BYTES_MAX = std::size_t{4} * 1024 * 1024;

/// A piece of an item, as large as a piece that is sent, so that one record answers one request for a piece.
struct NodeItemPiece
{
  Crypto::Hash256 holding{};
  NodeItemName item;
  std::uint32_t itemBytes = 0;
  std::uint32_t offsetBytes = 0;
  std::vector<std::uint8_t> bytes;

  bool operator==(const NodeItemPiece&) const = default;
};

/// A machine sent every byte of an item that the holding has. It comes after the item's pieces.
struct NodeItemSent
{
  Crypto::Hash256 holding{};
  Crypto::Hash256 sender{};
  NodeItemName item;

  bool operator==(const NodeItemSent&) const = default;
};

/// A key event of the holding's log, which the node's broker took.
struct NodeLogEvent
{
  Crypto::Hash256 holding{};
  SignedRecord event;
  std::uint8_t layer = 0; // the rules' layer of it, as the broker said: which part of the log's room it uses

  bool operator==(const NodeLogEvent&) const = default;
};

/// Key events the log has no more use for. One of the same name may come again later.
struct NodeLogDrop
{
  Crypto::Hash256 holding{};
  std::vector<Crypto::Hash256> names; // in ascending order, at least one

  bool operator==(const NodeLogDrop&) const = default;
};

/// A record's kind is its place in this list, counted from 1.
using NodeRecord = std::variant<NodeItemPiece, NodeItemSent, NodeLogEvent, NodeLogDrop>;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteNodeRecord(const NodeRecord& _record) noexcept;
[[nodiscard]] std::expected<NodeRecord, EncodingFault> ReadNodeRecord(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
