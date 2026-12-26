// Tests/BrokerCoreTests/Team.h
//
// A task with an agent and what it works on, and the whole broker of a device where that agent works.
#pragma once

#include "BrokerCore/ServingParts.h"
#include "CppUnitTest.h"
#include "Crypto/HashKind.h"
#include "Encoding/AgentDelegation.h"
#include "Encoding/Change.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Encoding/SigningChain.h"
#include "Encoding/TaskRequests.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/Machine.h"

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <optional>
#include <random>
#include <utility>
#include <vector>

namespace Neuron::BrokerCoreTests
{

[[nodiscard]] inline Principal AgentPrincipal(const Hash256& _agent)
{
  return {.kind = PrincipalKind::Agent, .name = _agent};
}

/// The same numbers in every run.
[[nodiscard]] inline std::mt19937_64 RandomFrom(std::uint64_t _seed)
{
  return std::mt19937_64(_seed);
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
  [[nodiscard]] Encoding::AgentScope Scope(std::vector<Encoding::AgentGrant> _grants,
                                           const std::vector<std::size_t>& _devices = {CENTER, LAPTOP},
                                           std::uint64_t _untilNanoseconds = WALL_START + 30 * DAY) const
  {
    std::vector<Hash256> devices;
    devices.reserve(_devices.size());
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
  [[nodiscard]] Encoding::AgentScope OwnPage(std::uint32_t _rights = Encoding::RIGHT_READ | Encoding::RIGHT_WRITE) const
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

/// The center's whole broker, with an agent that may write the page and call a tool of its task.
struct Workshop
{
  Workshop()
  {
    tool = team.house.Create(
      {.mode = Encoding::MergeMode{},
       .objectType = 6,
       .owningTask = team.own.task,
       .binding = Encoding::ActiveBinding{.app = Filled(0x50), .component = Filled(0x51), .exportedInterface = Filled(0x52)}});
    delegated = team.house.Delegated(CENTER, team.own.agent, team.own.task,
                                     team.Scope({{.object = team.own.page, .rights = Encoding::RIGHT_READ | Encoding::RIGHT_WRITE},
                                                 {.object = tool, .rights = Encoding::RIGHT_INVOKE}}));
    machine = std::make_unique<Machine>(team.house, std::initializer_list<std::size_t>{CENTER});
    machine->At(0).store.credentials.push_back(delegated);
    machine->At(0).store.credentials.push_back(team.house.Hosting(CENTER, tool, CENTER, team.own.task));
    machine->Start();
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(machine->RunUntil([this] { return machine->HasSaid("is ready"); }),
                                                                  L"the broker did not start");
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
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(
      Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer)->outcome == PCode::Outcome::Done);
  }
  static void Refuses(const Encoding::RuntimeToBrokerAnswer& _answer, std::uint32_t _detail)
  {
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::AreEqual(_detail, _answer.detail);
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::AreEqual(static_cast<std::uint32_t>(PCode::Outcome::Rejected),
                                                                    static_cast<std::uint32_t>(_answer.outcome));
  }

  Team team;
  Hash256 tool{};
  Credential delegated;
  std::unique_ptr<Machine> machine;
};

} // namespace Neuron::BrokerCoreTests
