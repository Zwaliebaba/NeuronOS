// Encoding/BackupLayouts.h
//
// The layouts that the records of a backup and of a storage node share (ADR-082): what a machine says to a node, what the
// node's broker asks of its store, and what that store keeps are made of the same parts.
//
// This header is for the .cpp files of Encoding. Whoever uses a record includes the record's own header.
#pragma once

#include "Encoding/BackupBook.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/RecoveryKeyLocks.h"
#include "Encoding/ServedMachines.h"
#include "Encoding/ServiceLayouts.h"
#include "Encoding/SharedLayouts.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace Neuron::Encoding
{

template <> struct LastNumber<LockSecretKind>
{
  static constexpr LockSecretKind VALUE = LockSecretKind::StandIn;
};

template <> struct LastNumber<NodeItemKind>
{
  static constexpr NodeItemKind VALUE = NodeItemKind::RecoveryKeyLocks;
};

template <> struct LastNumber<RecordVerdict>
{
  static constexpr RecordVerdict VALUE = RecordVerdict::Spent;
};

template <> struct LastNumber<NodeStatus>
{
  static constexpr NodeStatus VALUE = NodeStatus::Contested;
};

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeItemName>& _item) noexcept
{
  _archive.Enumerated(_item.kind);
  DescribeName(_archive, _item.name);
}

/// Items that are asked after together: at least one, in ascending order, each once.
template <class Archive>
void DescribeAskedItems(Archive& _archive, typename Archive::template Field<std::vector<NodeItemName>>& _items) noexcept
{
  NodeItemName previous{};
  bool isFirst = true;
  _archive.List(_items, 1, NODE_ASKED_ITEMS_MAX,
                [&_archive, &previous, &isFirst](auto& _item)
                {
                  Describe(_archive, _item);
                  _archive.Require(isFirst || previous < _item, EncodingFault::NotInOrder);
                  previous = _item;
                  isFirst = false;
                });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeHave>& _have) noexcept
{
  DescribeAskedItems(_archive, _have.items);
}

/// An item's size, and where a piece begins in it.
template <class Archive>
void DescribePlace(Archive& _archive, typename Archive::template Field<std::uint32_t>& _itemBytes,
                   typename Archive::template Field<std::uint32_t>& _offsetBytes) noexcept
{
  _archive.U32(_itemBytes);
  _archive.U32(_offsetBytes);
  _archive.Require(_itemBytes >= 1 && _itemBytes <= NODE_ITEM_BYTES_MAX, EncodingFault::SizeOutOfRange);
  _archive.Require(_offsetBytes < _itemBytes && _offsetBytes % NODE_PIECE_BYTES_MAX == 0, EncodingFault::SizeOutOfRange);
}

/// The bytes of the piece at that place: all that is left of the item, or a whole piece.
template <class Archive>
void DescribePiece(Archive& _archive, typename Archive::template Field<std::vector<std::uint8_t>>& _bytes, std::uint32_t _itemBytes,
                   std::uint32_t _offsetBytes) noexcept
{
  _archive.Bytes(_bytes, 1, NODE_PIECE_BYTES_MAX);
  const std::size_t leftBytes = _offsetBytes < _itemBytes ? std::size_t{_itemBytes} - _offsetBytes : 0;
  _archive.Require(_bytes.size() == std::min(leftBytes, NODE_PIECE_BYTES_MAX), EncodingFault::SizeOutOfRange);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodePut>& _put) noexcept
{
  Describe(_archive, _put.item);
  DescribePlace(_archive, _put.itemBytes, _put.offsetBytes);
  DescribePiece(_archive, _put.bytes, _put.itemBytes, _put.offsetBytes);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeGet>& _get) noexcept
{
  Describe(_archive, _get.item);
  _archive.U32(_get.offsetBytes);
  _archive.Require(_get.offsetBytes < NODE_ITEM_BYTES_MAX && _get.offsetBytes % NODE_PIECE_BYTES_MAX == 0, EncodingFault::SizeOutOfRange);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeList>& _list) noexcept
{
  _archive.Enumerated(_list.kind);
  _archive.Optional(_list.after, [&_archive](auto& _after) { DescribeName(_archive, _after); });
}

