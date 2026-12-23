// Tests/ObjectStoreCoreTests/SyncNodeTests.cpp
//
// Sync with a node (ADR-118, ADR-119). A node is a machine that hosts objects, and it is sent what is placed on it and
// nothing else. The stand-in broker of SyncWorld.h says what two machines share, as the identity broker does, and
// makes the egress check on the objects named beside every sync message: a test fails if that check ever had to
// refuse one, because a store that keeps the rules offers a node nothing it may not have.
#include "pch.h"
#include "ObjectStoreCore/ChainShape.h"
#include "Sync/SyncMessage.h"
#include "Tests/ObjectStoreCoreTests/SyncWorld.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <set>
#include <string>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ObjectStoreCoreTests
{
namespace
{

using Encoding::ScopeReach;

constexpr std::size_t HOME = 0;

/// Whether two machines hold the same versions of an object, and the same heads.
[[nodiscard]] bool HoldSameOf(const SyncWorld& _world, std::size_t _one, std::size_t _other, const Hash256& _object)
{
  const auto one = _world.Index(_one);
  const auto other = _world.Index(_other);
  const ObjectStoreCore::HeldObject* left = one->FindObject(_object);
  const ObjectStoreCore::HeldObject* right = other->FindObject(_object);
  if (left == nullptr || right == nullptr)
  {
    return false;
  }
  return std::set<Hash256>(left->writes.begin(), left->writes.end()) == std::set<Hash256>(right->writes.begin(), right->writes.end()) &&
         left->heads == right->heads;
}

/// Whether two machines hold the same links of every signing chain.
[[nodiscard]] bool HoldSameLinks(const SyncWorld& _world, std::size_t _one, std::size_t _other)
{
  const auto chainsOf = [&_world](std::size_t _node)
  {
    std::vector<std::string> chains;
    for (const std::string& holding : SyncWorld::Holdings(*_world.Index(_node)))
    {
      if (holding.starts_with("chain "))
      {
        chains.push_back(holding);
      }
    }
    return chains;
  };
  return chainsOf(_one) == chainsOf(_other);
}

[[nodiscard]] bool RunUntil(SyncWorld& _world, const std::function<bool()>& _isSo, std::uint64_t _nanosecondsMax)
{
  const std::uint64_t end = _world.Simulation().NowNanoseconds() + _nanosecondsMax;
  while (!_isSo())
  {
    if (_world.Simulation().NowNanoseconds() >= end)
    {
      return false;
    }
    _world.RunFor(SECOND / 2);
  }
  return true;
}

/// Nothing a store offered had to be stopped by its broker, and every store is up and whole.
void RequireKeptTheRules(SyncWorld& _world)
{
  for (std::size_t node = 0; node != _world.NodeCount(); ++node)
  {
    _world.RequireWhole(node);
    Assert::AreEqual(std::uint64_t{0}, _world.NodeAt(node).egressRefusedCount,
                     std::format(L"the store of machine {} offered what the egress check had to refuse", node).c_str());
    Assert::IsFalse(_world.NodeAt(node).isBroken, L"a store asked or answered what does not read");
    Assert::IsFalse(_world.NodeAt(node).hasStatedTooMuch, L"a store told another that it holds what was not durable yet");
    Assert::IsFalse(_world.NodeAt(node).storeExitStatus.has_value(), L"a store ended");
  }
}

/// A home device and a node, with the link between them cut until the test has set up what it wants.
struct HomeAndNode
{
  explicit HomeAndNode(std::uint64_t _seed)
    : world(_seed, 2)
  {
    world.NodeAt(NODE).isNode = true;
    world.Cut(HOME, NODE);
    world.StartAll();
  }

  void Place(const Hash256& _object, ScopeReach _reach = ScopeReach::Content)
  {
    world.NodeAt(NODE).placed[_object] = _reach;
  }

  void Meet()
  {
    world.Cut(HOME, NODE, false);
  }

  [[nodiscard]] bool NodeHoldsNothingOf(const Hash256& _object) const
  {
    const auto index = world.Index(NODE);
    const auto home = world.Index(HOME);
    const ObjectStoreCore::HeldObject* object = home->FindObject(_object);
    if (object == nullptr || index->FindObject(_object) != nullptr || index->FindChange(_object) != nullptr)
    {
      return false;
    }
    return std::ranges::none_of(object->writes, [&index](const Hash256& _write) { return index->FindChange(_write) != nullptr; });
  }

  static constexpr std::size_t NODE = 1;
  SyncWorld world;
};

} // namespace

TEST_CLASS(SyncNodeTests)
{
public:
  TEST_METHOD(ANodeTakesTheObjectItHostsAndOnlyTheLinksOfTheRest)
  {
    HomeAndNode pair(41);
    SyncWorld& world = pair.world;
    const Hash256 hosted = world.MustCreate(HOME);
    const Hash256 other = world.MustCreate(HOME);
    const Hash256 third = world.MustCreate(HOME);
    for (const Hash256& object : {hosted, other, hosted, third, other, hosted})
    {
      Assert::IsTrue(world.Write(HOME, object));
    }
    pair.Place(hosted);
    pair.Meet();
    Assert::IsTrue(RunUntil(
                     world, [&world, &hosted] { return HoldSameOf(world, HOME, HomeAndNode::NODE, hosted); }, 5 * MINUTE),
                   L"the node did not take the object it hosts");
    world.RunFor(MINUTE);
    Assert::IsTrue(pair.NodeHoldsNothingOf(other) && pair.NodeHoldsNothingOf(third),
                   L"the node holds a change of an object it does not host");
    // The chain is one, whatever its items are of: the node has every link, so that it can check what it is given.
    Assert::IsTrue(HoldSameLinks(world, HOME, HomeAndNode::NODE), L"the node lacks links of the home device's chain");
    // Each shows the object as synced with the other, and the home device knows the node lacks the rest.
    Assert::IsTrue(world.MissingAt(HOME, hosted, HomeAndNode::NODE) == std::uint64_t{0});
    Assert::IsTrue(world.MissingAt(HomeAndNode::NODE, hosted, HOME) == std::uint64_t{0});
    Assert::IsTrue(world.MissingAt(HOME, other, HomeAndNode::NODE) == std::uint64_t{3});
    RequireKeptTheRules(world);
  }

  TEST_METHOD(TwoThatHoldAllTheyShareAreOfferedNothingMore)
  {
    // What the node may not have must not make the two look different for ever: nothing would count as held, and the
    // same stretch would be offered in every round.
    HomeAndNode pair(42);
    SyncWorld& world = pair.world;
    const Hash256 hosted = world.MustCreate(HOME);
    const Hash256 other = world.MustCreate(HOME);
    Assert::IsTrue(world.Write(HOME, other) && world.Write(HOME, hosted) && world.Write(HOME, other));
    pair.Place(hosted);
    pair.Meet();
    Assert::IsTrue(RunUntil(world, [&world, &hosted] { return HoldSameOf(world, HOME, HomeAndNode::NODE, hosted); }, 5 * MINUTE));
    world.RunFor(2 * MINUTE);
    const std::size_t shownAtHome = world.NodeAt(HOME).chainsShown.size();
    const std::size_t shownAtNode = world.NodeAt(HomeAndNode::NODE).chainsShown.size();
    const std::uint64_t scopesRead = world.NodeAt(HOME).scopesReadCount;
    world.RunFor(10 * MINUTE);
    Assert::AreEqual(shownAtHome, world.NodeAt(HOME).chainsShown.size(), L"the home device was offered a stretch it has");
    Assert::AreEqual(shownAtNode, world.NodeAt(HomeAndNode::NODE).chainsShown.size(), L"the node was offered a stretch it has");
    // The rounds did go on, and each asked the broker anew what the two share.
    Assert::IsTrue(world.NodeAt(HOME).scopesReadCount > scopesRead);
    // Each also said that it had read the other's key events to their end, which is what keeps a view of the log fresh.
    Assert::AreEqual(world.NodeAt(HOME).scopesReadCount, world.NodeAt(HOME).logsReadCount);
    RequireKeptTheRules(world);
  }

  TEST_METHOD(WhatANodeWritesComesHome)
  {
    HomeAndNode pair(43);
    SyncWorld& world = pair.world;
    const Hash256 hosted = world.MustCreate(HOME);
    const Hash256 other = world.MustCreate(HOME);
    Assert::IsTrue(world.Write(HOME, hosted) && world.Write(HOME, other));
    pair.Place(hosted);
    pair.Meet();
    Assert::IsTrue(world.RunUntilHolds(HomeAndNode::NODE, hosted, 1, 5 * MINUTE));
    world.RunFor(2 * MINUTE);
    // Both write while they can't reach each other, as the edge of the demonstrator does.
    world.Cut(HOME, HomeAndNode::NODE);
    Assert::IsTrue(world.Write(HomeAndNode::NODE, hosted));
    Assert::IsTrue(world.Write(HOME, hosted) && world.Write(HOME, other));
    Assert::IsTrue(world.Write(HomeAndNode::NODE, hosted));
    world.RunFor(MINUTE);
    Assert::IsTrue(world.MissingAt(HomeAndNode::NODE, hosted, HOME) == std::uint64_t{2}, L"a write counts as synced that never left");
    pair.Meet();
    Assert::IsTrue(
      RunUntil(
        world, [&world, &hosted]
        { return HoldSameOf(world, HOME, HomeAndNode::NODE, hosted) && world.Index(HOME)->FindObject(hosted)->writes.size() == 4; },
        5 * MINUTE),
      L"the two did not end with the same versions of the object they share");
    Assert::AreEqual(std::size_t{2}, world.Index(HOME)->FindObject(hosted)->heads.size());
    world.RunFor(2 * MINUTE);
    Assert::IsTrue(world.MissingAt(HOME, hosted, HomeAndNode::NODE) == std::uint64_t{0});
    Assert::IsTrue(world.MissingAt(HomeAndNode::NODE, hosted, HOME) == std::uint64_t{0});
    Assert::IsTrue(pair.NodeHoldsNothingOf(other));
    Assert::IsTrue(HoldSameLinks(world, HOME, HomeAndNode::NODE));
    RequireKeptTheRules(world);
  }

  TEST_METHOD(AnObjectHostedLaterArrivesWithItsEarlierChanges)
  {
    HomeAndNode pair(44);
    SyncWorld& world = pair.world;
    const Hash256 first = world.MustCreate(HOME);
    const Hash256 later = world.MustCreate(HOME);
    for (const Hash256& object : {later, first, later, first, later})
    {
      Assert::IsTrue(world.Write(HOME, object));
    }
    pair.Place(first);
    pair.Meet();
    Assert::IsTrue(RunUntil(world, [&world, &first] { return HoldSameOf(world, HOME, HomeAndNode::NODE, first); }, 5 * MINUTE));
    world.RunFor(2 * MINUTE);
    Assert::IsTrue(pair.NodeHoldsNothingOf(later));
    Assert::IsTrue(HoldSameLinks(world, HOME, HomeAndNode::NODE));
    // The two agreed on the whole chain. Now the second object is placed on the node as well: its changes lie below
    // what they agreed on, and the node holds their links already.
    pair.Place(later);
    Assert::IsTrue(RunUntil(
                     world, [&world, &later] { return HoldSameOf(world, HOME, HomeAndNode::NODE, later); }, 5 * MINUTE),
                   L"an object that was hosted later did not arrive with its earlier changes");
    Assert::AreEqual(std::size_t{3}, world.Index(HomeAndNode::NODE)->FindObject(later)->writes.size());
    world.RunFor(2 * MINUTE);
    Assert::IsTrue(world.MissingAt(HOME, later, HomeAndNode::NODE) == std::uint64_t{0});
    RequireKeptTheRules(world);
  }

  TEST_METHOD(WhatANodeWroteBeforeItsHostingEndedIsTakenFromItAndNothingIsSentToIt)
  {
    HomeAndNode pair(45);
    SyncWorld& world = pair.world;
    const Hash256 object = world.MustCreate(HOME);
    Assert::IsTrue(world.Write(HOME, object));
    pair.Place(object);
    pair.Meet();
    Assert::IsTrue(world.RunUntilHolds(HomeAndNode::NODE, object, 1, 5 * MINUTE));
    // The node is cut off, writes, and its hosting decision runs out before it is back.
    world.Cut(HOME, HomeAndNode::NODE);
    Assert::IsTrue(world.Write(HomeAndNode::NODE, object));
    Assert::IsTrue(world.Write(HOME, object));
    pair.Place(object, ScopeReach::Withheld);
    pair.Meet();
    Assert::IsTrue(world.RunUntilHolds(HOME, object, 3, 5 * MINUTE), L"what the node wrote while it hosted the object never came home");
    world.RunFor(3 * MINUTE);
    Assert::AreEqual(std::size_t{2}, world.Index(HomeAndNode::NODE)->FindObject(object)->writes.size(),
                     L"the node was sent a change of an object it no longer hosts");
    Assert::IsTrue(HoldSameLinks(world, HOME, HomeAndNode::NODE));
    // The home device takes the node to hold what the two have in common, and not the write it was not sent.
    Assert::IsTrue(world.MissingAt(HOME, object, HomeAndNode::NODE) == std::uint64_t{1});
    RequireKeptTheRules(world);
  }

  TEST_METHOD(OfAnObjectThatIsOnlyDescribedTheCreationGoesAndNothingElse)
  {
    // A node's broker checks a hosting decision by the creation of the object's task, which the node rarely hosts.
    HomeAndNode pair(46);
    SyncWorld& world = pair.world;
    const Hash256 task = world.MustCreate(HOME);
    const Hash256 hosted = world.MustCreate(HOME);
    Assert::IsTrue(world.Write(HOME, task) && world.Write(HOME, hosted) && world.Write(HOME, task));
    pair.Place(hosted);
    pair.Place(task, ScopeReach::Described);
    pair.Meet();
    Assert::IsTrue(
      RunUntil(
        world, [&world, &hosted, &task]
        { return HoldSameOf(world, HOME, HomeAndNode::NODE, hosted) && world.Index(HomeAndNode::NODE)->FindObject(task) != nullptr; },
        5 * MINUTE),
      L"the node did not get the creation it has to know");
    world.RunFor(2 * MINUTE);
    Assert::IsTrue(world.Index(HomeAndNode::NODE)->FindObject(task)->writes.empty(),
                   L"the node holds a write of an object it is only told of");
    // The creation counts as held there, and the writes do not.
    Assert::IsTrue(world.MissingAt(HOME, task, HomeAndNode::NODE) == std::uint64_t{2});
    Assert::IsTrue(world.MissingAt(HOME, hosted, HomeAndNode::NODE) == std::uint64_t{0});
    const std::size_t shown = world.NodeAt(HomeAndNode::NODE).chainsShown.size();
    world.RunFor(5 * MINUTE);
    Assert::AreEqual(shown, world.NodeAt(HomeAndNode::NODE).chainsShown.size(), L"the node was offered a stretch it has");
    RequireKeptTheRules(world);
  }

  TEST_METHOD(WhileTheTwoBrokersDisagreeNothingIsCountedThatIsNotHeld)
  {
    // Each broker works out what the two share from its own credentials and clock. Here the home device has not yet
    // heard that the object is placed on the node, and the node has.
    HomeAndNode pair(47);
    SyncWorld& world = pair.world;
    const Hash256 object = world.MustCreate(HOME);
    Assert::IsTrue(world.Write(HOME, object));
    pair.Place(object);
    world.NodeAt(HOME).believed[HomeAndNode::NODE] = {};
    pair.Meet();
    world.RunFor(5 * MINUTE);
    Assert::IsTrue(pair.NodeHoldsNothingOf(object), L"a home device sent what its own broker does not take the node to host");
    Assert::IsTrue(HoldSameLinks(world, HOME, HomeAndNode::NODE));
    Assert::IsTrue(world.MissingAt(HOME, object, HomeAndNode::NODE) == std::uint64_t{2}, L"a change counts as held that was never sent");
    RequireKeptTheRules(world);
    // The other way round: the home device takes the node to host a second object that the node knows nothing of.
    const Hash256 second = world.MustCreate(HOME);
    Assert::IsTrue(world.Write(HOME, second));
    world.NodeAt(HOME).believed[HomeAndNode::NODE] = {{object, ScopeReach::Content}, {second, ScopeReach::Content}};
    Assert::IsTrue(RunUntil(
                     world, [&world, &object, &second]
                     { return HoldSameOf(world, HOME, HomeAndNode::NODE, object) && HoldSameOf(world, HOME, HomeAndNode::NODE, second); },
                     5 * MINUTE),
                   L"the node did not take what the home device's broker lets it have");
    // Once they agree, each counts what the other holds.
    world.NodeAt(HOME).believed.clear();
    pair.Place(second);
    world.RunFor(3 * MINUTE);
    Assert::IsTrue(world.MissingAt(HOME, object, HomeAndNode::NODE) == std::uint64_t{0});
    Assert::IsTrue(world.MissingAt(HOME, second, HomeAndNode::NODE) == std::uint64_t{0});
    RequireKeptTheRules(world);
  }

  TEST_METHOD(ANewNodeWhoseOwnBrokerKnowsOfNothingYetStillGetsStarted)
  {
    // A node's broker leaves an object out of what is shared until it holds the creations it checks the hosting
    // decision by. So a new node counts nothing as shared, while the home device already offers it the object.
    HomeAndNode pair(49);
    SyncWorld& world = pair.world;
    const Hash256 object = world.MustCreate(HOME);
    Assert::IsTrue(world.Write(HOME, object));
    pair.Place(object);
    world.NodeAt(HomeAndNode::NODE).believed[HomeAndNode::NODE] = {};
    pair.Meet();
    Assert::IsTrue(RunUntil(
                     world, [&world, &object] { return HoldSameOf(world, HOME, HomeAndNode::NODE, object); }, 5 * MINUTE),
                   L"a node whose own broker shares nothing yet took nothing");
    world.RunFor(2 * MINUTE);
    // The node states nothing of the object, so the home device does not count it as held there yet.
    Assert::IsTrue(world.MissingAt(HOME, object, HomeAndNode::NODE) == std::uint64_t{2});
    // With the creations there, its broker counts the object too, and then each takes the other to hold it.
    world.NodeAt(HomeAndNode::NODE).believed.clear();
    world.RunFor(3 * MINUTE);
    Assert::IsTrue(world.MissingAt(HOME, object, HomeAndNode::NODE) == std::uint64_t{0});
    Assert::IsTrue(world.MissingAt(HomeAndNode::NODE, object, HOME) == std::uint64_t{0});
    RequireKeptTheRules(world);
  }

  TEST_METHOD(AStoreThatIsToldOfNothingSharedGivesNothing)
  {
    // A scope that the broker did not fill in must never come out as everything.
    SyncWorld world(48, 2);
    world.StartAll();
    const Hash256 object = world.MustCreate(HOME);
    Assert::IsTrue(world.Write(HOME, object));
    const auto ask = [&world](const Sync::SyncRequest& _request, const Encoding::SyncScope& _scope)
    {
      const auto served =
        world.Ask(HOME, Encoding::BrokerToStore{Encoding::ServeSync{
                          .device = world.NodeAt(1).device, .message = Written(Sync::WriteSyncRequest(_request)), .scope = _scope}});
      const auto* results = SyncWorld::ResultsOf<Encoding::SyncServed>(served);
      Assert::IsTrue(results != nullptr);
      return results == nullptr ? Encoding::SyncServed{} : *results;
    };
    const Sync::SyncRequest fetch = Sync::FetchChanges{.names = {object}};
    const Encoding::SyncServed toHome = ask(fetch, Encoding::EveryObject{});
    Assert::IsTrue(toHome.objects == std::vector<Hash256>{object});
    const Encoding::SyncServed unfilled = ask(fetch, Encoding::SyncScope{});
    const auto answer = Sync::ReadSyncAnswer(unfilled.message);
    const auto* fetched = answer ? std::get_if<Sync::ChangesFetched>(&*answer) : nullptr;
    Assert::IsTrue(fetched != nullptr && fetched->changes.empty(), L"a change was given under a scope that names nothing");
    Assert::IsTrue(unfilled.objects.empty() && unfilled.described.empty());
    // And a stretch names the change as a link alone.
    const Encoding::SyncServed compared = ask(Sync::CompareChains{.keyEvents = {}, .credentials = {}, .chains = {}}, Encoding::SyncScope{});
    const auto stretches = Sync::ReadSyncAnswer(compared.message);
    const auto* chains = stretches ? std::get_if<Sync::ChainsCompared>(&*stretches) : nullptr;
    Assert::IsTrue(chains != nullptr && !chains->stretches.empty());
    if (chains != nullptr)
    {
      for (const Sync::Stretch& stretch : chains->stretches)
      {
        Assert::IsTrue(
          std::ranges::none_of(stretch.items, [](const Sync::StretchItem& _item) { return _item.kind == Sync::LinkedKind::Change; }));
      }
    }
  }

  TEST_METHOD(HomeDevicesAndANodeConvergeThroughLossCutsAndCrashes)
  {
    // Two home devices and a node. About half of the objects are placed on the node, which writes to them as well.
    constexpr std::size_t NODE = 2;
    for (std::uint64_t seed = 300; seed != 308; ++seed)
    {
      SimulatedPlatform::SeededChoices plan(seed);
      SyncWorld world(seed, 3,
                      {.lossPerMillion = 150'000,
                       .repeatPerMillion = 150'000,
                       .delayFirstNanoseconds = MILLISECOND,
                       .delayLastNanoseconds = 400 * MILLISECOND,
                       .patienceNanoseconds = SECOND,
                       .silentPerMillion = 20'000});
      world.NodeAt(NODE).isNode = true;
      world.StartAll();
      std::vector<Hash256> objects;
      for (std::size_t step = 0; step != 120; ++step)
      {
        const std::size_t node = static_cast<std::size_t>(plan.Pick(world.NodeCount()));
        switch (plan.Pick(10))
        {
        case 0:
          if (node != NODE && world.IsOn(node) && objects.size() < 5)
          {
            if (const auto object = world.Create(node))
            {
              objects.push_back(*object);
              if (plan.Happens(500'000))
              {
                world.NodeAt(NODE).placed[*object] = ScopeReach::Content;
              }
            }
          }
          break;
        case 1:
        case 2:
        case 3:
        case 4:
          if (world.IsOn(node) && !objects.empty())
          {
            // False where the machine does not hold the object, or went down over it.
            static_cast<void>(world.Write(node, objects[static_cast<std::size_t>(plan.Pick(objects.size()))]));
          }
          break;
        case 5:
          world.PlanCrash(node, plan.Between(1, 400));
          break;
        case 6:
          if (!world.IsOn(node))
          {
            world.SwitchOn(node);
          }
          break;
        case 7:
        {
          const std::size_t other = static_cast<std::size_t>(plan.Pick(world.NodeCount()));
          if (other != node)
          {
            world.Cut(node, other, !world.IsCut(node, other));
          }
          break;
        }
        case 8:
          // An object is placed on the node long after it was made.
          if (!objects.empty())
          {
            world.NodeAt(NODE).placed[objects[static_cast<std::size_t>(plan.Pick(objects.size()))]] = ScopeReach::Content;
          }
          break;
        default:
          world.RunFor(plan.Between(MILLISECOND, 3 * SECOND));
          break;
        }
      }
      world.SetHabits({});
      world.ComeBackOn(true);
      for (std::size_t node = 0; node != world.NodeCount(); ++node)
      {
        for (std::size_t other = 0; other != node; ++other)
        {
          world.Cut(node, other, false);
        }
      }
      const auto isSettled = [&world, &objects]
      {
        if (SyncWorld::Holdings(*world.Index(0)) != SyncWorld::Holdings(*world.Index(1)) || !HoldSameLinks(world, 0, NODE))
        {
          return false;
        }
        return std::ranges::all_of(objects, [&world](const Hash256& _object)
                                   { return !world.NodeAt(NODE).placed.contains(_object) || HoldSameOf(world, 0, NODE, _object); });
      };
      Assert::IsTrue(RunUntil(world, isSettled, 20 * MINUTE), std::format(L"seed {}: the machines did not settle", seed).c_str());
      const auto node = world.Index(NODE);
      for (const Hash256& object : objects)
      {
        Assert::IsTrue(world.NodeAt(NODE).placed.contains(object) || node->FindObject(object) == nullptr,
                       std::format(L"seed {}: the node holds an object that was never placed on it", seed).c_str());
      }
      RequireKeptTheRules(world);
    }
  }
};

} // namespace Neuron::ObjectStoreCoreTests
