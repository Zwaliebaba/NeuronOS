// Encoding/RuntimeInstanceCalls.cpp
#include "pch.h"
#include "Encoding/RuntimeInstanceCalls.h"
#include "Encoding/ServiceLayouts.h"

namespace Neuron::Encoding
{

template <> struct LastNumber<PCode::CallAttempt>
{
  static constexpr PCode::CallAttempt VALUE = PCode::CallAttempt::LookUp;
};

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<MemberImport>& _import) noexcept
{
  _archive.U32(_import.memberIndex);
  _archive.U32(_import.interfaceIndex);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ProvidedImport>& _import) noexcept
{
  _archive.U32(_import.providedIndex);
  DescribeHandle(_archive, _import.handle);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<InstanceMember>& _member) noexcept
{
  DescribeRecordBytes(_archive, _member.component, SERVICE_RECORD_BYTES_MAX);
  DescribeInterfaces(_archive, _member.shape.interfaces);
  _archive.U64(_member.shape.memoryBytes);
  _archive.U64(_member.shape.frameSlotCount);
  _archive.List(_member.imports, 0, SERVICE_LIST_MAX, [&_archive](auto& _import) { DescribeChoice(_archive, _import); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<InstanceProvision>& _provision) noexcept
{
  DescribeName(_archive, _provision.interfaceHash);
  _archive.U64(_provision.messageBytesMax);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<StartInstance>& _start) noexcept
{
  _archive.List(_start.members, 1, INSTANCE_MEMBERS_MAX, [&_archive](auto& _member) { Describe(_archive, _member); });
  _archive.List(_start.provided, 0, SERVICE_LIST_MAX, [&_archive](auto& _provision) { Describe(_archive, _provision); });
  _archive.U64(_start.memoryBytesMax);
  _archive.U64(_start.frameSlotCountMax);
  _archive.U32(_start.receivedHandleCountMax);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<InstanceHandle>& _handle) noexcept
{
  _archive.U32(_handle.providedIndex);
  DescribeHandle(_archive, _handle.handle);
  _archive.U8(_handle.state);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<EnterInstance>& _entry) noexcept
{
  _archive.U32(_entry.memberIndex);
  _archive.U32(_entry.interfaceIndex);
  _archive.U32(_entry.operation);
  _archive.List(_entry.handles, 0, CALL_HANDLES_MAX, [&_archive](auto& _handle) { Describe(_archive, _handle); });
  _archive.Bytes(_entry.values, 0, SERVICE_RECORD_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<OperationReturned>& _returned) noexcept
{
  DescribeOutcome(_archive, _returned.outcome);
  _archive.U32(_returned.detail);
  DescribeHandles(_archive, _returned.handles);
  _archive.Bytes(_returned.values, 0, SERVICE_RECORD_BYTES_MAX);
  const bool isEmpty = _returned.handles.empty() && _returned.values.empty();
  _archive.Require(isEmpty || PCode::EffectOf(_returned.outcome) == PCode::Effect::Done, EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<InstanceEnded>& _ended) noexcept
{
  _archive.U64(_ended.number);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<InstanceFaulted>& _faulted) noexcept
{
  _archive.U32(_faulted.kind);
  _archive.Require(_faulted.kind != 0, EncodingFault::UnknownNumber);
  _archive.U32(_faulted.memberIndex);
  _archive.U32(_faulted.functionNumber);
  _archive.U32(_faulted.instructionIndex);
  _archive.U32(_faulted.stopNumber);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<InstanceEntered>& _entered) noexcept
{
  DescribeChoice(_archive, _entered.end);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CallOut>& _call) noexcept
{
  DescribeHandle(_archive, _call.handle);
  _archive.U32(_call.operation);
  _archive.Enumerated(_call.attempt);
  _archive.U64(_call.entryNumber);
  _archive.U64(_call.callNumber);
  DescribeHandles(_archive, _call.passedHandles);
  _archive.Bytes(_call.values, 0, SERVICE_RECORD_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CallOutResults>& _results) noexcept
{
  _archive.List(_results.handles, 0, CALL_HANDLES_MAX, [&_archive](auto& _handle) { Describe(_archive, _handle); });
  _archive.Bytes(_results.values, 0, SERVICE_RECORD_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRuntimeToInstance(const RuntimeToInstance& _request) noexcept
{
  return WriteServiceRequest(_request);
}

std::expected<RuntimeToInstance, EncodingFault> ReadRuntimeToInstance(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadServiceRequest<RuntimeToInstance>(_bytes);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRuntimeToInstanceAnswer(const RuntimeToInstanceAnswer& _answer) noexcept
{
  return WriteServiceAnswer(_answer);
}

std::expected<RuntimeToInstanceAnswer, EncodingFault> ReadRuntimeToInstanceAnswer(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadServiceAnswer<RuntimeToInstanceAnswer>(_bytes);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteInstanceToRuntime(const InstanceToRuntime& _request) noexcept
{
  return WriteServiceRequest(_request);
}

std::expected<InstanceToRuntime, EncodingFault> ReadInstanceToRuntime(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadServiceRequest<InstanceToRuntime>(_bytes);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteInstanceToRuntimeAnswer(const InstanceToRuntimeAnswer& _answer) noexcept
{
  return WriteServiceAnswer(_answer);
}

std::expected<InstanceToRuntimeAnswer, EncodingFault> ReadInstanceToRuntimeAnswer(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadServiceAnswer<InstanceToRuntimeAnswer>(_bytes);
}

} // namespace Neuron::Encoding
