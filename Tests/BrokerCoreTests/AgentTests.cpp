// Tests/BrokerCoreTests/AgentTests.cpp
//
// What an agent may do, and what stops it (ADR-090): the checks one at a time on a device's books, and what the desk
// where a person delegates and stops does.
#include "pch.h"
#include "BrokerCore/Authority.h"
#include "Encoding/AgentDelegation.h"
#include "Encoding/AppManifest.h"
#include "Encoding/Change.h"
#include "Encoding/Effect.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Tests/BrokerCoreTests/Books.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/Machine.h"
#include "Tests/BrokerCoreTests/Office.h"

#include <algorithm>
#include <format>
#include <random>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using BrokerCore::DetailOf;
using BrokerCore::Refusal;
using Encoding::AgentStanding;
using Encoding::ChangeVerdict;
using Encoding::RIGHT_INVOKE;
using Encoding::RIGHT_READ;
using Encoding::RIGHT_WRITE;
using Encoding::ServiceDetail;

[[nodiscard]] Principal AgentPrincipal(const Hash256& _agent)
{
  return {.kind = PrincipalKind::Agent, .name = _agent};
}

template <class T> void Refused(const std::expected<T, Refusal>& _result, Refusal _expected)
{
  Assert::IsFalse(_result.has_value(), L"it was allowed");
  Assert::AreEqual(static_cast<int>(_expected), static_cast<int>(_result.error()));
}

/// A household with a task that has an agent and a page, and another task that has both too.
struct Team
{
  Team()
  {
    const Encoding::DecidedByOneDevice byCenter{house.devices[CENTER].name};
    for (Work* work : {&own, &other})
    {
      work->task = house.Create({.mode = byCenter, .objectType = Encoding::TASK_OBJECT_TYPE, .owningTask = {}, .binding = {}});
      work->agent = Make(Encoding::AGENT_OBJECT_TYPE, work->task);
      work->page = Make(2, work->task);
    }
  }

  struct Work
  {
    Hash256 task{};
    Hash256 agent{};
    Hash256 page{};
  };

  [[nodiscard]] Hash256 Make(std::uint32_t _type, const std::optional<Hash256>& _task)
  {
    // What is made twice alike is one link after the other, and so never the same.
    return house.Create({.mode = Encoding::MergeMode{}, .objectType = _type, .owningTask = _task, .binding = {}});
  }
  [[nodiscard]] Encoding::AgentScope Scope(std::vector<Encoding::AgentGrant> _grants, std::vector<std::size_t> _devices = {CENTER, LAPTOP},
                                           std::uint64_t _untilNanoseconds = WALL_START + 30 * DAY) const
  {
    std::vector<Hash256> devices;
    for (const std::size_t device : _devices)
    {
      devices.push_back(house.devices[device].name);
    }
    std::ranges::sort(devices);
    std::ranges::sort(_grants, {}, &Encoding::AgentGrant::object);
    return {.runsOn = std::move(devices),
            .grants = std::move(_grants),
            .budget = {.costMicrocentsMax = 5, .callsMax = 100},
            .untilNanoseconds = _untilNanoseconds};
  }
  [[nodiscard]] Encoding::AgentScope OwnPage(std::uint32_t _rights = RIGHT_READ | RIGHT_WRITE) const
  {
    return Scope({{.object = own.page, .rights = _rights}});
  }
  /// A write on a device's chain that cites a delegation.
  [[nodiscard]] Bytes Write(std::size_t _device, const Hash256& _object, const Encoding::Delegation& _delegation)
  {
    Bytes bytes =
      *Encoding::WriteChange({.signer = house.devices[_device].Signer(),
                              .place = {.number = house.chains[_device].end.number + 1, .previous = house.chains[_device].end.hash},
                              .position = house.position,
                              .delegation = _delegation,
                              .intent = {},
                              .body = Encoding::WriteObject{.object = _object, .follows = {_object}, .manifest = Filled(8)}});
    house.Extend(_device, Crypto::HashOf(Crypto::HashKind::Change, bytes), Encoding::LinkKind::Change);
    return bytes;
  }

  Household house;
  Work own;
  Work other;
};

[[nodiscard]] std::expected<Encoding::GrantedCapability, Refusal> Grant(const Books& _books, const Team& _team, std::size_t _device,
                                                                        const Hash256& _agent, const Hash256& _object,
                                                                        const Hash256& _delegation)
{
  return _books.identity->authority.FindGrant(
    AgentPrincipal(_agent), _team.house.devices[_device].name,
    {.object = _object, .delegation = Encoding::Delegation{.token = _delegation, .hostingDecision = {}}});
}

