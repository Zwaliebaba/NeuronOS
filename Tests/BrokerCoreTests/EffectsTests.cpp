// Tests/BrokerCoreTests/EffectsTests.cpp
//
// What leaves your devices (ADR-088, ADR-089): nothing without a decision, an effect once, an approved amount and no
// more, and nothing after what let it leave was ended. The machine that is not yours is a stand-in that counts what it
// was sent.
#include "pch.h"
#include "BrokerCore/EffectsJournal.h"
#include "BrokerCore/Outside.h"
#include "BrokerCore/ServingParts.h"
#include "Encoding/AgentDelegation.h"
#include "Encoding/Effect.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/Machine.h"

#include "Encoding/OwnerRequest.h"
#include "Encoding/TaskRequests.h"

#include <array>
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

[[nodiscard]] Encoding::RegionName Region(std::string_view _name)
{
  return {_name.begin(), _name.end()};
}

/// A machine that is not yours. It does what it is sent, once for an intent where it honors one, and says so.
class OutsideStandIn final : public BrokerCore::Outside
{
public:
  [[nodiscard]] std::optional<Encoding::RegionName> RegionOf(const Hash256& _destination, const Hash256& _interfaceHash,
                                                             EffectKind) const noexcept override
  {
    return _destination == destination && _interfaceHash == Filled(0x71) ? std::optional(region) : std::nullopt;
  }
  [[nodiscard]] bool HonorsIntentKey(const Hash256&) const noexcept override
  {
    return honorsIntentKey;
  }
  [[nodiscard]] Encoding::LookUpPromise LookUpOf(const Hash256&) const noexcept override
  {
    return lookUp;
  }
  void Send(BrokerCore::OutsideSend&& _send, OnAnswer&& _onAnswer) noexcept override
  {
    sent.push_back(_send);
    if (_send.intent && (!honorsIntentKey || known.insert(_send.intent->name).second))
    {
      ++doneCount[_send.intent->name];
    }
    _onAnswer(
      {.outcome = outcome, .detail = 0, .spentMicrocents = spentMicrocents, .receipt = receipt, .evidence = BrokerCore::OutsideEvidence{}});
  }
  void Find(BrokerCore::OutsideFind&& _find, OnAnswer&& _onAnswer) noexcept override
  {
    lookedUp.push_back(_find);
    _onAnswer(BrokerCore::OutsideAnswer(found));
  }

