// Encoding/ServiceLayouts.h
//
// The layouts of Encoding/ServiceParts.h and Encoding/KeptCalls.h, and how a request and an answer between two services
// are written and read. Like Encoding/Layout.h, this header is for the .cpp files of Encoding.
#pragma once

#include "Encoding/CallLayouts.h"
#include "Encoding/Change.h"
#include "Encoding/Effect.h"
#include "Encoding/KeptCalls.h"
#include "Encoding/ServiceAnswer.h"
#include "Encoding/ServiceParts.h"
#include "Encoding/SharedLayouts.h"

#include <algorithm>
#include <cstdint>
#include <expected>
#include <limits>
#include <span>
#include <type_traits>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

/// An outcome as one byte.
template <class Archive> void DescribeOutcome(Archive& _archive, typename Archive::template Field<PCode::Outcome>& _outcome) noexcept
{
  // Held against the list before it is one byte, so that a larger number is not cut down to an outcome.
  const auto given = static_cast<std::uint32_t>(_outcome);
  _archive.Require(given >= PCode::OUTCOME_FIRST && given <= PCode::OUTCOME_LAST, EncodingFault::UnknownNumber);
  auto number = static_cast<std::uint8_t>(given);
  _archive.U8(number);
  _archive.Require(number >= PCode::OUTCOME_FIRST && number <= PCode::OUTCOME_LAST, EncodingFault::UnknownNumber);
  if constexpr (Archive::IS_READER)
  {
    _outcome = static_cast<PCode::Outcome>(number);
  }
}

/// A record of ADR-043 inside one of these, as its bytes.
template <class Archive>
void DescribeRecordBytes(Archive& _archive, typename Archive::template Field<std::vector<std::uint8_t>>& _bytes,
                         std::size_t _maxBytes) noexcept
{
  _archive.Bytes(_bytes, 1, _maxBytes);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<GrantedCapability>& _granted) noexcept
{
  Describe(_archive, _granted.capability);
  _archive.U32(_granted.rights);
  _archive.Require(_granted.rights != 0 && (_granted.rights & ~RIGHTS_ALL) == 0, EncodingFault::UnknownNumber);
  _archive.Optional(_granted.expiresAtNanoseconds, [&_archive](auto& _time) { DescribeTime(_archive, _time); });
}

template <class Archive>
void DescribeGranted(Archive& _archive, typename Archive::template Field<std::vector<GrantedCapability>>& _granted) noexcept
{
  _archive.List(_granted, 0, CALL_HANDLES_MAX, [&_archive](auto& _one) { Describe(_archive, _one); });
}

