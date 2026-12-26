// Tests/EncodingTests/EffectTests.cpp: what leaves your devices, what you decided about it, and what is kept of it.
#include "pch.h"
#include "Encoding/Effect.h"
#include "Tests/EncodingTests/SampleValues.h"
#include "Tests/EncodingTests/Samples.h"

#include <cstdint>
#include <utility>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::EffectApproval;
using Encoding::EffectKind;
using Encoding::EffectOrder;
using Encoding::EncodingFault;
using Encoding::ExportDecision;
using Encoding::ExportPermit;
using Encoding::JournalEntry;
using Encoding::JournalStep;

[[nodiscard]] Encoding::Principal Instance()
{
  return {.kind = Encoding::PrincipalKind::Agent, .name = Name(0x98)};
}

[[nodiscard]] EffectOrder DataOrder()
{
  return {.caller = Instance(),
          .kind = EffectKind::SendData,
          .destination = Name(0xD1),
          .interfaceHash = Name(0x71),
          .operation = 3,
          .costMicrocentsMax = 0,
          .decision = Name(0xD2),
          .approval = {},
          .fields = {{.number = 0, .bytes = {1, 2, 3}}}};
}

[[nodiscard]] EffectOrder BookingOrder()
{
  return {.caller = {.kind = Encoding::PrincipalKind::Device, .name = Name(0x11)},
          .kind = EffectKind::Booking,
          .destination = Name(0xD1),
          .interfaceHash = Name(0x71),
          .operation = 4,
          .costMicrocentsMax = 250'000,
          .decision = Name(0xD2),
          .approval = Name(0xD3),
          .fields = {{.number = 1, .bytes = {}}, {.number = 2, .bytes = {4, 5}}}};
}

[[nodiscard]] ExportDecision Decision()
{
  return {.task = Name(0x93),
          .decidedBy = Name(0x11),
          .issuedAtNanoseconds = START_NANOSECONDS,
          .expiresAtNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS,
          .destination = Name(0xD1),
          .regions = {Region("eu-north"), Region("eu-west")},
          .interfaceHash = Name(0x71),
          .fields = {{.operation = 3, .field = 0}, {.operation = 3, .field = 2}, {.operation = 4, .field = 1}}};
}

[[nodiscard]] ExportPermit Permit()
{
  return {.decision = Name(0xD4),
          .goodUntilNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS,
          .regions = {Region("eu-north"), Region("eu-west")}};
}

[[nodiscard]] EffectApproval ApprovalOfAPayment()
{
  return {.task = Name(0x93),
          .decidedBy = Name(0x11),
          .issuedAtNanoseconds = START_NANOSECONDS,
          .expiresAtNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS,
          .who = Instance(),
          .kind = EffectKind::Payment,
          .destination = Name(0xD1)};
}

[[nodiscard]] JournalEntry Dispatching()
{
  return {.task = Name(0x93),
          .intent = Name(0x72),
          .fingerprint = Name(0x78),
          .caller = Instance(),
          .kind = EffectKind::SendData,
          .destination = Name(0xD1),
          .decision = Name(0xD2),
          .approval = {},
          .reservedMicrocents = 0,
          .endsAtNanoseconds = START_NANOSECONDS + HOUR_NANOSECONDS,
          .dispatchedAtNanoseconds = START_NANOSECONDS + 1,
          .step = JournalStep::Dispatching,
          .outcome = PCode::Outcome::Done,
          .detail = 0,
          .spentMicrocents = 0,
          .endedAtNanoseconds = 0,
          .receipt = {}};
}

[[nodiscard]] JournalEntry Ended()
{
  JournalEntry entry = Dispatching();
  entry.kind = EffectKind::Booking;
  entry.approval = Name(0xD3);
  entry.reservedMicrocents = 500'000;
  entry.step = JournalStep::Ended;
  entry.outcome = PCode::Outcome::Rejected;
  entry.detail = 256;
  entry.spentMicrocents = 200'000;
  entry.endedAtNanoseconds = START_NANOSECONDS + 2;
  entry.receipt = {6, 7};
  return entry;
}

} // namespace

