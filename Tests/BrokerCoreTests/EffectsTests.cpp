// Tests/BrokerCoreTests/EffectsTests.cpp
//
// What leaves your devices (ADR-088, ADR-089): nothing without a decision, an effect once, an approved amount and no
// more, and nothing after what let it leave was ended. The machine that is not yours is a stand-in that counts what it
// was sent.
#include "pch.h"
#include "BrokerCore/EffectsJournal.h"
#include "BrokerCore/Outside.h"
#include "BrokerCore/ServingParts.h"
#include "Encoding/Effect.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/Machine.h"

#include <map>
#include <set>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using BrokerCore::DetailOf;
using Encoding::EffectKind;
using Encoding::ServiceDetail;
using PCode::Outcome;

constexpr std::uint64_t MINUTE = 60 * SECOND;

/// A machine that is not yours. It does what it is sent, once for an intent where it honors one, and says so.
class OutsideStandIn final : public BrokerCore::Outside
{
public:
  [[nodiscard]] std::optional<std::uint32_t> RegionOf(const Hash256& _destination) const noexcept override
  {
    return _destination == destination ? std::optional(region) : std::nullopt;
  }
  [[nodiscard]] bool HonorsIntentKey(const Hash256&) const noexcept override
  {
    return honorsIntentKey;
  }
  void Send(BrokerCore::OutsideSend&& _send, OnAnswer&& _onAnswer) noexcept override
  {
    sent.push_back(_send);
    if (_send.intent && (!honorsIntentKey || known.insert(*_send.intent).second))
    {
      ++doneCount[*_send.intent];
    }
    _onAnswer({.outcome = outcome, .detail = 0, .spentMicrocents = spentMicrocents, .receipt = receipt});
  }

  Hash256 destination = Filled(0x70);
  std::uint32_t region = 1;
  bool honorsIntentKey = false;
  Outcome outcome = Outcome::Done;
  std::uint64_t spentMicrocents = 0;
  Bytes receipt = {7, 7};
  std::vector<BrokerCore::OutsideSend> sent;
  std::set<Hash256> known;
  std::map<Hash256, std::size_t> doneCount; // how often each intent was carried out
};

/// A household with a task as the workspace makes one, decided by the center, and a worker of that task that the center
/// and the laptop host. Made once for a test, since signing takes most of a run's time.
struct Prepared
{
  Prepared()
  {
    const Encoding::ActiveBinding binding{.app = Filled(0x50), .component = Filled(0x51), .exportedInterface = Filled(0x52)};
    const Encoding::DecidedByOneDevice byCenter{house.devices[CENTER].name};
    job = house.Create({.mode = byCenter, .objectType = Encoding::TASK_OBJECT_TYPE, .owningTask = {}, .binding = {}});
    secret = house.Create({.mode = byCenter, .objectType = Encoding::TASK_OBJECT_TYPE, .owningTask = {}, .binding = {}});
    worker = house.Create({.mode = Encoding::MergeMode{}, .objectType = 6, .owningTask = job, .binding = binding});
    credentials = {house.Approved(job, Encoding::MarkNotSensitive{}), house.Hosting(CENTER, worker, CENTER, job),
                   house.Hosting(CENTER, worker, LAPTOP, job)};
  }

  Household house;
  Hash256 job{};
  Hash256 secret{}; // a task that nothing says is not sensitive
  Hash256 worker{};
  std::vector<Credential> credentials;
};

struct Effects
{
  explicit Effects(const Prepared& _prepared, std::initializer_list<std::size_t> _devices = {CENTER}, std::uint64_t _seed = 1,
                   bool _hasOutside = true)
    : prepared(_prepared),
      machine(house, _devices, false, _seed,
              [this, _hasOutside](Platform::Port& _port) { return std::make_unique<BrokerCore::Broker>(_port, _hasOutside ? &outside : nullptr); })
  {
    for (std::size_t place = 0; place != _devices.size(); ++place)
    {
      auto& held = machine.At(place).store.credentials;
      held.insert(held.end(), prepared.credentials.begin(), prepared.credentials.end());
    }
  }

