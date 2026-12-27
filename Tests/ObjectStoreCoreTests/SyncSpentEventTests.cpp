// Tests/ObjectStoreCoreTests/SyncSpentEventTests.cpp
//
// Sync where the rules leave key events out (ADR-033, ADR-062, ADR-063). A broker may find an event spent as the log
// stands, and may have its store drop one it held. Then two stores of one owner hold different events for a while, and
// that must not keep them from holding the same changes, nor have them ask each other for the same event for ever. An
// event that is spent comes back when the log gains an event that makes it count, and when another event rests on it.
#include "pch.h"
#include "Tests/ObjectStoreCoreTests/SyncWorld.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ObjectStoreCoreTests
{
namespace
{

[[nodiscard]] bool CommitEvent(SyncWorld& _world, std::size_t _node, const Bytes& _event)
{
  const auto committed =
    _world.Ask(_node, Encoding::BrokerToStore{Encoding::CommitEntries{
                        {Encoding::CommitKeyEvent{_event}, Encoding::CommitSignatures{SignaturesOver(KeyEventName(_event))}}}});
  return SyncWorld::ResultsOf<Encoding::EntriesCommitted>(committed) != nullptr;
}

[[nodiscard]] bool CommitCredential(SyncWorld& _world, std::size_t _node, const Encoding::Credential& _credential)
{
  const auto committed =
    _world.Ask(_node, Encoding::BrokerToStore{Encoding::CommitEntries{
                        {Encoding::CommitCredentials{Written(Encoding::WriteCredentials({.items = {_credential}}))}}}});
  return SyncWorld::ResultsOf<Encoding::EntriesCommitted>(committed) != nullptr;
}

/// Has a machine's device suspend another: the one key event that is a link of a chain. Nothing if the machine went
/// down over it.
/// It rests on the events that added its signer and `_suspended`, and on nothing else.
[[nodiscard]] std::optional<Hash256> Suspend(SyncWorld& _world, std::size_t _node, const Hash256& _suspended)
{
  Author& author = _world.AuthorOf(_node);
  const Encoding::ItemLink before = author.Last();
  const Encoding::ChainPlace place{.number = before.number + 1, .previous = before.hash};
  const Bytes event = Written(Encoding::WriteKeyEvent(
    {.restsOn = {},
     .hadSeen = {},
     .body = Encoding::SuspendDevice{
       .signer = {.device = author.Device(), .certificate = Name(0x12)}, .place = place, .device = _suspended, .cut = {}}}));
  const Hash256 name = KeyEventName(event);
  const Hash256 link = Encoding::LinkOf(author.Device(), place, Encoding::LinkKind::KeyEvent, name);
  const auto committed = _world.Ask(_node, Encoding::BrokerToStore{Encoding::CommitEntries{
                                             {Encoding::CommitKeyEvent{event}, Encoding::CommitSignatures{SignaturesOver(link)}}}});
  if (SyncWorld::ResultsOf<Encoding::EntriesCommitted>(committed) == nullptr)
  {
    return std::nullopt;
  }
  author.GoBackTo({.number = place.number, .hash = link});
  return name;
}

[[nodiscard]] Hash256 MustSuspend(SyncWorld& _world, std::size_t _node, const Hash256& _suspended)
{
  const auto name = Suspend(_world, _node, _suspended);
  Assert::IsTrue(name.has_value(), L"the suspension was not committed");
  return name.value_or(Hash256{});
}

/// Has a machine's broker drop a key event its store holds, as the rules have it do with one that is spent.
[[nodiscard]] bool Drop(SyncWorld& _world, std::size_t _node, const Hash256& _event)
{
  const auto dropped =
    _world.Ask(_node, Encoding::BrokerToStore{Encoding::CommitEntries{{Encoding::DropKeyEvents{.after = {}, .names = {_event}}}}});
  if (SyncWorld::ResultsOf<Encoding::EntriesCommitted>(dropped) == nullptr)
  {
    return false;
  }
  _world.NodeAt(_node).knownKeyEvents.erase(_event);
  return true;
}

/// What a store holds, apart from which key events it keeps.
[[nodiscard]] std::vector<std::string> HoldingsButEvents(const SyncWorld& _world, std::size_t _node)
{
  std::vector<std::string> holdings = SyncWorld::Holdings(*_world.Index(_node));
  std::erase_if(holdings, [](const std::string& _line) { return _line.starts_with("key event "); });
  return holdings;
}

[[nodiscard]] bool RunUntilSameButEvents(SyncWorld& _world, std::uint64_t _nanosecondsMax)
{
  for (std::uint64_t passed = 0; passed < _nanosecondsMax; passed += SECOND)
  {
    bool isSame = true;
    for (std::size_t node = 1; node != _world.NodeCount(); ++node)
    {
      isSame = isSame && HoldingsButEvents(_world, node) == HoldingsButEvents(_world, 0);
    }
    if (isSame)
    {
      return true;
    }
    _world.RunFor(SECOND);
  }
  return false;
}

/// Two devices that have not met. Nothing the second one's broker will ever know brings back what the first finds spent.
struct Strangers
{
  explicit Strangers(std::uint64_t _seed)
    : world(_seed, 2),
      inception(KeyEventName(world.InceptionEvent()))
  {
    world.Cut(0, 1);
    world.StartAll();
  }

  void Meet()
  {
    world.Cut(0, 1, false);
  }

  [[nodiscard]] std::uint64_t ShownCount(const Hash256& _event)
  {
    return world.NodeAt(0).shownCount[_event];
  }

  SyncWorld world;
  Hash256 inception;
  Bytes bringsBack = KeyEventAfter({inception}, 99);
};

} // namespace

TEST_CLASS(SyncSpentEventTests)
{
public:
  TEST_METHOD(ASpentKeyEventIsNotKeptAndIsShownAgainOnlyWhenTheLogGainsMoreThanASuspension)
  {
    Strangers pair(31);
    const Bytes spent = KeyEventAfter({pair.inception}, 7);
    Assert::IsTrue(CommitEvent(pair.world, 1, spent));
    pair.world.NodeAt(0).spentUntil[KeyEventName(spent)] = KeyEventName(pair.bringsBack);
    pair.Meet();
    pair.world.RunFor(10 * MINUTE);
    Assert::IsFalse(pair.world.Index(0)->HoldsRecord(KeyEventName(spent)));
    Assert::AreEqual(std::uint64_t{1}, pair.ShownCount(KeyEventName(spent)), L"a spent event was fetched again while nothing changed");

    // A suspension brings nothing back, so a flood of them costs no round each.
    const Hash256 suspension = MustSuspend(pair.world, 1, pair.world.NodeAt(0).device);
    pair.world.RunFor(10 * MINUTE);
    Assert::IsTrue(pair.world.Index(0)->HoldsRecord(suspension));
    Assert::AreEqual(std::uint64_t{1}, pair.ShownCount(KeyEventName(spent)), L"a suspension had the spent event fetched again");

    Assert::IsTrue(CommitEvent(pair.world, 1, pair.bringsBack));
    Assert::IsTrue(pair.world.RunUntilSame(10 * MINUTE), pair.world.Difference().c_str());
    Assert::IsTrue(pair.world.Index(0)->HoldsRecord(KeyEventName(spent)));
    Assert::AreEqual(std::uint64_t{2}, pair.ShownCount(KeyEventName(spent)));
  }

  TEST_METHOD(AChainGoesOnOverASuspensionThatIsSpent)
  {
    Strangers pair(32);
    const Hash256 object = pair.world.MustCreate(1);
    Assert::IsTrue(pair.world.Write(1, object));
    const Hash256 suspension = MustSuspend(pair.world, 1, pair.world.NodeAt(0).device);
    Assert::IsTrue(pair.world.Write(1, object));
    Assert::IsTrue(pair.world.Write(1, object));
    pair.world.NodeAt(0).spentUntil[suspension] = KeyEventName(pair.bringsBack);
    pair.Meet();
    Assert::IsTrue(RunUntilSameButEvents(pair.world, 10 * MINUTE), pair.world.Difference().c_str());
    pair.world.RunFor(3 * MINUTE);
    Assert::IsFalse(pair.world.Index(0)->HoldsRecord(suspension));
    Assert::AreEqual(std::size_t{3}, pair.world.Index(0)->FindObject(object)->writes.size());
    // Each knows that the other holds every change, though one keeps an event the other does not.
    Assert::IsTrue(pair.world.MissingAt(0, object, 1) == std::uint64_t{0});
    Assert::IsTrue(pair.world.MissingAt(1, object, 0) == std::uint64_t{0});

    // The event comes back to the place its link kept.
    Assert::IsTrue(CommitEvent(pair.world, 1, pair.bringsBack));
    Assert::IsTrue(pair.world.RunUntilSame(10 * MINUTE), pair.world.Difference().c_str());
    Assert::IsTrue(pair.world.Index(0)->HoldsRecord(suspension));
  }

  TEST_METHOD(ADroppedSuspensionGoesAsItsLinkAlone)
  {
    Strangers pair(33);
    const Hash256 object = pair.world.MustCreate(1);
    const Hash256 suspension = MustSuspend(pair.world, 1, pair.world.NodeAt(0).device);
    Assert::IsTrue(pair.world.Write(1, object));
    Assert::IsTrue(Drop(pair.world, 1, suspension));
    pair.Meet();
    Assert::IsTrue(pair.world.RunUntilSame(10 * MINUTE), pair.world.Difference().c_str());
    const auto index = pair.world.Index(0);
    Assert::IsFalse(index->HoldsRecord(suspension));
    // The creation, the suspension's link, the record of the epoch and the write.
    Assert::AreEqual(std::size_t{4}, index->FindChain(pair.world.NodeAt(1).device)->line.size());
    Assert::AreEqual(std::uint64_t{0}, pair.ShownCount(suspension));
  }

  TEST_METHOD(ADeviceThatDropsAnEventTheOtherKeepsStillAgreesWithIt)
  {
    Strangers pair(34);
    const Hash256 object = pair.world.MustCreate(1);
    const Hash256 suspension = MustSuspend(pair.world, 1, pair.world.NodeAt(0).device);
    Assert::IsTrue(pair.world.Write(1, object));
    pair.Meet();
    Assert::IsTrue(pair.world.RunUntilSame(10 * MINUTE), pair.world.Difference().c_str());
    Assert::IsTrue(Drop(pair.world, 0, suspension));
    pair.world.NodeAt(0).spentUntil[suspension] = KeyEventName(pair.bringsBack);
    pair.world.RunFor(10 * MINUTE);
    Assert::IsFalse(pair.world.Index(0)->HoldsRecord(suspension));
    Assert::IsTrue(pair.world.Index(1)->HoldsRecord(suspension));
    Assert::IsTrue(pair.world.MissingAt(0, object, 1) == std::uint64_t{0});
    Assert::IsTrue(pair.world.MissingAt(1, object, 0) == std::uint64_t{0});
    // It was offered once more after the drop, found spent, and then left alone.
    Assert::IsTrue(pair.ShownCount(suspension) <= 2, L"a dropped event was fetched again and again");
    Assert::IsTrue(pair.world.Write(1, object));
    Assert::IsTrue(RunUntilSameButEvents(pair.world, 10 * MINUTE), pair.world.Difference().c_str());
  }

  TEST_METHOD(WhatAWaitingEventRestsOnIsFetchedThoughItWasFoundSpent)
  {
    Strangers pair(35);
    // The adding of a third device, which the first finds spent.
    const Bytes spent = DeviceAddedAfter(pair.inception, 0x71);
    Assert::IsTrue(CommitEvent(pair.world, 1, spent));
    pair.world.NodeAt(0).spentUntil[KeyEventName(spent)] = KeyEventName(pair.bringsBack);
    pair.Meet();
    pair.world.RunFor(5 * MINUTE);
    Assert::IsFalse(pair.world.Index(0)->HoldsRecord(KeyEventName(spent)));

    // A suspension of that device rests on its adding. It starts nothing over, so only the fetch by name can bring it.
    const Hash256 suspension = MustSuspend(pair.world, 1, KeyEventName(spent));
    Assert::IsTrue(pair.world.RunUntilSame(10 * MINUTE), pair.world.Difference().c_str());
    Assert::IsTrue(pair.world.Index(0)->HoldsRecord(KeyEventName(spent)));
    Assert::IsTrue(pair.world.Index(0)->HoldsRecord(suspension));
    Assert::AreEqual(std::uint64_t{2}, pair.ShownCount(KeyEventName(spent)));
  }

  TEST_METHOD(AWaitingEventIsShownTogetherWithEverythingItRestsOnThatWasSpent)
  {
    // A broker keeps an event that the rules have no use for only while it holds one that rests on it, and remembers
    // nothing of an event that waits. So the suspension comes only when it is shown in one question with the adding of
    // its device, and that with the event it rests on: two levels down.
    Strangers pair(37);
    const Bytes below = KeyEventAfter({pair.inception}, 8);
    const Bytes spent = DeviceAddedAfter(KeyEventName(below), 0x72);
    Assert::IsTrue(CommitEvent(pair.world, 1, below));
    Assert::IsTrue(CommitEvent(pair.world, 1, spent));
    pair.world.NodeAt(0).spentUntil[KeyEventName(below)] = KeyEventName(pair.bringsBack);
    pair.world.NodeAt(0).spentUntil[KeyEventName(spent)] = KeyEventName(pair.bringsBack);
    pair.Meet();
    pair.world.RunFor(5 * MINUTE);
    Assert::IsFalse(pair.world.Index(0)->HoldsRecord(KeyEventName(below)));
    Assert::IsFalse(pair.world.Index(0)->HoldsRecord(KeyEventName(spent)));

    const Hash256 suspension = MustSuspend(pair.world, 1, KeyEventName(spent));
    Assert::IsTrue(pair.world.RunUntilSame(10 * MINUTE), pair.world.Difference().c_str());
    Assert::IsTrue(pair.world.Index(0)->HoldsRecord(KeyEventName(below)));
    Assert::IsTrue(pair.world.Index(0)->HoldsRecord(KeyEventName(spent)));
    Assert::IsTrue(pair.world.Index(0)->HoldsRecord(suspension));
  }

  TEST_METHOD(AWaitingEventAndWhatItRestsOnAreNotCutApartByTheEndOfAQuestion)
  {
    // One question fetches 64 records. The adding of the device is found spent in the first, the suspension waits in
    // the second, and both are then put behind the 63 names that are still to be fetched: without care the third
    // question would end between them, and the adding would be spent once more.
    Strangers pair(38);
    const Bytes spent = DeviceAddedAfter(pair.inception, 0x73);
    Assert::IsTrue(CommitEvent(pair.world, 1, spent));
    pair.world.NodeAt(0).spentUntil[KeyEventName(spent)] = KeyEventName(pair.bringsBack);
    for (std::uint64_t other = 0; other != 64; ++other)
    {
      Assert::IsTrue(CommitEvent(pair.world, 1, KeyEventAfter({pair.inception}, 1000 + other)));
    }
    const Hash256 suspension = MustSuspend(pair.world, 1, KeyEventName(spent));
    for (std::uint64_t other = 0; other != 125; ++other)
    {
      Assert::IsTrue(CommitEvent(pair.world, 1, KeyEventAfter({pair.inception}, 2000 + other)));
    }
    pair.Meet();
    Assert::IsTrue(pair.world.RunUntilSame(10 * MINUTE), pair.world.Difference().c_str());
    Assert::IsTrue(pair.world.Index(0)->HoldsRecord(KeyEventName(spent)));
    Assert::IsTrue(pair.world.Index(0)->HoldsRecord(suspension));
    Assert::AreEqual(std::uint64_t{2}, pair.ShownCount(KeyEventName(spent)), L"the two were shown apart once more");
    Assert::AreEqual(std::uint64_t{2}, pair.ShownCount(suspension));
  }

  TEST_METHOD(ReviewACredentialThatWasSetAsideIsShownAgainWhenItsDeviceIsKnown)
  {
    Strangers pair(36);
    const Encoding::Credential certificate = SomeCertificate(0x41);
    const Hash256 name = Encoding::NameOf(certificate);
    Assert::IsTrue(CommitCredential(pair.world, 1, certificate));
    pair.world.NodeAt(0).credentialsSpentUntil[name] = KeyEventName(pair.bringsBack);
    pair.Meet();
    const std::uint64_t readBefore = pair.world.NodeAt(0).logsReadCount;
    pair.world.RunFor(5 * MINUTE);
    Assert::IsFalse(pair.world.Index(0)->HoldsRecord(name));
    Assert::IsTrue(pair.world.NodeAt(0).logsReadCount > readBefore, L"what is set aside keeps a round from counting");

    Assert::IsTrue(CommitEvent(pair.world, 1, pair.bringsBack));
    Assert::IsTrue(pair.world.RunUntilSame(10 * MINUTE), pair.world.Difference().c_str());
    Assert::IsTrue(pair.world.Index(0)->HoldsRecord(name));
  }

  TEST_METHOD(ReviewACredentialIsShownAgainWhenTheEventComesWhileCredentialsAreRead)
  {
    // The first certificate was set aside. While a later page of the credentials is under way, this device's own broker
    // commits the event that makes the first one count, as it does when a person adds a device here.
    Strangers pair(37);
    const Encoding::Credential first = SomeCertificate(0x41);
    const Encoding::Credential second = SomeCertificate(0x42);
    const Hash256 firstName = Encoding::NameOf(first);
    const Hash256 secondName = Encoding::NameOf(second);
    Assert::IsTrue(CommitCredential(pair.world, 1, first));
    Node& node = pair.world.NodeAt(0);
    node.credentialsSpentUntil[firstName] = KeyEventName(pair.bringsBack);
    pair.Meet();
    pair.world.RunFor(5 * MINUTE);
    Assert::IsFalse(pair.world.Index(0)->HoldsRecord(firstName));

    bool isCommitted = false;
    node.rewriteAnswer = [&node, &pair, &secondName, &isCommitted](const Bytes&, Bytes _answer)
    {
      if (!isCommitted && !std::ranges::search(_answer, secondName).empty())
      {
        isCommitted = true;
        node.calls.push_back(Encoding::BrokerToStore{Encoding::CommitEntries{
          {Encoding::CommitKeyEvent{pair.bringsBack}, Encoding::CommitSignatures{SignaturesOver(KeyEventName(pair.bringsBack))}}}});
      }
      return _answer;
    };
    Assert::IsTrue(CommitCredential(pair.world, 1, second));
    pair.world.RunFor(10 * MINUTE);
    Assert::IsTrue(isCommitted && pair.world.Index(0)->HoldsRecord(KeyEventName(pair.bringsBack)));
    Assert::IsTrue(pair.world.Index(0)->HoldsRecord(secondName));
    Assert::IsTrue(pair.world.Index(0)->HoldsRecord(firstName), L"a certificate that counts now is never asked for again");
  }

  TEST_METHOD(DevicesThatKeepDifferentEventsHoldTheSameChangesThroughLossCutsAndCrashes)
  {
    KeepDifferentEventsThroughLossCutsAndCrashes(500, 506, {});
  }

  TEST_METHOD(DevicesWhoseStoresAreWrittenAnewKeepDifferentEventsAndHoldTheSameChanges)
  {
    // Written anew whenever a store has grown by a tenth: so dropped events, and the signatures that stay for their chains,
    // go through a store that is made from the index many times (ADR-114).
    KeepDifferentEventsThroughLossCutsAndCrashes(500, 503,
                                                 {.storeBytesMin = 1, .deadPercentMin = 0, .growthPercent = 10, .turnBytesMax = 4000});
  }

  static void KeepDifferentEventsThroughLossCutsAndCrashes(std::uint64_t _firstSeed, std::uint64_t _lastSeed,
                                                           const ObjectStoreCore::RewriteRule& _rule)
  {
    // Three devices. The first suspends now and then, the second finds every suspension spent, and the third drops
    // those it holds. In the end the log gains an event that makes them all count, and every store holds them all.
    for (std::uint64_t seed = _firstSeed; seed != _lastSeed; ++seed)
    {
      SimulatedPlatform::SeededChoices plan(seed);
      SyncWorld world(seed, 3,
                      {.lossPerMillion = 150'000,
                       .repeatPerMillion = 150'000,
                       .delayFirstNanoseconds = MILLISECOND,
                       .delayLastNanoseconds = 400 * MILLISECOND,
                       .patienceNanoseconds = SECOND,
                       .silentPerMillion = 20'000},
                      ObjectStoreCore::HELD_BYTES_MAX, {}, _rule);
      const Hash256 inception = KeyEventName(world.InceptionEvent());
      const Bytes bringsBack = KeyEventAfter({inception}, 99);
      world.StartAll();
      std::vector<Hash256> objects;
      std::vector<Hash256> suspensions;
      for (std::size_t step = 0; step != 100; ++step)
      {
        const std::size_t node = static_cast<std::size_t>(plan.Pick(world.NodeCount()));
        switch (plan.Pick(10))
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
          if (world.IsOn(node) && !objects.empty())
          {
            static_cast<void>(world.Write(node, objects[static_cast<std::size_t>(plan.Pick(objects.size()))]));
          }
          break;
        case 4:
          if (world.IsOn(0) && suspensions.size() < 12)
          {
            if (const auto suspension = Suspend(world, 0, world.NodeAt(1).device))
            {
              suspensions.push_back(*suspension);
              world.NodeAt(1).spentUntil[*suspension] = KeyEventName(bringsBack);
            }
          }
          break;
        case 5:
          if (world.IsOn(2) && !suspensions.empty())
          {
            const Hash256& suspension = suspensions[static_cast<std::size_t>(plan.Pick(suspensions.size()))];
            if (world.Index(2)->HoldsRecord(suspension))
            {
              static_cast<void>(Drop(world, 2, suspension));
            }
          }
          break;
        case 6:
          world.PlanCrash(node, plan.Between(1, 400));
          break;
        case 7:
          if (!world.IsOn(node))
          {
            world.SwitchOn(node);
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
          break;
        }
        world.RunFor(plan.Between(1, 20) * SECOND);
      }
      for (std::size_t node = 0; node != world.NodeCount(); ++node)
      {
        if (!world.IsOn(node))
        {
          world.SwitchOn(node);
        }
        for (std::size_t other = 0; other != node; ++other)
        {
          world.Cut(node, other, false);
        }
      }
      Assert::IsTrue(RunUntilSameButEvents(world, 60 * MINUTE), (std::format(L"seed {}: ", seed) + world.Difference()).c_str());
      Assert::IsFalse(std::ranges::any_of(world.Simulation().ConsoleLines(), [](const auto& _line)
                                          { return _line.text.find("would not have held the same") != std::string::npos; }),
                      std::format(L"seed {}: a store could not be written from its index", seed).c_str());
      for (const Hash256& suspension : suspensions)
      {
        Assert::IsFalse(world.Index(1)->HoldsRecord(suspension), std::format(L"seed {}: a spent event was kept", seed).c_str());
      }
      for (std::size_t node = 0; node != world.NodeCount(); ++node)
      {
        world.RequireWhole(node);
      }

      while (!CommitEvent(world, 0, bringsBack))
      {
        if (!world.IsOn(0))
        {
          world.SwitchOn(0);
        }
      }
      Assert::IsTrue(world.RunUntilSame(60 * MINUTE),
                     (std::format(L"seed {}, with every event back: ", seed) + world.Difference()).c_str());
      for (const Hash256& suspension : suspensions)
      {
        Assert::IsTrue(world.Index(1)->HoldsRecord(suspension), std::format(L"seed {}: an event did not come back", seed).c_str());
      }
    }
  }
};

} // namespace Neuron::ObjectStoreCoreTests