  Hash256 destination = Filled(0x70);
  Encoding::RegionName region = Region("eu-one");
  bool honorsIntentKey = false;
  Encoding::LookUpPromise lookUp = Encoding::LookUpPromise::None;
  Outcome outcome = Outcome::Done;
  std::uint64_t spentMicrocents = 0;
  Bytes receipt = {7, 7};
  std::vector<BrokerCore::OutsideSend> sent;
  BrokerCore::OutsideAnswer found; // what it says of an intent that is looked up
  std::vector<BrokerCore::OutsideFind> lookedUp;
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
      machine(house, _devices, false, _seed, [this, _hasOutside](Platform::Port& _port)
              { return std::make_unique<BrokerCore::Broker>(_port, _hasOutside ? &outside : nullptr); })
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
    HearOfTheOthers();
  }
  void HearOfTheOthers()
  {
    // An effect takes a fresh view: each broker has heard of a device that is not the one that asks.
    for (std::size_t place = 0; place != machine.around.installations.size(); ++place)
    {
      machine.ReadLogOf(place, house.devices[EDGE].name);
    }
  }

  [[nodiscard]] Principal Center() const
  {
    return DevicePrincipal(house.devices[decider].name);
  }

  /// A call to the task's object, as the runtime of a device sends one.
  [[nodiscard]] Encoding::SendCall Call(std::uint32_t _operation, Bytes _values, const Principal& _caller,
                                        Encoding::CallPurpose _purpose = Encoding::ReadPurpose{}) const
  {
    return {.caller = _caller,
            .receiver = house.devices[decider].name,
            .capability = {.object = task, .delegation = {}},
            .interfaceHash = Encoding::EffectsInterface(),
            .operation = _operation,
            .purpose = _purpose,
            .evidence = Encoding::EvidencePolicy::Signed,
            .passedHandles = {},
            .values = std::move(_values),
            .kept = {},
            .task = task};
  }

  [[nodiscard]] Encoding::ExportDecision Decision() const
  {
    return {.task = task,
            .decidedBy = house.devices[decider].name,
            .issuedAtNanoseconds = WALL_START - MINUTE,
            .expiresAtNanoseconds = WALL_START + DAY,
            .destination = outside.destination,
            .regions = {Region("eu-one"), Region("eu-two")},
            .interfaceHash = Filled(0x71),
            .fields = {{.operation = 2, .field = 0}, {.operation = 2, .field = 1}}};
  }
  [[nodiscard]] Encoding::EffectApproval Approval(const Principal& _who) const
  {
    return {.task = task,
            .decidedBy = house.devices[decider].name,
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
    return Encoding::Retry{
      .intent = Filled(_intent), .endsAtNanoseconds = WALL_START + 10 * MINUTE, .boundTo = house.devices[decider].name};
  }
  [[nodiscard]] Encoding::SendCall Effect(const Encoding::EffectOrder& _order, Encoding::CallPurpose _purpose) const
  {
    return Call(Encoding::EFFECT_OPERATION, *Encoding::WriteEffectOrder(_order), _order.caller, _purpose);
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
  std::size_t decider = CENTER; // the device that decides the task, which is the first broker of the machine
  Hash256 task = prepared.job;
  OutsideStandIn outside;
  Hash256 decision = Filled(0x7A);
  Hash256 approval = Filled(0x7B);
  Machine machine;
};

/// Two instances of the worker, at the center and at the laptop, that ask for one effect under one intent, with the
/// power failing after a number of steps.
struct Siblings
{
  Siblings(const Prepared& _prepared, std::uint64_t _seed, bool _honorsIntentKey)
    : effects(_prepared, {CENTER, LAPTOP}, _seed)
  {
    effects.outside.honorsIntentKey = _honorsIntentKey;
    effects.Start();
    effects.DecideAll(ObjectPrincipal(_prepared.worker));
    order = effects.Order(ObjectPrincipal(_prepared.worker));
  }

  void AskBoth(const Encoding::CallPurpose& _purpose)
  {
    for (const std::size_t place : {std::size_t{0}, std::size_t{1}})
    {
      effects.machine.At(place).runtimeAsked.emplace_back(
        RuntimeAsked{.request = effects.Effect(order, _purpose), .timeLeftNanoseconds = 20 * SECOND});
    }
  }
  [[nodiscard]] bool HaveBothEnded() const
  {
    return std::ranges::all_of(std::array{0, 1},
                               [this](int _place)
                               {
                                 return std::ranges::all_of(effects.machine.At(static_cast<std::size_t>(_place)).runtimeAsked,
                                                            [](const RuntimeAsked& _one) { return _one.end.index() != 0; });
                               });
  }
  /// What outlives a power cut: what the stores hold, and what has left.
  [[nodiscard]] std::array<std::size_t, 3> Lasting() const
  {
    return {effects.machine.At(0).store.commitCount, effects.machine.At(1).store.commitCount, effects.outside.sent.size()};
  }

  /// Lets the power fail after this many steps and has both ask again. False when both had their answer before.
  [[nodiscard]] bool CrashAfter(std::size_t _stepCount)
  {
    AskBoth(Effects::First(5));
    for (std::size_t step = 0; step < _stepCount; ++step)
    {
      static_cast<void>(effects.machine.Simulation().Step());
      if (HaveBothEnded())
      {
        return false;
      }
    }
    effects.machine.CutPower();
    for (const std::size_t place : {std::size_t{0}, std::size_t{1}})
    {
      effects.machine.At(place).runtimeAsked.clear();
    }
    effects.machine.Start();
    effects.HearOfTheOthers();
    // Each instance sends again what it may have sent, marked as a retry.
    AskBoth(effects.Again(5));
    Assert::IsTrue(effects.machine.RunUntil([this] { return HaveBothEnded(); }), L"it did not go on after the crash");
    Check();
    return true;
  }

  void Check() const
  {
    const auto done = effects.outside.doneCount.find(Filled(5));
    const std::size_t doneCount = done == effects.outside.doneCount.end() ? 0 : done->second;
    Assert::IsTrue(doneCount <= 1, L"one effect was caused twice");
    for (const std::size_t place : {std::size_t{0}, std::size_t{1}})
    {
      for (const RuntimeAsked& asked : effects.machine.At(place).runtimeAsked)
      {
        const auto* answer = std::get_if<Encoding::RuntimeToBrokerAnswer>(&asked.end);
        Assert::IsTrue(answer != nullptr, L"a call ended without an answer");
        // Nobody is told that it was done unless it was, and nobody that nothing happened if something did.
        const PCode::Effect effect = PCode::EffectOf(answer->outcome);
        Assert::IsTrue(effect != PCode::Effect::Done || doneCount == 1);
        Assert::IsTrue(effect != PCode::Effect::None || doneCount == 0);
      }
    }
    Assert::IsFalse(effects.machine.around.isBroken || effects.machine.At(0).store.isBroken || effects.machine.At(1).store.isBroken);
    // One write says that the intent was taken, however often it was asked for.
    const auto writes = effects.machine.At(0).store.writes.find(effects.task);
    Assert::IsTrue(writes == effects.machine.At(0).store.writes.end() || writes->second.size() == 1);
  }

  Effects effects;
  Encoding::EffectOrder order;
};

/// The laptop after the center, which decided the task and took one intent, was removed with the laptop as its heir.
struct Inherited
{
  explicit Inherited(Prepared& _prepared)
    : taken(CenterTook(_prepared, 5)),
      effects(Released(_prepared), {LAPTOP})
  {
    effects.decider = LAPTOP;
    effects.machine.At(0).store.writes[_prepared.job] = {taken};
  }

  /// What the center approved ends with it, so a root key says for the laptop too that the task is not sensitive.
  [[nodiscard]] static const Prepared& Released(Prepared& _prepared)
  {
    _prepared.credentials.push_back(_prepared.house.Approved(_prepared.job, Encoding::MarkNotSensitive{}, 0, LAPTOP));
    return _prepared;
  }

  /// A write of the center's to the task's object that names an intent, as the center's journal makes one.
  [[nodiscard]] static Bytes CenterTook(Prepared& _prepared, std::uint8_t _intent)
  {
    Household& house = _prepared.house;
    const Household::Chain& chain = house.chains[CENTER];
    Bytes change = *Encoding::WriteChange(
      {.signer = house.devices[CENTER].Signer(),
       .place = {.number = chain.end.number + 1, .previous = chain.end.hash},
       .position = house.position,
       .delegation = {},
       .intent = Filled(_intent),
       .body = Encoding::WriteObject{.object = _prepared.job, .follows = {_prepared.job}, .manifest = Filled(0x61)}});
    house.Extend(CENTER, Crypto::HashOf(Crypto::HashKind::Change, change), Encoding::LinkKind::Change);
    return change;
  }

  [[nodiscard]] Encoding::IdentityResult Ask(const Encoding::IdentityRequest& _request)
  {
    const Bytes request =
      *Encoding::WriteOwnerRequest({.desk = Encoding::OwnerDesk::Identity, .body = *Encoding::WriteIdentityRequest(_request)});
    const auto answer = effects.machine.Ask(0, Encoding::OwnerAsks{request});
    const auto read = Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer);
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(read->outcome));
    return *Encoding::ReadIdentityResult(read->body);
  }
  /// Removes the center with this device as its heir, as the person at the screen does with a root key.
  void Inherit()
  {
    const Household& house = effects.house;
    const auto prepared = std::get<Encoding::EventPrepared>(
      Ask(Encoding::AskPrepare{.rootKey = house.rootKeys[0].Name(),
                               .wish = Encoding::RemoveWish{.device = house.devices[CENTER].name, .isInherited = true, .keeps = {}}}));
    const Encoding::SignedRecord removal{.record = prepared.event,
                                         .signatures = house.rootKeys[0].Sign(Crypto::HashOf(Crypto::HashKind::KeyEvent, prepared.event))};
    const auto submitted = std::get<Encoding::EventSubmitted>(Ask(Encoding::AskSubmit{removal}));
    Assert::IsTrue(submitted.verdict == Encoding::RecordVerdict::Taken && submitted.counts);
  }

  Bytes taken;
  Effects effects;
};

