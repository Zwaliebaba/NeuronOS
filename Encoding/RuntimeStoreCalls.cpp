// Encoding/RuntimeStoreCalls.cpp
#include "pch.h"
#include "Encoding/RuntimeStoreCalls.h"
#include "Encoding/ServiceLayouts.h"

#include <algorithm>

namespace Neuron::Encoding
{

template <> struct LastNumber<StoredItemKind>
{
  static constexpr StoredItemKind VALUE = StoredItemKind::Component;
};

template <> struct LastNumber<OfflineState>
{
  static constexpr OfflineState VALUE = OfflineState::Unknown;
};

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ReadObject>& _read) noexcept
{
  DescribeName(_archive, _read.object);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ReadChanges>& _read) noexcept
{
  DescribeName(_archive, _read.object);
  _archive.U64(_read.start);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ReadItem>& _read) noexcept
{
  _archive.Enumerated(_read.kind);
  DescribeName(_archive, _read.name);
  DescribeName(_archive, _read.object);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<KeepChunk>& _keep) noexcept
{
  DescribeName(_archive, _keep.object);
  DescribeRecordBytes(_archive, _keep.chunk, STORED_ITEM_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CommitKeptValues>& _commit) noexcept
{
  DescribeKeptValues(_archive, _commit.set);
  DescribeNames(_archive, _commit.forget, 0, SERVICE_LIST_MAX);
  for (const KeptValue& value : _commit.set)
  {
    _archive.Require(!std::ranges::binary_search(_commit.forget, value.name), EncodingFault::Contradiction);
  }
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ReadServedIntent>& _read) noexcept
{
  DescribeName(_archive, _read.intent);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ReadSyncState>& _read) noexcept
{
  DescribeName(_archive, _read.object);
  // A list and not a set: the counts come back in its order.
  _archive.List(_read.devices, 1, SERVICE_LIST_MAX, [&_archive](auto& _device) { DescribeName(_archive, _device); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ListObjects>& _list) noexcept
{
  _archive.U32(_list.objectType);
  _archive.Require(_list.objectType != 0, EncodingFault::UnknownNumber);
  _archive.Optional(_list.after, [&_archive](auto& _name) { DescribeName(_archive, _name); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ObjectsListed>& _listed) noexcept
{
  DescribeNames(_archive, _listed.objects, 0, SERVICE_LIST_MAX);
  _archive.Flag(_listed.isLast);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<StatePinned>& _state) noexcept
{
  _archive.List(_state.tasks, 0, SERVICE_LIST_MAX,
                [&_archive](auto& _task)
                {
                  DescribeName(_archive, _task.task);
                  DescribeNames(_archive, _task.objects, 0, PINNED_OBJECTS_MAX);
                });
  _archive.U64(_state.pinnedBytesMax);
  _archive.U64(_state.recentBytesMax);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ReadOfflineState>& _read) noexcept
{
  DescribeName(_archive, _read.task);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<OfflineStateRead>& _read) noexcept
{
  _archive.Enumerated(_read.state);
  _archive.U64(_read.neededCount);
  _archive.U64(_read.readyCount);
  _archive.Require(_read.readyCount <= _read.neededCount, EncodingFault::Contradiction);
  _archive.List(_read.missingKeys, 0, MISSING_KEYS_MAX,
                [&_archive](auto& _key)
                {
                  DescribeName(_archive, _key.object);
                  DescribeName(_archive, _key.epoch);
                });
  // Ready is said only of a task that lacks nothing.
  _archive.Require(_read.state != OfflineState::Ready || (_read.readyCount == _read.neededCount && _read.missingKeys.empty()),
                   EncodingFault::Contradiction);
  _archive.Require(_read.state != OfflineState::KeyMissing || !_read.missingKeys.empty(), EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ObjectRead>& _read) noexcept
{
  DescribeRecordBytes(_archive, _read.creation, CHANGE_BYTES_MAX);
  DescribeNames(_archive, _read.heads, 1, SERVICE_LIST_MAX);
  _archive.U64(_read.changeCount);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<StoredVersion>& _version) noexcept
{
  DescribeRecordBytes(_archive, _version.change, CHANGE_BYTES_MAX);
  DescribeRecordBytes(_archive, _version.manifest, MANIFEST_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ChangesRead>& _read) noexcept
{
  _archive.List(_read.versions, 0, SERVICE_LIST_MAX, [&_archive](auto& _version) { Describe(_archive, _version); });
  _archive.Flag(_read.isLast);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ItemRead>& _read) noexcept
{
  DescribeRecordBytes(_archive, _read.bytes, STORED_ITEM_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ChunkKept>& _kept) noexcept
{
  DescribeName(_archive, _kept.name);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ServedIntentRead>& _read) noexcept
{
  _archive.Optional(_read.served, [&_archive](auto& _served) { Describe(_archive, _served); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SyncStateRead>& _read) noexcept
{
  _archive.U64(_read.heldCount);
  // An object that is here has its creation at the least.
  _archive.Require(_read.heldCount != 0, EncodingFault::Contradiction);
  _archive.List(_read.missingCounts, 1, SERVICE_LIST_MAX,
                [&_archive, &_read](auto& _count)
                {
                  _archive.U64(_count);
                  _archive.Require(_count <= _read.heldCount, EncodingFault::Contradiction);
                });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ListServedIntents>& _list) noexcept
{
  _archive.U64(_list.endedBySeconds);
  _archive.Optional(_list.after, [&_archive](auto& _name) { DescribeName(_archive, _name); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ForgetIntents>& _forget) noexcept
{
  _archive.U64(_forget.forgottenThroughSeconds);
  DescribeNames(_archive, _forget.intents, 0, FORGOTTEN_NAMES_MAX);
  DescribeNames(_archive, _forget.values, 0, FORGOTTEN_NAMES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ServedIntentsListed>& _listed) noexcept
{
  _archive.U64(_listed.forgottenThroughSeconds);
  _archive.List(_listed.intents, 0, SERVICE_LIST_MAX,
                [&_archive](auto& _intent)
                {
                  DescribeName(_archive, _intent.intent);
                  DescribeTime(_archive, _intent.endsAtNanoseconds);
                });
  _archive.Flag(_listed.isLast);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<IntentsForgotten>& _forgotten) noexcept
{
  _archive.U64(_forgotten.forgottenThroughSeconds);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SyncStateChanged>& _changed) noexcept
{
  DescribeName(_archive, _changed.object);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<OfflineStateChanged>& _changed) noexcept
{
  DescribeName(_archive, _changed.task);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ObjectChanged>& _changed) noexcept
{
  DescribeName(_archive, _changed.object);
  _archive.U64(_changed.changeCount);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRuntimeToStore(const RuntimeToStore& _request) noexcept
{
  return WriteServiceRequest(_request);
}

std::expected<RuntimeToStore, EncodingFault> ReadRuntimeToStore(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadServiceRequest<RuntimeToStore>(_bytes);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRuntimeToStoreAnswer(const RuntimeToStoreAnswer& _answer) noexcept
{
  return WriteServiceAnswer(_answer);
}

std::expected<RuntimeToStoreAnswer, EncodingFault> ReadRuntimeToStoreAnswer(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadServiceAnswer<RuntimeToStoreAnswer>(_bytes);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteStoreToRuntime(const StoreToRuntime& _request) noexcept
{
  return WriteServiceRequest(_request);
}

std::expected<StoreToRuntime, EncodingFault> ReadStoreToRuntime(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadServiceRequest<StoreToRuntime>(_bytes);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteStoreToRuntimeAnswer(const StoreToRuntimeAnswer& _answer) noexcept
{
  return WriteServiceAnswer(_answer);
}

std::expected<StoreToRuntimeAnswer, EncodingFault> ReadStoreToRuntimeAnswer(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadServiceAnswer<StoreToRuntimeAnswer>(_bytes);
}

} // namespace Neuron::Encoding
