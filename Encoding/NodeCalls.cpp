// Encoding/NodeCalls.cpp
#include "pch.h"
#include "Encoding/NodeCalls.h"
#include "Encoding/BackupLayouts.h"

namespace Neuron::Encoding
{

// A call is carried as the bytes of a ServeNode, which has this much room (Encoding/BrokerStoreCalls.cpp).
static_assert(NODE_CALL_BYTES_MAX <= SYNC_BYTES_MAX);

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeStoreHave>& _have) noexcept
{
  DescribeName(_archive, _have.holding);
  DescribeName(_archive, _have.sender);
  DescribeAskedItems(_archive, _have.items);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeStorePut>& _put) noexcept
{
  DescribeName(_archive, _put.holding);
  DescribeName(_archive, _put.sender);
  _archive.U64(_put.roomBytes);
  Describe(_archive, _put.put);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeStoreGet>& _get) noexcept
{
  DescribeName(_archive, _get.holding);
  _archive.Optional(_get.sender, [&_archive](auto& _sender) { DescribeName(_archive, _sender); });
  Describe(_archive, _get.get);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeStoreList>& _list) noexcept
{
  DescribeName(_archive, _list.holding);
  Describe(_archive, _list.list);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeStoreKeepLog>& _keep) noexcept
{
  DescribeName(_archive, _keep.holding);
  DescribeEvents(_archive, _keep.events, 0);
  _archive.List(_keep.layers, 0, NODE_EVENTS_MAX,
                [&_archive](auto& _layer)
                {
                  _archive.U8(_layer);
                  _archive.Require(_layer < NODE_LOG_LAYER_COUNT, EncodingFault::UnknownNumber);
                });
  _archive.Require(_keep.layers.size() == _keep.events.size(), EncodingFault::Contradiction);
  DescribeNames(_archive, _keep.dropped, 0, NODE_DROPPED_EVENTS_MAX);
  _archive.Require(!_keep.events.empty() || !_keep.dropped.empty(), EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeStoreReadLog>& _read) noexcept
{
  DescribeName(_archive, _read.holding);
  _archive.Optional(_read.after, [&_archive](auto& _after) { DescribeName(_archive, _after); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeStoreUsed>& _used) noexcept
{
  DescribeName(_archive, _used.holding);
  DescribeNames(_archive, _used.senders, 1, SERVED_MACHINES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeUsedAnswer>& _answer) noexcept
{
  _archive.Enumerated(_answer.status);
  _archive.List(_answer.usedBytes, 0, SERVED_MACHINES_MAX, [&_archive](auto& _bytes) { _archive.U64(_bytes); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeLogKept>& _kept) noexcept
{
  _archive.Enumerated(_kept.status);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeStoreCall>& _call) noexcept
{
  DescribeChoice(_archive, _call);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeStoreAnswer>& _answer) noexcept
{
  DescribeChoice(_archive, _answer);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteNodeStoreCall(const NodeStoreCall& _call) noexcept
{
  return WriteRecord(_call, NODE_CALL_VERSION, NODE_CALL_BYTES_MAX);
}

std::expected<NodeStoreCall, EncodingFault> ReadNodeStoreCall(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<NodeStoreCall>(_bytes, NODE_CALL_VERSION, NODE_CALL_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteNodeStoreAnswer(const NodeStoreAnswer& _answer) noexcept
{
  return WriteRecord(_answer, NODE_CALL_VERSION, NODE_CALL_BYTES_MAX);
}

std::expected<NodeStoreAnswer, EncodingFault> ReadNodeStoreAnswer(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<NodeStoreAnswer>(_bytes, NODE_CALL_VERSION, NODE_CALL_BYTES_MAX);
}

} // namespace Neuron::Encoding