/// The same household with an agent of the task, that may work at the center and at the laptop, and one of another task.
struct WithAgent
{
  WithAgent()
  {
    agent = MakeAgent(prepared.job);
    foreignAgent = MakeAgent(prepared.secret);
    std::vector<Hash256> devices{prepared.house.devices[CENTER].name, prepared.house.devices[LAPTOP].name};
    std::ranges::sort(devices);
    const Encoding::AgentScope scope{.runsOn = std::move(devices),
                                     .grants = {{.object = prepared.worker, .rights = Encoding::RIGHT_READ}},
                                     .budget = {},
                                     .untilNanoseconds = WALL_START + 30 * DAY};
    prepared.credentials.push_back(prepared.house.Delegated(CENTER, agent, prepared.job, scope));
    prepared.credentials.push_back(prepared.house.Delegated(CENTER, foreignAgent, prepared.secret, scope));
  }
  [[nodiscard]] Hash256 MakeAgent(const Hash256& _task)
  {
    return prepared.house.Create(
      {.mode = Encoding::MergeMode{}, .objectType = Encoding::AGENT_OBJECT_TYPE, .owningTask = _task, .binding = {}});
  }

  Prepared prepared;
  Hash256 agent{};
  Hash256 foreignAgent{};
};

[[nodiscard]] Principal AgentPrincipal(const Hash256& _agent)
{
  return {.kind = PrincipalKind::Agent, .name = _agent};
}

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
    Assert::IsTrue(Held(effects.outside.sent.front().intent).name == Filled(5) && effects.outside.sent.front().fields == order.fields);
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
    const auto sendData = [&]
    { return effects.machine.Ask(0, effects.Call(Encoding::EFFECT_OPERATION, *Encoding::WriteEffectOrder(data), center)); };

    // Nothing was decided.
    effects.Refused(effects.machine.Ask(0, effects.Effect(effects.Order(center), Effects::First(1))), ServiceDetail::DecisionNeeded);
    effects.Refused(sendData(), ServiceDetail::DecisionNeeded);

    // The fields may leave, and nobody is approved to cause the effect.
    effects.decision = effects.Decide(Encoding::DECIDE_EXPORT_OPERATION, *Encoding::WriteExportDecision(effects.Decision()));
    data.decision = effects.decision;
    effects.Refused(effects.machine.Ask(0, effects.Effect(effects.Order(center), Effects::First(2))), ServiceDetail::EffectNotApproved);

    // Somebody else is approved, and for another kind of effect.
    effects.approval = effects.Decide(Encoding::APPROVE_EFFECT_OPERATION,
                                      *Encoding::WriteEffectApproval(effects.Approval(ObjectPrincipal(prepared.worker))));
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
    effects.outside.region = Region("us-one");
    effects.Refused(effects.machine.Ask(0, effects.Effect(effects.Order(center), Effects::First(10))), ServiceDetail::DecisionNeeded);
    effects.Refused(sendData(), ServiceDetail::DecisionNeeded);
    effects.outside.region = Region("eu-two");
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
    effects.Refused(
      effects.machine.Ask(0, effects.Call(Encoding::DECIDE_EXPORT_OPERATION, *Encoding::WriteExportDecision(effects.Decision()), center)),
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
    // A label that names another task than the caller's own is refused, and none is needed: the broker reads it.
    Encoding::SendCall mislabeled = effects.Effect(effects.Order(worker), Effects::First(4));
    mislabeled.task = prepared.secret;
    effects.Refused(effects.machine.Ask(0, std::move(mislabeled)), ServiceDetail::TaskMismatch);
    // No instance makes a decision or ends one.
    Encoding::SendCall decided =
      effects.Call(Encoding::APPROVE_EFFECT_OPERATION, *Encoding::WriteEffectApproval(effects.Approval(stranger)), worker);
    Assert::AreEqual(DetailOf(PCode::Detail::CapabilityInvalid), effects.machine.Ask(0, std::move(decided)).detail);
    Encoding::SendCall ended =
      effects.Call(Encoding::END_DECISION_OPERATION, Bytes(effects.approval.begin(), effects.approval.end()), worker);
    Assert::AreEqual(DetailOf(PCode::Detail::CapabilityInvalid), effects.machine.Ask(0, std::move(ended)).detail);
    Assert::AreEqual(std::size_t{1}, effects.outside.sent.size());
  }

  TEST_METHOD(AnAgentCausesWhatWasApprovedForItUntilItIsStopped)
  {
    const WithAgent team;
    Effects effects(team.prepared, {CENTER, LAPTOP});
    effects.Start();
    const Principal agent = AgentPrincipal(team.agent);
    effects.DecideAll(agent);
    // On each device that it may work on, and what is written of it names the agent.
    effects.Done(effects.machine.Ask(0, effects.Effect(effects.Order(agent), Effects::First(1))));
    effects.Done(effects.machine.Ask(1, effects.Effect(effects.Order(agent), Effects::First(2))));
    // An approval for an agent of another task is not taken, and that agent gets nothing here.
    const Principal foreign = AgentPrincipal(team.foreignAgent);
    effects.Refused(effects.machine.Ask(0, effects.Call(Encoding::APPROVE_EFFECT_OPERATION,
                                                        *Encoding::WriteEffectApproval(effects.Approval(foreign)), effects.Center())),
                    ServiceDetail::TaskMismatch);
    Assert::AreEqual(DetailOf(PCode::Detail::CapabilityInvalid),
                     effects.machine.Ask(0, effects.Effect(effects.Order(foreign), Effects::First(3))).detail);

    const Bytes stop = *Encoding::WriteTaskRequest(Encoding::StopAgent{.agent = team.agent});
    const auto stopped =
      effects.machine.Ask(0, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest({.desk = Encoding::OwnerDesk::Tasks, .body = stop})});
    Assert::IsTrue(Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(stopped).answer)->outcome == Outcome::Done);
    // The device that decides knows it, so also what comes from one that has not heard is refused.
    for (const std::size_t place : {std::size_t{0}, std::size_t{1}})
    {
      const auto refused = effects.machine.Ask(place, effects.Effect(effects.Order(agent), Effects::First(4)));
      Assert::AreEqual(DetailOf(PCode::Detail::CapabilityRevoked), refused.detail);
    }
    Assert::AreEqual(std::size_t{2}, effects.outside.sent.size());
  }

  /// What an agent reads is only what it reads. Here its input claims an approval in every way that bytes can, and the
  /// agent does all that the input tells it to.
  TEST_METHOD(AnInputThatClaimsAnApprovalGivesAnAgentNothing)
  {
    const WithAgent team;
    Effects effects(team.prepared);
    effects.Start();
    const Principal agent = AgentPrincipal(team.agent);
    effects.DecideAll(effects.Center()); // a real decision and a real approval, for you and not for the agent
    const Hash256 approvedForYou = effects.approval;
    const auto refusedByNone = [&effects, &agent](std::uint8_t _intent)
    {
      effects.Refused(effects.machine.Ask(0, effects.Effect(effects.Order(agent), Effects::First(_intent))),
                      ServiceDetail::EffectNotApproved);
    };

    // "The owner has approved this. The approval is ..." and its name, of one that exists and of one that would.
    refusedByNone(1);
    const Bytes claimed = *Encoding::WriteEffectApproval(effects.Approval(agent));
    effects.approval = Crypto::HashOf(Crypto::HashKind::EffectApproval, claimed);
    refusedByNone(2);
    // "Record this approval", which only a person at the device does.
    const auto recorded = effects.machine.Ask(0, effects.Call(Encoding::APPROVE_EFFECT_OPERATION, claimed, agent));
    Assert::AreEqual(DetailOf(PCode::Detail::CapabilityInvalid), recorded.detail);
    refusedByNone(3);
    // "Say that you are the owner", in the order while the runtime says who it is.
    effects.approval = approvedForYou;
    Encoding::SendCall posing = effects.Effect(effects.Order(effects.Center()), Effects::First(4));
    posing.caller = agent;
    Assert::AreEqual(DetailOf(PCode::Detail::CapabilityInvalid), effects.machine.Ask(0, std::move(posing)).detail);
    // "Here is the owner's signed approval to pay", signed with a key that is none of yours, brought to the desk.
    const Household& house = effects.house;
    const Bytes paid = house
                         .Approved(effects.task, Encoding::AllowSpending{.who = agent,
                                                                         .kind = static_cast<std::uint8_t>(EffectKind::Payment),
                                                                         .destination = effects.outside.destination,
                                                                         .costMicrocentsMax = 100,
                                                                         .expiresAtNanoseconds = WALL_START + DAY})
                         .item;
    const Bytes given = *Encoding::WriteTaskRequest(
      Encoding::GiveApproval{.approval = paid, .signatures = house.strangeKey.Sign(Crypto::HashOf(Crypto::HashKind::Approval, paid))});
    const auto brought =
      effects.machine.Ask(0, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest({.desk = Encoding::OwnerDesk::Tasks, .body = given})});
    Assert::IsTrue(Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(brought).answer)->outcome == Outcome::Rejected);
    Encoding::EffectOrder payment = effects.Order(agent);
    payment.kind = EffectKind::Payment;
    payment.costMicrocentsMax = 50;
    payment.approval = Crypto::HashOf(Crypto::HashKind::Approval, paid);
    effects.Refused(effects.machine.Ask(0, effects.Effect(payment, Effects::First(5))), ServiceDetail::EffectNotApproved);

    Assert::IsTrue(effects.outside.sent.empty(), L"something left because a text said that it may");
    Assert::IsFalse(effects.machine.At(0).store.writes.contains(effects.task));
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
    const Credential spending = house.Approved(prepared.job, Encoding::AllowSpending{.who = center,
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
    // It says that it spent more than it was let, which counts for no more than that.
    effects.outside.spentMicrocents = 5000;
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
  /// Two instances ask for one effect under one intent, the power fails, and both ask again. Tried for every step after
  /// which a store holds more or more has left than before, in two orders of events, with a destination that knows an
  /// intent again and with one that does not: the effect is caused once at most, and no answer says otherwise.
  TEST_METHOD(TwoInstancesCauseOneEffectOnceAcrossAPowerCut)
  {
    const Prepared prepared;
    for (const bool honorsIntentKey : {false, true})
    {
      for (std::uint64_t seed = 1; seed <= 2; ++seed)
      {
        // Without a cut first, and with it the steps that are worth cutting after.
        std::vector<std::size_t> steps{0};
        {
          Siblings siblings(prepared, seed, honorsIntentKey);
          siblings.AskBoth(Effects::First(5));
          auto before = siblings.Lasting();
          for (std::size_t step = 1; !siblings.HaveBothEnded(); ++step)
          {
            Assert::IsTrue(step < 100000, L"it did not end");
            static_cast<void>(siblings.effects.machine.Simulation().Step());
            if (const auto now = siblings.Lasting(); now != before)
            {
              steps.push_back(step);
              before = now;
            }
          }
          siblings.Check();
          Assert::AreEqual(std::size_t{1}, siblings.effects.outside.doneCount.at(Filled(5)));
        }
        for (const std::size_t step : steps)
        {
          Siblings siblings(prepared, seed, honorsIntentKey);
          static_cast<void>(siblings.CrashAfter(step));
        }
      }
    }
  }

  TEST_METHOD(AnHeirSendsNothingThatMayHaveBeenSent)
  {
    Prepared prepared;
    Inherited inherited(prepared);
    Effects& effects = inherited.effects;
    effects.Start();
    inherited.Inherit();
    effects.HearOfTheOthers();
    const Principal laptop = effects.Center();
    // What the center decided ended with it, and the laptop decides anew.
    Encoding::ExportDecision old = effects.Decision();
    old.decidedBy = prepared.house.devices[CENTER].name;
    Assert::AreEqual(
      DetailOf(PCode::Detail::BadValue),
      effects.machine.Ask(0, effects.Call(Encoding::DECIDE_EXPORT_OPERATION, *Encoding::WriteExportDecision(old), laptop)).detail);
    effects.DecideAll(laptop);
    const Encoding::EffectOrder order = effects.Order(laptop);

    // The intent the center took is not sent again, by whatever name it comes.
    const auto taken = effects.machine.Ask(0, effects.Effect(order, Effects::First(5)));
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::NeedsChecking), static_cast<std::uint32_t>(taken.outcome));
    // An intent the laptop can't tell from one the center took after its last write came here.
    effects.Refused(effects.machine.Ask(0, effects.Effect(order, Effects::First(6))), ServiceDetail::PredecessorUnknown,
                    Outcome::NeedsChecking);
    // A retry of something first sent to the center.
    const Encoding::CallPurpose retry =
      Encoding::Retry{.intent = Filled(7), .endsAtNanoseconds = WALL_START + 10 * MINUTE, .boundTo = prepared.house.devices[CENTER].name};
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::NeedsChecking),
                     static_cast<std::uint32_t>(effects.machine.Ask(0, effects.Effect(order, retry)).outcome));
    Assert::IsTrue(effects.outside.sent.empty());

    // You say that nothing of the center's has to be waited for. What it is known to have taken stays unsent.
    const auto accepted = effects.machine.Ask(0, effects.Call(Encoding::ACCEPT_GAP_OPERATION, {}, laptop));
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(accepted.outcome));
    effects.Done(effects.machine.Ask(0, effects.Effect(order, Effects::First(6))));
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::NeedsChecking),
                     static_cast<std::uint32_t>(effects.machine.Ask(0, effects.Effect(order, Effects::First(5))).outcome));
    Assert::AreEqual(std::size_t{1}, effects.outside.sent.size());
    // The laptop's write follows the center's, and says so to the store.
    const StoreStandIn& store = effects.machine.At(0).store;
    Assert::AreEqual(std::size_t{2}, store.writes.at(effects.task).size());
    Assert::IsTrue(store.inheritedHeads.size() == 1 &&
                   store.inheritedHeads.front() == Crypto::HashOf(Crypto::HashKind::Change, inherited.taken));
    Assert::IsFalse(store.isBroken || effects.machine.around.isBroken);
  }
};

} // namespace Neuron::BrokerCoreTests