template <class Archive>
void DescribeEvents(Archive& _archive, typename Archive::template Field<std::vector<SignedRecord>>& _events, std::size_t _minCount) noexcept
{
  _archive.List(_events, _minCount, NODE_EVENTS_MAX, [&_archive](auto& _event) { Describe(_archive, _event); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeLogPut>& _put) noexcept
{
  DescribeEvents(_archive, _put.events, 1);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeLogRead>& _read) noexcept
{
  _archive.Optional(_read.after, [&_archive](auto& _after) { DescribeName(_archive, _after); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeShowPermit>& _shown) noexcept
{
  DescribeRecordBytes(_archive, _shown.permit, BACKUP_PERMIT_BYTES_MAX);
  DescribeRecordBytes(_archive, _shown.signatures, SIGNATURE_RECORD_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeShowProof>& _shown) noexcept
{
  DescribeName(_archive, _shown.proof);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeProofAnswer>& _answer) noexcept
{
  DescribeName(_archive, _answer.identity);
  _archive.List(_answer.rootKeys, 0, RECOVERY_ROOT_KEYS_MAX, [&_archive](auto& _key) { Describe(_archive, _key); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeHaveAnswer>& _answer) noexcept
{
  if constexpr (Archive::IS_READER)
  {
    std::vector<std::uint8_t> flags;
    _archive.List(flags, 1, NODE_ASKED_ITEMS_MAX,
                  [&_archive](auto& _flag)
                  {
                    _archive.U8(_flag);
                    _archive.Require(_flag <= 1, EncodingFault::UnknownNumber);
                  });
    _answer.isThere.assign(flags.size(), false);
    for (std::size_t index = 0; index < flags.size(); ++index)
    {
      _answer.isThere[index] = flags[index] == 1;
    }
  }
  else
  {
    std::vector<std::uint8_t> flags(_answer.isThere.size());
    for (std::size_t index = 0; index < flags.size(); ++index)
    {
      flags[index] = _answer.isThere[index] ? 1 : 0;
    }
    _archive.List(flags, 1, NODE_ASKED_ITEMS_MAX, [&_archive](auto& _flag) { _archive.U8(_flag); });
  }
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodePutAnswer>& _answer) noexcept
{
  _archive.Enumerated(_answer.status);
  _archive.U32(_answer.nextOffsetBytes);
  _archive.Require(_answer.nextOffsetBytes <= NODE_ITEM_BYTES_MAX, EncodingFault::SizeOutOfRange);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeGetAnswer>& _answer) noexcept
{
  _archive.Enumerated(_answer.status);
  _archive.U32(_answer.itemBytes);
  _archive.Bytes(_answer.bytes, 0, NODE_PIECE_BYTES_MAX);
  const bool isDone = _answer.status == NodeStatus::Done;
  _archive.Require(isDone == !_answer.bytes.empty() && isDone == (_answer.itemBytes != 0), EncodingFault::Contradiction);
  _archive.Require(_answer.itemBytes <= NODE_ITEM_BYTES_MAX && _answer.bytes.size() <= _answer.itemBytes, EncodingFault::SizeOutOfRange);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeListAnswer>& _answer) noexcept
{
  _archive.Enumerated(_answer.status);
  DescribeNames(_archive, _answer.names, 0, NODE_LISTED_NAMES_MAX);
  _archive.Flag(_answer.isLast);
  _archive.Require(_answer.status == NodeStatus::Done || (_answer.names.empty() && !_answer.isLast), EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeLogPutAnswer>& _answer) noexcept
{
  _archive.Enumerated(_answer.status);
  _archive.List(_answer.verdicts, 0, NODE_EVENTS_MAX, [&_archive](auto& _verdict) { _archive.Enumerated(_verdict); });
  _archive.Require((_answer.status == NodeStatus::Done) == !_answer.verdicts.empty(), EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeLogReadAnswer>& _answer) noexcept
{
  _archive.Enumerated(_answer.status);
  DescribeEvents(_archive, _answer.events, 0);
  _archive.Flag(_answer.isLast);
  _archive.Require(_answer.status == NodeStatus::Done || (_answer.events.empty() && !_answer.isLast), EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodePermitAnswer>& _answer) noexcept
{
  _archive.Enumerated(_answer.status);
  _archive.Require(_answer.status == NodeStatus::Done || _answer.status == NodeStatus::TimeWrong || _answer.status == NodeStatus::Contested,
                   EncodingFault::Contradiction);
  DescribeTime(_archive, _answer.nodeTimeNanoseconds);
}

template <> struct LastNumber<MachineRight>
{
  static constexpr MachineRight VALUE = MachineRight::Read;
};

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ServedMachine>& _entry) noexcept
{
  Describe(_archive, _entry.keys);
  DescribeName(_archive, _entry.holding);
  _archive.Enumerated(_entry.right);
  _archive.U64(_entry.roomBytes);
  _archive.U64(_entry.untilNanoseconds);
  const bool isReader = _entry.right == MachineRight::Read;
  _archive.Require(isReader ? _entry.roomBytes == 0 : _entry.untilNanoseconds == 0, EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ServedMachines>& _list) noexcept
{
  Crypto::Hash256 previous{};
  _archive.List(_list.machines, 0, SERVED_MACHINES_MAX,
                [&_archive, &previous](auto& _entry)
                {
                  Describe(_archive, _entry);
                  const Crypto::Hash256 name = NameOf(_entry.keys).value_or(Crypto::Hash256{});
                  _archive.Require(previous < name, EncodingFault::NotInOrder);
                  previous = name;
                });
}

template <> struct LastNumber<NodeRole>
{
  static constexpr NodeRole VALUE = NodeRole::Checkpoint;
};

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NamedNode>& _node) noexcept
{
  Describe(_archive, _node.keys);
  for (auto& octet : _node.address.ipv6)
  {
    _archive.U8(octet);
  }
  _archive.U16(_node.address.portNumber);
  _archive.Require(_node.address.portNumber != 0, EncodingFault::Contradiction);
  _archive.Enumerated(_node.role);
}

/// The nodes a device's person named: in ascending order of their keys' names, and at most one of each role.
template <class Archive>
void DescribeNamedNodes(Archive& _archive, typename Archive::template Field<std::vector<NamedNode>>& _nodes) noexcept
{
  Crypto::Hash256 previous{};
  std::size_t backupCount = 0;
  _archive.List(_nodes, 0, NAMED_NODES_MAX,
                [&_archive, &previous, &backupCount](auto& _node)
                {
                  Describe(_archive, _node);
                  const Crypto::Hash256 name = NameOf(_node.keys).value_or(Crypto::Hash256{});
                  _archive.Require(previous < name, EncodingFault::NotInOrder);
                  previous = name;
                  backupCount += _node.role == NodeRole::Backup ? 1 : 0;
                });
  _archive.Require(backupCount <= 1 && _nodes.size() - backupCount <= 1, EncodingFault::Contradiction);
}

} // namespace Neuron::Encoding
