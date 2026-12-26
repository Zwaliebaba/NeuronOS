// Tests/BrokerCoreTests/Abroad.h
//
// Devices of the household that reach a mock machine which is not yours, over a session (ADR-092, ADR-093).
#pragma once

#include "BrokerCore/ServingParts.h"
#include "CppUnitTest.h"
#include "Encoding/TaskRequests.h"
#include "Encoding/Effect.h"
#include "Encoding/KnownMachines.h"
#include "Encoding/OutsideDesk.h"
#include "Encoding/OutsideMessages.h"
#include "Encoding/OwnerRequest.h"
#include "Runtime/Component.h"
#include "Runtime/ComponentShape.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/Machine.h"
#include "Tools/Assembler/Assembler.h"
#include "Tools/OutsideMock/ConfinedRun.h"
#include "Tools/OutsideMock/MockMachine.h"
#include "Tools/OutsideMock/SampleJob.h"

#include <algorithm>
#include <initializer_list>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace Neuron::BrokerCoreTests
{

/// The interface of the outside system that the tests know.
inline constexpr std::uint8_t HOTEL = 0x71;

[[nodiscard]] inline Encoding::RegionName Region(std::string_view _name)
{
  return {_name.begin(), _name.end()};
}

// ── A component to send ──

using OutsideMock::ADD;
using OutsideMock::ASK;
using OutsideMock::JOB_TEXT;
using OutsideMock::TELL;

struct Job
{
  Job()
  {
    using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
    const auto assembled = Assembler::Assemble(JOB_TEXT);
    Assert::IsTrue(assembled.has_value(), L"the component must assemble");
    component = *assembled;
    const auto verified = Runtime::Component::Verify(component);
    Assert::IsTrue(verified.has_value(), L"the component must verify");
    model = verified->Interfaces()[0].hash;
    job = verified->Interfaces()[1].hash;
    shape = Runtime::ShapeOf(*verified);
  }

  Bytes component;
  PCode::ComponentShape shape; // as the manifest of its app would say it
  Hash256 model{};
  Hash256 job{};
};

[[nodiscard]] inline Bytes Numbers(std::initializer_list<std::uint64_t> _numbers)
{
  Bytes bytes;
  for (const std::uint64_t number : _numbers)
  {
    for (std::uint32_t shift = 0; shift < 64; shift += 8)
    {
      bytes.push_back(static_cast<std::uint8_t>(number >> shift));
    }
  }
  return bytes;
}

/// Runs a component again as the runtime is to (ADR-092): every call is answered from the record, in its order, or not
/// at all, and all of the record is used.
[[nodiscard]] inline Encoding::BrokerToRuntimeAnswer CheckAgain(const Encoding::CheckResult& _asked)
{
  if (Runtime::ReadComponentShape(_asked.component) != _asked.shape)
  {
    return {.outcome = PCode::Outcome::Busy, .detail = 0, .results = {}}; // no instance starts
  }
  std::size_t next = 0;
  const auto ran = OutsideMock::RunConfined(
    _asked.component, _asked.interfaceHash, _asked.operation, _asked.values,
    [&](const OutsideMock::ConfinedCall& _call) -> std::optional<OutsideMock::ConfinedAnswer>
    {
      if (next == _asked.answers.size() || _asked.answers[next].interfaceHash != _call.interfaceHash ||
          _asked.answers[next].operation != _call.operation || !std::ranges::equal(_asked.answers[next].values, _call.values))
      {
        return std::nullopt;
      }
      const Encoding::RecordedAnswer& answer = _asked.answers[next++];
      return OutsideMock::ConfinedAnswer{.outcome = answer.outcome, .detail = answer.detail, .values = answer.results};
    });
  const bool isSame = ran && next == _asked.answers.size() && ran->outcome == _asked.outcome && ran->values == _asked.result &&
                      (ran->detail < PCode::DETAIL_FIRST_OF_AN_INTERFACE ? 0 : ran->detail) == _asked.detail;
  return {.outcome = PCode::Outcome::Done, .detail = 0, .results = Encoding::ResultChecked{isSame}};
}

// ── The devices and the machine ──

/// A household with a task that the center decides, one that nothing says is not sensitive, and a worker of each. Made
/// once for a test, since signing takes most of a run's time.
struct Travellers
{
  Travellers()
  {
    const Encoding::ActiveBinding binding{.app = Filled(0x50), .component = Filled(0x51), .exportedInterface = Filled(0x52)};
    const Encoding::DecidedByOneDevice byCenter{house.devices[CENTER].name};
    open = house.Create({.mode = byCenter, .objectType = Encoding::TASK_OBJECT_TYPE, .owningTask = {}, .binding = {}});
    secret = house.Create({.mode = byCenter, .objectType = Encoding::TASK_OBJECT_TYPE, .owningTask = {}, .binding = {}});
    worker = house.Create({.mode = Encoding::MergeMode{}, .objectType = 6, .owningTask = open, .binding = binding});
    secretWorker = house.Create({.mode = Encoding::MergeMode{}, .objectType = 7, .owningTask = secret, .binding = binding});
    credentials = {house.Approved(open, Encoding::MarkNotSensitive{}), house.Hosting(CENTER, worker, CENTER, open),
                   house.Hosting(CENTER, worker, LAPTOP, open), house.Hosting(CENTER, secretWorker, CENTER, secret)};
  }

  Household house;
  Hash256 open{};
  Hash256 secret{};
  Hash256 worker{};
  Hash256 secretWorker{};
  std::vector<Credential> credentials;
};

struct Abroad
{
  /// An outside system that promises all there is to promise. A test changes it before Start.
  explicit Abroad(const Travellers& _travellers, std::initializer_list<std::size_t> _devices = {CENTER}, std::uint64_t _seed = 1)
    : travellers(_travellers),
      entry{.keys = key.Group(),
            .address = AddressAt(_devices.size()),
            .use = Encoding::OutsideUse::System,
            .interfaceHash = Filled(HOTEL),
            .statedRegion = Region("eu-one"),
            .honorsIntentKey = true,
            .lookUp = Encoding::LookUpPromise::FindsOrCloses},
      machine(_travellers.house, _devices, true, _seed)
  {
    for (std::size_t place = 0; place != _devices.size(); ++place)
    {
      auto& held = machine.At(place).store.credentials;
      held.insert(held.end(), travellers.credentials.begin(), travellers.credentials.end());
      machine.At(place).check = CheckAgain;
    }
  }

  /// The machine speaks as untrusted compute that runs components.
  void MakeItCompute()
  {
    entry.use = Encoding::OutsideUse::Compute;
    entry.interfaceHash = Encoding::RunInterface();
    entry.honorsIntentKey = false;
    entry.lookUp = Encoding::LookUpPromise::None;
  }

  void Start(bool _isFresh = true)
  {
    using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
    mock.emplace(entry, [this](const Hash256& _subject) { return key.Sign(_subject); });
    mock->otherSign = [](const Hash256& _subject) { return TestKey(98).Sign(_subject); };
    Stranger& stranger = Held(machine.around.stranger);
    stranger.machineKey = key;
    stranger.answer = [this](const Session::RequestArrived& _arrived) { return mock->Answer(_arrived.request, WALL_START); };
    for (const auto& installation : machine.around.installations)
    {
      if (isKnown)
      {
        installation->store.brokerValues[Encoding::KEPT_KNOWN_MACHINES] =
          *Encoding::WriteKnownMachines({.machines = {}, .outside = {entry}});
      }
    }
    machine.Start();
    Assert::IsTrue(machine.RunUntil([this] { return machine.HasSaid("is ready"); }), L"the broker did not start");
    if (_isFresh)
    {
      HearOfTheOthers();
    }
  }
  void HearOfTheOthers()
  {
    // An effect takes a fresh view: each broker has heard of a device that is not the one that asks.
    for (std::size_t place = 0; place != machine.around.installations.size(); ++place)
    {
      machine.ReadLogOf(place, house.devices[EDGE].name);
    }
  }
  void Restart()
  {
    machine.CutPower();
    for (const auto& installation : machine.around.installations)
    {
      installation->runtimeAsked.clear();
    }
    machine.Start();
    HearOfTheOthers();
  }

  /// Asks as the runtime. A call whose time ran out before anybody answered it *timed out*, as its caller is told.
  Encoding::RuntimeToBrokerAnswer Ask(std::size_t _place, const Encoding::SendCall& _call)
  {
    using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
    RuntimeAsked& asked = machine.At(_place).runtimeAsked.emplace_back(RuntimeAsked{.request = _call, .timeLeftNanoseconds = 20 * SECOND});
    Assert::IsTrue(machine.RunUntil([&asked] { return asked.end.index() != 0; }), L"the call did not end");
    Assert::IsFalse(machine.around.isBroken, L"a broker sent what does not read");
    if (const auto* answer = std::get_if<Encoding::RuntimeToBrokerAnswer>(&asked.end))
    {
      return *answer;
    }
    Assert::IsTrue(std::get<Ipc::CallEnd>(asked.end) == Ipc::CallEnd::TimedOut, L"the call broke off");
    return {.outcome = PCode::Outcome::TimedOut, .detail = 0, .results = {}};
  }

  [[nodiscard]] Principal Center() const
  {
    return DevicePrincipal(house.devices[CENTER].name);
  }

  // ── What is decided ──

  [[nodiscard]] Encoding::SendCall Call(std::uint32_t _operation, Bytes _values, const Principal& _caller,
                                        const Encoding::CallPurpose& _purpose = Encoding::ReadPurpose{}) const
  {
    return {.caller = _caller,
            .receiver = house.devices[CENTER].name,
            .capability = {.object = task, .delegation = {}},
            .interfaceHash = Encoding::EffectsInterface(),
            .operation = _operation,
            .purpose = _purpose,
            .evidence = policy,
            .passedHandles = {},
            .values = std::move(_values),
            .kept = {},
            .task = task};
  }
  [[nodiscard]] Encoding::ExportDecision Decision() const
  {
    return {.task = task,
            .decidedBy = house.devices[CENTER].name,
            .issuedAtNanoseconds = WALL_START - Machine::MINUTE,
            .expiresAtNanoseconds = WALL_START + DAY,
            .destination = key.Name(),
            .regions = {Region("eu-one"), Region("eu-two")},
            .interfaceHash = entry.interfaceHash,
            .fields = {{.operation = 0, .field = 0}, {.operation = 0, .field = 1}, {.operation = 0, .field = 2}}};
  }
  [[nodiscard]] Encoding::EffectApproval Approval(const Principal& _who) const
  {
    return {.task = task,
            .decidedBy = house.devices[CENTER].name,
            .issuedAtNanoseconds = WALL_START - Machine::MINUTE,
            .expiresAtNanoseconds = WALL_START + DAY,
            .who = _who,
            .kind = Encoding::EffectKind::Booking,
            .destination = key.Name()};
  }
  /// Asks the center, where you sit. The name that it is kept under, or none where it was refused.
  std::optional<Hash256> Decide(std::uint32_t _operation, const Bytes& _record)
  {
    const auto answer = Ask(0, Call(_operation, _record, Center()));
    if (answer.outcome != PCode::Outcome::Done)
    {
      return std::nullopt;
    }
    Hash256 name{};
    std::ranges::copy(ResultOf<Encoding::CallAnswered>(answer).values, name.begin());
    return name;
  }
  /// Decides that everything may leave to the machine, and approves bookings there by whoever is named.
  void DecideAll(const Principal& _who)
  {
    decision = Held(Decide(Encoding::DECIDE_EXPORT_OPERATION, *Encoding::WriteExportDecision(Decision())));
    approval = Held(Decide(Encoding::APPROVE_EFFECT_OPERATION, *Encoding::WriteEffectApproval(Approval(_who))));
  }

  // ── What is sent ──

  /// Sends data from a device, for that device itself.
  [[nodiscard]] Encoding::RuntimeToBrokerAnswer SendData(std::vector<Encoding::OrderField> _fields, std::size_t _place = 0)
  {
    const Principal self = DevicePrincipal(house.devices[machine.At(_place).device].name);
    const Encoding::EffectOrder order{.caller = self,
                                      .kind = Encoding::EffectKind::SendData,
                                      .destination = key.Name(),
                                      .interfaceHash = entry.interfaceHash,
                                      .operation = 0,
                                      .costMicrocentsMax = 0,
                                      .decision = decision,
                                      .approval = {},
                                      .fields = std::move(_fields)};
    return Ask(_place, Call(Encoding::EFFECT_OPERATION, *Encoding::WriteEffectOrder(order), self));
  }
  /// Has the machine run an operation of the component, which may answer it by the interfaces named.
  [[nodiscard]] Encoding::RuntimeToBrokerAnswer Run(const Job& _job, std::uint32_t _operation, Bytes _values,
                                                    std::vector<Hash256> _answeredThere = {}, std::size_t _place = 0)
  {
    return SendData(
      {{.number = Encoding::RUN_COMPONENT_FIELD, .bytes = _job.component},
       {.number = Encoding::RUN_TERMS_FIELD,
        .bytes = *Encoding::WriteRunTerms(
          {.interfaceHash = _job.job, .operation = _operation, .answeredThere = std::move(_answeredThere), .shape = _job.shape})},
       {.number = Encoding::RUN_VALUES_FIELD, .bytes = std::move(_values)}},
      _place);
  }

  [[nodiscard]] Encoding::SendCall Booking(const Encoding::CallPurpose& _purpose, std::size_t _place = 0) const
  {
    const Principal self = DevicePrincipal(house.devices[machine.At(_place).device].name);
    const Encoding::EffectOrder order{.caller = self,
                                      .kind = Encoding::EffectKind::Booking,
                                      .destination = key.Name(),
                                      .interfaceHash = entry.interfaceHash,
                                      .operation = 0,
                                      .costMicrocentsMax = 0,
                                      .decision = decision,
                                      .approval = approval,
                                      .fields = {{.number = 0, .bytes = {1}}, {.number = 1, .bytes = {2, 2}}}};
    return Call(Encoding::EFFECT_OPERATION, *Encoding::WriteEffectOrder(order), self, _purpose);
  }
  [[nodiscard]] static Encoding::CallPurpose First(std::uint8_t _intent)
  {
    return Encoding::FirstSend{.intent = Filled(_intent), .endsAtNanoseconds = WALL_START + 10 * Machine::MINUTE};
  }
  [[nodiscard]] Encoding::CallPurpose Again(std::uint8_t _intent) const
  {
    return Encoding::Retry{
      .intent = Filled(_intent), .endsAtNanoseconds = WALL_START + 10 * Machine::MINUTE, .boundTo = house.devices[CENTER].name};
  }
  [[nodiscard]] Encoding::CallPurpose LookUp(std::uint8_t _intent) const
  {
    return Encoding::LookUp{
      .intent = Filled(_intent), .endsAtNanoseconds = WALL_START + 10 * Machine::MINUTE, .boundTo = house.devices[CENTER].name};
  }
  Encoding::RuntimeToBrokerAnswer Book(const Encoding::CallPurpose& _purpose, std::size_t _place = 0)
  {
    return Ask(_place, Booking(_purpose, _place));
  }
  /// How often the machine really did this one.
  [[nodiscard]] std::size_t TimesDone(std::uint8_t _intent) const
  {
    const auto& deeds = Held(mock).Deeds();
    const auto deed = deeds.find(Filled(_intent));
    return deed == deeds.end() ? 0 : deed->second.count;
  }

  // ── The owner's desk ──

  Encoding::OwnerAnswer AskDesk(const Encoding::OutsideRequest& _request, std::size_t _place = 0)
  {
    const Bytes request =
      *Encoding::WriteOwnerRequest({.desk = Encoding::OwnerDesk::Outside, .body = *Encoding::WriteOutsideRequest(_request)});
    const auto answer = machine.Ask(_place, Encoding::OwnerAsks{request});
    return *Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer);
  }
  /// Asks the center, where the task is decided, about its sensitivity.
  Encoding::TaskAnswer AskAboutTask(const Encoding::TaskRequest& _request)
  {
    const auto answer = machine.Ask(0, Encoding::OwnerAsks{SaidOfTask(_request)});
    return *Encoding::ReadTaskAnswer(Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer)->body);
  }
  [[nodiscard]] static Bytes SaidOfTask(const Encoding::TaskRequest& _request)
  {
    return *Encoding::WriteOwnerRequest({.desk = Encoding::OwnerDesk::Tasks, .body = *Encoding::WriteTaskRequest(_request)});
  }
  void MarkSensitive(const Hash256& _task)
  {
    static_cast<void>(std::get<Encoding::TaskMarkedSensitive>(AskAboutTask(Encoding::MarkSensitive{_task})));
  }
  /// By a root key, once more.
  void MarkNotSensitive(const Hash256& _task)
  {
    const TestKey rootKey(1);
    Bytes given = std::get<Encoding::ApprovalDrafted>(
                    AskAboutTask(Encoding::DraftApproval{.task = _task, .rootKey = rootKey.Name(), .body = Encoding::MarkNotSensitive{}}))
                    .approval;
    Bytes signatures = rootKey.Sign(Crypto::HashOf(Crypto::HashKind::Approval, given));
    static_cast<void>(std::get<Encoding::ApprovalGiven>(
      AskAboutTask(Encoding::GiveApproval{.approval = std::move(given), .signatures = std::move(signatures)})));
  }
  void Limit(std::vector<Encoding::RegionName> _regions)
  {
    using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
    const auto answer = AskDesk(Encoding::AskLimitRegions{.task = task, .regions = std::move(_regions)});
    Assert::AreEqual(static_cast<std::uint32_t>(PCode::Outcome::Done), static_cast<std::uint32_t>(answer.outcome));
  }

  const Travellers& travellers;
  const Household& house = travellers.house;
  Hash256 task = travellers.open;
  Encoding::EvidencePolicy policy = Encoding::EvidencePolicy::Signed;
  TestKey key{97};
  Encoding::OutsideMachine entry;
  bool isKnown = true; // whether the devices have the entry from the start
  std::optional<OutsideMock::MockMachine> mock;
  Hash256 decision = Filled(0x7A);
  Hash256 approval = Filled(0x7B);
  Machine machine;
};

} // namespace Neuron::BrokerCoreTests
