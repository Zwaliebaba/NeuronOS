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
#include "Encoding/NodeRecord.h"
#include "Encoding/ServiceParts.h"
#include "Platform/Identifiers.h"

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
/// How much the index holds before the node takes nothing more: about what its maps need, and the key events whole.
inline constexpr std::uint64_t NODE_INDEX_BYTES_MAX = std::uint64_t{1} << 30u;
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
};

struct NodeHolding
{
  std::map<Encoding::NodeItemName, NodeHeldItem> items;
  std::vector<NodeHeldEvent> log;                     // in the order they came, each after those it rests on
  std::map<Crypto::Hash256, std::uint64_t> usedBytes; // by the machine that sent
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
  /// Whether this much more may be held.
  [[nodiscard]] bool HasRoomFor(std::uint64_t _bytes) const noexcept;
  [[nodiscard]] std::uint64_t HeldBytes() const noexcept;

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
  std::uint64_t m_heldBytes = 0;
};

/// The name a key event has in a holding's log.
[[nodiscard]] Crypto::Hash256 NameOfLogEvent(const Encoding::SignedRecord& _event) noexcept;

} // namespace Neuron::ObjectStoreCore
