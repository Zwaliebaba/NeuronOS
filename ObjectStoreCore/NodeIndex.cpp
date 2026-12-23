// ObjectStoreCore/NodeIndex.cpp
#include "pch.h"
#include "ObjectStoreCore/NodeIndex.h"
#include "Crypto/HashKind.h"

#include <algorithm>
#include <utility>

namespace Neuron::ObjectStoreCore
{

Crypto::Hash256 NameOfLogEvent(const Encoding::SignedRecord& _event) noexcept
{
  return Crypto::HashOf(Crypto::HashKind::KeyEvent, _event.record);
}

std::uint64_t NodeIndex::BytesOfEvent(const Encoding::SignedRecord& _event) noexcept
{
  return NODE_ITEM_ENTRY_BYTES + _event.record.size() + _event.signatures.size();
}

bool NodeIndex::TakeRecord(std::span<const std::uint8_t> _record, Platform::RecordPlace _place) noexcept
{
  const auto record = Encoding::ReadNodeRecord(_record);
  return record && Take(*record, _place);
}

bool NodeIndex::Take(const Encoding::NodeRecord& _record, Platform::RecordPlace _place) noexcept
{
  if (const auto* piece = std::get_if<Encoding::NodeItemPiece>(&_record))
  {
    return TakePiece(*piece, _place);
  }
  // Whatever else comes ends an item that was not whole: a crash cut it off, and it is not there.
  m_unfinished.reset();
  if (const auto* sent = std::get_if<Encoding::NodeItemSent>(&_record))
  {
    return TakeSent(*sent);
  }
  if (const auto* event = std::get_if<Encoding::NodeLogEvent>(&_record))
  {
    return TakeEvent(*event);
  }
  return TakeDrop(std::get<Encoding::NodeLogDrop>(_record));
}

bool NodeIndex::TakePiece(const Encoding::NodeItemPiece& _piece, Platform::RecordPlace _place) noexcept
{
  if (_piece.offsetBytes == 0)
  {
    m_unfinished =
      Unfinished{.holding = _piece.holding, .item = _piece.item, .itemBytes = _piece.itemBytes, .nextOffsetBytes = 0, .pieces = {}};
  }
  else if (!m_unfinished || m_unfinished->holding != _piece.holding || m_unfinished->item != _piece.item ||
           m_unfinished->itemBytes != _piece.itemBytes || m_unfinished->nextOffsetBytes != _piece.offsetBytes)
  {
    return false; // a later piece is written only after the one before it
  }
  Unfinished& unfinished = *m_unfinished;
  unfinished.pieces.push_back(_place);
  unfinished.nextOffsetBytes += static_cast<std::uint32_t>(_piece.bytes.size());
  if (unfinished.nextOffsetBytes < unfinished.itemBytes)
  {
    return true;
  }
  if (m_holdings.size() >= NODE_HOLDINGS_MAX && !m_holdings.contains(unfinished.holding))
  {
    return false;
  }
  NodeHolding& holding = m_holdings[unfinished.holding];
  if (const auto [held, isNew] = holding.items.try_emplace(unfinished.item); isNew)
  {
    held->second.itemBytes = unfinished.itemBytes;
    held->second.pieces = std::move(unfinished.pieces);
    m_itemBytes += NODE_ITEM_ENTRY_BYTES;
  }
  m_unfinished.reset();
  return true;
}

bool NodeIndex::TakeSent(const Encoding::NodeItemSent& _sent) noexcept
{
  const auto holding = m_holdings.find(_sent.holding);
  if (holding == m_holdings.end())
  {
    return false;
  }
  const auto held = holding->second.items.find(_sent.item);
  if (held == holding->second.items.end())
  {
    return false; // its pieces come before it
  }
  NodeHeldItem& item = held->second;
  const auto place = std::ranges::lower_bound(item.senders, _sent.sender);
  if (place != item.senders.end() && *place == _sent.sender)
  {
    return true;
  }
  // The first to send an item pays for it, and everybody after that for the note that it sent it too.
  const bool isFirst = item.senders.empty();
  holding->second.usedBytes[_sent.sender] += isFirst ? NODE_ITEM_ENTRY_BYTES + item.itemBytes : NODE_SENT_ENTRY_BYTES;
  m_machineBytes[_sent.sender] += isFirst ? NODE_ITEM_ENTRY_BYTES + NODE_SENT_ENTRY_BYTES : NODE_SENT_ENTRY_BYTES;
  item.senders.insert(place, _sent.sender);
  m_itemBytes += NODE_SENT_ENTRY_BYTES;
  return true;
}

bool NodeIndex::TakeEvent(const Encoding::NodeLogEvent& _event) noexcept
{
  if (m_holdings.size() >= NODE_HOLDINGS_MAX && !m_holdings.contains(_event.holding))
  {
    return false;
  }
  NodeHolding& holding = m_holdings[_event.holding];
  const Crypto::Hash256 name = NameOfLogEvent(_event.event);
  if (std::ranges::any_of(holding.log, [&name](const NodeHeldEvent& _held) { return _held.name == name; }))
  {
    return true;
  }
  holding.logBytes += BytesOfEvent(_event.event);
  holding.log.push_back({.name = name, .event = _event.event});
  return true;
}

bool NodeIndex::TakeDrop(const Encoding::NodeLogDrop& _drop) noexcept
{
  const auto holding = m_holdings.find(_drop.holding);
  if (holding == m_holdings.end())
  {
    return false;
  }
  std::uint64_t& logBytes = holding->second.logBytes;
  std::erase_if(holding->second.log,
                [&logBytes, &_drop](const NodeHeldEvent& _held)
                {
                  if (!std::ranges::binary_search(_drop.names, _held.name))
                  {
                    return false;
                  }
                  logBytes -= std::min(logBytes, BytesOfEvent(_held.event));
                  return true;
                });
  return true;
}

const NodeHolding* NodeIndex::FindHolding(const Crypto::Hash256& _holding) const noexcept
{
  const auto found = m_holdings.find(_holding);
  return found == m_holdings.end() ? nullptr : &found->second;
}

const NodeHeldItem* NodeIndex::FindItem(const Crypto::Hash256& _holding, const Encoding::NodeItemName& _item) const noexcept
{
  const NodeHolding* holding = FindHolding(_holding);
  if (holding == nullptr)
  {
    return nullptr;
  }
  const auto found = holding->items.find(_item);
  return found == holding->items.end() ? nullptr : &found->second;
}

bool NodeIndex::WasSentBy(const NodeHeldItem& _item, const Crypto::Hash256& _sender) noexcept
{
  return std::ranges::binary_search(_item.senders, _sender);
}

std::uint64_t NodeIndex::UsedBytes(const Crypto::Hash256& _holding, const Crypto::Hash256& _sender) const noexcept
{
  const NodeHolding* holding = FindHolding(_holding);
  if (holding == nullptr)
  {
    return 0;
  }
  const auto found = holding->usedBytes.find(_sender);
  return found == holding->usedBytes.end() ? 0 : found->second;
}

bool NodeIndex::HasRoomForHolding(const Crypto::Hash256& _holding) const noexcept
{
  return m_holdings.size() < NODE_HOLDINGS_MAX || m_holdings.contains(_holding);
}

bool NodeIndex::HasRoomForItem(const Crypto::Hash256& _sender) const noexcept
{
  const std::uint64_t cost = NODE_ITEM_ENTRY_BYTES + NODE_SENT_ENTRY_BYTES;
  const auto machine = m_machineBytes.find(_sender);
  const std::uint64_t sent = machine == m_machineBytes.end() ? 0 : machine->second;
  return m_itemBytes <= NODE_ITEM_INDEX_BYTES_MAX - cost && sent <= NODE_MACHINE_INDEX_BYTES_MAX - cost;
}

bool NodeIndex::HasRoomForEvents(const Crypto::Hash256& _holding, std::uint64_t _bytes) const noexcept
{
  const NodeHolding* holding = FindHolding(_holding);
  const std::uint64_t held = holding == nullptr ? 0 : holding->logBytes;
  return _bytes <= NODE_LOG_BYTES_MAX && held <= NODE_LOG_BYTES_MAX - _bytes;
}

} // namespace Neuron::ObjectStoreCore
