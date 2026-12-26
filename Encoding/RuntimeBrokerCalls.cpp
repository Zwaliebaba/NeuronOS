// Encoding/RuntimeBrokerCalls.cpp
#include "pch.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Encoding/ChangeLayouts.h"
#include "Encoding/OutsideLayouts.h"
#include "Encoding/ServiceLayouts.h"

namespace Neuron::Encoding
{

template <> struct LastNumber<ChangeVerdict>
{
  static constexpr ChangeVerdict VALUE = ChangeVerdict::NotYet;
};

template <> struct LastNumber<SeatState>
{
  static constexpr SeatState VALUE = SeatState::Left;
};

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<FindHosts>& _find) noexcept
{
  DescribeName(_archive, _find.object);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<FindCapabilities>& _find) noexcept
{
  Describe(_archive, _find.holder);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CheckCapability>& _check) noexcept
{
  Describe(_archive, _check.holder);
  Describe(_archive, _check.capability);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SendCall>& _call) noexcept
{
  Describe(_archive, _call.caller);
  DescribeName(_archive, _call.receiver);
  Describe(_archive, _call.capability);
  DescribeName(_archive, _call.interfaceHash);
  _archive.U32(_call.operation);
  DescribeChoice(_archive, _call.purpose);
  _archive.Enumerated(_call.evidence);
  DescribeCapabilities(_archive, _call.passedHandles);
  _archive.Bytes(_call.values, 0, REMOTE_VALUES_BYTES_MAX);
  DescribeKeptValues(_archive, _call.kept);
  _archive.Require(_call.kept.empty() || std::holds_alternative<FirstSend>(_call.purpose), EncodingFault::Contradiction);
  _archive.Optional(_call.task, [&_archive](auto& _task) { DescribeName(_archive, _task); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CommitVersion>& _version) noexcept
{
  DescribeName(_archive, _version.object);
  DescribeNames(_archive, _version.follows, 1, FOLLOWED_CHANGES_MAX);
  _archive.Optional(_version.delegation, [&_archive](auto& _delegation) { Describe(_archive, _delegation); });
  _archive.Optional(_version.intent, [&_archive](auto& _intent) { DescribeName(_archive, _intent); });
  _archive.U32(_version.objectType);
  _archive.U32(_version.contentVersion);
  _archive.Require(_version.objectType != 0 && _version.contentVersion != 0, EncodingFault::UnknownNumber);
  _archive.List(_version.chunks, 0, MANIFEST_CHUNKS_MAX, [&_archive](auto& _chunk) { Describe(_archive, _chunk); });
  _archive.Optional(_version.served, [&_archive](auto& _served) { Describe(_archive, _served); });
  DescribeKeptValues(_archive, _version.kept);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<JudgeChanges>& _judge) noexcept
{
  _archive.List(_judge.changes, 1, SERVICE_LIST_MAX,
                [&_archive](auto& _change) { DescribeRecordBytes(_archive, _change, CHANGE_BYTES_MAX); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AwaitDevice>& _await) noexcept
{
  DescribeName(_archive, _await.device);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<FindEpoch>& _find) noexcept
{
  DescribeName(_archive, _find.object);
  _archive.Optional(_find.epoch, [&_archive](auto& _epoch) { DescribeName(_archive, _epoch); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<OwnerAsks>& _asks) noexcept
{
  DescribeRecordBytes(_archive, _asks.request, OWNER_RECORD_BYTES_MAX);
}

template <> struct LastNumber<TaskSensitivity>
{
  static constexpr TaskSensitivity VALUE = TaskSensitivity::Sensitive;
};

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<HostsFound>& _found) noexcept
{
  _archive.List(_found.hosts, 0, HOSTS_MAX, [&_archive](auto& _host) { Describe(_archive, _host); });
  _archive.Enumerated(_found.sensitivity);
  Describe(_archive, _found.limit);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CapabilitiesFound>& _found) noexcept
{
  _archive.U64(_found.view);
  DescribeGranted(_archive, _found.capabilities);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CapabilityChecked>& _checked) noexcept
{
  _archive.U64(_checked.view);
  Describe(_archive, _checked.granted);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CallAnswered>& _answered) noexcept
{
  _archive.Flag(_answered.isWorkOwed);
  DescribeGranted(_archive, _answered.handles);
  _archive.Bytes(_answered.values, 0, REMOTE_VALUES_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<VersionCommitted>& _committed) noexcept
{
  _archive.Optional(_committed.change, [&_archive](auto& _change) { DescribeItem(_archive, _change); });
  Describe(_archive, _committed.refusal);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ChangesJudged>& _judged) noexcept
{
  _archive.U64(_judged.view);
  _archive.List(_judged.verdicts, 1, SERVICE_LIST_MAX, [&_archive](auto& _verdict) { _archive.Enumerated(_verdict); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<EpochFound>& _found) noexcept
{
  DescribeName(_archive, _found.epoch);
  DescribeName(_archive, _found.writer);
  _archive.Hash(_found.key);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<KeepingKeyFound>& _found) noexcept
{
  _archive.Hash(_found.key);
  DescribeTime(_archive, _found.timeNanoseconds);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<OwnerAnswered>& _answered) noexcept
{
  DescribeRecordBytes(_archive, _answered.answer, OWNER_RECORD_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CommitCreation>& _commit) noexcept
{
  Describe(_archive, _commit.creation);
  _archive.Require(!_commit.creation.binding || _commit.creation.owningTask, EncodingFault::Contradiction);
  DescribeKeptValues(_archive, _commit.kept);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ReadAsAgent>& _read) noexcept
{
  DescribeName(_archive, _read.agent);
  DescribeName(_archive, _read.object);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ObjectCreated>& _created) noexcept
{
  _archive.Optional(_created.change, [&_archive](auto& _change) { DescribeItem(_archive, _change); });
  Describe(_archive, _created.refusal);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<TellSeat>& _tell) noexcept
{
  _archive.Enumerated(_tell.seat);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SeatTold>& _told) noexcept
{
  _archive.Flag(_told.isKept);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ServeCall>& _call) noexcept
{
  DescribeName(_archive, _call.callerDevice);
  Describe(_archive, _call.caller);
  Describe(_archive, _call.capability);
  DescribeName(_archive, _call.interfaceHash);
  _archive.U32(_call.operation);
  DescribeChoice(_archive, _call.purpose);
  _archive.Enumerated(_call.evidence);
  DescribeName(_archive, _call.fingerprint);
  _archive.Flag(_call.isBoundHere);
  _archive.Require(_call.isBoundHere || std::holds_alternative<Retry>(_call.purpose) || std::holds_alternative<LookUp>(_call.purpose),
                   EncodingFault::Contradiction);
  DescribeGranted(_archive, _call.passedHandles);
  _archive.Bytes(_call.values, 0, REMOTE_VALUES_BYTES_MAX);
  // No time is not a time before every end, and is not read.
  DescribeTime(_archive, _call.timeNanoseconds);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ViewChanged>& _changed) noexcept
{
  _archive.U64(_changed.view);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CheckResult>& _check) noexcept
{
  _archive.Bytes(_check.component, 1, EFFECT_ORDER_BYTES_MAX);
  DescribeShape(_archive, _check.shape);
  DescribeName(_archive, _check.interfaceHash);
  _archive.U32(_check.operation);
  _archive.Bytes(_check.values, 0, EFFECT_ORDER_BYTES_MAX);
  _archive.List(_check.answers, 0, RECORDED_ANSWERS_MAX, [&_archive](auto& _answer) { Describe(_archive, _answer); });
  DescribeOutcome(_archive, _check.outcome);
  _archive.U32(_check.detail);
  _archive.Bytes(_check.result, 0, RECEIPT_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ResultChecked>& _checked) noexcept
{
  _archive.Flag(_checked.isSame);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CallServed>& _served) noexcept
{
  _archive.Flag(_served.isWorkOwed);
  DescribeCapabilities(_archive, _served.handles);
  _archive.Bytes(_served.values, 0, REMOTE_VALUES_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRuntimeToBroker(const RuntimeToBroker& _request) noexcept
{
  return WriteServiceRequest(_request);
}

std::expected<RuntimeToBroker, EncodingFault> ReadRuntimeToBroker(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadServiceRequest<RuntimeToBroker>(_bytes);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRuntimeToBrokerAnswer(const RuntimeToBrokerAnswer& _answer) noexcept
{
  return WriteServiceAnswer(_answer);
}

std::expected<RuntimeToBrokerAnswer, EncodingFault> ReadRuntimeToBrokerAnswer(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadServiceAnswer<RuntimeToBrokerAnswer>(_bytes);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBrokerToRuntime(const BrokerToRuntime& _request) noexcept
{
  return WriteServiceRequest(_request);
}

std::expected<BrokerToRuntime, EncodingFault> ReadBrokerToRuntime(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadServiceRequest<BrokerToRuntime>(_bytes);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBrokerToRuntimeAnswer(const BrokerToRuntimeAnswer& _answer) noexcept
{
  return WriteServiceAnswer(_answer);
}

std::expected<BrokerToRuntimeAnswer, EncodingFault> ReadBrokerToRuntimeAnswer(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadServiceAnswer<BrokerToRuntimeAnswer>(_bytes);
}

} // namespace Neuron::Encoding
