// Encoding/OwnerRequest.cpp
#include "pch.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/ServiceLayouts.h"
#include "Encoding/SharedLayouts.h"

namespace Neuron::Encoding
{

template <> struct LastNumber<OwnerDesk>
{
  static constexpr OwnerDesk VALUE = OwnerDesk::RootKeys;
};

template <> struct LastNumber<RecordVerdict>
{
  static constexpr RecordVerdict VALUE = RecordVerdict::Spent;
};

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<OwnerRequest>& _request) noexcept
{
  _archive.Enumerated(_request.desk);
  _archive.Bytes(_request.body, 1, OWNER_BODY_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<OwnerAnswer>& _answer) noexcept
{
  DescribeOutcome(_archive, _answer.outcome);
  _archive.U32(_answer.detail);
  _archive.Bytes(_answer.body, 0, OWNER_BODY_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<LiftWish>& _wish) noexcept
{
  DescribeName(_archive, _wish.device);
  DescribeChoice(_archive, _wish.accepted);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RemoveWish>& _wish) noexcept
{
  DescribeName(_archive, _wish.device);
  _archive.Flag(_wish.isInherited);
  DescribeNames(_archive, _wish.keeps, 0, KEPT_SUSPENSIONS_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<HeirWish>& _wish) noexcept
{
  DescribeName(_archive, _wish.removedDevice);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AcceptWish>& _wish) noexcept
{
  DescribeName(_archive, _wish.device);
  DescribeItem(_archive, _wish.last);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SwitchWish>& _wish) noexcept
{
  Describe(_archive, _wish.fallbackKey);
  DescribeRootKeys(_archive, _wish.rootKeys);
  DescribeName(_archive, _wish.nextFallbackCommitment);
  _archive.Require(NameOf(_wish.fallbackKey).value_or(Crypto::Hash256{}) != _wish.nextFallbackCommitment, EncodingFault::Contradiction);
  DescribeNames(_archive, _wish.notYours, 0, HAD_SEEN_EVENTS_MAX);
  DescribeNames(_archive, _wish.notYourKeys, 0, NOT_YOUR_KEYS_MAX);
  DescribeNames(_archive, _wish.broughtBack, 0, KNOWN_DEVICES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskPrepare>& _asked) noexcept
{
  DescribeName(_archive, _asked.rootKey);
  DescribeChoice(_archive, _asked.wish);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskSubmit>& _asked) noexcept
{
  _archive.Bytes(_asked.event.record, 1, KEY_EVENT_BYTES_MAX);
  _archive.Bytes(_asked.event.signatures, 1, SIGNATURE_RECORD_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskSuspend>& _asked) noexcept
{
  DescribeName(_archive, _asked.device);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskSubmitSwitch>& _asked) noexcept
{
  _archive.Bytes(_asked.event.record, 1, KEY_EVENT_BYTES_MAX);
  _archive.Bytes(_asked.event.signatures, 1, SIGNATURE_RECORD_BYTES_MAX);
  _archive.Bytes(_asked.shown, 0, SIGNATURE_RECORD_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskEvents>& _asked) noexcept
{
  DescribeNames(_archive, _asked.notYourKeys, 0, NOT_YOUR_KEYS_MAX);
  DescribeNames(_archive, _asked.keysHere, 0, KEYS_HERE_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<IdentityRequest>& _request) noexcept
{
  DescribeChoice(_archive, _request);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<EventPrepared>& _prepared) noexcept
{
  _archive.Bytes(_prepared.event, 1, KEY_EVENT_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<EventSubmitted>& _submitted) noexcept
{
  _archive.Enumerated(_submitted.verdict);
  _archive.Flag(_submitted.counts);
  _archive.Require(!_submitted.counts || _submitted.verdict == RecordVerdict::Taken, EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<DeviceSuspended>& _suspended) noexcept
{
  DescribeName(_archive, _suspended.event);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<DevicesKnown>& _known) noexcept
{
  Crypto::Hash256 previous{};
  _archive.List(_known.devices, 0, KNOWN_DEVICES_MAX,
                [&_archive, &previous](auto& _device)
                {
                  DescribeName(_archive, _device.device);
                  _archive.Require(previous < _device.device, EncodingFault::NotInOrder);
                  previous = _device.device;
                  _archive.Enumerated(_device.role);
                  _archive.Flag(_device.isInteractive);
                  _archive.Flag(_device.isThisDevice);
                  _archive.Flag(_device.isRemoved);
                  _archive.Flag(_device.isSuspended);
                  Describe(_archive, _device.chainEnd);
                  _archive.Optional(_device.heir, [&_archive](auto& _heir) { DescribeName(_archive, _heir); });
                  _archive.Flag(_device.decidesNothing);
                  _archive.Require(_device.isRemoved || (!_device.heir && !_device.decidesNothing), EncodingFault::Contradiction);
                });
  _archive.Flag(_known.isContested);
  DescribeNames(_archive, _known.rootKeys, 0, ROOT_KEYS_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SwitchPrepared>& _prepared) noexcept
{
  _archive.Bytes(_prepared.event, 1, KEY_EVENT_BYTES_MAX);
  _archive.Flag(_prepared.isViewFresh);
  _archive.Flag(_prepared.endsContest);
  DescribeNames(_archive, _prepared.rootKeys, 0, ROOT_KEYS_MAX);
  DescribeNames(_archive, _prepared.rootKeysEnded, 0, ROOT_KEYS_MAX);
  DescribeNames(_archive, _prepared.devicesLost, 0, KNOWN_DEVICES_MAX);
  DescribeNames(_archive, _prepared.devicesBack, 0, KNOWN_DEVICES_MAX);
  DescribeNames(_archive, _prepared.devicesHeld, 0, KNOWN_DEVICES_MAX);
  DescribeNames(_archive, _prepared.eventsVoided, 0, SWITCH_NAMES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<EventsKnown>& _known) noexcept
{
  Crypto::Hash256 previous{};
  _archive.List(_known.events, 0, SWITCH_NAMES_MAX,
                [&_archive, &previous](auto& _event)
                {
                  DescribeName(_archive, _event.event);
                  _archive.Require(previous < _event.event, EncodingFault::NotInOrder);
                  previous = _event.event;
                  _archive.U8(_event.kind);
                  _archive.Require(_event.kind >= 1 && _event.kind <= std::variant_size_v<KeyEventBody>, EncodingFault::UnknownNumber);
                  // All zeros is "none" here, which DescribeName would refuse.
                  _archive.Hash(_event.signer);
                  _archive.Hash(_event.subject);
                  _archive.Hash(_event.added);
                  static_assert(std::is_same_v<std::variant_alternative_t<6, KeyEventBody>, ReplaceRootKey>);
                  _archive.Require(_event.added == Crypto::Hash256{} || _event.kind == 7, EncodingFault::Contradiction);
                  _archive.Flag(_event.counts);
                  _archive.Flag(_event.isKept);
                  _archive.Require(!(_event.counts && _event.isKept), EncodingFault::Contradiction);
                });
  _archive.Flag(_known.isContested);
  Crypto::Hash256 previousKey{};
  _archive.List(_known.rootKeys, 0, KNOWN_ROOT_KEYS_MAX,
                [&_archive, &previousKey](auto& _rootKey)
                {
                  Describe(_archive, _rootKey.group);
                  const Crypto::Hash256 name = NameOf(_rootKey.group).value_or(Crypto::Hash256{});
                  _archive.Require(previousKey < name, EncodingFault::NotInOrder);
                  previousKey = name;
                  _archive.Flag(_rootKey.counts);
                  // All zeros is "none" here, which DescribeName would refuse.
                  _archive.Hash(_rootKey.namedBy);
                  _archive.Hash(_rootKey.broughtInBy);
                  _archive.Require(_rootKey.broughtInBy != name, EncodingFault::Contradiction);
                  _archive.Require((_rootKey.namedBy == Crypto::Hash256{}) == (_rootKey.broughtInBy == Crypto::Hash256{}),
                                   EncodingFault::Contradiction);
                });
  _archive.U32(_known.rootKeysLeftOut);
  Crypto::Hash256 previousCommitment{};
  _archive.List(_known.fallbackCommitments, 0, FALLBACK_COMMITMENTS_MAX,
                [&_archive, &previousCommitment](auto& _commitment)
                {
                  DescribeName(_archive, _commitment);
                  _archive.Require(previousCommitment < _commitment, EncodingFault::NotInOrder);
                  previousCommitment = _commitment;
                });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<IdentityResult>& _result) noexcept
{
  DescribeChoice(_archive, _result);
}

template <class Archive>
void DescribeNumbered(Archive& _archive, typename Archive::template Field<std::vector<NumberedRecord>>& _records) noexcept
{
  std::uint64_t previous = 0;
  _archive.List(_records, 0, OWNER_INBOX_REQUESTS_MAX,
                [&_archive, &previous](auto& _record)
                {
                  _archive.U64(_record.number);
                  _archive.Require(previous < _record.number, EncodingFault::NotInOrder);
                  previous = _record.number;
                  _archive.Bytes(_record.record, 1, OWNER_BOX_BYTES_MAX);
                });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<OwnerInbox>& _inbox) noexcept
{
  DescribeNumbered(_archive, _inbox.requests);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<OwnerOutbox>& _outbox) noexcept
{
  _archive.U64(_outbox.doneThrough);
  DescribeNumbered(_archive, _outbox.answers);
  _archive.Require(_outbox.answers.empty() || _outbox.answers.back().number <= _outbox.doneThrough, EncodingFault::Contradiction);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteOwnerRequest(const OwnerRequest& _request) noexcept
{
  return WriteRecord(_request, OWNER_REQUEST_VERSION, OWNER_REQUEST_BYTES_MAX);
}

std::expected<OwnerRequest, EncodingFault> ReadOwnerRequest(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<OwnerRequest>(_bytes, OWNER_REQUEST_VERSION, OWNER_REQUEST_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteOwnerAnswer(const OwnerAnswer& _answer) noexcept
{
  return WriteRecord(_answer, OWNER_ANSWER_VERSION, OWNER_REQUEST_BYTES_MAX);
}

std::expected<OwnerAnswer, EncodingFault> ReadOwnerAnswer(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<OwnerAnswer>(_bytes, OWNER_ANSWER_VERSION, OWNER_REQUEST_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteIdentityRequest(const IdentityRequest& _request) noexcept
{
  return WriteRecord(_request, IDENTITY_REQUEST_VERSION, OWNER_BODY_BYTES_MAX);
}

std::expected<IdentityRequest, EncodingFault> ReadIdentityRequest(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<IdentityRequest>(_bytes, IDENTITY_REQUEST_VERSION, OWNER_BODY_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteIdentityResult(const IdentityResult& _result) noexcept
{
  return WriteRecord(_result, IDENTITY_RESULT_VERSION, OWNER_BODY_BYTES_MAX);
}

std::expected<IdentityResult, EncodingFault> ReadIdentityResult(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<IdentityResult>(_bytes, IDENTITY_RESULT_VERSION, OWNER_BODY_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteOwnerInbox(const OwnerInbox& _inbox) noexcept
{
  return WriteRecord(_inbox, OWNER_INBOX_VERSION, OWNER_BOX_BYTES_MAX);
}

std::expected<OwnerInbox, EncodingFault> ReadOwnerInbox(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<OwnerInbox>(_bytes, OWNER_INBOX_VERSION, OWNER_BOX_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteOwnerOutbox(const OwnerOutbox& _outbox) noexcept
{
  return WriteRecord(_outbox, OWNER_OUTBOX_VERSION, OWNER_BOX_BYTES_MAX);
}

std::expected<OwnerOutbox, EncodingFault> ReadOwnerOutbox(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<OwnerOutbox>(_bytes, OWNER_OUTBOX_VERSION, OWNER_BOX_BYTES_MAX);
}

} // namespace Neuron::Encoding
