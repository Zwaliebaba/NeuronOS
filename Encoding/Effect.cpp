// Encoding/Effect.cpp
#include "pch.h"
#include "Encoding/Effect.h"
#include "Crypto/HashKind.h"
#include "Encoding/ServiceLayouts.h"
#include "Encoding/SharedLayouts.h"

#include <algorithm>
#include <array>
#include <string_view>

namespace Neuron::Encoding
{

namespace
{

// What the interface of a task's object is named by. Nothing describes it as P-code does an app's interface: the broker
// serves it and no component does.
constexpr std::string_view EFFECTS_INTERFACE_TEXT = "NeuronCore effects journal 1";

[[nodiscard]] Crypto::Hash256 NameOfTwo(Crypto::HashKind _kind, const Crypto::Hash256& _first, const Crypto::Hash256& _second) noexcept
{
  std::array<std::uint8_t, 2 * Crypto::HASH256_BYTES> bytes{};
  std::ranges::copy(_second, std::ranges::copy(_first, bytes.begin()).out);
  return Crypto::HashOf(_kind, bytes);
}

} // namespace

template <> struct LastNumber<EffectKind>
{
  static constexpr EffectKind VALUE = EffectKind::Payment;
};

template <> struct LastNumber<JournalStep>
{
  static constexpr JournalStep VALUE = JournalStep::Ended;
};

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<EffectOrder>& _order) noexcept
{
  Describe(_archive, _order.caller);
  _archive.Enumerated(_order.kind);
  DescribeName(_archive, _order.destination);
  DescribeName(_archive, _order.interfaceHash);
  _archive.U32(_order.operation);
  _archive.U64(_order.costMicrocentsMax);
  DescribeName(_archive, _order.decision);
  _archive.Optional(_order.approval, [&_archive](auto& _name) { DescribeName(_archive, _name); });
  bool isFirst = true;
  std::uint32_t previous = 0;
  _archive.List(_order.fields, 0, ORDER_FIELDS_MAX,
                [&_archive, &isFirst, &previous](auto& _field)
                {
                  _archive.U32(_field.number);
                  _archive.Require(isFirst || previous < _field.number, EncodingFault::NotInOrder);
                  isFirst = false;
                  previous = _field.number;
                  _archive.Bytes(_field.bytes, 0, EFFECT_ORDER_BYTES_MAX);
                });
  // Data that is sent changes nothing at the other end, so it spends nothing and takes no approval beside the decision.
  const bool isData = _order.kind == EffectKind::SendData;
  _archive.Require(!isData || _order.costMicrocentsMax == 0, EncodingFault::Contradiction);
  _archive.Require(isData != _order.approval.has_value(), EncodingFault::Contradiction);
}

template <class Archive> void DescribeRegions(Archive& _archive, typename Archive::template Field<std::vector<std::uint32_t>>& _regions) noexcept
{
  std::uint32_t previousRegion = 0;
  _archive.List(_regions, 1, EXPORT_REGIONS_MAX,
                [&_archive, &previousRegion](auto& _region)
                {
                  _archive.U32(_region);
                  _archive.Require(previousRegion < _region, EncodingFault::NotInOrder);
                  previousRegion = _region;
                });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ExportDecision>& _decision) noexcept
{
  DescribeName(_archive, _decision.task);
  DescribeName(_archive, _decision.decidedBy);
  DescribeLifetime(_archive, _decision.issuedAtNanoseconds, _decision.expiresAtNanoseconds);
  DescribeName(_archive, _decision.destination);
  DescribeRegions(_archive, _decision.regions);
  DescribeName(_archive, _decision.interfaceHash);
  bool isFirst = true;
  ExportedField previous{};
  _archive.List(_decision.fields, 0, EXPORTED_FIELDS_MAX,
                [&_archive, &isFirst, &previous](auto& _field)
                {
                  _archive.U32(_field.operation);
                  _archive.U32(_field.field);
                  const ExportedField field{.operation = _field.operation, .field = _field.field};
                  _archive.Require(isFirst || previous < field, EncodingFault::NotInOrder);
                  isFirst = false;
                  previous = field;
                });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ExportPermit>& _permit) noexcept
{
  DescribeName(_archive, _permit.decision);
  DescribeTime(_archive, _permit.goodUntilNanoseconds);
  DescribeRegions(_archive, _permit.regions);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<EffectApproval>& _approval) noexcept
{
  DescribeName(_archive, _approval.task);
  DescribeName(_archive, _approval.decidedBy);
  DescribeLifetime(_archive, _approval.issuedAtNanoseconds, _approval.expiresAtNanoseconds);
  Describe(_archive, _approval.who);
  _archive.Enumerated(_approval.kind);
  _archive.Require(_approval.kind != EffectKind::SendData, EncodingFault::Contradiction);
  DescribeName(_archive, _approval.destination);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<JournalEntry>& _entry) noexcept
{
  DescribeName(_archive, _entry.task);
  DescribeName(_archive, _entry.intent);
  DescribeName(_archive, _entry.fingerprint);
  Describe(_archive, _entry.caller);
  _archive.Enumerated(_entry.kind);
  DescribeName(_archive, _entry.destination);
  _archive.Hash(_entry.decision);
  _archive.Hash(_entry.approval);
  _archive.U64(_entry.reservedMicrocents);
  DescribeTime(_archive, _entry.endsAtNanoseconds);
  _archive.U64(_entry.dispatchedAtNanoseconds);
  _archive.Enumerated(_entry.step);
  const bool hasEnded = _entry.step == JournalStep::Ended;
  if (hasEnded)
  {
    DescribeOutcome(_archive, _entry.outcome);
    _archive.U32(_entry.detail);
    _archive.U64(_entry.spentMicrocents);
    _archive.U64(_entry.endedAtNanoseconds);
    _archive.Bytes(_entry.receipt, 0, RECEIPT_BYTES_MAX);
    _archive.Require(_entry.spentMicrocents <= _entry.reservedMicrocents, EncodingFault::Contradiction);
  }
  else
  {
    // What an entry that has not ended says of its end is what nobody filled in.
    _archive.Require(_entry.outcome == PCode::Outcome::Done && _entry.detail == 0 && _entry.spentMicrocents == 0 &&
                       _entry.endedAtNanoseconds == 0 && _entry.receipt.empty(),
                     EncodingFault::Contradiction);
  }
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SpendingTotal>& _total) noexcept
{
  _archive.U64(_total.reservedMicrocents);
  _archive.U64(_total.spentMicrocents);
  _archive.U64(_total.effectCount);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<JournalStart>& _start) noexcept
{
  DescribeTime(_archive, _start.tookOverAtNanoseconds);
  _archive.Flag(_start.isGapAccepted);
}