  void Start()
  {
    machine.Start();
    Assert::IsTrue(machine.RunUntil([this] { return machine.HasSaid("is ready"); }), L"the broker did not start");
    // An effect takes a fresh view: each broker has heard of a device that is not the one that asks.
    for (std::size_t place = 0; place != machine.around.installations.size(); ++place)
    {
      machine.ReadLogOf(place, house.devices[EDGE].name);
    }
  }

  [[nodiscard]] Principal Center() const
  {
    return DevicePrincipal(house.devices[CENTER].name);
  }

  /// A call to the task's object, as the runtime of a device sends one.
  [[nodiscard]] Encoding::SendCall Call(std::uint32_t _operation, Bytes _values, const Principal& _caller,
                                        Encoding::CallPurpose _purpose = Encoding::ReadPurpose{}) const
  {
    return {.caller = _caller,
            .receiver = house.devices[CENTER].name,
            .capability = {.object = task, .delegation = {}},
            .interfaceHash = Encoding::EffectsInterface(),
            .operation = _operation,
            .purpose = std::move(_purpose),
            .evidence = Encoding::EvidencePolicy::Yours,
            .passedHandles = {},
            .values = std::move(_values),
            .kept = {},
            .task = task};
  }

  [[nodiscard]] Encoding::ExportDecision Decision() const
  {
    return {.task = task,
            .decidedBy = house.devices[CENTER].name,
            .issuedAtNanoseconds = WALL_START - MINUTE,
            .expiresAtNanoseconds = WALL_START + DAY,
            .destination = outside.destination,
            .regions = {1, 4},
            .interfaceHash = Filled(0x71),
            .fields = {{.operation = 2, .field = 0}, {.operation = 2, .field = 1}}};
  }
  [[nodiscard]] Encoding::EffectApproval Approval(const Principal& _who) const
  {
    return {.task = task,
            .decidedBy = house.devices[CENTER].name,
            .issuedAtNanoseconds = WALL_START - MINUTE,
            .expiresAtNanoseconds = WALL_START + DAY,
            .who = _who,
            .kind = EffectKind::Booking,
            .destination = outside.destination};
  }

  /// Asks the center, where you sit, and gives the name back that the answer holds.
  [[nodiscard]] Hash256 Decide(std::uint32_t _operation, const Bytes& _record)
  {
    const auto answer = machine.Ask(0, Call(_operation, _record, Center()));
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(answer.outcome), L"it was not decided");
    Hash256 name{};
    const Bytes& values = ResultOf<Encoding::CallAnswered>(answer).values;
    Assert::AreEqual(name.size(), values.size());
    std::ranges::copy(values, name.begin());
    return name;
  }
  /// Decides that the two fields may leave, and approves bookings by whoever is named.
  void DecideAll(const Principal& _who)
  {
    decision = Decide(Encoding::DECIDE_EXPORT_OPERATION, *Encoding::WriteExportDecision(Decision()));
    approval = Decide(Encoding::APPROVE_EFFECT_OPERATION, *Encoding::WriteEffectApproval(Approval(_who)));
  }

  [[nodiscard]] Encoding::EffectOrder Order(const Principal& _caller) const
  {
    return {.caller = _caller,
            .kind = EffectKind::Booking,
            .destination = outside.destination,
            .interfaceHash = Filled(0x71),
            .operation = 2,
            .costMicrocentsMax = 0,
            .decision = decision,
            .approval = approval,
            .fields = {{.number = 0, .bytes = {1}}, {.number = 1, .bytes = {2, 2}}}};
  }
  [[nodiscard]] static Encoding::CallPurpose First(std::uint8_t _intent)
  {
    return Encoding::FirstSend{.intent = Filled(_intent), .endsAtNanoseconds = WALL_START + 10 * MINUTE};
  }
  [[nodiscard]] Encoding::CallPurpose Again(std::uint8_t _intent) const
  {
    return Encoding::Retry{.intent = Filled(_intent), .endsAtNanoseconds = WALL_START + 10 * MINUTE, .boundTo = house.devices[CENTER].name};
  }
  [[nodiscard]] Encoding::SendCall Effect(const Encoding::EffectOrder& _order, Encoding::CallPurpose _purpose) const
  {
    return Call(Encoding::EFFECT_OPERATION, *Encoding::WriteEffectOrder(_order), _order.caller, std::move(_purpose));
  }

  void Refused(const Encoding::RuntimeToBrokerAnswer& _answer, ServiceDetail _detail, Outcome _outcome = Outcome::Rejected) const
  {
    Assert::AreEqual(static_cast<std::uint32_t>(_outcome), static_cast<std::uint32_t>(_answer.outcome));
    Assert::AreEqual(DetailOf(_detail), _answer.detail);
  }
  void Done(const Encoding::RuntimeToBrokerAnswer& _answer) const
  {
    Assert::AreEqual(0U, _answer.detail);
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(_answer.outcome));
    Assert::IsTrue(ResultOf<Encoding::CallAnswered>(_answer).values == outside.receipt);
  }

  [[nodiscard]] Encoding::SpendingTotal TotalOf(const Hash256& _name)
  {
    const auto answer = machine.Ask(0, Call(Encoding::TOTAL_OPERATION, Bytes(_name.begin(), _name.end()), Center()));
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(answer.outcome));
    return *Encoding::ReadSpendingTotal(ResultOf<Encoding::CallAnswered>(answer).values);
  }

  const Prepared& prepared;
  const Household& house = prepared.house;
  Hash256 task = prepared.job;
  OutsideStandIn outside;
  Hash256 decision = Filled(0x7A);
  Hash256 approval = Filled(0x7B);
  Machine machine;
};

} // namespace

