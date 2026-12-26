// Tests/RuntimeServiceCoreTests/PlacementTests.cpp: what placement is told about the machines and the work (ADR-094,
// ADR-095), where it comes from, and what is said where a part of it is not known.
#include "pch.h"
#include "CppUnitTest.h"

#include "RuntimeServiceCore/AppLinks.h"
#include "RuntimeServiceCore/WorkspaceHost.h"
#include "Tests/RuntimeServiceCoreTests/Rig.h"
#include "Tests/RuntimeServiceCoreTests/Scenario.h"
#include "WorkspaceCore/Entries.h"
#include "WorkspaceCore/Machines.h"
#include "WorkspaceCore/PlacementChoices.h"

#include <algorithm>
#include <optional>
#include <utility>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeServiceCoreTests
{
namespace
{

using Crypto::Hash256;
using Encoding::Fact;
using RuntimeServiceCore::KnowledgeState;
using RuntimeServiceCore::Neighbor;
using RuntimeServiceCore::PlacementKnowledge;

const Creation WORKSPACE_CREATION = CreationOf(
  40,
  {.mode = Encoding::MergeMode{}, .objectType = WorkspaceCore::WORKSPACE_OBJECT_TYPE, .owningTask = std::nullopt, .binding = std::nullopt});
const Creation MACHINES_CREATION = CreationOf(
  41,
  {.mode = Encoding::MergeMode{}, .objectType = WorkspaceCore::MACHINES_OBJECT_TYPE, .owningTask = std::nullopt, .binding = std::nullopt});

[[nodiscard]] Encoding::DevicesKnown TwoHomes()
{
  const auto home = [](const Hash256& _device)
  {
    Encoding::KnownDevice known;
    known.device = _device;
    known.isInteractive = true;
    known.isThisDevice = _device == EDGE;
    known.chainEnd = {.number = 1, .hash = NameOf(30, 1)};
    return known;
  };
  return {.devices = {home(EDGE), home(CENTRAL)}, .isContested = false, .rootKeys = {}};
}

/// A merge object as another device writes it.
struct Written
{
  World& world;
  WorkspaceCore::MergeDocument document;

  Written(World& _world, const Creation& _creation)
    : world(_world),
      document(_creation.name)
  {
    world.AddObject(_creation);
  }
  Hash256 Write(const WorkspaceCore::Edit& _edit)
  {
    const auto written = document.Write(_edit);
    Assert::IsTrue(written.has_value());
    const Hash256 change = world.WriteObject(document.Object(), written->content);
    Assert::IsTrue(document.Take({.change = change, .follows = written->follows, .content = written->content}) ==
                   WorkspaceCore::TakeResult::Taken);
    return change;
  }
};

/// The world of these tests with a workspace that names a description of its two machines.
struct Described
{
  World world;
  Written workspace{world, WORKSPACE_CREATION};
  Written machines{world, MACHINES_CREATION};
  Hash256 description{}; // the change that says how CENTRAL is

  Described()
  {
    world.devices = TwoHomes();
    WorkspaceCore::Edit names;
    Assert::IsTrue(WorkspaceCore::SetMachinesObject(names, MACHINES_CREATION.name));
    workspace.Write(names);
    WorkspaceCore::Edit says;
    Assert::IsTrue(WorkspaceCore::SetCost(says, CENTRAL, 7) && WorkspaceCore::SetEnergy(says, EDGE, Encoding::EnergyState::Battery) &&
                   WorkspaceCore::SetLatency(says, EDGE, CENTRAL, 40'000));
    description = machines.Write(says);
  }
  void Choose(const std::optional<Hash256>& _machine)
  {
    WorkspaceCore::Edit edit;
    if (_machine)
    {
      Assert::IsTrue(WorkspaceCore::ChooseMachine(edit, TALLY, *_machine));
    }
    else
    {
      WorkspaceCore::LeaveToTheRanking(edit, TALLY);
    }
    workspace.Write(edit);
  }
};

/// The workspace of a device without a screen, answered by the world at once.
struct Reader
{
  World& world;
  RuntimeServiceCore::WorkspaceHost host;
  PlacementKnowledge knowledge; // as it was told last
  std::uint64_t now = ONE_SECOND;
  std::size_t commitCount = 0;

  explicit Reader(World& _world)
    : world(_world)
  {
    host.Start(At());
    Run();
  }
  [[nodiscard]] RuntimeServiceCore::Moment At() const
  {
    return {.monotonicNanoseconds = now, .wallNanoseconds = 0};
  }
  void Run()
  {
    for (std::vector<RuntimeServiceCore::Output> outputs = host.TakeOutputs(); !outputs.empty(); outputs = host.TakeOutputs())
    {
      for (const RuntimeServiceCore::Output& output : outputs)
      {
        const auto* call = std::get_if<RuntimeServiceCore::OutgoingCall>(&output);
        Assert::IsTrue(call != nullptr && call->to != Neighbor::Screen, L"nothing is shown where there is no screen");
        const auto request =
          call->to == Neighbor::Broker ? Encoding::ReadRuntimeToBroker(call->record) : std::unexpected(Encoding::EncodingFault::Truncated);
        commitCount += request && std::holds_alternative<Encoding::CommitVersion>(*request) ? 1 : 0;
        if (const auto answer = world.Serve(call->to, call->record))
        {
          host.OnAnswer(call->tag, *answer, At());
        }
      }
    }
    if (auto taken = host.TakePlacementKnowledge())
    {
      knowledge = *std::move(taken);
    }
  }
  void Pass(std::uint64_t _nanoseconds)
  {
    now += _nanoseconds;
    host.OnTime(At());
    Run();
  }
  void Changed(const Hash256& _object)
  {
    const auto told = Encoding::WriteStoreToRuntime(Encoding::ObjectChanged{.object = _object, .changeCount = 1});
    Assert::IsTrue(told.has_value());
    host.OnNotice(Neighbor::Store, *told, At());
    Run();
  }
};

[[nodiscard]] const Encoding::PlacementCandidate& Of(const Encoding::RankHosts& _ranking, const Hash256& _device)
{
  const auto found =
    std::ranges::find(_ranking.hosts, _device, [](const Encoding::PlacementCandidate& _candidate) { return _candidate.host.device; });
  Assert::IsTrue(found != _ranking.hosts.end());
  return *found;
}

/// The caller's program of the installation, whose one call to the tally has two hosts.
[[nodiscard]] const Encoding::RankHosts& RankingOfTheTally(World& _world, Rig& _rig)
{
  _world.tallyApp = TallyApp;
  _world.callerApp = [](std::uint32_t /*exportIndex*/, std::uint32_t /*operation*/, std::span<const std::uint8_t> /*values*/,
                        const std::vector<AppReply>& _replies) -> AppStep
  {
    if (_replies.empty())
    {
      return AppCall{.handle = CALLER_TALLY_HANDLE, .operation = RECORD, .values = Bytes64(5), .isSplittable = true};
    }
    return AppReturn{.outcome = PCode::Outcome::Done, .values = {0, 0, 0, 0}};
  };
  _rig.Run(60 * ONE_SECOND);
  const auto found = std::ranges::find(_world.askedRankings, TALLY, &Encoding::RankHosts::object);
  Assert::IsTrue(found != _world.askedRankings.end(), L"the hosts of the tally were ranked");
  return *found;
}

} // namespace

TEST_CLASS(PlacementTests)
{
public:
  // ── What is read of the workspace ──

  TEST_METHOD(WithoutAScreenTheDescriptionAndTheChoicesAreReadAndFollowed)
  {
    Described described;
    described.Choose(CENTRAL);
    Reader reader(described.world);
    const PlacementKnowledge& known = reader.knowledge;
    Assert::IsTrue(known.choices == KnowledgeState::Read && known.machines == KnowledgeState::Read);
    Assert::IsTrue(known.measured.at(CENTRAL).costMicrocentsPerHour == 7u && known.measured.at(CENTRAL).latencyMicroseconds == 40'000u);
    Assert::IsTrue(known.energyHere == Encoding::EnergyState::Battery);
    Assert::IsTrue(known.chosen.size() == 1 && known.chosen.at(TALLY) == CENTRAL);

    described.Choose(std::nullopt);
    WorkspaceCore::Edit weights;
    Assert::IsTrue(
      WorkspaceCore::SetRankingWeights(weights, Encoding::EnergyState::Battery, {.data = 1, .latency = 2, .cost = 3, .energy = 4}));
    described.workspace.Write(weights);
    reader.Changed(WORKSPACE_CREATION.name);
    Assert::IsTrue(known.chosen.empty(), L"the choice was taken back");
    Assert::IsTrue(known.weights == Encoding::RankingWeights{.data = 1, .latency = 2, .cost = 3, .energy = 4});
  }

  TEST_METHOD(ADescriptionThatIsNotWholeIsNotUsedAndTheChoiceStands)
  {
    Described described;
    described.Choose(CENTRAL);
    // Its content is not on this device.
    World apart = described.world;
    const auto manifest = Encoding::ReadManifest(apart.objects[MACHINES_CREATION.name].versions.front().manifest);
    Assert::IsTrue(manifest.has_value());
    apart.chunks.erase(manifest->chunks.front().address);
    Reader missing(apart);
    Assert::IsTrue(missing.knowledge.machines == KnowledgeState::NotWhole && missing.knowledge.measured.empty());
    Assert::IsTrue(missing.knowledge.choices == KnowledgeState::Read && missing.knowledge.chosen.at(TALLY) == CENTRAL);

    // One of its versions is written in a way this build can't read, though another before it can be.
    World newer = described.world;
    newer.WriteObject(MACHINES_CREATION.name, std::vector<std::uint8_t>{1, 2, 3}, 2);
    Reader unreadable(newer);
    Assert::IsTrue(unreadable.knowledge.machines == KnowledgeState::NotWhole && unreadable.knowledge.measured.empty());
  }

  TEST_METHOD(WhatIsNotThereIsSaidToBeNone)
  {
    World world;
    Reader nobody(world);
    Assert::IsTrue(nobody.knowledge.choices == KnowledgeState::NotReadYet, L"it does not know its devices yet");
    world.devices = TwoHomes();
    nobody.Pass(6 * ONE_SECOND);
    Assert::IsTrue(nobody.knowledge.choices == KnowledgeState::None && nobody.knowledge.machines == KnowledgeState::None);
    // A workspace that comes later is found, and one without a description is none that can't be read.
    Written workspace(world, WORKSPACE_CREATION);
    WorkspaceCore::Edit choice;
    Assert::IsTrue(WorkspaceCore::ChooseMachine(choice, TALLY, EDGE));
    workspace.Write(choice);
    nobody.Changed(WORKSPACE_CREATION.name);
    Assert::IsTrue(nobody.knowledge.choices == KnowledgeState::Read && nobody.knowledge.machines == KnowledgeState::None);
    Assert::IsTrue(nobody.knowledge.chosen.at(TALLY) == EDGE);
  }

  /// Without a stand-in the broker asks security keys, and it is asked which root keys it can ask (ADR-146).
  TEST_METHOD(TheBrokerIsAskedForItsRootKeysOnceForTheRootKeysThatCount)
  {
    Described described;
    World here = described.world;
    Encoding::DevicesKnown known = TwoHomes();
    known.rootKeys = {Hash256{71}, Hash256{72}};
    here.devices = known;
    Reader reader(here);
    reader.Pass(ONE_SECOND);
    reader.Changed(TALLY); // whatever is gathered anew asks nothing again
    Assert::AreEqual(std::size_t{1}, here.rootKeyAsks.size());
    Assert::IsTrue(std::holds_alternative<Encoding::AskRootKeysHere>(here.rootKeyAsks.front()));

    // Where no root key counts, none could be asked.
    World bare = described.world;
    bare.devices = TwoHomes();
    Reader other(bare);
    other.Pass(ONE_SECOND);
    Assert::IsTrue(bare.rootKeyAsks.empty());
  }

  TEST_METHOD(ANodeReadsNoWorkspaceAndADescriptionThatANodeMadeCountsForNothing)
  {
    Described described;
    World here = described.world;
    Encoding::DevicesKnown known = TwoHomes();
    known.devices[0].role = Encoding::DeviceRole::Node;
    here.devices = known;
    Reader node(here);
    Assert::IsTrue(node.knowledge == PlacementKnowledge{});

    World there = described.world; // where CENTRAL, which made both, is a node
    known = TwoHomes();
    known.devices[1].role = Encoding::DeviceRole::Node;
    there.devices = known;
    Reader home(there);
    Assert::IsTrue(home.knowledge.choices == KnowledgeState::None && home.knowledge.measured.empty());
  }

  TEST_METHOD(ALatencyIsWrittenWhereItIsFarFromWhatStandsThereAndNotOften)
  {
    Described described;
    Reader reader(described.world);
    const auto measure = [&reader](std::uint64_t _microseconds)
    {
      reader.host.OnMeasuredLatencies({{CENTRAL, _microseconds}}, reader.At());
      reader.Run();
      return reader.commitCount;
    };
    Assert::AreEqual(std::size_t{0}, measure(50'000), L"40 ms stand there");
    Assert::AreEqual(std::size_t{1}, measure(90'000));
    Assert::IsTrue(reader.knowledge.measured.at(CENTRAL).latencyMicroseconds == 90'000u, L"and it is read again");
    Assert::AreEqual(std::size_t{1}, measure(10'000), L"one was just written");
    reader.now += 3601 * ONE_SECOND;
    Assert::AreEqual(std::size_t{2}, measure(10'000));
  }

  // ── What placement is told ──

  TEST_METHOD(PlacementIsToldWhatTheDescriptionAndTheChoiceSay)
  {
    World world;
    world.StartCaller();
    Rig rig(world);
    PlacementKnowledge known;
    known.choices = KnowledgeState::Read;
    known.machines = KnowledgeState::Read;
    known.measured[CENTRAL].costMicrocentsPerHour = 7;
    known.chosen[TALLY] = CENTRAL;
    known.weights = Encoding::RankingWeights{.data = 1, .latency = 2, .cost = 3, .energy = 4};
    known.energyHere = Encoding::EnergyState::Mains;
    rig.Core().SetPlacementKnowledge(known);
    const Encoding::RankHosts ranking = RankingOfTheTally(world, rig);
    Assert::IsTrue(ranking.chosen == CENTRAL && ranking.weights == known.weights && ranking.energyHere == known.energyHere);
    Assert::IsTrue(Of(ranking, CENTRAL).measured.costMicrocentsPerHour == 7u && !Of(ranking, EDGE).measured.costMicrocentsPerHour);
    const RuntimeServiceCore::PlacementExplained* why = rig.Core().PlacementOf(TALLY);
    Assert::IsTrue(why != nullptr && why->choices == KnowledgeState::Read && why->machines == KnowledgeState::Read && why->areNeedsKnown);
  }

  TEST_METHOD(WhatWasNotReadYetIsWaitedForByNobodyAndSaid)
  {
    World world;
    world.StartCaller();
    Rig rig(world);
    const Encoding::RankHosts ranking = RankingOfTheTally(world, rig);
    Assert::IsTrue(!ranking.chosen && !ranking.weights && !ranking.energyHere);
    const RuntimeServiceCore::PlacementExplained* why = rig.Core().PlacementOf(TALLY);
    Assert::IsTrue(why != nullptr && why->choices == KnowledgeState::NotReadYet && why->machines == KnowledgeState::NotReadYet);
    Assert::IsTrue(!why->ranked.hosts.empty(), L"and why the work went where it did");
  }

  TEST_METHOD(AMachineHoldsTheDataOnceItsStoreSaidSo)
  {
    for (const bool isLinkUp : {true, false})
    {
      World world;
      world.isLinkUp = isLinkUp;
      world.StartCaller();
      // A write that the other machine has only where there is a way to it.
      world.WriteObject(TALLY, Bytes64(1));
      Rig rig(world);
      const Encoding::RankHosts ranking = RankingOfTheTally(world, rig);
      Assert::IsTrue(Of(ranking, EDGE).holdsData == Fact::Yes);
      Assert::IsTrue(Of(ranking, CENTRAL).holdsData == (isLinkUp ? Fact::Yes : Fact::No));
    }
  }

  TEST_METHOD(APlanGoesByWhatTheStoreAnswersAndByNothingWhereItDoesNot)
  {
    RuntimeServiceCore::EpochKeys keys;
    RuntimeServiceCore::KnownManifests manifests;
    const Encoding::HostsFound found{.hosts = {{.device = EDGE, .nodePlace = std::nullopt, .isThisDevice = true, .isReachable = true},
                                               {.device = CENTRAL, .nodePlace = std::nullopt}},
                                     .limit = {}};
    const auto planAfter = [&](const Encoding::RuntimeToStoreAnswer* _answer)
    {
      RuntimeServiceCore::PlacementPlan plan(TALLY, found, std::nullopt, keys, manifests);
      const auto ask = plan.Next(0);
      Assert::IsTrue(ask && std::get<Encoding::RuntimeToStore>(*ask) ==
                              Encoding::RuntimeToStore{Encoding::ReadSyncState{.object = TALLY, .devices = {CENTRAL}}});
      Assert::IsFalse(plan.Next(0).has_value(), L"one question at a time");
      plan.Take(_answer != nullptr ? Encoding::WriteRuntimeToStoreAnswer(*_answer).value_or(std::vector<std::uint8_t>{})
                                   : std::vector<std::uint8_t>{},
                0);
      while (plan.Next(0))
      {
        plan.Take({}, 0);
      }
      return plan.Ranking({});
    };
    const auto silent = planAfter(nullptr);
    Assert::IsTrue(Of(silent, EDGE).holdsData == Fact::Yes && Of(silent, CENTRAL).holdsData == Fact::Unknown,
                   L"the order there was before");
    const Encoding::RuntimeToStoreAnswer notHere{
      .outcome = PCode::Outcome::Rejected, .detail = static_cast<std::uint32_t>(Encoding::ServiceDetail::NotHere), .results = std::nullopt};
    const auto absent = planAfter(&notHere);
    Assert::IsTrue(Of(absent, EDGE).holdsData == Fact::No && Of(absent, CENTRAL).holdsData == Fact::Unknown);
  }

  TEST_METHOD(AMeasuredLatencyStandsInForOneThatIsMissingOrFarFromIt)
  {
    RuntimeServiceCore::EpochKeys keys;
    RuntimeServiceCore::KnownManifests manifests;
    const auto latencyFor = [&](std::optional<std::uint64_t> _written, std::optional<std::uint64_t> _measured)
    {
      const RuntimeServiceCore::PlacementPlan plan(
        TALLY, {.hosts = {{.device = CENTRAL, .nodePlace = std::nullopt, .latencyMicroseconds = _measured}}, .limit = {}}, std::nullopt,
        keys, manifests);
      PlacementKnowledge known;
      known.measured[CENTRAL].latencyMicroseconds = _written;
      return plan.Ranking(known).hosts.front().measured.latencyMicroseconds;
    };
    Assert::IsTrue(latencyFor(std::nullopt, 30'000) == 30'000u);
    Assert::IsTrue(latencyFor(20'000, 30'000) == 20'000u, L"so that two machines don't change places all the time");
    Assert::IsTrue(latencyFor(20'000, 50'000) == 50'000u);
    Assert::IsTrue(latencyFor(20'000, std::nullopt) == 20'000u);
  }

  // ── What a component needs ──

  /// The limit comes from the broker with the hosts, and nobody else is asked for it (ADR-093).
  TEST_METHOD(PlacementIsToldToWhichRegionsATaskIsLimited)
  {
    const Encoding::RegionName region{'e', 'u'};
    RuntimeServiceCore::EpochKeys keys;
    RuntimeServiceCore::KnownManifests manifests;
    const std::vector<Encoding::HostCandidate> hosts{{.device = CENTRAL, .nodePlace = std::nullopt}};
    const Encoding::RankHosts free =
      RuntimeServiceCore::PlacementPlan(TALLY, {.hosts = hosts, .limit = {}}, std::nullopt, keys, manifests).Ranking({});
    Assert::IsTrue(free.needs.isRegionLimited == Fact::No && free.needs.regions.empty());
    Assert::IsTrue(free.hosts.front().isYours == Fact::Yes, L"the broker names your devices only");
    const Encoding::RankHosts limited =
      RuntimeServiceCore::PlacementPlan(TALLY, {.hosts = hosts, .limit = {.isLimited = true, .regions = {region}}}, std::nullopt, keys,
                                        manifests)
        .Ranking({});
    Assert::IsTrue(limited.needs.isRegionLimited == Fact::Yes && limited.needs.regions == std::vector<Encoding::RegionName>{region});
  }

  TEST_METHOD(PlacementIsToldWhatTheComponentsOfAnInstanceNeedTogether)
  {
    constexpr std::uint64_t LARGE = std::uint64_t{1} << 30U;
    AppToPublish app = MakeApp(EveryComponent());
    const auto buildOf = [&app](std::uint8_t _component) -> Encoding::ComponentBuild&
    {
      const auto found = std::ranges::find(app.manifest.components, ComponentName(_component),
                                           [](const Encoding::AppComponent& _one) { return _one.builds.front().component; });
      Assert::IsTrue(found != app.manifest.components.end());
      return found->builds.front();
    };
    Assert::IsTrue(RuntimeServiceCore::NeedsOf(app.manifest, ComponentName(FRONT_COMPONENT)) ==
                     RuntimeServiceCore::ComponentNeeds{.hardware = {}, .memoryBytes = 4096 + 8192},
                   L"it and its helper");
    buildOf(HELPER_COMPONENT).hardware = {Encoding::HardwareKind::Gpu};
    buildOf(HELPER_COMPONENT).memoryBytes = LARGE;
    Assert::IsTrue(RuntimeServiceCore::NeedsOf(app.manifest, ComponentName(FRONT_COMPONENT)) ==
                   RuntimeServiceCore::ComponentNeeds{.hardware = {Encoding::HardwareKind::Gpu}, .memoryBytes = LARGE + 4096});
    Assert::IsTrue(RuntimeServiceCore::NeedsOf(app.manifest, ComponentName(TALLY_COMPONENT))
                     .value_or(RuntimeServiceCore::ComponentNeeds{.hardware = {Encoding::HardwareKind::Gpu}, .memoryBytes = 0})
                     .hardware.empty(),
                   L"across no splittable link");
    Assert::IsFalse(RuntimeServiceCore::NeedsOf(app.manifest, ComponentName(WRONG_COMPONENT)).has_value());
  }

  TEST_METHOD(TheHardwareInTheManifestIsAskedOfTheMachines)
  {
    World world;
    AppToPublish app = MakeApp(EveryComponent(), 2);
    for (Encoding::AppComponent& component : app.manifest.components)
    {
      if (component.builds.front().component == ComponentName(TALLY_COMPONENT))
      {
        component.builds.front().hardware = {Encoding::HardwareKind::Gpu};
      }
    }
    world.Publish(app);
    world.StartCaller();
    Rig rig(world);
    const Encoding::RankHosts ranking = RankingOfTheTally(world, rig);
    Assert::IsTrue(ranking.needs.hardware == std::vector{Encoding::HardwareKind::Gpu});
    Assert::IsTrue(ranking.needs.memoryBytes == 0, L"every machine has that little");
  }

  TEST_METHOD(ThePlacementsOfTheOldestObjectsMakeRoom)
  {
    RuntimeServiceCore::PlacementsExplained placements;
    const auto name = [](std::size_t _number)
    { return NameOf(static_cast<std::uint8_t>(100 + (_number >> 8U)), static_cast<std::uint8_t>(_number)); };
    for (std::size_t number = 0; number <= RuntimeServiceCore::PlacementsExplained::OBJECTS_MAX; ++number)
    {
      placements.Keep(name(number), {});
    }
    Assert::IsTrue(placements.Find(name(0)) == nullptr && placements.Find(name(1)) != nullptr);
  }
};

} // namespace Neuron::RuntimeServiceCoreTests