Crypto::Hash256 EffectsInterface() noexcept
{
  std::array<std::uint8_t, EFFECTS_INTERFACE_TEXT.size()> bytes{};
  std::ranges::copy(EFFECTS_INTERFACE_TEXT, bytes.begin());
  return Crypto::HashOf(Crypto::HashKind::Interface, bytes);
}

Crypto::Hash256 JournalEntryName(const Crypto::Hash256& _task, const Crypto::Hash256& _intent) noexcept
{
  return NameOfTwo(Crypto::HashKind::JournalEntry, _task, _intent);
}

Crypto::Hash256 SpendingTotalName(const Crypto::Hash256& _task, const Crypto::Hash256& _approvalOrPrincipal) noexcept
{
  return NameOfTwo(Crypto::HashKind::SpendingTotal, _task, _approvalOrPrincipal);
}

Crypto::Hash256 JournalStartName(const Crypto::Hash256& _task) noexcept
{
  return JournalEntryName(_task, Crypto::Hash256{});
}

Crypto::Hash256 ExportDecisionName(std::span<const std::uint8_t> _decision) noexcept
{
  return Crypto::HashOf(Crypto::HashKind::ExportDecision, _decision);
}

Crypto::Hash256 EffectApprovalName(std::span<const std::uint8_t> _approval) noexcept
{
  return Crypto::HashOf(Crypto::HashKind::EffectApproval, _approval);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteEffectOrder(const EffectOrder& _order) noexcept
{
  return WriteRecord(_order, EFFECT_ORDER_VERSION, EFFECT_ORDER_BYTES_MAX);
}

std::expected<EffectOrder, EncodingFault> ReadEffectOrder(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<EffectOrder>(_bytes, EFFECT_ORDER_VERSION, EFFECT_ORDER_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteExportDecision(const ExportDecision& _decision) noexcept
{
  return WriteRecord(_decision, EXPORT_DECISION_VERSION, EXPORT_DECISION_BYTES_MAX);
}

std::expected<ExportDecision, EncodingFault> ReadExportDecision(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<ExportDecision>(_bytes, EXPORT_DECISION_VERSION, EXPORT_DECISION_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteExportPermit(const ExportPermit& _permit) noexcept
{
  return WriteRecord(_permit, EXPORT_DECISION_VERSION, EXPORT_DECISION_BYTES_MAX);
}

std::expected<ExportPermit, EncodingFault> ReadExportPermit(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<ExportPermit>(_bytes, EXPORT_DECISION_VERSION, EXPORT_DECISION_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteEffectApproval(const EffectApproval& _approval) noexcept
{
  return WriteRecord(_approval, EFFECT_APPROVAL_VERSION, EFFECT_APPROVAL_BYTES_MAX);
}

std::expected<EffectApproval, EncodingFault> ReadEffectApproval(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<EffectApproval>(_bytes, EFFECT_APPROVAL_VERSION, EFFECT_APPROVAL_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteJournalEntry(const JournalEntry& _entry) noexcept
{
  return WriteRecord(_entry, JOURNAL_ENTRY_VERSION, JOURNAL_ENTRY_BYTES_MAX);
}

std::expected<JournalEntry, EncodingFault> ReadJournalEntry(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<JournalEntry>(_bytes, JOURNAL_ENTRY_VERSION, JOURNAL_ENTRY_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteSpendingTotal(const SpendingTotal& _total) noexcept
{
  return WriteRecord(_total, JOURNAL_ENTRY_VERSION, JOURNAL_ENTRY_BYTES_MAX);
}

std::expected<SpendingTotal, EncodingFault> ReadSpendingTotal(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<SpendingTotal>(_bytes, JOURNAL_ENTRY_VERSION, JOURNAL_ENTRY_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteJournalStart(const JournalStart& _start) noexcept
{
  return WriteRecord(_start, JOURNAL_ENTRY_VERSION, JOURNAL_ENTRY_BYTES_MAX);
}

std::expected<JournalStart, EncodingFault> ReadJournalStart(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<JournalStart>(_bytes, JOURNAL_ENTRY_VERSION, JOURNAL_ENTRY_BYTES_MAX);
}

} // namespace Neuron::Encoding
