// Encoding/BrokerStoreCalls.cpp
#include "pch.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/Chunk.h"
#include "Encoding/Credentials.h"
#include "Encoding/EpochRecord.h"
#include "Encoding/ServiceLayouts.h"

namespace Neuron::Encoding
{

template <> struct LastNumber<KeptValueOwner>
{
  static constexpr KeptValueOwner VALUE = KeptValueOwner::Runtime;
};

template <> struct LastNumber<KeyRecordKind>
{
  static constexpr KeyRecordKind VALUE = KeyRecordKind::Grant;
};

template <> struct LastNumber<ScopeReach>
{
  static constexpr ScopeReach VALUE = ScopeReach::Described;
};

template <> struct LastNumber<RecordVerdict>
{
  static constexpr RecordVerdict VALUE = RecordVerdict::Spent;
};

template <> struct LastNumber<VersionsVerdict>
{
  static constexpr VersionsVerdict VALUE = VersionsVerdict::NotYet;
};

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CommitChange>& _entry) noexcept
{
  DescribeRecordBytes(_archive, _entry.change, CHANGE_BYTES_MAX);
  _archive.Bytes(_entry.manifest, 0, MANIFEST_BYTES_MAX);
  _archive.Optional(_entry.inheritedHead, [&_archive](auto& _head) { DescribeName(_archive, _head); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CommitKeyEvent>& _entry) noexcept
{
  DescribeRecordBytes(_archive, _entry.event, KEY_EVENT_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CommitCredentials>& _entry) noexcept
{
  DescribeRecordBytes(_archive, _entry.credentials, CREDENTIALS_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CommitSignatures>& _entry) noexcept
{
  DescribeRecordBytes(_archive, _entry.signatures, SIGNATURE_RECORD_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CommitLink>& _entry) noexcept
{
  DescribeName(_archive, _entry.device);
  Describe(_archive, _entry.entry);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CommitServedIntent>& _entry) noexcept
{
  Describe(_archive, _entry.served);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CommitKeptValue>& _entry) noexcept
{
  _archive.Enumerated(_entry.owner);
  Describe(_archive, _entry.value);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ForgetKeptValue>& _entry) noexcept
{
  DescribeName(_archive, _entry.name);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<DropKeyEvents>& _entry) noexcept
{
  DescribeNames(_archive, _entry.after, 0, DROPPED_KEY_EVENTS_MAX);
  DescribeNames(_archive, _entry.names, 0, DROPPED_KEY_EVENTS_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CommitKeyRecord>& _entry) noexcept
{
  _archive.Enumerated(_entry.kind);
  DescribeRecordBytes(_archive, _entry.record, _entry.kind == KeyRecordKind::Epoch ? EPOCH_RECORD_BYTES_MAX : KEY_GRANT_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CommitEntries>& _commit) noexcept
{
  _archive.List(_commit.entries, 1, COMMIT_ENTRIES_MAX, [&_archive](auto& _entry) { DescribeChoice(_archive, _entry); });
  RequireAlone<DropKeyEvents>(_archive, _commit.entries);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ReadKeyEvents>& _read) noexcept
{
  _archive.U64(_read.start);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ReadStoredCredentials>& _read) noexcept
{
  _archive.U64(_read.start);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ReadChain>& _read) noexcept
{
  DescribeName(_archive, _read.device);
  _archive.U64(_read.after);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NamedObjects>& _named) noexcept
{
  Crypto::Hash256 previous{};
  bool isFirst = true;
  _archive.List(_named.objects, 0, SYNC_SCOPE_OBJECTS_MAX,
                [&_archive, &previous, &isFirst](auto& _object)
                {
                  DescribeName(_archive, _object.object);
                  _archive.Enumerated(_object.reach);
                  _archive.Require(isFirst || previous < _object.object, EncodingFault::NotInOrder);
                  previous = _object.object;
                  isFirst = false;
                });
}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<EveryObject>& /*_every*/) noexcept {}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ServeSync>& _serve) noexcept
{
  DescribeName(_archive, _serve.device);
  _archive.Bytes(_serve.message, 0, SYNC_BYTES_MAX);
  DescribeChoice(_archive, _serve.scope);
  _archive.Flag(_serve.isBelieved);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ReadCreation>& _read) noexcept
{
  DescribeName(_archive, _read.object);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<KeepKeyGrant>& _keep) noexcept
{
  DescribeRecordBytes(_archive, _keep.grant, KEY_GRANT_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<KeepLogChunk>& _keep) noexcept
{
  DescribeRecordBytes(_archive, _keep.chunk, CHUNK_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ListEpochs>& _list) noexcept
{
  DescribeName(_archive, _list.object);
  _archive.U64(_list.start);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ReadEpoch>& _read) noexcept
{
  DescribeName(_archive, _read.epoch);
  DescribeName(_archive, _read.keyGroup);
  DescribeName(_archive, _read.signedBy);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ReadWrites>& _read) noexcept
{
  DescribeName(_archive, _read.object);
  _archive.U64(_read.start);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ReadHeldThrough>& _read) noexcept
{
  DescribeName(_archive, _read.device);
  _archive.U64(_read.upTo);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<StateOrderHead>& _state) noexcept
{
  DescribeName(_archive, _state.object);
  DescribeName(_archive, _state.head);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<StateHeirs>& _state) noexcept
{
  _archive.Optional(_state.self, [&_archive](auto& _name) { DescribeName(_archive, _name); });
  _archive.List(_state.heirs, 0, SERVICE_LIST_MAX,
                [&_archive](auto& _heir)
                {
                  DescribeName(_archive, _heir.device);
                  DescribeName(_archive, _heir.heir);
                  _archive.U64(_heir.start);
                });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ServeNode>& _serve) noexcept
{
  _archive.Bytes(_serve.call, 1, SYNC_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeServed>& _served) noexcept
{
  _archive.Bytes(_served.answer, 1, SYNC_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ReadForBackup>& _read) noexcept
{
  _archive.Bytes(_read.question, 1, SYNC_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackupRead>& _read) noexcept
{
  _archive.Bytes(_read.answer, 1, SYNC_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<WritesRead>& _read) noexcept
{
  _archive.List(_read.changes, 0, SERVICE_LIST_MAX,
                [&_archive](auto& _change) { DescribeRecordBytes(_archive, _change, CHANGE_BYTES_MAX); });
  _archive.U64(_read.count);
  _archive.Flag(_read.isLast);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<HeldThroughRead>& _read) noexcept
{
  Describe(_archive, _read.through);
  Describe(_archive, _read.throughWithLater);
  _archive.List(_read.later, 0, HELD_LATER_VERSIONS_MAX,
                [&_archive](auto& _change) { DescribeRecordBytes(_archive, _change, CHANGE_BYTES_MAX); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<EpochsListed>& _listed) noexcept
{
  _archive.List(_listed.epochs, 0, SERVICE_LIST_MAX, [&_archive](auto& _epoch) { DescribeName(_archive, _epoch); });
  _archive.Flag(_listed.isLast);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ListEpochsWithoutGrant>& _list) noexcept
{
  DescribeName(_archive, _list.keyGroup);
  DescribeName(_archive, _list.signedBy);
  _archive.Hash(_list.after); // all zero for the first part
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<EpochsWithoutGrantListed>& _listed) noexcept
{
  Crypto::Hash256 previous{};
  _archive.List(_listed.epochs, 0, SERVICE_LIST_MAX,
                [&_archive, &previous](auto& _epoch)
                {
                  DescribeName(_archive, _epoch.object);
                  DescribeName(_archive, _epoch.epoch);
                  _archive.Require(previous < _epoch.epoch, EncodingFault::NotInOrder);
                  previous = _epoch.epoch;
                });
  _archive.Hash(_listed.through); // all zero where the store holds no epoch
  _archive.Flag(_listed.isLast);
  _archive.Require(!(_listed.through < previous), EncodingFault::NotInOrder);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<EpochRead>& _read) noexcept
{
  DescribeRecordBytes(_archive, _read.record, EPOCH_RECORD_BYTES_MAX);
  _archive.Bytes(_read.grant, 0, KEY_GRANT_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<EntriesCommitted>& _committed) noexcept
{
  Describe(_archive, _committed.refusal);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<KeyEventsRead>& _read) noexcept
{
  _archive.List(_read.events, 0, SERVICE_LIST_MAX, [&_archive](auto& _event) { Describe(_archive, _event); });
  _archive.Flag(_read.isLast);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<StoredCredentialsRead>& _read) noexcept
{
  DescribeRecordBytes(_archive, _read.credentials, CREDENTIALS_BYTES_MAX);
  _archive.U64(_read.next);
  _archive.Flag(_read.isLast);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ChainRead>& _read) noexcept
{
  Describe(_archive, _read.stretch);
  _archive.List(_read.signatures, 0, SERVICE_LIST_MAX,
                [&_archive](auto& _signatures) { DescribeRecordBytes(_archive, _signatures, SIGNATURE_RECORD_BYTES_MAX); });
  _archive.Flag(_read.isLast);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SyncServed>& _served) noexcept
{
  DescribeNames(_archive, _served.objects, 0, SERVICE_LIST_MAX);
  DescribeNames(_archive, _served.described, 0, SERVICE_LIST_MAX);
  _archive.Bytes(_served.message, 0, SYNC_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CreationRead>& _read) noexcept
{
  DescribeRecordBytes(_archive, _read.change, CHANGE_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<TakeKeyEvents>& _take) noexcept
{
  _archive.List(_take.events, 1, SERVICE_LIST_MAX, [&_archive](auto& _event) { Describe(_archive, _event); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<TakeCredentials>& _take) noexcept
{
  DescribeRecordBytes(_archive, _take.credentials, CREDENTIALS_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<TakeChain>& _take) noexcept
{
  DescribeName(_archive, _take.device);
  Describe(_archive, _take.stretch);
  _archive.List(_take.signatures, 0, SERVICE_LIST_MAX,
                [&_archive](auto& _signatures) { DescribeRecordBytes(_archive, _signatures, SIGNATURE_RECORD_BYTES_MAX); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CarrySync>& _carry) noexcept
{
  DescribeName(_archive, _carry.device);
  DescribeNames(_archive, _carry.objects, 0, SERVICE_LIST_MAX);
  _archive.Bytes(_carry.message, 0, SYNC_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ReadSyncScope>& _read) noexcept
{
  DescribeName(_archive, _read.device);
  _archive.Flag(_read.hasReadLog);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<JudgeVersions>& _judge) noexcept
{
  DescribeName(_archive, _judge.object);
  DescribeName(_archive, _judge.version);
  DescribeName(_archive, _judge.head);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<VersionsJudged>& _judged) noexcept
{
  _archive.Enumerated(_judged.verdict);
  _archive.U64(_judged.view);
  _archive.Optional(_judged.value, [&_archive](auto& _name) { DescribeName(_archive, _name); });
  _archive.Optional(_judged.identityTurn, [&_archive](auto& _name) { DescribeName(_archive, _name); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SyncScopeRead>& _read) noexcept
{
  DescribeChoice(_archive, _read.scope);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<KeyEventsTaken>& _taken) noexcept
{
  _archive.List(_taken.verdicts, 1, SERVICE_LIST_MAX, [&_archive](auto& _verdict) { _archive.Enumerated(_verdict); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CredentialsTaken>& _taken) noexcept
{
  _archive.List(_taken.verdicts, 1, SERVICE_LIST_MAX, [&_archive](auto& _verdict) { _archive.Enumerated(_verdict); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ChainTaken>& _taken) noexcept
{
  _archive.U64(_taken.signedUpTo);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SyncCarried>& _carried) noexcept
{
  _archive.Bytes(_carried.message, 0, SYNC_BYTES_MAX);
  _archive.Flag(_carried.isBelieved);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBrokerToStore(const BrokerToStore& _request) noexcept
{
  return WriteServiceRequest(_request);
}

std::expected<BrokerToStore, EncodingFault> ReadBrokerToStore(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadServiceRequest<BrokerToStore>(_bytes);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBrokerToStoreAnswer(const BrokerToStoreAnswer& _answer) noexcept
{
  return WriteServiceAnswer(_answer);
}

std::expected<BrokerToStoreAnswer, EncodingFault> ReadBrokerToStoreAnswer(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadServiceAnswer<BrokerToStoreAnswer>(_bytes);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteStoreToBroker(const StoreToBroker& _request) noexcept
{
  return WriteServiceRequest(_request);
}

std::expected<StoreToBroker, EncodingFault> ReadStoreToBroker(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadServiceRequest<StoreToBroker>(_bytes);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteStoreToBrokerAnswer(const StoreToBrokerAnswer& _answer) noexcept
{
  return WriteServiceAnswer(_answer);
}

std::expected<StoreToBrokerAnswer, EncodingFault> ReadStoreToBrokerAnswer(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadServiceAnswer<StoreToBrokerAnswer>(_bytes);
}

} // namespace Neuron::Encoding
