// Encoding/NodeRecord.cpp
#include "pch.h"
#include "Encoding/NodeRecord.h"
#include "Encoding/BackupLayouts.h"
#include "Encoding/NodeCalls.h"

namespace Neuron::Encoding
{

static_assert(NODE_PIECE_BYTES_MAX + SIGNATURE_RECORD_BYTES_MAX / 2 < NODE_RECORD_BYTES_MAX);
static_assert(KEY_EVENT_BYTES_MAX + SIGNATURE_RECORD_BYTES_MAX + 1024 < NODE_RECORD_BYTES_MAX);

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeItemPiece>& _piece) noexcept
{
  DescribeName(_archive, _piece.holding);
  Describe(_archive, _piece.item);
  DescribePlace(_archive, _piece.itemBytes, _piece.offsetBytes);
  DescribePiece(_archive, _piece.bytes, _piece.itemBytes, _piece.offsetBytes);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeItemSent>& _sent) noexcept
{
  DescribeName(_archive, _sent.holding);
  DescribeName(_archive, _sent.sender);
  Describe(_archive, _sent.item);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeLogEvent>& _event) noexcept
{
  DescribeName(_archive, _event.holding);
  Describe(_archive, _event.event);
  _archive.U8(_event.layer);
  _archive.Require(_event.layer < NODE_LOG_LAYER_COUNT, EncodingFault::UnknownNumber);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeLogDrop>& _drop) noexcept
{
  DescribeName(_archive, _drop.holding);
  DescribeNames(_archive, _drop.names, 1, NODE_DROPPED_EVENTS_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeRecord>& _record) noexcept
{
  DescribeChoice(_archive, _record);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteNodeRecord(const NodeRecord& _record) noexcept
{
  return WriteRecord(_record, NODE_RECORD_VERSION, NODE_RECORD_BYTES_MAX);
}

std::expected<NodeRecord, EncodingFault> ReadNodeRecord(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<NodeRecord>(_bytes, NODE_RECORD_VERSION, NODE_RECORD_BYTES_MAX);
}

} // namespace Neuron::Encoding
