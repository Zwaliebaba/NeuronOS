// RuntimeServiceCore/RuntimeRecords.cpp
#include "pch.h"
#include "RuntimeServiceCore/RuntimeRecords.h"
#include "Crypto/HashKind.h"
#include "Encoding/CallLayouts.h"
#include "Encoding/Layout.h"
#include "Encoding/ServiceLayouts.h"
#include "Encoding/ServiceParts.h"
#include "Encoding/SharedLayouts.h"

#include <limits>

namespace Neuron::Encoding
{

template <> struct LastNumber<RuntimeServiceCore::KeptState>
{
  static constexpr RuntimeServiceCore::KeptState VALUE = RuntimeServiceCore::KeptState::Delivered;
};

} // namespace Neuron::Encoding

namespace Neuron::RuntimeServiceCore
{

namespace
{

// Numbers no call of an activation has: an activation stops long before it has made this many.
constexpr std::uint64_t ACTIVATION_RECORD_INDEX = std::numeric_limits<std::uint64_t>::max();
constexpr std::uint64_t KEPT_INTENT_INDEX = ACTIVATION_RECORD_INDEX - 1;
constexpr std::uint64_t DELIVERY_INDEX = ACTIVATION_RECORD_INDEX - 2;

} // namespace

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<StoredAnswer>& _answer) noexcept
{
  Encoding::DescribeOutcome(_archive, _answer.outcome);
  _archive.U32(_answer.detail);
  _archive.Flag(_answer.isWorkOwed);
  _archive.Bytes(_answer.values, 0, Encoding::REMOTE_VALUES_BYTES_MAX);
  _archive.Require(!_answer.isWorkOwed || _answer.outcome == PCode::Outcome::Done, Encoding::EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SentNote>& _note) noexcept
{
  _archive.U64(_note.callNumber);
  _archive.Hash(_note.fingerprint);
  _archive.Optional(_note.receiver, [&_archive](auto& _receiver) { Encoding::DescribeName(_archive, _receiver); });
  _archive.U64(_note.endsAtNanoseconds);
  _archive.Optional(_note.told,
                    [&_archive](auto& _told)
                    {
                      Encoding::DescribeOutcome(_archive, _told.outcome);
                      _archive.U32(_told.detail);
                      _archive.Require(PCode::EffectOf(_told.outcome) == PCode::Effect::None, Encoding::EncodingFault::Contradiction);
                    });
  _archive.Require(_note.receiver.has_value() || _note.told.has_value(), Encoding::EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ActivationRecord>& _record) noexcept
{
  Encoding::DescribeName(_archive, _record.intent);
  _archive.Hash(_record.fingerprint);
  _archive.U64(_record.startChangeCount);
  // None for a program the installation starts, which has no object of its own.
  Encoding::DescribeNames(_archive, _record.startHeads, 0, Encoding::FOLLOWED_CHANGES_MAX);
  std::uint64_t numberAfter = 0;
  _archive.List(_record.sent, 0, SENT_NOTES_MAX,
                [&_archive, &numberAfter](auto& _note)
                {
                  Describe(_archive, _note);
                  _archive.Require(_note.callNumber >= numberAfter, Encoding::EncodingFault::Contradiction);
                  numberAfter = _note.callNumber + 1;
                });
  _archive.Optional(_record.answer, [&_archive](auto& _answer) { Describe(_archive, _answer); });
  _archive.U64(_record.endsAtNanoseconds);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<KeptIntentRecord>& _record) noexcept
{
  Encoding::DescribeName(_archive, _record.object);
  Encoding::DescribeName(_archive, _record.intent);
  _archive.U64(_record.token);
  _archive.U64(_record.attemptNanoseconds);
  Encoding::Describe(_archive, _record.capability);
  Encoding::DescribeName(_archive, _record.interfaceHash);
  _archive.U32(_record.operation);
  _archive.Bytes(_record.values, 0, Encoding::REMOTE_VALUES_BYTES_MAX);
  _archive.Optional(_record.receiver, [&_archive](auto& _receiver) { Encoding::DescribeName(_archive, _receiver); });
  _archive.Flag(_record.wasSent);
  _archive.U64(_record.endsAtNanoseconds);
  _archive.Enumerated(_record.state);
  Encoding::DescribeOutcome(_archive, _record.outcome);
  _archive.U32(_record.detail);
  // Nothing is sent before a receiver is bound, and the end is set with the first attempt that is sent.
  _archive.Require(!_record.wasSent || (_record.receiver.has_value() && _record.endsAtNanoseconds != 0),
                   Encoding::EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RuntimeRecord>& _record) noexcept
{
  Encoding::DescribeChoice(_archive, _record);
}

Crypto::Hash256 ActivationRecordName(const Crypto::Hash256& _intent) noexcept
{
  return Encoding::DeriveIntent(_intent, ACTIVATION_RECORD_INDEX);
}

Crypto::Hash256 KeptIntentName(const Crypto::Hash256& _intent) noexcept
{
  return Encoding::DeriveIntent(_intent, KEPT_INTENT_INDEX);
}

Crypto::Hash256 DeliveryIntent(const Crypto::Hash256& _keptIntent) noexcept
{
  return Encoding::DeriveIntent(_keptIntent, DELIVERY_INDEX);
}

Crypto::Hash256 ProgramIntent(const Encoding::StartedProgram& _program, std::uint64_t _number) noexcept
{
  // The entry as a record of its own is longer than what DeriveIntent hashes, so it can't be taken for a derived one.
  const auto bytes = Encoding::WriteStartedPrograms({.programs = {_program}});
  const Crypto::Hash256 entry =
    Crypto::HashOf(Crypto::HashKind::Intent, bytes ? std::span<const std::uint8_t>(*bytes) : std::span<const std::uint8_t>());
  return Encoding::DeriveIntent(entry, _number);
}

std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault> WriteRuntimeRecord(const RuntimeRecord& _record) noexcept
{
  return Encoding::WriteRecord(_record, RUNTIME_RECORD_VERSION, Encoding::KEPT_BYTES_MAX);
}

std::expected<RuntimeRecord, Encoding::EncodingFault> ReadRuntimeRecord(std::span<const std::uint8_t> _bytes) noexcept
{
  return Encoding::ReadRecord<RuntimeRecord>(_bytes, RUNTIME_RECORD_VERSION, Encoding::KEPT_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault> WriteStoredAnswer(const StoredAnswer& _answer) noexcept
{
  return Encoding::WriteRecord(_answer, RUNTIME_RECORD_VERSION, Encoding::KEPT_BYTES_MAX);
}

std::expected<StoredAnswer, Encoding::EncodingFault> ReadStoredAnswer(std::span<const std::uint8_t> _bytes) noexcept
{
  return Encoding::ReadRecord<StoredAnswer>(_bytes, RUNTIME_RECORD_VERSION, Encoding::KEPT_BYTES_MAX);
}

} // namespace Neuron::RuntimeServiceCore
