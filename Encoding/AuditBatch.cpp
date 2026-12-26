// Encoding/AuditBatch.cpp
#include "pch.h"
#include "Encoding/AuditBatch.h"
#include "Encoding/EffectLayouts.h"
#include "Encoding/ServiceLayouts.h"
#include "Encoding/SharedLayouts.h"

namespace Neuron::Encoding
{

template <> struct LastNumber<AuditUseKind>
{
  static constexpr AuditUseKind VALUE = AuditUseKind::DataSent;
};

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AuditUse>& _use) noexcept
{
  DescribeName(_archive, _use.key.agent);
  DescribeName(_archive, _use.key.task);
  _archive.Enumerated(_use.key.kind);
  _archive.Hash(_use.key.object);
  _archive.U32(_use.key.operation);
  _archive.U32(_use.key.detail);
  _archive.Require(!IsZero(_use.key.object) || _use.key.operation == 0, EncodingFault::Contradiction);
  _archive.U64(_use.count);
  _archive.Require(_use.count != 0, EncodingFault::CountOutOfRange);
  DescribeTime(_archive, _use.firstNanoseconds);
  DescribeTime(_archive, _use.lastNanoseconds);
  _archive.Require(_use.firstNanoseconds <= _use.lastNanoseconds, EncodingFault::TimeOutOfRange);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AuditEffect>& _effect) noexcept
{
  DescribeName(_archive, _effect.task);
  DescribeName(_archive, _effect.intent);
  Describe(_archive, _effect.caller);
  DescribeName(_archive, _effect.fromDevice);
  _archive.Enumerated(_effect.kind);
  DescribeName(_archive, _effect.destination);
  _archive.Hash(_effect.approval);
  _archive.U64(_effect.reservedMicrocents);
  DescribeTime(_archive, _effect.atNanoseconds);
  _archive.Enumerated(_effect.step);
  if (_effect.step == JournalStep::Ended)
  {
    DescribeOutcome(_archive, _effect.outcome);
    _archive.U32(_effect.detail);
    _archive.U64(_effect.spentMicrocents);
    _archive.Require(_effect.spentMicrocents <= _effect.reservedMicrocents, EncodingFault::Contradiction);
  }
  else
  {
    _archive.Require(_effect.outcome == PCode::Outcome::Done && _effect.detail == 0 && _effect.spentMicrocents == 0,
                     EncodingFault::Contradiction);
  }
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AuditBatch>& _batch) noexcept
{
  _archive.U64(_batch.number);
  _archive.Require(_batch.number != 0, EncodingFault::CountOutOfRange);
  DescribeTime(_archive, _batch.openedAtNanoseconds);
  DescribeTime(_archive, _batch.closedAtNanoseconds);
  _archive.Require(_batch.openedAtNanoseconds <= _batch.closedAtNanoseconds, EncodingFault::TimeOutOfRange);
  _archive.Optional(_batch.gap,
                    [&_archive](auto& _gap)
                    {
                      DescribeTime(_archive, _gap.sinceNanoseconds);
                      DescribeTime(_archive, _gap.untilNanoseconds);
                      _archive.Require(_gap.sinceNanoseconds <= _gap.untilNanoseconds, EncodingFault::TimeOutOfRange);
                    });
  AuditUseKey previous{};
  _archive.List(_batch.uses, 0, AUDIT_USES_MAX,
                [&_archive, &previous](auto& _use)
                {
                  Describe(_archive, _use);
                  // The first is above this too, since no agent is zeros.
                  _archive.Require(previous < _use.key, EncodingFault::NotInOrder);
                  previous = _use.key;
                });
  _archive.List(_batch.effects, 0, AUDIT_EFFECTS_MAX, [&_archive](auto& _effect) { Describe(_archive, _effect); });
  Crypto::Hash256 agent{};
  _archive.List(_batch.others, 0, AUDIT_OTHERS_MAX,
                [&_archive, &agent](auto& _other)
                {
                  DescribeName(_archive, _other.agent);
                  _archive.U64(_other.count);
                  _archive.Require(_other.count != 0, EncodingFault::CountOutOfRange);
                  _archive.Require(agent < _other.agent, EncodingFault::NotInOrder);
                  agent = _other.agent;
                });
  _archive.U64(_batch.uncounted);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AuditMark>& _mark) noexcept
{
  _archive.Optional(_mark.log, [&_archive](auto& _name) { DescribeName(_archive, _name); });
  _archive.U64(_mark.nextNumber);
  _archive.Require(_mark.nextNumber != 0, EncodingFault::CountOutOfRange);
  _archive.Optional(_mark.lastChange, [&_archive](auto& _name) { DescribeName(_archive, _name); });
  // A batch was written exactly if there is a write that holds it, and for that there has to be a log.
  _archive.Require(_mark.lastChange.has_value() == (_mark.nextNumber > 1), EncodingFault::Contradiction);
  _archive.Require(_mark.log.has_value() || !_mark.lastChange.has_value(), EncodingFault::Contradiction);
  _archive.Optional(_mark.openSinceNanoseconds, [&_archive](auto& _since) { DescribeTime(_archive, _since); });
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteAuditBatch(const AuditBatch& _batch) noexcept
{
  return WriteRecord(_batch, AUDIT_BATCH_VERSION, AUDIT_BATCH_BYTES_MAX);
}

std::expected<AuditBatch, EncodingFault> ReadAuditBatch(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<AuditBatch>(_bytes, AUDIT_BATCH_VERSION, AUDIT_BATCH_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteAuditMark(const AuditMark& _mark) noexcept
{
  return WriteRecord(_mark, AUDIT_MARK_VERSION, AUDIT_MARK_BYTES_MAX);
}

std::expected<AuditMark, EncodingFault> ReadAuditMark(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<AuditMark>(_bytes, AUDIT_MARK_VERSION, AUDIT_MARK_BYTES_MAX);
}

} // namespace Neuron::Encoding
