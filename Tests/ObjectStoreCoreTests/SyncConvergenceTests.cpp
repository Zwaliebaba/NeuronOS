// Tests/ObjectStoreCoreTests/SyncConvergenceTests.cpp
//
// Sync between the object stores of one owner's devices, on simulated machines (ADR-062, ADR-063). What must hold is
// what sync is for: devices that were given the same changes end up holding the same, whatever the network lost,
// repeated, delayed or cut and whichever machine went down when, and no store ever holds a change without what it
// leads to.
#include "pch.h"
#include "Sync/SyncMessage.h"
#include "Tests/ObjectStoreCoreTests/SyncWorld.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ObjectStoreCoreTests
{
namespace
{

/// Written anew whenever a store has grown by a tenth, whatever it holds, and a little in each turn: so every store is
/// written anew many times while it syncs, and goes down over it wherever a test has machines go down (ADR-114).
constexpr ObjectStoreCore::RewriteRule OFTEN{.storeBytesMin = 1, .deadPercentMin = 0, .growthPercent = 10, .turnBytesMax = 4000};

void RequireSame(SyncWorld& _world, std::uint64_t _nanosecondsMax, std::uint64_t _seed)
{
  const bool isSame = _world.RunUntilSame(_nanosecondsMax);
  Assert::IsTrue(isSame, (std::format(L"seed {}: the stores did not end up the same: ", _seed) + _world.Difference()).c_str());
  for (std::size_t node = 0; node != _world.NodeCount(); ++node)
  {
    _world.RequireWhole(node);
    Assert::IsFalse(_world.NodeAt(node).isBroken, L"a store asked or answered what does not read");
    Assert::IsFalse(_world.NodeAt(node).hasStatedTooMuch, L"a store told another that it holds what was not durable yet");
    Assert::IsFalse(_world.NodeAt(node).storeExitStatus.has_value(), L"a store ended");
  }
}

} // namespace

TEST_CLASS(SyncConvergenceTests)
{
public:
  TEST_METHOD(AChangeReachesEveryDevice)
  {
    SyncWorld world(1, 3);
    world.StartAll();
    const Hash256 object = world.MustCreate(0);
    Assert::IsTrue(world.Write(0, object));
    RequireSame(world, 30 * SECOND, 1);
    const auto index = world.Index(2);
    Assert::IsTrue(index->FindObject(object) != nullptr && index->FindObject(object)->writes.size() == 1);
  }

  TEST_METHOD(DevicesThatWriteTheSameObjectEndWithTheSameHeads)
  {
    SyncWorld world(2, 3);
    world.StartAll();
    const Hash256 object = world.MustCreate(0);
    RequireSame(world, 30 * SECOND, 2);
    // Each writes without having heard of the others' versions.
    world.Cut(0, 1);
    world.Cut(0, 2);
    world.Cut(1, 2);
    for (std::size_t node = 0; node != 3; ++node)
    {
      Assert::IsTrue(world.Write(node, object));
    }
    world.Cut(0, 1, false);
    world.Cut(0, 2, false);
    world.Cut(1, 2, false);
    RequireSame(world, 5 * MINUTE, 2);
    Assert::AreEqual(std::size_t{3}, world.Index(1)->FindObject(object)->heads.size());
    // One that has heard of all three follows them all.
    Assert::IsTrue(world.Write(1, object));
    RequireSame(world, 60 * SECOND, 2);
    Assert::AreEqual(std::size_t{1}, world.Index(0)->FindObject(object)->heads.size());
  }

  TEST_METHOD(AChangePassesThroughADeviceInBetween)
  {
    // The first and the last never reach each other.
    SyncWorld world(3, 3);
    world.Cut(0, 2);
    world.StartAll();
    const Hash256 object = world.MustCreate(0);
    Assert::IsTrue(world.Write(0, object));
    Assert::IsTrue(world.Write(2, world.MustCreate(2)));
    RequireSame(world, 5 * MINUTE, 3);
  }

  TEST_METHOD(DevicesThatAreAwayLeaveAStoreAtRest)
  {
    // More devices are away than rounds run at once. The store that is left tries them, each less often, and between
    // the tries it waits: it is not woken for a round that it can't begin.
    SyncWorld world(5, 8);
    world.StartAll();
    for (std::size_t node = 1; node < 8; ++node)
    {
      world.SwitchOff(node);
    }
    const std::uint64_t stepCount = world.StepsIn(120 * SECOND);
    Logger::WriteMessage(std::format("{} steps in 120 s beside seven devices that are away\n", stepCount).c_str());
    Assert::IsTrue(stepCount < 20'000, L"a store beside devices that are away does not rest");
  }

  TEST_METHOD(DevicesThatNeverAnswerDoNotKeepAStoreFromTheOneThatDoes)
  {
    // One device writes. The others are away or never answer, so each round with them lasts until its questions run out.
    // Whichever name the one that is there has among them, the store hears what it wrote.
    constexpr std::size_t DEVICE_COUNT = 10;
    std::string late;
    std::vector<Hash256> names;
    for (std::size_t writer = 1; writer < DEVICE_COUNT; ++writer)
    {
      SyncWorld world(5, DEVICE_COUNT, {.patienceNanoseconds = 29 * SECOND, .silentPerMillion = 0, .isAwayWaitedFor = true});
      world.StartAll();
      names.clear();
      for (std::size_t node = 1; node < DEVICE_COUNT; ++node)
      {
        names.push_back(world.NodeAt(node).device);
        if (node != writer)
        {
          world.SwitchOff(node);
        }
      }
      std::ranges::sort(names);
      world.RunFor(3 * MINUTE);
      const Hash256 object = world.MustCreate(writer);
      Assert::IsTrue(world.Write(writer, object));
      const auto place = std::ranges::find(names, world.NodeAt(writer).device) - names.begin();
      const bool isHeard = world.RunUntilHolds(0, object, 1, 20 * MINUTE);
      late += std::format("place {}: {}\n", place, isHeard ? "heard" : "NOT heard in 20 minutes");
    }
    Logger::WriteMessage(late.c_str());
    Assert::IsTrue(late.find("NOT") == std::string::npos, L"devices that never answer keep a store from one that does");
  }

  TEST_METHOD(ADeviceThatWasOffCatchesUp)
  {
    SyncWorld world(4, 3);
    world.StartAll();
    world.SwitchOff(2);
    const Hash256 object = world.MustCreate(0);
    for (std::size_t count = 0; count != 5; ++count)
    {
      const std::size_t writer = count % 2;
      Assert::IsTrue(world.RunUntilHolds(writer, object, count, 60 * SECOND), L"a version did not reach the other device");
      Assert::IsTrue(world.Write(writer, object));
    }
    world.RunFor(20 * SECOND);
    world.SwitchOn(2);
    RequireSame(world, 5 * MINUTE, 4);
    Assert::AreEqual(std::size_t{5}, world.Index(2)->FindObject(object)->writes.size());
  }

  TEST_METHOD(KeyEventsAndCredentialsReachEveryDevice)
  {
    SyncWorld world(5, 3);
    world.StartAll();
    const Hash256 inception = KeyEventName(world.InceptionEvent());
    // Each event has seen the one before it, and they are found in whatever order the list has them.
    Hash256 last = inception;
    std::vector<Encoding::CommitEntry> entries;
    for (std::uint64_t time = 1; time <= 5; ++time)
    {
      const Bytes event = KeyEventAfter({last}, time);
      last = KeyEventName(event);
      entries.emplace_back(Encoding::CommitKeyEvent{event});
      entries.emplace_back(Encoding::CommitSignatures{SignaturesOver(last)});
    }
    SyncWorld::Require(1, world.Ask(1, Encoding::BrokerToStore{Encoding::CommitEntries{std::move(entries)}}));
    std::vector<Encoding::Credential> certificates{SomeCertificate(0x41), SomeCertificate(0x42)};
    std::ranges::sort(certificates, {}, [](const Encoding::Credential& _one) { return Encoding::NameOf(_one); });
    SyncWorld::Require(2, world.Ask(2, Encoding::BrokerToStore{Encoding::CommitEntries{
                                         {Encoding::CommitCredentials{Written(Encoding::WriteCredentials({.items = certificates}))}}}}));
    RequireSame(world, 5 * MINUTE, 5);
    Assert::IsTrue(world.Index(0)->HoldsRecord(last));
    Assert::IsTrue(world.Index(0)->HoldsRecord(Encoding::NameOf(certificates[0])));
    Assert::IsTrue(world.Index(0)->FindSignatures(Encoding::NameOf(certificates[1])) != nullptr);
  }

  TEST_METHOD(AChainThatForksIsHeldWithBothBranchesEverywhere)
  {
    // A device that was set back to an old state signs a second item with a number it had used. Its own store has one
    // branch, and another device was handed the other.
    SyncWorld world(7, 3);
    world.Cut(0, 1);
    world.Cut(0, 2);
    world.Cut(1, 2);
    world.StartAll();
    const Hash256 shared = world.MustCreate(0);
    const Encoding::ItemLink fork = world.AuthorOf(0).Last();
    const Hash256 here = world.MustCreate(0);
    Author other(world.NodeAt(0).device);
    const MadeChange first = other.Create(Encoding::MergeMode{});
    Assert::IsTrue(first.name == shared && other.Last() == fork);
    const MadeChange there = other.Create(Encoding::SingleWriter{world.NodeAt(0).device});
    SyncWorld::Require(1, world.Ask(1, Encoding::BrokerToStore{Encoding::CommitEntries{
                                         {first.entry, there.entry, Encoding::CommitSignatures{SignaturesOver(there.link)}}}}));
    world.Cut(0, 1, false);
    world.Cut(0, 2, false);
    world.Cut(1, 2, false);
    RequireSame(world, 5 * MINUTE, 7);
    {
      const auto index = world.Index(2);
      const ObjectStoreCore::HeldChain* chain = index->FindChain(world.NodeAt(0).device);
      Assert::IsTrue(chain != nullptr && chain->entries.at(2).size() == 2, L"a branch is missing");
      Assert::IsTrue(index->FindObject(here) != nullptr && index->FindObject(there.name) != nullptr);
    }
    // The device goes on along its own branch, and that reaches the others too.
    Assert::IsTrue(world.Write(0, here));
    RequireSame(world, 5 * MINUTE, 7);
    Assert::AreEqual(std::size_t{1}, world.Index(1)->FindObject(here)->writes.size());
    // What the device that follows the other branch holds of this one is counted, since it states the branch's end.
    world.RunFor(2 * MINUTE);
    Assert::IsTrue(world.MissingAt(0, here, 1) == std::uint64_t{0});
    Assert::IsTrue(world.MissingAt(0, here, 2) == std::uint64_t{0});
  }

  TEST_METHOD(AChangeOnABranchTheOtherDeviceDoesNotFollowIsNotCountedAsHeld)
  {
    SyncWorld world(8, 3);
    world.Cut(0, 1);
    world.Cut(0, 2);
    world.Cut(1, 2);
    world.StartAll();
    const Hash256 shared = world.MustCreate(0);
    const Hash256 here = world.MustCreate(0);
    Author other(world.NodeAt(0).device);
    const MadeChange first = other.Create(Encoding::MergeMode{});
    Assert::IsTrue(first.name == shared);
    const MadeChange there = other.Create(Encoding::SingleWriter{world.NodeAt(0).device});
    SyncWorld::Require(1, world.Ask(1, Encoding::BrokerToStore{Encoding::CommitEntries{
                                         {first.entry, there.entry, Encoding::CommitSignatures{SignaturesOver(there.link)}}}}));
    // The third device takes the chain while it is one line, and says that it holds both its items.
    world.Cut(0, 2, false);
    Assert::IsTrue(world.RunUntilHolds(2, here, 0, 60 * SECOND));
    world.RunFor(10 * SECOND);
    Assert::IsTrue(world.MissingAt(0, here, 2) == std::uint64_t{0});
    world.Cut(0, 2);
    // Then the first learns of the other second item, which the third has never seen.
    world.Cut(0, 1, false);
    Assert::IsTrue(world.RunUntilHolds(0, there.name, 0, 60 * SECOND));
    Assert::IsTrue(world.MissingAt(0, there.name, 2) == std::uint64_t{1}, L"an item was counted as held because of its number alone");
    Assert::IsTrue(world.MissingAt(0, here, 2) == std::uint64_t{0});
  }

  TEST_METHOD(ALongChainIsTakenInStretchesAndAGapDeepInItIsFilled)
  {
    // More items than one answer names, and one of them, far from the end, that the second device is first told is
    // nothing a store keeps.
    SyncWorld world(6, 2);
    world.Cut(0, 1);
    world.StartAll();
    Author& author = world.AuthorOf(0);
    std::vector<Hash256> objects;
    for (std::size_t commitCount = 0; commitCount != 100; ++commitCount)
    {
      Encoding::CommitEntries commit;
      Hash256 link{};
      for (std::size_t count = 0; count != 50; ++count)
      {
        MadeChange creation = author.Create(Encoding::MergeMode{});
        objects.push_back(creation.name);
        link = creation.link;
        commit.entries.emplace_back(std::move(creation.entry));
      }
      commit.entries.emplace_back(Encoding::CommitSignatures{SignaturesOver(link)});
      SyncWorld::Require(0, world.Ask(0, Encoding::BrokerToStore{std::move(commit)}));
    }
    const Hash256 lacked = objects[2899];
    world.NodeAt(1).rewriteAnswer = [lacked](const Bytes&, Bytes _answer)
    {
      auto answer = Sync::ReadSyncAnswer(_answer);
      if (!answer || !std::holds_alternative<Sync::ChainsCompared>(*answer))
      {
        return _answer;
      }
      for (Sync::Stretch& stretch : std::get<Sync::ChainsCompared>(*answer).stretches)
      {
        for (Sync::StretchItem& item : stretch.items)
        {
          item.isGiven = item.name != lacked && item.isGiven;
        }
      }
      return Sync::WriteSyncAnswer(*answer).value_or(_answer);
    };
    world.Cut(0, 1, false);
    world.RunFor(3 * MINUTE);
    {
      const auto index = world.Index(1);
      const ObjectStoreCore::HeldChain* chain = index->FindChain(world.NodeAt(0).device);
      Assert::IsTrue(chain != nullptr && chain->line.size() == 5000, L"the chain was not taken to its end");
      Assert::IsTrue(index->FindChange(lacked) == nullptr);
      Assert::AreEqual(std::size_t{4999}, index->Objects().size());
    }
    // The places the two state lie further apart, that deep, than one answer reaches. The round walks there.
    world.NodeAt(1).rewriteAnswer = nullptr;
    world.RunFor(3 * MINUTE);
    RequireSame(world, 0, 6);
  }

  TEST_METHOD(StoresConvergeThroughLossRepeatsCutsAndCrashes)
  {
    ConvergeThroughLossRepeatsCutsAndCrashes(100, 112, {}, false);
  }

  TEST_METHOD(StoresThatAreWrittenAnewConvergeThroughLossRepeatsCutsAndCrashes)
  {
    ConvergeThroughLossRepeatsCutsAndCrashes(100, 104, OFTEN, true);
  }

  static void ConvergeThroughLossRepeatsCutsAndCrashes(std::uint64_t _firstSeed, std::uint64_t _lastSeed,
                                                       const ObjectStoreCore::RewriteRule& _rule, bool _isWrittenAnew)
  {
    for (std::uint64_t seed = _firstSeed; seed != _lastSeed; ++seed)
    {
      SimulatedPlatform::SeededChoices plan(seed);
      SyncWorld world(seed, 4,
                      {.lossPerMillion = 150'000,
                       .repeatPerMillion = 150'000,
                       .delayFirstNanoseconds = MILLISECOND,
                       .delayLastNanoseconds = 400 * MILLISECOND,
                       .patienceNanoseconds = SECOND,
                       .silentPerMillion = 20'000},
                      ObjectStoreCore::HELD_BYTES_MAX, {}, _rule);
      world.StartAll();
      std::vector<Hash256> objects;
      for (std::size_t step = 0; step != 150; ++step)
      {
        const std::size_t node = static_cast<std::size_t>(plan.Pick(world.NodeCount()));
        switch (plan.Pick(12))
        {
        case 0:
          if (world.IsOn(node) && objects.size() < 4)
          {
            if (const auto object = world.Create(node))
            {
              objects.push_back(*object);
            }
          }
          break;
        case 1:
        case 2:
        case 3:
        case 4:
        case 5:
          if (world.IsOn(node) && !objects.empty())
          {
            // False where the machine has not heard of the object yet, or went down over it.
            static_cast<void>(world.Write(node, objects[static_cast<std::size_t>(plan.Pick(objects.size()))]));
          }
          break;
        case 6:
          // Down in the middle of whatever comes next: a write of its own, a round, an answer to another store.
          world.PlanCrash(node, plan.Between(1, 400));
          break;
        case 9:
          // Down a few steps after a write of another device's has had time to arrive here.
          if (world.IsOn(node) && !objects.empty())
          {
            const std::size_t writer = (node + 1) % world.NodeCount();
            if (world.IsOn(writer) && world.Write(writer, objects[static_cast<std::size_t>(plan.Pick(objects.size()))]))
            {
              world.PlanCrash(node, plan.Between(1, 3000));
            }
          }
          break;
        case 7:
          if (!world.IsOn(node))
          {
            world.SwitchOn(node);
          }
          else if (plan.Happens(200'000))
          {
            world.FailStore(node);
          }
          break;
        case 8:
        {
          const std::size_t other = static_cast<std::size_t>(plan.Pick(world.NodeCount()));
          if (other != node)
          {
            world.Cut(node, other, !world.IsCut(node, other));
          }
          break;
        }
        default:
          world.RunFor(plan.Between(MILLISECOND, 3 * SECOND));
          break;
        }
      }
      // The network heals and every machine is on: from here they must agree.
      world.SetHabits({});
      world.ComeBackOn(true);
      for (std::size_t node = 0; node != world.NodeCount(); ++node)
      {
        for (std::size_t other = 0; other != node; ++other)
        {
          world.Cut(node, other, false);
        }
      }
      RequireSame(world, 20 * MINUTE, seed);
      for (std::size_t node = 0; node != world.NodeCount(); ++node)
      {
        Assert::IsTrue(!_isWrittenAnew || world.Index(node)->Generation() > 2, L"a store was hardly written anew");
      }
      // A copy that would not hold what its store holds is given up, which is safe and frees nothing: it must not happen.
      Assert::IsFalse(std::ranges::any_of(world.Simulation().ConsoleLines(), [](const auto& _line)
                                          { return _line.text.find("would not have held the same") != std::string::npos; }),
                      std::format(L"seed {}: a store could not be written from its index", seed).c_str());
    }
  }

  TEST_METHOD(StoresConvergeWhileTheNetworkStaysBad)
  {
    for (std::uint64_t seed = 200; seed != 204; ++seed)
    {
      SyncWorld world(seed, 3,
                      {.lossPerMillion = 250'000,
                       .repeatPerMillion = 250'000,
                       .delayFirstNanoseconds = MILLISECOND,
                       .delayLastNanoseconds = 3 * SECOND,
                       .patienceNanoseconds = 8 * SECOND,
                       .silentPerMillion = 50'000});
      world.StartAll();
      const Hash256 object = world.MustCreate(0);
      for (int count = 0; count != 12; ++count)
      {
        static_cast<void>(world.Write(static_cast<std::size_t>(count % 3), object));
      }
      RequireSame(world, 60 * MINUTE, seed);
    }
  }

  TEST_METHOD(AStoreLargerThanItsMemorySyncsThroughLossAndCrashes)
  {
    // Each store may hold 64 KiB of an index, and ends with 640 KiB of chunks (ADR-080).
    constexpr std::uint64_t HELD = std::uint64_t{64} << 10u;
    for (std::uint64_t seed = 1; seed <= 2; ++seed)
    {
      SyncWorld world(seed, 2, {.lossPerMillion = 50'000}, HELD);
      world.StartAll();
      world.Cut(0, 1);
      const Hash256 object = world.MustCreate(0);
      std::vector<Bytes> chunks;
      for (std::size_t version = 0; version != 4; ++version)
      {
        for (std::size_t number = 0; number != 4; ++number)
        {
          const Bytes content(std::size_t{40} << 10u, static_cast<std::uint8_t>((version * 4) + number));
          chunks.push_back(ChunkOf(std::span<const std::uint8_t>(content)));
        }
        Assert::IsTrue(world.Write(0, object, chunks));
      }
      world.Cut(0, 1, false);
      world.PlanCrash(seed % 2, 100 + (seed * 50));
      world.ComeBackOn(true);
      Assert::IsTrue(world.RunUntilSame(5 * MINUTE), std::format(L"seed {}: ", seed).append(world.Difference()).c_str());
      world.RequireWhole(1);
      for (const Bytes& chunk : chunks)
      {
        const auto read = world.Ask(1, Encoding::RuntimeToStore{Encoding::ReadItem{
                                         .kind = Encoding::StoredItemKind::Chunk, .name = ChunkName(chunk), .object = object}});
        const auto* item = SyncWorld::ResultsOf<Encoding::ItemRead>(read);
        Assert::IsTrue(item != nullptr && item->bytes == chunk);
      }
    }
  }
};

} // namespace Neuron::ObjectStoreCoreTests