void Judged(const Books& _books, const Bytes& _change, ChangeVerdict _expected)
{
  const auto verdict = _books.identity->authority.JudgeChange(_change);
  Assert::IsTrue(verdict.has_value());
  Assert::AreEqual(static_cast<int>(_expected), static_cast<int>(*verdict));
}

/// The desk of a device of a team, and what a person asks there about its agent.
struct AgentOffice
{
  explicit AgentOffice(std::size_t _self = CENTER)
    : office(Household(team.house), _self)
  {
  }
  [[nodiscard]] Hash256 Delegate(const Encoding::AgentScope& _scope)
  {
    return office.Done<Encoding::AgentDelegated>(Encoding::DelegateToAgent{.agent = team.own.agent, .scope = _scope}).delegation;
  }
  void Stop()
  {
    static_cast<void>(office.Done<Encoding::AgentStopped>(Encoding::StopAgent{.agent = team.own.agent}));
  }
  /// What a device makes of all that this one's store kept: until when the agent works there, or why it doesn't.
  [[nodiscard]] std::expected<std::uint64_t, Refusal> SeenOn(std::size_t _device, std::uint64_t _wallNanoseconds = WALL_START) const
  {
    Books books(team.house, _device);
    books.SetWallClock(_wallNanoseconds);
    for (const Credential& credential : office.Store().credentials)
    {
      books.Hold(credential);
    }
    const auto found = books.identity->authority.FindAgentDelegation(team.own.agent, team.house.devices[_device].name);
    return found ? std::expected<std::uint64_t, Refusal>(books.identity->credentials.FindAgentDelegation(*found)->expiresAtNanoseconds)
                 : std::unexpected(found.error());
  }
  [[nodiscard]] Encoding::KnownAgent Known()
  {
    const auto known = office.Done<Encoding::TasksKnown>(Encoding::AskTasks{.tasks = {team.own.task}});
    Assert::AreEqual(std::size_t{1}, known.agents.size());
    return known.agents[0];
  }

  Team team;
  Office office;
};

/// The center's whole broker, with an agent that may write the page and call a tool of its task.
struct Workshop
{
  Workshop()
  {
    tool = team.house.Create({.mode = Encoding::MergeMode{},
                              .objectType = 6,
                              .owningTask = team.own.task,
                              .binding = Encoding::ActiveBinding{
                                .app = Filled(0x50), .component = Filled(0x51), .exportedInterface = Filled(0x52)}});
    delegated = team.house.Delegated(
      CENTER, team.own.agent, team.own.task,
      team.Scope({{.object = team.own.page, .rights = RIGHT_READ | RIGHT_WRITE}, {.object = tool, .rights = RIGHT_INVOKE}}));
    machine = std::make_unique<Machine>(team.house, std::initializer_list<std::size_t>{CENTER});
    machine->At(0).store.credentials.push_back(delegated);
    machine->At(0).store.credentials.push_back(team.house.Hosting(CENTER, tool, CENTER, team.own.task));
    machine->Start();
    Assert::IsTrue(machine->RunUntil([this] { return machine->HasSaid("is ready"); }), L"the broker did not start");
    machine->ReadLogOf(0, team.house.devices[LAPTOP].name);
  }