TEST_CLASS(EffectsTests)
{
public:
  TEST_METHOD(AnEffectLeavesOnceForItsIntent)
  {
    const Prepared prepared;
    Effects effects(prepared);
    effects.Start();
    effects.DecideAll(effects.Center());
    const Encoding::EffectOrder order = effects.Order(effects.Center());

    effects.Done(effects.machine.Ask(0, effects.Effect(order, Effects::First(5))));
    Assert::AreEqual(std::size_t{1}, effects.outside.sent.size());
    Assert::IsTrue(effects.outside.sent.front().intent == Filled(5) && effects.outside.sent.front().fields == order.fields);
    // That it was taken is a write of the task's object, which the device that decides next will find.
    Assert::AreEqual(std::size_t{1}, effects.machine.At(0).store.writes.at(effects.task).size());

    // The same intent again, unmarked as a second instance sends it and marked as a retry, gets what the first got.
    effects.Done(effects.machine.Ask(0, effects.Effect(order, Effects::First(5))));
    effects.Done(effects.machine.Ask(0, effects.Effect(order, effects.Again(5))));
    Assert::AreEqual(std::size_t{1}, effects.outside.sent.size());
    Assert::AreEqual(std::size_t{1}, effects.machine.At(0).store.writes.at(effects.task).size());

    // The same intent with other contents is refused, and another intent is another effect.
    Encoding::EffectOrder other = order;
    other.fields.front().bytes = {9};
    const auto differs = effects.machine.Ask(0, effects.Effect(other, effects.Again(5)));
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Rejected), static_cast<std::uint32_t>(differs.outcome));
    Assert::AreEqual(DetailOf(PCode::Detail::RetryDiffers), differs.detail);
    effects.Done(effects.machine.Ask(0, effects.Effect(other, Effects::First(6))));
    Assert::AreEqual(std::size_t{2}, effects.outside.sent.size());
    Assert::IsFalse(effects.machine.At(0).store.isBroken || effects.machine.around.isBroken);
  }

  /// Every place that sends, with each thing that it takes to send missing in turn (AGENTS.md R23).
  TEST_METHOD(NothingLeavesWithoutADecision)
  {
    const Prepared prepared;
    Effects effects(prepared);
    effects.Start();
    const Principal center = effects.Center();
    Encoding::EffectOrder data = effects.Order(center);
    data.kind = EffectKind::SendData;
    data.approval.reset();
    const auto sendData = [&] { return effects.machine.Ask(0, effects.Call(Encoding::EFFECT_OPERATION, *Encoding::WriteEffectOrder(data), center)); };

    // Nothing was decided.
    effects.Refused(effects.machine.Ask(0, effects.Effect(effects.Order(center), Effects::First(1))), ServiceDetail::DecisionNeeded);
    effects.Refused(sendData(), ServiceDetail::DecisionNeeded);

    // The fields may leave, and nobody is approved to cause the effect.
    effects.decision = effects.Decide(Encoding::DECIDE_EXPORT_OPERATION, *Encoding::WriteExportDecision(effects.Decision()));
    data.decision = effects.decision;
    effects.Refused(effects.machine.Ask(0, effects.Effect(effects.Order(center), Effects::First(2))), ServiceDetail::EffectNotApproved);

    // Somebody else is approved, and for another kind of effect.
    effects.approval =
      effects.Decide(Encoding::APPROVE_EFFECT_OPERATION, *Encoding::WriteEffectApproval(effects.Approval(ObjectPrincipal(prepared.worker))));
    effects.Refused(effects.machine.Ask(0, effects.Effect(effects.Order(center), Effects::First(3))), ServiceDetail::EffectNotApproved);
    effects.approval = effects.Decide(Encoding::APPROVE_EFFECT_OPERATION, *Encoding::WriteEffectApproval(effects.Approval(center)));
    Encoding::EffectOrder order = effects.Order(center);
    order.kind = EffectKind::Message;
    effects.Refused(effects.machine.Ask(0, effects.Effect(order, Effects::First(4))), ServiceDetail::EffectNotApproved);
    // A click approves nothing that spends.
    order = effects.Order(center);
    order.costMicrocentsMax = 1;
    effects.Refused(effects.machine.Ask(0, effects.Effect(order, Effects::First(5))), ServiceDetail::EffectNotApproved);

    // A field that was not decided, another operation, another interface, another destination.
    order = effects.Order(center);
    order.fields.push_back({.number = 2, .bytes = {3}});
    effects.Refused(effects.machine.Ask(0, effects.Effect(order, Effects::First(6))), ServiceDetail::DecisionNeeded);
    data.fields.push_back({.number = 2, .bytes = {3}});
    effects.Refused(sendData(), ServiceDetail::DecisionNeeded);
    data.fields.pop_back();
    order = effects.Order(center);
    order.operation = 3;
    effects.Refused(effects.machine.Ask(0, effects.Effect(order, Effects::First(7))), ServiceDetail::DecisionNeeded);
    order = effects.Order(center);
    order.interfaceHash = Filled(0x72);
    effects.Refused(effects.machine.Ask(0, effects.Effect(order, Effects::First(8))), ServiceDetail::DecisionNeeded);
    order = effects.Order(center);
    order.destination = Filled(0x73);
    effects.Refused(effects.machine.Ask(0, effects.Effect(order, Effects::First(9))), ServiceDetail::DecisionNeeded);

    // The destination is in a region that was not decided, or nothing reaches it.
    effects.outside.region = 2;
    effects.Refused(effects.machine.Ask(0, effects.Effect(effects.Order(center), Effects::First(10))), ServiceDetail::DecisionNeeded);
    effects.Refused(sendData(), ServiceDetail::DecisionNeeded);
    effects.outside.region = 4;
    effects.outside.destination = Filled(0x74);
    effects.Refused(effects.machine.Ask(0, effects.Effect(effects.Order(center), Effects::First(11))), ServiceDetail::DecisionNeeded);
    effects.outside.destination = Filled(0x70);

    Assert::IsTrue(effects.outside.sent.empty(), L"something left that nothing let leave");
    Assert::IsFalse(effects.machine.At(0).store.writes.contains(effects.task), L"an intent was taken that was not sent");

    // With all of it there, each of the two leaves.
    effects.Done(effects.machine.Ask(0, effects.Effect(effects.Order(center), Effects::First(12))));
    const auto sent = sendData();
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(sent.outcome));
    Assert::AreEqual(std::size_t{2}, effects.outside.sent.size());
    Assert::IsTrue(!effects.outside.sent.back().intent && effects.outside.sent.back().fields == data.fields);
  }

  TEST_METHOD(NothingOfASensitiveTaskLeaves)
  {
    const Prepared prepared;
    Effects effects(prepared);
    effects.task = prepared.secret;
    effects.Start();
    const Principal center = effects.Center();
    // Not even a decision is taken for it.
    effects.Refused(effects.machine.Ask(0, effects.Call(Encoding::DECIDE_EXPORT_OPERATION, *Encoding::WriteExportDecision(effects.Decision()), center)),
                    ServiceDetail::EgressRefused);
    effects.Refused(effects.machine.Ask(0, effects.Effect(effects.Order(center), Effects::First(1))), ServiceDetail::EgressRefused);
    Encoding::EffectOrder data = effects.Order(center);
    data.kind = EffectKind::SendData;
    data.approval.reset();
    effects.Refused(effects.machine.Ask(0, effects.Call(Encoding::EFFECT_OPERATION, *Encoding::WriteEffectOrder(data), center)),
                    ServiceDetail::EgressRefused);
    Assert::IsTrue(effects.outside.sent.empty());
  }

  TEST_METHOD(ABrokerWithNoWayOutSendsNothing)
  {
    const Prepared prepared;
    Effects effects(prepared, {CENTER}, 1, false);
    effects.Start();
    effects.DecideAll(effects.Center());
    effects.Refused(effects.machine.Ask(0, effects.Effect(effects.Order(effects.Center()), Effects::First(1))), ServiceDetail::NoWayOut);
    Assert::IsFalse(effects.machine.At(0).store.writes.contains(effects.task));
  }

  TEST_METHOD(OnlyWhoeverIsOfTheTaskAsks)
  {
    const Prepared prepared;
    Effects effects(prepared);
    effects.Start();
    const Principal worker = ObjectPrincipal(prepared.worker);
    effects.DecideAll(worker);
    // An instance of the task, on a device that hosts it.
    effects.Done(effects.machine.Ask(0, effects.Effect(effects.Order(worker), Effects::First(1))));

    // An object of another task, and an order that names another caller than the runtime does.
    const Principal stranger = ObjectPrincipal(prepared.house.stranger);
    effects.Refused(effects.machine.Ask(0, effects.Effect(effects.Order(stranger), Effects::First(2))), ServiceDetail::TaskMismatch);
    Encoding::SendCall forged = effects.Effect(effects.Order(worker), Effects::First(3));
    forged.caller = effects.Center();
    const auto refused = effects.machine.Ask(0, std::move(forged));
    Assert::AreEqual(DetailOf(PCode::Detail::CapabilityInvalid), refused.detail);
    // The label is not left out, and is the task's own.
    Encoding::SendCall unlabeled = effects.Effect(effects.Order(worker), Effects::First(4));
    unlabeled.task.reset();
    effects.Refused(effects.machine.Ask(0, std::move(unlabeled)), ServiceDetail::TaskMismatch);
    // No instance makes a decision or ends one.
    Encoding::SendCall decided =
      effects.Call(Encoding::APPROVE_EFFECT_OPERATION, *Encoding::WriteEffectApproval(effects.Approval(stranger)), worker);
    Assert::AreEqual(DetailOf(PCode::Detail::CapabilityInvalid), effects.machine.Ask(0, std::move(decided)).detail);
    Encoding::SendCall ended =
      effects.Call(Encoding::END_DECISION_OPERATION, Bytes(effects.approval.begin(), effects.approval.end()), worker);
    Assert::AreEqual(DetailOf(PCode::Detail::CapabilityInvalid), effects.machine.Ask(0, std::move(ended)).detail);
    Assert::AreEqual(std::size_t{1}, effects.outside.sent.size());
  }

  TEST_METHOD(WhatWasEndedStopsTheNextEffect)
  {
    const Prepared prepared;
    Effects effects(prepared);
    effects.Start();
    const Principal center = effects.Center();
    effects.DecideAll(center);
    effects.Done(effects.machine.Ask(0, effects.Effect(effects.Order(center), Effects::First(1))));
    const auto end = [&](const Hash256& _name)
    { return effects.machine.Ask(0, effects.Call(Encoding::END_DECISION_OPERATION, Bytes(_name.begin(), _name.end()), center)); };

    // The approval is ended: the next effect is refused, and what was done stays as it was told.
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(end(effects.approval).outcome));
    effects.Refused(effects.machine.Ask(0, effects.Effect(effects.Order(center), Effects::First(2))), ServiceDetail::EffectNotApproved);
    effects.Done(effects.machine.Ask(0, effects.Effect(effects.Order(center), effects.Again(1))));
    // The same approval is not taken a second time, and another one is.
    effects.Refused(effects.machine.Ask(0, effects.Call(Encoding::APPROVE_EFFECT_OPERATION,
                                                        *Encoding::WriteEffectApproval(effects.Approval(center)), center)),
                    ServiceDetail::AlreadyEnded);
    Encoding::EffectApproval renewed = effects.Approval(center);
    renewed.expiresAtNanoseconds += MINUTE;
    effects.approval = effects.Decide(Encoding::APPROVE_EFFECT_OPERATION, *Encoding::WriteEffectApproval(renewed));
    effects.Done(effects.machine.Ask(0, effects.Effect(effects.Order(center), Effects::First(3))));

    // The export decision is ended.
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(end(effects.decision).outcome));
    effects.Refused(effects.machine.Ask(0, effects.Effect(effects.Order(center), Effects::First(4))), ServiceDetail::DecisionNeeded);
    Assert::AreEqual(std::size_t{2}, effects.outside.sent.size());

    // Nobody is told that something ended of which this device holds nothing, or that is no decision of this task.
    effects.Refused(end(Filled(0x33)), ServiceDetail::NotHere);
    effects.Refused(end(Encoding::JournalEntryName(effects.task, Filled(1))), ServiceDetail::NotHere);
    // Ending again changes nothing.
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(end(effects.decision).outcome));
  }

  TEST_METHOD(ADecisionThatWasHeldBackIsNotTaken)
  {
    const Prepared prepared;
    Effects effects(prepared);
    effects.Start();
    const Principal center = effects.Center();
    const auto decide = [&](const Encoding::ExportDecision& _decision)
    { return effects.machine.Ask(0, effects.Call(Encoding::DECIDE_EXPORT_OPERATION, *Encoding::WriteExportDecision(_decision), center)); };
    const std::size_t keptBefore = effects.machine.At(0).store.brokerValues.size();
    // Made more than a day ago, made in the future, for longer than any lasts, and made by another device.
    Encoding::ExportDecision decision = effects.Decision();
    decision.issuedAtNanoseconds = WALL_START - 2 * DAY;
    Assert::AreEqual(DetailOf(PCode::Detail::BadValue), decide(decision).detail);
    decision = effects.Decision();
    decision.issuedAtNanoseconds = WALL_START + HOUR;
    Assert::AreEqual(DetailOf(PCode::Detail::BadValue), decide(decision).detail);
    decision = effects.Decision();
    decision.expiresAtNanoseconds = WALL_START + 100 * DAY;
    Assert::AreEqual(DetailOf(PCode::Detail::BadValue), decide(decision).detail);
    decision = effects.Decision();
    decision.decidedBy = prepared.house.devices[LAPTOP].name;
    Assert::AreEqual(DetailOf(PCode::Detail::BadValue), decide(decision).detail);
    decision = effects.Decision();
    decision.task = prepared.secret;
    Assert::AreEqual(DetailOf(PCode::Detail::BadValue), decide(decision).detail);
    Assert::IsTrue(effects.machine.At(0).store.brokerValues.size() == keptBefore, L"something was kept of a decision that was refused");
  }

  TEST_METHOD(AnApprovedAmountIsNotExceeded)
  {
    Prepared prepared;
    Household& house = prepared.house;
    const Principal center = DevicePrincipal(house.devices[CENTER].name);
    const Credential spending =
      house.Approved(prepared.job, Encoding::AllowSpending{.who = center,
                                                           .kind = static_cast<std::uint8_t>(EffectKind::Payment),
                                                           .destination = Filled(0x70),
                                                           .costMicrocentsMax = 100,
                                                           .expiresAtNanoseconds = WALL_START + DAY});
    prepared.credentials.push_back(spending);
    Effects effects(prepared);
    effects.Start();
    effects.DecideAll(center);
    effects.approval = Encoding::NameOf(spending);
    const auto pay = [&](std::uint64_t _costMax, std::uint8_t _intent)
    {
      Encoding::EffectOrder order = effects.Order(center);
      order.kind = EffectKind::Payment;
      order.costMicrocentsMax = _costMax;
      return effects.machine.Ask(0, effects.Effect(order, Effects::First(_intent)));
    };

    // 60 may be spent and 50 are: 50 of the 100 are left.
    effects.outside.spentMicrocents = 50;
    effects.Done(pay(60, 1));
    effects.Refused(pay(60, 2), ServiceDetail::AmountExceeded);
    effects.Refused(pay(101, 3), ServiceDetail::AmountExceeded);
    // What an effect may have spent stays taken while nobody knows what became of it.
    effects.outside.outcome = Outcome::NeedsChecking;
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::NeedsChecking), static_cast<std::uint32_t>(pay(30, 4).outcome));
    effects.outside.outcome = Outcome::Done;
    effects.Refused(pay(30, 5), ServiceDetail::AmountExceeded);
    // What ended with nothing done gives back what it had taken.
    effects.outside.outcome = Outcome::Unreachable;
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Unreachable), static_cast<std::uint32_t>(pay(20, 6).outcome));
    effects.outside.outcome = Outcome::Done;
    effects.outside.spentMicrocents = 20;
    effects.Done(pay(20, 7));
    effects.Refused(pay(1, 8), ServiceDetail::AmountExceeded);
    Assert::AreEqual(std::size_t{4}, effects.outside.sent.size());

    // The totals are kept and shown: of the approval, and of whoever spent in the task.
    const Encoding::SpendingTotal ofApproval = effects.TotalOf(effects.approval);
    Assert::IsTrue(ofApproval.spentMicrocents == 70 && ofApproval.reservedMicrocents == 30);
    const Encoding::SpendingTotal ofCenter = effects.TotalOf(center.name);
    Assert::IsTrue(ofCenter.spentMicrocents == 70 && ofCenter.reservedMicrocents == 30 && ofCenter.effectCount == 4);

    // You end the approval where you sit, and nothing more is spent by it.
    const auto ended = effects.machine.Ask(
      0, effects.Call(Encoding::END_DECISION_OPERATION, Bytes(effects.approval.begin(), effects.approval.end()), center));
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(ended.outcome));
    effects.outside.outcome = Outcome::Done;
    const auto after = pay(0, 9);
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Rejected), static_cast<std::uint32_t>(after.outcome));
    Assert::AreEqual(std::size_t{4}, effects.outside.sent.size());
  }

  TEST_METHOD(AnApprovalToSpendLetsNothingBeHosted)
  {
    Prepared prepared;
    Household& house = prepared.house;
    const Credential spending =
      house.Approved(prepared.secret, Encoding::AllowSpending{.who = DevicePrincipal(house.devices[CENTER].name),
                                                              .kind = static_cast<std::uint8_t>(EffectKind::Payment),
                                                              .destination = Filled(0x70),
                                                              .costMicrocentsMax = 100,
                                                              .expiresAtNanoseconds = WALL_START + DAY});
    prepared.credentials.push_back(spending);
    Effects effects(prepared);
    effects.Start();
    // The task stays sensitive: an approval of something else says nothing of that.
    const auto found = effects.machine.Ask(0, Encoding::FindHosts{.object = prepared.secret});
    Assert::IsTrue(ResultOf<Encoding::HostsFound>(found).sensitivity == Encoding::TaskSensitivity::Sensitive);
  }

  TEST_METHOD(ATasksObjectIsServedByTheDeviceThatDecidesIt)
  {
    const Prepared prepared;
    Effects effects(prepared);
    effects.Start();
    const auto found = effects.machine.Ask(0, Encoding::FindHosts{.object = prepared.job});
    const auto& hosts = ResultOf<Encoding::HostsFound>(found);
    Assert::IsTrue(hosts.sensitivity == Encoding::TaskSensitivity::NotSensitive);
    Assert::IsTrue(hosts.hosts.size() == 1 && hosts.hosts.front().device == prepared.house.devices[CENTER].name &&
                   hosts.hosts.front().isThisDevice);
    const auto ofWorker = effects.machine.Ask(0, Encoding::FindHosts{.object = prepared.worker});
    Assert::IsTrue(ResultOf<Encoding::HostsFound>(ofWorker).sensitivity == Encoding::TaskSensitivity::NotSensitive);
    Assert::AreEqual(std::size_t{2}, ResultOf<Encoding::HostsFound>(ofWorker).hosts.size());
  }
};

} // namespace Neuron::BrokerCoreTests
