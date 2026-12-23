// ObjectStoreCore/NodeIndex.h
//
// What a storage node keeps, as its store knows it (ADR-082): for each holding the items, by name, with the machines that
// sent each and how much room each machine has used; and the holding's key events. The bytes of an item are in the
// byte store and not here, so a node may keep far more than its memory.
//
// Nothing here judges anything. An item is in the index because its bytes gave its name when it came, and a key event
// because the node's broker took it.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/NodeCalls.h"
#include "Encoding/NodeRecord.h"
#include "Encoding/ServiceParts.h"
#include "Platform/Identifiers.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::ObjectStoreCore
{

/// How many holdings a node keeps: as many as it has machines on its list (AGENTS.md R16).
inline constexpr std::size_t NODE_HOLDINGS_MAX = 16;
/// How much the index holds before the node takes nothing more: about what its maps need, and the key events whole. It
/// is 1 GiB in all, in parts that can't use each other up. Each holding has a part that only its key events use, so that
/// a removal is kept whatever else was sent. The rest is for items, and no machine has more than its share of it: a
/// machine that sends millions of tiny items fills its share and nobody else's.
inline constexpr std::uint64_t NODE_LOG_BYTES_MAX = std::uint64_t{16} << 20u; // of one holding
/// Of that, what the events of one of the rules' layers may use. A stolen root key can fill the layer of added devices;
/// the event that replaces the key is of another layer, and has room.
inline constexpr std::uint64_t NODE_LOG_LAYER_BYTES_MAX = NODE_LOG_BYTES_MAX / Encoding::NODE_LOG_LAYER_COUNT;
inline constexpr std::uint64_t NODE_ITEM_INDEX_BYTES_MAX = (std::uint64_t{1} << 30u) - NODE_HOLDINGS_MAX * NODE_LOG_BYTES_MAX;
inline constexpr std::uint64_t NODE_MACHINE_INDEX_BYTES_MAX = NODE_ITEM_INDEX_BYTES_MAX / 16; // as many as a list has machines
/// What an item counts for in the index and against its first sender's room, beside its bytes.
inline constexpr std::uint64_t NODE_ITEM_ENTRY_BYTES = 256;
/// What it costs a machine to have sent an item that was there already.
inline constexpr std::uint64_t NODE_SENT_ENTRY_BYTES = 64;

struct NodeHeldItem
{
  std::uint32_t itemBytes = 0;
  std::vector<Platform::RecordPlace> pieces; // in order, each but the last of NODE_PIECE_BYTES_MAX
  std::vector<Crypto::Hash256> senders;      // the machines that sent every byte of it, in ascending order
};

struct NodeHeldEvent
{
  Crypto::Hash256 name{};
  Encoding::SignedRecord event;
  std::uint8_t layer = 0;
};

struct NodeHolding
{
  std::map<Encoding::NodeItemName, NodeHeldItem> items;
  std::vector<NodeHeldEvent> log;                                       // in the order they came, each after those it rests on
  std::map<Crypto::Hash256, std::uint64_t> usedBytes;                   // by the machine that sent
  std::array<std::uint64_t, Encoding::NODE_LOG_LAYER_COUNT> logBytes{}; // what its key events count for, by layer
};

class NodeIndex
{
public:
  /// Takes a record of the byte store, as it is read again or as it is appended. False for one that does not read or does
  /// not fit what came before it: the store is then not one this build wrote.
  [[nodiscard]] bool TakeRecord(std::span<const std::uint8_t> _record, Platform::RecordPlace _place) noexcept;
  [[nodiscard]] bool Take(const Encoding::NodeRecord& _record, Platform::RecordPlace _place) noexcept;

  [[nodiscard]] const NodeHolding* FindHolding(const Crypto::Hash256& _holding) const noexcept;
  [[nodiscard]] const NodeHeldItem* FindItem(const Crypto::Hash256& _holding, const Encoding::NodeItemName& _item) const noexcept;
  /// Whether this machine sent the item.
  [[nodiscard]] static bool WasSentBy(const NodeHeldItem& _item, const Crypto::Hash256& _sender) noexcept;
  [[nodiscard]] std::uint64_t UsedBytes(const Crypto::Hash256& _holding, const Crypto::Hash256& _sender) const noexcept;

  /// Whether a holding of this name is there or may still begin.
  [[nodiscard]] bool HasRoomForHolding(const Crypto::Hash256& _holding) const noexcept;
  /// Whether one more item may be held that this machine is the first to send.
  [[nodiscard]] bool HasRoomForItem(const Crypto::Hash256& _sender) const noexcept;
  /// Whether the holding's log may take these events once those names are dropped from it. `_layers` has one for each.
  [[nodiscard]] bool HasRoomForEvents(const Crypto::Hash256& _holding, std::span<const Encoding::SignedRecord> _events,
                                      std::span<const std::uint8_t> _layers, std::span<const Crypto::Hash256> _dropped) const noexcept;
  /// What a key event counts for in a holding's log.
  [[nodiscard]] static std::uint64_t BytesOfEvent(const Encoding::SignedRecord& _event) noexcept;

private:
  /// An item's pieces so far, while its last has not come.
  struct Unfinished
  {
    Crypto::Hash256 holding{};
    Encoding::NodeItemName item;
    std::uint32_t itemBytes = 0;
    std::uint32_t nextOffsetBytes = 0;
    std::vector<Platform::RecordPlace> pieces;
  };

  [[nodiscard]] bool TakePiece(const Encoding::NodeItemPiece& _piece, Platform::RecordPlace _place) noexcept;
  [[nodiscard]] bool TakeSent(const Encoding::NodeItemSent& _sent) noexcept;
  [[nodiscard]] bool TakeEvent(const Encoding::NodeLogEvent& _event) noexcept;
  [[nodiscard]] bool TakeDrop(const Encoding::NodeLogDrop& _drop) noexcept;

  std::map<Crypto::Hash256, NodeHolding> m_holdings;
  std::optional<Unfinished> m_unfinished;
  std::uint64_t m_itemBytes = 0;                           // what all items and their senders count for
  std::map<Crypto::Hash256, std::uint64_t> m_machineBytes; // and what each machine's count for, over all holdings
};

/// The name a key event has in a holding's log.
[[nodiscard]] Crypto::Hash256 NameOfLogEvent(const Encoding::SignedRecord& _event) noexcept;

} // namespace Neuron::ObjectStoreCore