  [[nodiscard]] Encoding::Delegation ByDelegation() const
  {
    return {.token = Encoding::NameOf(delegated), .hostingDecision = {}};
  }
  [[nodiscard]] Encoding::RuntimeToBrokerAnswer Write(const Hash256& _object, std::uint32_t _type = 2)
  {
    const auto epoch = machine->Ask(0, Encoding::FindEpoch{.object = _object, .epoch = {}});
    const auto& found = ResultOf<Encoding::EpochFound>(epoch);
    return machine->Ask(0, Encoding::CommitVersion{.object = _object,
                                                   .follows = {_object},
                                                   .delegation = ByDelegation(),
                                                   .intent = {},
                                                   .objectType = _type,
                                                   .contentVersion = 1,
                                                   .chunks = {{.address = Filled(1), .epoch = found.epoch, .writer = found.writer}},
                                                   .served = {},
                                                   .kept = {}});
  }
  [[nodiscard]] Encoding::SendCall Call(const Hash256& _object) const
  {
    return {.caller = AgentPrincipal(team.own.agent),
            .receiver = team.house.devices[CENTER].name,
            .capability = {.object = _object, .delegation = ByDelegation()},
            .interfaceHash = Filled(0x52),
            .operation = 3,
            .purpose = Encoding::ReadPurpose{},
            .evidence = Encoding::EvidencePolicy::Yours,
            .passedHandles = {},
            .values = {1, 2, 3},
            .kept = {},
            .task = team.own.task};
  }
  [[nodiscard]] std::size_t FoundCount()
  {
    const auto found = machine->Ask(0, Encoding::FindCapabilities{.holder = AgentPrincipal(team.own.agent)});
    return ResultOf<Encoding::CapabilitiesFound>(found).capabilities.size();
  }
  void Stop()
  {
    const Encoding::TaskRequest request = Encoding::StopAgent{.agent = team.own.agent};
    const auto answer = machine->Ask(0, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest(
                                          {.desk = Encoding::OwnerDesk::Tasks, .body = *Encoding::WriteTaskRequest(request)})});
    Assert::IsTrue(Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer)->outcome == PCode::Outcome::Done);
  }
  static void Refuses(const Encoding::RuntimeToBrokerAnswer& _answer, std::uint32_t _detail)
  {
    Assert::AreEqual(_detail, _answer.detail);
    Assert::AreEqual(static_cast<std::uint32_t>(PCode::Outcome::Rejected), static_cast<std::uint32_t>(_answer.outcome));
  }

  Team team;
  Hash256 tool{};
  Credential delegated;
  std::unique_ptr<Machine> machine;
};

} // namespace