TEST_CLASS(EffectTests)
{
public:
  TEST_METHOD(TheOrders)
  {
    RequireSample(SAMPLE_EFFECT_ORDER_DATA, DataOrder(), Encoding::WriteEffectOrder, Encoding::ReadEffectOrder);
    RequireSample(SAMPLE_EFFECT_ORDER_BOOKING, BookingOrder(), Encoding::WriteEffectOrder, Encoding::ReadEffectOrder);
  }

  TEST_METHOD(TheDecisionsAndTheirNames)
  {
    RequireSample(SAMPLE_EXPORT_DECISION, Decision(), Encoding::WriteExportDecision, Encoding::ReadExportDecision);
    RequireSameName(SAMPLE_EXPORT_DECISION_HASH, Encoding::ExportDecisionName(BytesOf(SAMPLE_EXPORT_DECISION)));
    RequireSample(SAMPLE_EXPORT_PERMIT, Permit(), Encoding::WriteExportPermit, Encoding::ReadExportPermit);
    RequireSample(SAMPLE_EFFECT_APPROVAL, ApprovalOfAPayment(), Encoding::WriteEffectApproval, Encoding::ReadEffectApproval);
    RequireSameName(SAMPLE_EFFECT_APPROVAL_HASH, Encoding::EffectApprovalName(BytesOf(SAMPLE_EFFECT_APPROVAL)));
  }

  TEST_METHOD(WhatTheJournalKeeps)
  {
    RequireSample(SAMPLE_JOURNAL_DISPATCHING, Dispatching(), Encoding::WriteJournalEntry, Encoding::ReadJournalEntry);
    RequireSample(SAMPLE_JOURNAL_ENDED, Ended(), Encoding::WriteJournalEntry, Encoding::ReadJournalEntry);
    RequireSample(SAMPLE_SPENDING_TOTAL,
                  Encoding::SpendingTotal{.reservedMicrocents = 500'000, .spentMicrocents = 200'000, .effectCount = 3},
                  Encoding::WriteSpendingTotal, Encoding::ReadSpendingTotal);
    RequireSample(SAMPLE_JOURNAL_START, Encoding::JournalStart{.tookOverAtNanoseconds = START_NANOSECONDS, .isGapAccepted = true},
                  Encoding::WriteJournalStart, Encoding::ReadJournalStart);
  }

  TEST_METHOD(TheNamesTheJournalKeepsThingsUnder)
  {
    RequireSameName(SAMPLE_EFFECTS_INTERFACE, Encoding::EffectsInterface());
    RequireSameName(SAMPLE_JOURNAL_ENTRY_NAME, Encoding::JournalEntryName(Name(0x93), Name(0x72)));
    RequireSameName(SAMPLE_JOURNAL_START_NAME, Encoding::JournalStartName(Name(0x93)));
    RequireSameName(SAMPLE_SPENDING_TOTAL_NAME, Encoding::SpendingTotalName(Name(0x93), Name(0xD3)));
  }

  TEST_METHOD(TheFieldsOfAnOrderAreInOrderAndEachOnce)
  {
    EffectOrder order = BookingOrder();
    order.fields[1].number = order.fields[0].number;
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteEffectOrder(order));
    order = BookingOrder();
    std::swap(order.fields[0], order.fields[1]);
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteEffectOrder(order));
  }

  TEST_METHOD(DataThatIsSentSpendsNothingAndTakesNoApproval)
  {
    EffectOrder order = DataOrder();
    order.costMicrocentsMax = 1;
    RequireFault(EncodingFault::Contradiction, Encoding::WriteEffectOrder(order));
    order = DataOrder();
    order.approval = Name(0xD3);
    RequireFault(EncodingFault::Contradiction, Encoding::WriteEffectOrder(order));
  }

  TEST_METHOD(WhatIsNotDataTakesAnApproval)
  {
    EffectOrder order = BookingOrder();
    order.approval.reset();
    RequireFault(EncodingFault::Contradiction, Encoding::WriteEffectOrder(order));
  }

  TEST_METHOD(TheExportedFieldsAreInOrderAndEachOnce)
  {
    ExportDecision decision = Decision();
    decision.fields[1] = decision.fields[0];
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteExportDecision(decision));
    decision = Decision();
    std::swap(decision.fields[1], decision.fields[2]);
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteExportDecision(decision));
  }

  TEST_METHOD(RegionsAreNamesInOrderAndAtLeastOne)
  {
    using Regions = std::vector<Encoding::RegionName>;
    const auto require = [](EncodingFault _fault, const Regions& _regions)
    {
      ExportDecision decision = Decision();
      decision.regions = _regions;
      RequireFault(_fault, Encoding::WriteExportDecision(decision));
      ExportPermit permit = Permit();
      permit.regions = _regions;
      RequireFault(_fault, Encoding::WriteExportPermit(permit));
    };
    require(EncodingFault::NotInOrder, {Region("eu-west"), Region("eu-north")});
    require(EncodingFault::NotInOrder, {Region("eu-west"), Region("eu-west")});
    require(EncodingFault::UnknownNumber, {Region("EU")});
    require(EncodingFault::SizeOutOfRange, {Region("")});
    require(EncodingFault::CountOutOfRange, {});
  }

  TEST_METHOD(ADecisionEndsAfterItBegan)
  {
    ExportDecision decision = Decision();
    decision.expiresAtNanoseconds = decision.issuedAtNanoseconds;
    RequireFault(EncodingFault::TimeOutOfRange, Encoding::WriteExportDecision(decision));
    EffectApproval approval = ApprovalOfAPayment();
    approval.expiresAtNanoseconds = approval.issuedAtNanoseconds;
    RequireFault(EncodingFault::TimeOutOfRange, Encoding::WriteEffectApproval(approval));
  }

  TEST_METHOD(NoApprovalOfAnEffectLetsDataLeave)
  {
    EffectApproval approval = ApprovalOfAPayment();
    approval.kind = EffectKind::SendData;
    RequireFault(EncodingFault::Contradiction, Encoding::WriteEffectApproval(approval));
  }

  TEST_METHOD(NoMoreIsSpentThanWasReserved)
  {
    JournalEntry entry = Ended();
    entry.spentMicrocents = entry.reservedMicrocents;
    Assert::IsTrue(Encoding::WriteJournalEntry(entry).has_value());
    ++entry.spentMicrocents;
    RequireFault(EncodingFault::Contradiction, Encoding::WriteJournalEntry(entry));
  }

  TEST_METHOD(AnEntryThatHasNotEndedSaysNothingOfItsEnd)
  {
    const auto isRefused = [](const auto& _change)
    {
      JournalEntry entry = Dispatching();
      _change(entry);
      RequireFault(EncodingFault::Contradiction, Encoding::WriteJournalEntry(entry));
    };
    isRefused([](JournalEntry& _entry) { _entry.receipt = {1}; });
    isRefused([](JournalEntry& _entry) { _entry.outcome = PCode::Outcome::Rejected; });
    isRefused([](JournalEntry& _entry) { _entry.detail = 1; });
    isRefused([](JournalEntry& _entry) { _entry.spentMicrocents = 1; });
    isRefused([](JournalEntry& _entry) { _entry.endedAtNanoseconds = 1; });
  }
};

} // namespace Neuron::EncodingTests