/// An entry of this kind has a commit to itself, so that a refusal of it stops nothing else.
template <class Entry, class Archive, class Entries> void RequireAlone(Archive& _archive, const Entries& _entries) noexcept
{
  const auto isOne = [](const auto& _entry) { return std::holds_alternative<Entry>(_entry); };
  _archive.Require(_entries.size() == 1 || std::ranges::none_of(_entries, isOne), EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SignedRecord>& _signed) noexcept
{
  DescribeRecordBytes(_archive, _signed.record, KEY_EVENT_BYTES_MAX);
  DescribeRecordBytes(_archive, _signed.signatures, SIGNATURE_RECORD_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ChainEntry>& _entry) noexcept
{
  _archive.U64(_entry.number);
  _archive.Enumerated(_entry.kind);
  DescribeName(_archive, _entry.item);
  _archive.Hash(_entry.previous);
  _archive.Require(_entry.number != 0 && (_entry.number == 1) == IsZero(_entry.previous), EncodingFault::BadLink);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ChainStretch>& _stretch) noexcept
{
  Describe(_archive, _stretch.start);
  // A list of names and not a set: they are in the order of the chain.
  _archive.List(_stretch.items, 0, SERVICE_LIST_MAX,
                [&_archive](auto& _item)
                {
                  _archive.Enumerated(_item.kind);
                  DescribeName(_archive, _item.name);
                });
  const std::uint64_t room = std::numeric_limits<std::uint64_t>::max() - _stretch.start.number;
  _archive.Require(_stretch.items.size() <= room, EncodingFault::BadLink);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<KeptValue>& _value) noexcept
{
  DescribeName(_archive, _value.name);
  _archive.Bytes(_value.bytes, 0, KEPT_BYTES_MAX);
}

/// Values that are set in one step, in ascending order of their names, so that none is set twice.
template <class Archive>
void DescribeKeptValues(Archive& _archive, typename Archive::template Field<std::vector<KeptValue>>& _values) noexcept
{
  Crypto::Hash256 previous{};
  _archive.List(_values, 0, KEPT_VALUES_PER_COMMIT_MAX,
                [&_archive, &previous](auto& _value)
                {
                  Describe(_archive, _value);
                  _archive.Require(previous < _value.name, EncodingFault::NotInOrder);
                  previous = _value.name;
                });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ServedIntent>& _served) noexcept
{
  DescribeName(_archive, _served.intent);
  Describe(_archive, _served.caller);
  DescribeName(_archive, _served.fingerprint);
  DescribeTime(_archive, _served.endsAtNanoseconds);
  _archive.Bytes(_served.reply, 0, KEPT_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CommitRefusal>& _refusal) noexcept
{
  DescribeNames(_archive, _refusal.heads, 0, FOLLOWED_CHANGES_MAX);
  _archive.Optional(_refusal.knownIntent, [&_archive](auto& _known) { Describe(_archive, _known); });
  _archive.Optional(_refusal.chainEnd, [&_archive](auto& _end) { Describe(_archive, _end); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<HostCandidate>& _host) noexcept
{
  DescribeName(_archive, _host.device);
  _archive.Enumerated(_host.role);
  _archive.Implied(_host.nodePlace, _host.role == DeviceRole::Node, [&_archive](auto& _place) { _archive.Enumerated(_place); });
  _archive.Flag(_host.isThisDevice);
  _archive.Flag(_host.isReachable);
  _archive.Optional(_host.latencyMicroseconds, [&_archive](auto& _latency) { _archive.U64(_latency); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ReadKeptValue>& _read) noexcept
{
  DescribeName(_archive, _read.name);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ListKeptValues>& _list) noexcept
{
  _archive.Hash(_list.after);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<KeptValueRead>& _read) noexcept
{
  _archive.Optional(_read.bytes, [&_archive](auto& _bytes) { _archive.Bytes(_bytes, 0, KEPT_BYTES_MAX); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<KeptValuesListed>& _listed) noexcept
{
  DescribeNames(_archive, _listed.names, 0, SERVICE_LIST_MAX);
  _archive.Flag(_listed.isLast);
}

template <class Request>
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteServiceRequest(const Request& _request) noexcept
{
  LayoutWriter writer(SERVICE_RECORD_BYTES_MAX);
  DescribeVersion(writer, SERVICE_CALLS_VERSION);
  DescribeChoice(writer, _request);
  return writer.Finish();
}

template <class Request>
[[nodiscard]] std::expected<Request, EncodingFault> ReadServiceRequest(std::span<const std::uint8_t> _bytes) noexcept
{
  if (_bytes.size() > SERVICE_RECORD_BYTES_MAX)
  {
    return std::unexpected(EncodingFault::TooLarge);
  }
  LayoutReader reader(_bytes);
  Request request{};
  DescribeVersion(reader, SERVICE_CALLS_VERSION);
  DescribeChoice(reader, request);
  const EncodingFault fault = reader.Finish();
  if (fault != EncodingFault::None)
  {
    return std::unexpected(fault);
  }
  return request;
}

template <class Archive, class Answer> void DescribeServiceAnswer(Archive& _archive, Answer& _answer) noexcept
{
  DescribeVersion(_archive, SERVICE_CALLS_VERSION);
  DescribeOutcome(_archive, _answer.outcome);
  _archive.U32(_answer.detail);
  _archive.Optional(_answer.results, [&_archive](auto& _results) { DescribeChoice(_archive, _results); });
  _archive.Require(_answer.results.has_value() || PCode::EffectOf(_answer.outcome) != PCode::Effect::Done, EncodingFault::Contradiction);
}

template <class Results>
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteServiceAnswer(const ServiceAnswer<Results>& _answer) noexcept
{
  LayoutWriter writer(SERVICE_RECORD_BYTES_MAX);
  DescribeServiceAnswer(writer, _answer);
  return writer.Finish();
}

template <class Answer> [[nodiscard]] std::expected<Answer, EncodingFault> ReadServiceAnswer(std::span<const std::uint8_t> _bytes) noexcept
{
  if (_bytes.size() > SERVICE_RECORD_BYTES_MAX)
  {
    return std::unexpected(EncodingFault::TooLarge);
  }
  LayoutReader reader(_bytes);
  Answer answer{};
  DescribeServiceAnswer(reader, answer);
  const EncodingFault fault = reader.Finish();
  if (fault != EncodingFault::None)
  {
    return std::unexpected(fault);
  }
  return answer;
}

/// What an order sends, as the order and the question to the machine that gets it both say it.
template <class Archive>
void DescribeOrderFields(Archive& _archive, typename Archive::template Field<std::vector<OrderField>>& _fields) noexcept
{
  bool isFirst = true;
  std::uint32_t previous = 0;
  _archive.List(_fields, 0, ORDER_FIELDS_MAX,
                [&_archive, &isFirst, &previous](auto& _field)
                {
                  _archive.U32(_field.number);
                  _archive.Require(isFirst || previous < _field.number, EncodingFault::NotInOrder);
                  isFirst = false;
                  previous = _field.number;
                  _archive.Bytes(_field.bytes, 0, EFFECT_ORDER_BYTES_MAX);
                });
}

} // namespace Neuron::Encoding