TEST_CLASS(AgentTests)
{
public:
  // ── What it reaches ──

  TEST_METHOD(AnAgentReachesWhatItWasGivenOfItsTaskAndNothingElse)
  {
    // The scopes name whatever there is, as a device that decides a task could sign them if it did not look: what is
    // asked here is that no other device goes by that.
    Team team;
    const Encoding::ActiveBinding binding{.app = Filled(0x50), .component = Filled(0x51), .exportedInterface = Filled(0x52)};
    const Hash256 bound =
      team.house.Create({.mode = Encoding::MergeMode{}, .objectType = 2, .owningTask = team.own.task, .binding = binding});
    const Hash256 app = team.Make(Encoding::APP_OBJECT_TYPE, team.own.task);
    const Hash256 ownerless = team.Make(2, std::nullopt);
    const Hash256 secondAgent = team.Make(Encoding::AGENT_OBJECT_TYPE, team.own.task);
    std::vector<Hash256> objects{team.own.page, bound, app, ownerless, secondAgent};
    for (const Hash256& object :
         {team.own.task, team.own.agent, team.other.task, team.other.agent, team.other.page, team.house.counter, team.house.task})
    {
      objects.push_back(object);
    }
    const std::vector<Hash256> agents{team.own.agent, secondAgent, team.other.agent};
    std::mt19937_64 random(29);
    const auto pick = [&random](std::size_t _count) { return static_cast<std::size_t>(random() % _count); };

    Books books(team.house);
    struct Given
    {
      Hash256 name{};
      Hash256 agent{};
      Encoding::AgentScope scope;
    };
    std::vector<Given> given;
    for (std::size_t round = 0; round < 40; ++round)
    {
      std::map<Hash256, std::uint32_t> rights;
      for (std::size_t count = 1 + pick(objects.size()); count > 0; --count)
      {
        rights[objects[pick(objects.size())]] = 1 + static_cast<std::uint32_t>(pick(Encoding::RIGHTS_ALL));
      }
      std::vector<Encoding::AgentGrant> grants;
      for (const auto& [object, mask] : rights)
      {
        grants.push_back({.object = object, .rights = mask});
      }
      const std::vector<std::vector<std::size_t>> places{{CENTER}, {LAPTOP}, {CENTER, EDGE}, {CENTER, EDGE, LAPTOP}};
      const Hash256& agent = agents[pick(2)]; // the two of the task
      const Encoding::AgentScope scope = team.Scope(std::move(grants), places[pick(places.size())]);
      given.push_back({.name = books.Hold(team.house.Delegated(CENTER, agent, team.own.task, scope)), .agent = agent, .scope = scope});
    }

    std::size_t allowedCount = 0;
    for (std::size_t round = 0; round < 6'000; ++round)
    {
      const Given& by = given[pick(given.size())];
      const Hash256& agent = pick(3) == 0 ? agents[pick(agents.size())] : by.agent;
      const Hash256& object = objects[pick(objects.size())];
      const std::size_t device = pick(DEVICE_COUNT);
      std::uint32_t expected = 0;
      for (const Encoding::AgentGrant& grant : by.scope.grants)
      {
        expected = grant.object == object ? grant.rights : expected;
      }
      if (object == app)
      {
        expected &= ~RIGHT_WRITE;
      }
      const bool isReachable = object == team.own.page || object == bound || object == app;
      const bool runsHere = device != EDGE && std::ranges::binary_search(by.scope.runsOn, team.house.devices[device].name);
      if (!isReachable || !runsHere || agent != by.agent)
      {
        expected = 0;
      }
      const auto granted = Grant(books, team, device, agent, object, by.name);
      Assert::AreEqual(expected, granted ? granted->rights : 0, std::format(L"try {}", round).c_str());
      allowedCount += granted ? 1 : 0;
    }
    Assert::IsTrue(allowedCount > 100, std::format(L"only {} were allowed", allowedCount).c_str());
  }

  TEST_METHOD(OnlyTheDeviceThatDecidesTheTaskDelegates)
  {
    Team team;
    Books books(team.house);
    const Hash256 byLaptop = books.Hold(team.house.Delegated(LAPTOP, team.own.agent, team.own.task, team.OwnPage()));
    Refused(Grant(books, team, CENTER, team.own.agent, team.own.page, byLaptop), Refusal::Invalid);
    const Hash256 noTask = books.Hold(team.house.Delegated(CENTER, team.own.agent, team.house.ledger, team.OwnPage()));
    Refused(Grant(books, team, CENTER, team.own.agent, team.own.page, noTask), Refusal::Invalid);
    const Hash256 tooLong =
      books.Hold(team.house.Delegated(CENTER, team.own.agent, team.own.task, team.OwnPage(), WALL_START - HOUR, DAY + 1));
    Refused(Grant(books, team, CENTER, team.own.agent, team.own.page, tooLong), Refusal::Invalid);
    const Hash256 good = books.Hold(team.house.Delegated(CENTER, team.own.agent, team.own.task, team.OwnPage()));
    Assert::IsTrue(Grant(books, team, CENTER, team.own.agent, team.own.page, good).has_value());
    Refused(Grant(books, team, CENTER, team.own.agent, team.own.page, Filled(9)), Refusal::NotHeld);
  }

  TEST_METHOD(ATokenOrAHostingDecisionGivesAnAgentNothing)
  {
    Team team;
    Books books(team.house);
    const Hash256 token = books.Hold(team.house.Token(CENTER, AgentPrincipal(team.own.agent), team.own.page, RIGHT_READ));
    Refused(Grant(books, team, CENTER, team.own.agent, team.own.page, token), Refusal::NotHeld);
    const Hash256 hosting = books.Hold(team.house.Hosting(CENTER, team.own.agent, LAPTOP, team.own.task));
    const Hash256 delegation = books.Hold(team.house.Delegated(CENTER, team.own.agent, team.own.task, team.OwnPage()));
    Refused(books.identity->authority.FindGrant(AgentPrincipal(team.own.agent), team.house.devices[LAPTOP].name,
                                                {.object = team.own.page, .delegation = Encoding::Delegation{delegation, hosting}}),
            Refusal::Invalid);
    // An object by the same name as the agent is not the agent, and a device has no use for its delegation.
    for (const Principal& holder : {ObjectPrincipal(team.own.agent), DevicePrincipal(team.house.devices[LAPTOP].name)})
    {
      Assert::IsFalse(books.identity->authority
                        .FindGrant(holder, team.house.devices[LAPTOP].name,
                                   {.object = team.own.page, .delegation = Encoding::Delegation{delegation, {}}})
                        .has_value());
    }
  }

  // ── What it writes ──

  TEST_METHOD(AnAgentsWriteCountsWhereItMayWrite)
  {
    Team team;
    const Credential writes = team.house.Delegated(CENTER, team.own.agent, team.own.task, team.OwnPage());
    const Credential reads = team.house.Delegated(CENTER, team.own.agent, team.own.task, team.OwnPage(RIGHT_READ | RIGHT_INVOKE));
    const Bytes good = team.Write(LAPTOP, team.own.page, {Encoding::NameOf(writes), {}});
    const Bytes elsewhere = team.Write(LAPTOP, team.other.page, {Encoding::NameOf(writes), {}});
    const Bytes readOnly = team.Write(LAPTOP, team.own.page, {Encoding::NameOf(reads), {}});
    const Bytes hosted = team.Write(LAPTOP, team.own.page, {Encoding::NameOf(writes), Filled(7)});
    const Bytes byNode = team.Write(EDGE, team.own.page, {Encoding::NameOf(writes), {}});
    Books books(team.house);
    Judged(books, good, ChangeVerdict::NotYet); // the delegation is not here yet
    books.Hold(writes);
    books.Hold(reads);
    Judged(books, good, ChangeVerdict::Admitted);
    Judged(books, elsewhere, ChangeVerdict::Refused);
    Judged(books, readOnly, ChangeVerdict::Refused);
    Judged(books, hosted, ChangeVerdict::Refused);
    Judged(books, byNode, ChangeVerdict::Refused);
    // Whether it counts is the same for a device that heard of the stop, and one that looks a year later.
    books.Hold(team.house.Withdrawn(LAPTOP, Encoding::AgentIsStopped{team.own.agent}));
    Judged(books, good, ChangeVerdict::Admitted);
    books.SetWallClock(WALL_START + 300 * DAY);
    Judged(books, good, ChangeVerdict::Admitted);
  }

  TEST_METHOD(NoDelegationWritesAnAuditLog)
  {
    Team team;
    const Hash256 log = team.Make(Encoding::AUDIT_LOG_OBJECT_TYPE, team.own.task);
    const Encoding::AgentScope scope = team.Scope({{.object = log, .rights = RIGHT_READ | RIGHT_WRITE}});
    const Credential delegation = team.house.Delegated(CENTER, team.own.agent, team.own.task, scope);
    const Credential token = team.house.Token(CENTER, DevicePrincipal(team.house.devices[LAPTOP].name), log, RIGHT_WRITE);
    const Bytes byAgent = team.Write(LAPTOP, log, {Encoding::NameOf(delegation), {}});
    const Bytes byToken = team.Write(LAPTOP, log, {Encoding::NameOf(token), {}});
    Books books(team.house);
    books.Hold(delegation);
    books.Hold(token);
    Judged(books, byAgent, ChangeVerdict::Refused);
    Judged(books, byToken, ChangeVerdict::Refused);
    const auto granted = Grant(books, team, LAPTOP, team.own.agent, log, Encoding::NameOf(delegation));
    Assert::IsTrue(!granted.has_value());
  }

  // ── What stops it ──

  TEST_METHOD(AStopCountsAtOnceWhereItIsHeardAndByExpiryWhereItIsNot)
  {
    Team team;
    const Credential delegation = team.house.Delegated(CENTER, team.own.agent, team.own.task, team.OwnPage(), WALL_START);
    const Credential stop = team.house.Withdrawn(CENTER, Encoding::AgentIsStopped{team.own.agent});
    const Hash256 name = Encoding::NameOf(delegation);
    Books heard(team.house);
    Books cutOff(team.house, LAPTOP);
    heard.Hold(delegation);
    cutOff.Hold(delegation);
    Assert::IsTrue(Grant(heard, team, CENTER, team.own.agent, team.own.page, name).has_value());
    heard.Hold(stop);
    Refused(Grant(heard, team, CENTER, team.own.agent, team.own.page, name), Refusal::Revoked);
    Assert::IsTrue(heard.identity->credentials.IsWithdrawn(name));
    Refused(heard.identity->authority.FindAgentDelegation(team.own.agent, team.house.devices[CENTER].name), Refusal::Revoked);

    cutOff.SetWallClock(WALL_START + DAY - SECOND);
    Assert::IsTrue(Grant(cutOff, team, LAPTOP, team.own.agent, team.own.page, name).has_value(), L"it can't know yet");
    cutOff.SetWallClock(WALL_START + DAY);
    Refused(Grant(cutOff, team, LAPTOP, team.own.agent, team.own.page, name), Refusal::Expired);
    Refused(cutOff.identity->authority.FindAgentDelegation(team.own.agent, team.house.devices[LAPTOP].name), Refusal::Expired);
  }

  TEST_METHOD(AStoppedAgentIsNotStartedByADelegationThatKnowsOfTheStop)
  {
    // Of an approval, one given with the withdrawal in view counts again. Of an agent, none does.
    Team team;
    const Credential stop = team.house.Withdrawn(LAPTOP, Encoding::AgentIsStopped{team.own.agent});
    Books books(team.house);
    books.Hold(stop);
    Encoding::AgentDelegation later =
      *Encoding::ReadAgentDelegation(team.house.Delegated(CENTER, team.own.agent, team.own.task, team.OwnPage()).item);
    later.after = {Encoding::NameOf(stop)};
    const Hash256 name =
      books.Hold(Household::Signed(Encoding::CredentialKind::AgentDelegation, *Encoding::WriteAgentDelegation(later),
                                   team.house.devices[CENTER].workingKey));
    Refused(Grant(books, team, CENTER, team.own.agent, team.own.page, name), Refusal::Revoked);
  }

  TEST_METHOD(ANodesWordStopsNoAgentAndAStopIsForOneAgent)
  {
    Team team;
    Books books(team.house);
    const Hash256 name = books.Hold(team.house.Delegated(CENTER, team.own.agent, team.own.task, team.OwnPage()));
    books.Hold(team.house.Withdrawn(LAPTOP, Encoding::AgentIsStopped{team.other.agent}));
    static_cast<void>(books.identity->credentials.Take(
      Household::Together({team.house.Withdrawn(EDGE, Encoding::AgentIsStopped{team.own.agent})})));
    Assert::IsTrue(Grant(books, team, CENTER, team.own.agent, team.own.page, name).has_value());
    // A task marked sensitive again, by the name of the agent, is another matter.
    books.Hold(team.house.Withdrawn(LAPTOP, Encoding::TaskIsSensitive{team.own.agent}));
    Assert::IsTrue(Grant(books, team, CENTER, team.own.agent, team.own.page, name).has_value());
  }

  // ── The desk ──

  TEST_METHOD(ADelegationIsGivenOnceAndRenewedUntilItsEnd)
  {
    AgentOffice agents;
    Encoding::AgentScope scope = agents.team.OwnPage();
    scope.untilNanoseconds = WALL_START + 2 * DAY + HOUR;
    const Hash256 first = agents.Delegate(scope);
    // The desk signs with its own clock, which has gone on for a moment since the machine started.
    const auto isAbout = [](std::uint64_t _expected, std::uint64_t _found) { return _found >= _expected && _found - _expected < HOUR; };
    Assert::IsTrue(isAbout(WALL_START + DAY, agents.SeenOn(LAPTOP).value_or(0)));
    const Encoding::KnownAgent known = agents.Known();
    Assert::IsTrue(known == Encoding::KnownAgent{.agent = agents.team.own.agent,
                                                 .task = agents.team.own.task,
                                                 .standing = AgentStanding::Works,
                                                 .expiresAtNanoseconds = known.expiresAtNanoseconds,
                                                 .scope = scope});
    Assert::IsTrue(isAbout(WALL_START + DAY, known.expiresAtNanoseconds));
    const std::size_t kept = agents.office.Store().credentials.size();
    Assert::IsTrue(agents.Delegate(scope) == first);
    Assert::AreEqual(kept, agents.office.Store().credentials.size());

    const auto renewsAt = [&agents, &isAbout](std::uint64_t _wallNanoseconds, std::uint64_t _expected)
    {
      const std::size_t before = agents.office.Store().credentials.size();
      agents.office.Restart(_wallNanoseconds);
      Assert::IsTrue(agents.office.machine.RunUntil([&] { return agents.office.Store().credentials.size() == before + 1; }),
                     L"it was not renewed");
      Assert::IsTrue(isAbout(_expected, agents.SeenOn(LAPTOP, _wallNanoseconds).value_or(0)));
    };
    agents.office.Restart(WALL_START + DAY / 2 - HOUR);
    Assert::IsFalse(agents.office.machine.RunUntil([&] { return agents.office.Store().credentials.size() != kept; }, SECOND),
                    L"it is not due yet");
    renewsAt(WALL_START + DAY / 2 + SECOND * 60, WALL_START + DAY + DAY / 2);
    // Two days late: the device was off, and nobody stopped the agent.
    renewsAt(WALL_START + 2 * DAY, scope.untilNanoseconds);
    const std::size_t last = agents.office.Store().credentials.size();
    agents.office.Restart(scope.untilNanoseconds);
    Assert::IsFalse(agents.office.machine.RunUntil([&] { return agents.office.Store().credentials.size() != last; }, SECOND));
    Assert::IsTrue(agents.SeenOn(LAPTOP, scope.untilNanoseconds) == std::unexpected(Refusal::Expired));
    Assert::IsTrue(agents.Known().standing == AgentStanding::Ended);
  }

  TEST_METHOD(AStoppedAgentStaysStopped)
  {
    AgentOffice agents;
    const Encoding::AgentScope scope = agents.team.OwnPage();
    static_cast<void>(agents.Delegate(scope));
    agents.Stop();
    Assert::IsTrue(agents.SeenOn(CENTER) == std::unexpected(Refusal::Revoked));
    Assert::IsTrue(agents.Known().standing == AgentStanding::Stopped);
    const std::size_t kept = agents.office.Store().credentials.size();
    agents.Stop(); // again, and it is still once
    agents.office.Refused(Encoding::DelegateToAgent{.agent = agents.team.own.agent, .scope = scope}, DetailOf(ServiceDetail::AgentStopped));
    agents.office.Restart(WALL_START + DAY / 2 + HOUR);
    Assert::IsFalse(agents.office.machine.RunUntil([&] { return agents.office.Store().credentials.size() != kept; }, SECOND),
                    L"nothing renews it");
  }

  TEST_METHOD(AnotherHomeDeviceStopsAnAgentAndDelegatesNothing)
  {
    AgentOffice agents(LAPTOP);
    const Encoding::AgentScope scope = agents.team.OwnPage();
    agents.office.Refused(Encoding::DelegateToAgent{.agent = agents.team.own.agent, .scope = scope},
                          DetailOf(ServiceDetail::NotDecidedHere));
    agents.office.Store().credentials.push_back(agents.team.house.Delegated(CENTER, agents.team.own.agent, agents.team.own.task, scope));
    Assert::IsTrue(agents.SeenOn(CENTER).has_value());
    agents.Stop();
    Assert::IsTrue(agents.SeenOn(CENTER) == std::unexpected(Refusal::Revoked));
  }

  TEST_METHOD(NobodyDelegatesMoreThanTheTaskHas)
  {
    AgentOffice agents;
    const Team& team = agents.team;
    const auto refused = [&agents](const Encoding::AgentScope& _scope, std::uint32_t _detail)
    { agents.office.Refused(Encoding::DelegateToAgent{.agent = agents.team.own.agent, .scope = _scope}, _detail); };
    refused(team.Scope({{.object = team.other.page, .rights = RIGHT_READ}}), DetailOf(ServiceDetail::TaskMismatch));
    refused(team.Scope({{.object = team.own.agent, .rights = RIGHT_READ}}), DetailOf(PCode::Detail::BadValue));
    refused(team.Scope({{.object = team.own.page, .rights = RIGHT_READ}}, {CENTER, EDGE}), DetailOf(PCode::Detail::BadValue));
    Encoding::AgentScope unknown = team.OwnPage();
    unknown.runsOn = {Filled(9)};
    refused(unknown, DetailOf(ServiceDetail::DeviceUnknown));
    refused(team.Scope({{.object = team.own.page, .rights = RIGHT_READ}}, {CENTER}, WALL_START), DetailOf(PCode::Detail::BadValue));
    refused(team.Scope({{.object = team.own.page, .rights = RIGHT_READ}}, {CENTER}, WALL_START + 91 * DAY),
            DetailOf(PCode::Detail::BadValue));
    agents.office.Refused(Encoding::DelegateToAgent{.agent = team.own.page, .scope = team.OwnPage()}, DetailOf(PCode::Detail::BadValue));
    agents.office.Refused(Encoding::StopAgent{.agent = team.own.page}, DetailOf(PCode::Detail::BadValue));
    // Once it has been given, nothing else is, less included.
    static_cast<void>(agents.Delegate(team.OwnPage()));
    refused(team.OwnPage(RIGHT_READ), DetailOf(ServiceDetail::AgentHasOtherScope));
  }

  TEST_METHOD(NothingIsDelegatedWithoutAFreshView)
  {
    AgentOffice agents;
    agents.office.talk.hasHeardOfOthers = false;
    agents.office.Restart(WALL_START + DAY);
    agents.office.Refused(Encoding::DelegateToAgent{.agent = agents.team.own.agent, .scope = agents.team.OwnPage()},
                          DetailOf(ServiceDetail::ViewNotFresh));
    agents.Stop(); // which never waits for one
  }

  // ── The whole broker ──

  TEST_METHOD(AnAgentWritesAndCallsWithinItsTaskUntilItIsStopped)
  {
    Workshop shop;
    const Team& team = shop.team;
    Assert::AreEqual(std::size_t{2}, shop.FoundCount());
    Assert::IsTrue(shop.Write(team.own.page).outcome == PCode::Outcome::Done);
    const auto written = Encoding::ReadChange(shop.machine->At(0).store.changes.back());
    Assert::IsTrue(written->delegation == shop.ByDelegation(), L"the change says that it was the agent");
    const auto called = shop.machine->Ask(0, shop.Call(shop.tool));
    Assert::IsTrue(called.outcome == PCode::Outcome::Done);
    Assert::IsTrue(shop.machine->At(0).served.back().caller == AgentPrincipal(team.own.agent), L"the callee is told who calls");

    // What it was not given, what it was given for something else, and a call under another task's name.
    const std::uint32_t invalid = DetailOf(PCode::Detail::CapabilityInvalid);
    Workshop::Refuses(shop.Write(team.other.page), invalid);
    Workshop::Refuses(shop.Write(shop.tool, 6), invalid);
    Workshop::Refuses(shop.machine->Ask(0, shop.Call(team.own.page)), invalid);
    Encoding::SendCall mislabeled = shop.Call(shop.tool);
    mislabeled.task = team.other.task;
    Workshop::Refuses(shop.machine->Ask(0, mislabeled), DetailOf(ServiceDetail::TaskMismatch));
    Encoding::SendCall posing = shop.Call(shop.tool);
    posing.caller = AgentPrincipal(team.other.agent);
    Workshop::Refuses(shop.machine->Ask(0, posing), invalid);

    shop.Stop();
    const std::uint32_t revoked = DetailOf(PCode::Detail::CapabilityRevoked);
    Assert::AreEqual(std::size_t{0}, shop.FoundCount());
    Assert::IsFalse(shop.machine->At(0).viewsTold.empty(), L"the runtime was not told");
    Workshop::Refuses(shop.Write(team.own.page), revoked);
    Workshop::Refuses(shop.machine->Ask(0, shop.Call(shop.tool)), revoked);
    Assert::IsFalse(shop.machine->At(0).store.isBroken || shop.machine->around.isBroken);
  }

  TEST_METHOD(NoProgramMakesAnAuditLogOrAnAgentOfNoTask)
  {
    Workshop shop;
    const auto create = [&shop](std::uint32_t _type, const std::optional<Hash256>& _task)
    {
      return shop.machine
        ->Ask(0, Encoding::CommitCreation{
                   .creation = {.mode = Encoding::MergeMode{}, .objectType = _type, .owningTask = _task, .binding = {}}, .kept = {}});
    };
    const std::uint32_t badValue = DetailOf(PCode::Detail::BadValue);
    Workshop::Refuses(create(Encoding::AUDIT_LOG_OBJECT_TYPE, std::nullopt), badValue);
    Workshop::Refuses(create(Encoding::AUDIT_LOG_OBJECT_TYPE, shop.team.own.task), badValue);
    Workshop::Refuses(create(Encoding::AGENT_OBJECT_TYPE, std::nullopt), badValue);
    Assert::IsTrue(create(Encoding::AGENT_OBJECT_TYPE, shop.team.own.task).outcome == PCode::Outcome::Done);
  }

  TEST_METHOD(AnAgentIsAllowedToSpendUntilItIsStopped)
  {
    AgentOffice agents;
    const Team& team = agents.team;
    const auto spending = [&team](const Hash256& _agent)
    {
      return Encoding::DraftApproval{
        .task = team.own.task,
        .rootKey = team.house.rootKeys[0].Name(),
        .body = Encoding::AllowSpending{.who = AgentPrincipal(_agent),
                                        .kind = static_cast<std::uint8_t>(Encoding::EffectKind::Payment),
                                        .destination = Filled(4),
                                        .costMicrocentsMax = 100,
                                        .expiresAtNanoseconds = WALL_START + DAY}};
    };
    agents.office.Refused(spending(team.other.agent), DetailOf(ServiceDetail::TaskMismatch));
    static_cast<void>(agents.office.Done<Encoding::ApprovalDrafted>(spending(team.own.agent)));
    const Credential approval = team.house.Approved(team.own.task, spending(team.own.agent).body);
    Books books(team.house);
    const Hash256 name = books.Hold(approval);
    Assert::IsFalse(books.identity->credentials.IsWithdrawn(name));
    books.Hold(team.house.Withdrawn(LAPTOP, Encoding::AgentIsStopped{team.own.agent}));
    Assert::IsTrue(books.identity->credentials.IsWithdrawn(name));
    agents.Stop();
    agents.office.Refused(spending(team.own.agent), DetailOf(ServiceDetail::AgentStopped));
  }
};

} // namespace Neuron::BrokerCoreTests
