// Tests/ObjectStoreCoreTests/SyncTrustTests.cpp
//
// What a store keeps of what another device's store answers (ADR-063). Nothing from another machine is kept because
// that machine says so: a record is the bytes its name is the hash of, a chain item is one that the identity broker
// found a signature for, and a change stands where it says it stands. A store that is answered anything else keeps
// what it had, stays up, and takes the same things from a device that keeps the rules.
#include "pch.h"
#include "Encoding/BackupReading.h"
#include "Encoding/BackupRecords.h"
#include "ObjectStoreCore/BackupReading.h"
#include "ObjectStoreCore/ChainShape.h"
#include "Sync/SyncMessage.h"
#include "Tests/ObjectStoreCoreTests/SyncWorld.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <set>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ObjectStoreCoreTests
{
namespace
{

/// Changes every answer of one kind on its way in, and leaves the others as they are.
template <class Answer> [[nodiscard]] std::function<Bytes(const Bytes&, Bytes)> Rewriting(std::function<void(Answer&)> _change)
{
  return [change = std::move(_change)](const Bytes& /*_question*/, Bytes _answer)
  {
    auto answer = Sync::ReadSyncAnswer(_answer);
    if (!answer || !std::holds_alternative<Answer>(*answer))
    {
      return _answer;
    }
    change(std::get<Answer>(*answer));
    return Sync::WriteSyncAnswer(*answer).value_or(_answer);
  };
}

/// Has a store be told that this item of a chain is not given: the other store says it does not hold it.
[[nodiscard]] std::function<Bytes(const Bytes&, Bytes)> Without(const Hash256& _item)
{
  return Rewriting<Sync::ChainsCompared>(
    [_item](Sync::ChainsCompared& _compared)
    {
      for (Sync::Stretch& stretch : _compared.stretches)
      {
        for (Sync::StretchItem& item : stretch.items)
        {
          item.isGiven = item.name != _item && item.isGiven;
        }
      }
    });
}

/// Has a store be told that this item of a chain is of another kind than the one its device signed.
[[nodiscard]] std::function<Bytes(const Bytes&, Bytes)> SaidToBe(const Hash256& _item, Encoding::LinkKind _kind)
{
  return Rewriting<Sync::ChainsCompared>(
    [_item, _kind](Sync::ChainsCompared& _compared)
    {
      for (Sync::Stretch& stretch : _compared.stretches)
      {
        for (Sync::StretchItem& item : stretch.items)
        {
          item.kind = item.name == _item ? _kind : item.kind;
          item.isGiven = item.name != _item && item.isGiven;
        }
      }
    });
}

[[nodiscard]] Bytes ForgedSignaturesOver(const Hash256& _subject)
{
  return Written(Encoding::WriteSignatureRecord(
    {.subject = _subject, .groups = {{.keyGroup = Name(0x31), .signatures = {{.algorithm = 1, .bytes = Bytes(64, 0x82)}}}}}));
}

/// Two devices. The second has an object with three versions, and the first is about to take them.
struct Pair
{
  explicit Pair(std::uint64_t _seed)
    : world(_seed, 2)
  {
    world.Cut(0, 1);
    world.StartAll();
    object = world.MustCreate(1);
    for (int count = 0; count != 3; ++count)
    {
      Assert::IsTrue(world.Write(1, object));
    }
  }

  void Meet()
  {
    world.Cut(0, 1, false);
  }

  /// The first device holds nothing of the object, and is up.
  void RequireNothingTaken()
  {
    const auto index = world.Index(0);
    Assert::IsTrue(index->FindObject(object) == nullptr, L"the object was taken");
    Assert::IsTrue(index->FindChain(world.NodeAt(1).device) == nullptr, L"items of the chain were taken");
    RequireUp();
  }

  void RequireUp()
  {
    Assert::IsFalse(world.NodeAt(0).storeExitStatus.has_value(), L"the store ended");
    Assert::IsTrue(world.IsOn(0));
    Assert::IsFalse(world.NodeAt(0).isBroken);
    world.RequireWhole(0);
  }

  /// With a device that keeps the rules, the first ends up holding what the second holds.
  void RequireSameOnceHonest()
  {
    world.NodeAt(0).rewriteAnswer = nullptr;
    world.NodeAt(0).signedUpTo = nullptr;
    Assert::IsTrue(world.RunUntilSame(10 * MINUTE), world.Difference().c_str());
    RequireUp();
  }

  SyncWorld world;
  Hash256 object{};
};

} // namespace

TEST_CLASS(SyncTrustTests)
{
public:
  TEST_METHOD(AnAnswerThatDoesNotReadIsNotKept)
  {
    Pair pair(11);
    pair.world.NodeAt(0).rewriteAnswer = [](const Bytes&, Bytes _answer)
    {
      _answer.assign(_answer.size(), 0xa5);
      return _answer;
    };
    pair.Meet();
    pair.world.RunFor(3 * MINUTE);
    pair.RequireNothingTaken();
    pair.RequireSameOnceHonest();
  }

  TEST_METHOD(AnAnswerToAnotherQuestionEndsTheRound)
  {
    Pair pair(12);
    // Whatever was asked, the answer is a list of names.
    pair.world.NodeAt(0).rewriteAnswer = [](const Bytes&, Bytes _answer)
    {
      const auto read = Sync::ReadSyncAnswer(_answer);
      if (read && std::holds_alternative<Sync::RecordsListed>(*read))
      {
        return _answer;
      }
      return Sync::WriteSyncAnswer(Sync::RecordsListed{.start = 0, .names = {Name(0x77)}, .isLast = true}).value_or(_answer);
    };
    pair.Meet();
    pair.world.RunFor(3 * MINUTE);
    pair.RequireNothingTaken();
    pair.RequireSameOnceHonest();
  }

  TEST_METHOD(AKeyEventThatIsNotWhatItsNameSaysIsNotKept)
  {
    Pair pair(13);
    const Bytes event = KeyEventAfter({KeyEventName(pair.world.InceptionEvent())}, 7);
    SyncWorld::Require(
      1, pair.world.Ask(1, Encoding::BrokerToStore{Encoding::CommitEntries{
                             {Encoding::CommitKeyEvent{event}, Encoding::CommitSignatures{SignaturesOver(KeyEventName(event))}}}}));
    // Another event, with signatures that hold, under the name that was asked for.
    const Bytes other = KeyEventAfter({KeyEventName(pair.world.InceptionEvent())}, 8);
    pair.world.NodeAt(0).rewriteAnswer = Rewriting<Sync::RecordsFetched>(
      [other](Sync::RecordsFetched& _fetched)
      {
        for (Sync::FetchedRecord& record : _fetched.records)
        {
          record.record = other;
          record.signatures = SignaturesOver(KeyEventName(other));
        }
      });
    pair.Meet();
    pair.world.RunFor(3 * MINUTE);
    const auto index = pair.world.Index(0);
    Assert::IsFalse(index->HoldsRecord(KeyEventName(other)), L"a record was kept that was not asked for");
    Assert::IsFalse(index->HoldsRecord(KeyEventName(event)));
    pair.RequireUp();
    pair.RequireSameOnceHonest();
    Assert::IsTrue(pair.world.Index(0)->HoldsRecord(KeyEventName(event)));
  }

  TEST_METHOD(AKeyEventTheBrokerRefusesIsNotKeptAndNotAskedForAgain)
  {
    Pair pair(14);
    const Bytes event = KeyEventAfter({KeyEventName(pair.world.InceptionEvent())}, 7);
    SyncWorld::Require(
      1, pair.world.Ask(1, Encoding::BrokerToStore{Encoding::CommitEntries{
                             {Encoding::CommitKeyEvent{event}, Encoding::CommitSignatures{SignaturesOver(KeyEventName(event))}}}}));
    pair.world.NodeAt(0).refusedRecords.insert(KeyEventName(event));
    std::size_t fetchCount = 0;
    pair.world.NodeAt(0).rewriteAnswer = [&fetchCount](const Bytes&, Bytes _answer)
    {
      const auto read = Sync::ReadSyncAnswer(_answer);
      fetchCount += read && std::holds_alternative<Sync::RecordsFetched>(*read) ? 1 : 0;
      return _answer;
    };
    pair.Meet();
    pair.world.RunFor(10 * MINUTE);
    const auto index = pair.world.Index(0);
    Assert::IsFalse(index->HoldsRecord(KeyEventName(event)));
    // The rest came through all the same.
    Assert::IsTrue(index->FindObject(pair.object) != nullptr && index->FindObject(pair.object)->writes.size() == 3);
    Assert::AreEqual(std::size_t{1}, fetchCount, L"a refused record was fetched again");
    pair.RequireUp();
  }

  // The kind of an item is in its link, which its device signed. A store that says a change is a call, so that an
  // heir would pass over it, gives a chain whose signatures do not hold from that item on.
  TEST_METHOD(AnItemSaidToBeOfAnotherKindBreaksTheSignature)
  {
    SyncWorld world(41, 2);
    world.Cut(0, 1);
    world.StartAll();
    const Hash256 first = world.MustCreate(0);
    const Hash256 second = world.MustCreate(0);
    world.NodeAt(1).rewriteAnswer = SaidToBe(second, Encoding::LinkKind::Call);
    world.Cut(0, 1, false);
    world.RunFor(3 * MINUTE);
    {
      const auto index = world.Index(1);
      const ObjectStoreCore::HeldChain* chain = index->FindChain(world.NodeAt(0).device);
      Assert::IsTrue(chain == nullptr || chain->line.size() < 2, L"a link was kept under a kind its device did not sign");
      Assert::IsTrue(index->FindChange(second) == nullptr);
      // The links that follow from what was said are not the ones that were signed, which the round sees by itself.
      Assert::IsTrue(world.NodeAt(1).chainsShown.empty(), L"a stretch whose signature is over another link went to the broker");
    }
    // Told the truth, it takes everything.
    world.NodeAt(1).rewriteAnswer = nullptr;
    Assert::IsTrue(world.RunUntilSame(10 * MINUTE), world.Difference().c_str());
    Assert::IsTrue(world.Index(1)->FindChange(first) != nullptr && world.Index(1)->FindChange(second) != nullptr);
  }

  TEST_METHOD(ChainItemsWithoutASignatureThatHoldsAreNotKept)
  {
    SyncWorld world(15, 2);
    world.Cut(0, 1);
    world.StartAll();
    // The second device's store was given signatures that do not hold. Its own broker would not have done that, so
    // this is a device that is not what it says.
    Author& author = world.AuthorOf(1);
    const MadeChange creation = author.Create(Encoding::MergeMode{});
    const Bytes chunk = ChunkOf("content");
    SyncWorld::Require(1, world.Ask(1, Encoding::RuntimeToStore{Encoding::KeepChunk{.object = creation.name, .chunk = chunk}}));
    const FixtureEpoch epoch = author.Epoch(creation.name);
    SyncWorld::Require(
      1, world.Ask(1, Encoding::BrokerToStore{Encoding::CommitEntries{
                        {creation.entry, Encoding::CommitKeyRecord{.kind = Encoding::KeyRecordKind::Epoch, .record = epoch.record}}}}));
    const MadeChange write = author.Write(creation.name, {creation.name}, {ChunkName(chunk)}, epoch.name);
    SyncWorld::Require(1, world.Ask(1, Encoding::BrokerToStore{Encoding::CommitEntries{
                                         {write.entry, Encoding::CommitSignatures{ForgedSignaturesOver(write.link)}}}}));
    world.Cut(0, 1, false);
    world.RunFor(5 * MINUTE);
    {
      const auto index = world.Index(0);
      Assert::IsTrue(index->FindChain(world.NodeAt(1).device) == nullptr, L"unsigned items were kept");
      Assert::IsTrue(index->FindObject(creation.name) == nullptr);
      Assert::IsFalse(world.NodeAt(0).chainsShown.empty(), L"the broker was never asked");
    }
    // A signature that holds over a later link vouches for all before it.
    Assert::IsTrue(world.Write(1, creation.name));
    Assert::IsTrue(world.RunUntilSame(10 * MINUTE), world.Difference().c_str());
  }

  TEST_METHOD(OnlyWhatTheBrokerVouchesForIsKept)
  {
    Pair pair(16);
    pair.world.NodeAt(0).signedUpTo = [](const Encoding::TakeChain&, std::uint64_t _honest) { return std::min<std::uint64_t>(_honest, 3); };
    pair.Meet();
    pair.world.RunFor(5 * MINUTE);
    const auto index = pair.world.Index(0);
    const ObjectStoreCore::HeldChain* chain = index->FindChain(pair.world.NodeAt(1).device);
    // The creation, the record of the epoch and the first write.
    Assert::IsTrue(chain != nullptr && chain->entries.size() == 3, L"not exactly the three items the broker vouched for were kept");
    Assert::AreEqual(std::size_t{1}, index->FindObject(pair.object)->writes.size());
    pair.RequireUp();
    pair.RequireSameOnceHonest();
  }

  TEST_METHOD(AChangeThatIsNotTheChainsItemIsNotKept)
  {
    Pair pair(17);
    pair.world.NodeAt(0).rewriteAnswer = Rewriting<Sync::ChangesFetched>(
      [](Sync::ChangesFetched& _fetched)
      {
        for (Bytes& change : _fetched.changes)
        {
          change.back() ^= 1U;
        }
      });
    pair.Meet();
    pair.world.RunFor(3 * MINUTE);
    Assert::IsTrue(pair.world.Index(0)->FindObject(pair.object) == nullptr);
    pair.RequireUp();
    pair.RequireSameOnceHonest();
  }

  TEST_METHOD(AChangeThatStandsElsewhereThanTheChainSaysIsNotKept)
  {
    SyncWorld world(18, 2);
    world.Cut(0, 1);
    world.StartAll();
    // A device whose chain names its first change a second time, as its second item, and signs that.
    Author& author = world.AuthorOf(1);
    const MadeChange creation = author.Create(Encoding::MergeMode{});
    const Encoding::ChainEntry again{.number = 2, .kind = Encoding::LinkKind::Change, .item = creation.name, .previous = creation.link};
    const Hash256 link = ObjectStoreCore::LinkOf(author.Device(), again);
    SyncWorld::Require(1, world.Ask(1, Encoding::BrokerToStore{Encoding::CommitEntries{
                                         {creation.entry, Encoding::CommitLink{.device = author.Device(), .entry = again},
                                          Encoding::CommitSignatures{SignaturesOver(link)}}}}));
    world.Cut(0, 1, false);
    world.RunFor(5 * MINUTE);
    const auto index = world.Index(0);
    world.RequireWhole(0);
    Assert::IsFalse(world.NodeAt(0).storeExitStatus.has_value());
    // The change is the chain's first item, and is kept as that. Nothing is kept of a second item that it is not.
    const ObjectStoreCore::HeldChange* change = index->FindChange(creation.name);
    Assert::IsTrue(change == nullptr || change->number == 1);
    const ObjectStoreCore::HeldChain* chain = index->FindChain(world.NodeAt(1).device);
    Assert::IsTrue(chain == nullptr || !chain->entries.contains(2), L"a link was kept to a change that stands elsewhere");
  }

  TEST_METHOD(AnItemThatIsNotWhatItsNameSaysIsNotKept)
  {
    Pair pair(19);
    std::vector<Hash256> altered;
    pair.world.NodeAt(0).rewriteAnswer = Rewriting<Sync::ItemsFetched>(
      [&altered](Sync::ItemsFetched& _fetched)
      {
        for (Sync::FetchedPiece& piece : _fetched.pieces)
        {
          piece.bytes.front() ^= 1U;
          if (piece.kind == Sync::NeededKind::Chunk && piece.bytes.size() == piece.itemBytes)
          {
            altered.push_back(ChunkName(piece.bytes));
          }
        }
      });
    pair.Meet();
    pair.world.RunFor(3 * MINUTE);
    const auto index = pair.world.Index(0);
    // Not under the name that was asked for, and not under its own.
    for (const Hash256& chunk : altered)
    {
      Assert::IsTrue(index->FindItem(Encoding::ItemKind::Chunk, chunk) == nullptr, L"bytes nobody asked for were kept");
    }
    // The creation leads to no item, so it may be there. No version is: each needs a manifest and a chunk.
    Assert::IsTrue(index->FindObject(pair.object) == nullptr || index->FindObject(pair.object)->writes.empty());
    pair.RequireUp();
    pair.RequireSameOnceHonest();
  }

  TEST_METHOD(AnItemSaidToBeLongerThanItIsIsNotKept)
  {
    Pair pair(20);
    pair.world.NodeAt(0).rewriteAnswer = Rewriting<Sync::ItemsFetched>(
      [](Sync::ItemsFetched& _fetched)
      {
        for (Sync::FetchedPiece& piece : _fetched.pieces)
        {
          ++piece.itemBytes;
        }
      });
    pair.Meet();
    pair.world.RunFor(3 * MINUTE);
    const auto index = pair.world.Index(0);
    Assert::IsTrue(index->FindObject(pair.object) == nullptr || index->FindObject(pair.object)->writes.empty());
    pair.RequireUp();
    pair.RequireSameOnceHonest();
  }

  TEST_METHOD(AMessageThatDoesNotReadIsRefused)
  {
    SyncWorld world(21, 2);
    world.StartAll();
    const auto garbage =
      world.Ask(0, Encoding::BrokerToStore{Encoding::ServeSync{
                     .device = world.NodeAt(1).device, .message = Bytes(40, 0xa5), .scope = Encoding::EveryObject{}, .isBelieved = true}});
    Assert::IsTrue(garbage.has_value() && std::get<Encoding::BrokerToStoreAnswer>(*garbage).outcome != PCode::Outcome::Done);
    // A later version of sync is told that this one does not know it, and so is the one before it (ADR-130).
    for (const std::uint16_t version :
         {static_cast<std::uint16_t>(Sync::SYNC_VERSION + 1), static_cast<std::uint16_t>(Sync::SYNC_VERSION - 1)})
    {
      Bytes other = Written(Sync::WriteSyncRequest(Sync::ListRecords{.list = Sync::RecordList::KeyEvents, .start = 0, .before = {}}));
      other[0] = static_cast<std::uint8_t>(version);
      const auto unknown =
        world.Ask(0, Encoding::BrokerToStore{Encoding::ServeSync{
                       .device = world.NodeAt(1).device, .message = other, .scope = Encoding::EveryObject{}, .isBelieved = true}});
      Assert::IsTrue(unknown.has_value() &&
                     std::get<Encoding::BrokerToStoreAnswer>(*unknown).outcome == PCode::Outcome::UnsupportedVersion);
    }
    Assert::IsFalse(world.NodeAt(0).storeExitStatus.has_value());
  }
};

TEST_CLASS(SyncStateTests)
{
public:
  TEST_METHOD(ADeviceLacksAChangeUntilItsStoreSaysItHoldsIt)
  {
    SyncWorld world(31, 3);
    world.StartAll();
    const Hash256 object = world.MustCreate(0);
    Assert::IsTrue(world.RunUntilSame(60 * SECOND));
    world.SwitchOff(2);
    Assert::IsTrue(world.Write(0, object));
    Assert::IsTrue(world.Write(0, object));
    Assert::IsTrue(world.RunUntilHolds(1, object, 2, 60 * SECOND));
    world.RunFor(10 * SECOND);
    // The one that answered holds all three changes. The one that is off is taken to lack the two it can't have.
    Assert::IsTrue(world.MissingAt(0, object, 1) == std::uint64_t{0});
    Assert::IsTrue(world.MissingAt(0, object, 2) == std::uint64_t{2});
    // And the device that took them knows that the writer holds them.
    Assert::IsTrue(world.MissingAt(1, object, 0) == std::uint64_t{0});
    world.SwitchOn(2);
    Assert::IsTrue(world.RunUntilSame(5 * MINUTE));
    world.RunFor(10 * SECOND);
    Assert::IsTrue(world.MissingAt(0, object, 2) == std::uint64_t{0});
    // The runtime was told of both: that the object changed where it arrived, and that the count changed where it left.
    const auto told = [&world](std::size_t _node, const Encoding::StoreToRuntime& _notice)
    { return std::ranges::count(world.NodeAt(_node).notices, _notice) != 0; };
    Assert::IsTrue(told(2, Encoding::ObjectChanged{.object = object, .changeCount = 2}));
    Assert::IsTrue(told(0, Encoding::SyncStateChanged{.object = object}));
    Assert::IsFalse(told(0, Encoding::ObjectChanged{.object = object, .changeCount = 2}), L"a device was told of its own write");
  }

  TEST_METHOD(ADeviceTheStoreHasNotHeardFromLacksEverything)
  {
    SyncWorld world(32, 2);
    world.Cut(0, 1);
    world.StartAll();
    const Hash256 object = world.MustCreate(0);
    Assert::IsTrue(world.Write(0, object));
    const auto state = world.Ask(0, Encoding::RuntimeToStore{Encoding::ReadSyncState{
                                      .object = object, .devices = {world.NodeAt(1).device, Name(0x99), world.NodeAt(0).device}}});
    const auto* read = SyncWorld::ResultsOf<Encoding::SyncStateRead>(state);
    Assert::IsTrue(read != nullptr);
    Assert::IsTrue(*read == Encoding::SyncStateRead{.heldCount = 2, .missingCounts = {2, 2, 2}});
  }

  TEST_METHOD(WhatADeviceHeldIsForgottenWhenTheStoreStartsAgain)
  {
    SyncWorld world(33, 2);
    world.StartAll();
    const Hash256 object = world.MustCreate(0);
    Assert::IsTrue(world.RunUntilSame(60 * SECOND));
    world.RunFor(5 * SECOND);
    Assert::IsTrue(world.MissingAt(0, object, 1) == std::uint64_t{0});
    world.Cut(0, 1);
    world.SwitchOff(0);
    world.SwitchOn(0);
    // Until the other store says so again, the count is too high, which is the side it may err on.
    Assert::IsTrue(world.MissingAt(0, object, 1) == std::uint64_t{1});
    world.Cut(0, 1, false);
    world.RunFor(2 * MINUTE);
    Assert::IsTrue(world.MissingAt(0, object, 1) == std::uint64_t{0});
  }

  TEST_METHOD(WhatALockedDeviceStatesItHoldsIsNotKept)
  {
    // A locked device proved a key that whoever has the machine has too (ADR-144). It is sent what it lacks and gives
    // what it holds, and that it says it holds something counts for nothing: otherwise a thief states that the stolen
    // machine holds everything, and a cache device drops what is nowhere else (ADR-117).
    SyncWorld world(37, 2);
    world.NodeAt(1).isLocked = true;
    world.StartAll();
    const Hash256 object = world.MustCreate(0);
    Assert::IsTrue(world.Write(0, object));
    Assert::IsTrue(world.RunUntilSame(3 * MINUTE), L"a locked device was not sent what it lacks");
    world.RunFor(2 * MINUTE);
    Assert::IsTrue(world.MissingAt(0, object, 1) == std::uint64_t{2}, L"a locked device was believed to hold what it says");
    // It gives what it holds all the same: what it wrote before it was locked arrives, and proves itself.
    Assert::IsTrue(world.Write(1, object));
    Assert::IsTrue(world.RunUntilSame(3 * MINUTE), L"nothing was taken from a locked device");
    // The device it states to is believed by it as ever.
    Assert::IsTrue(world.MissingAt(1, object, 0) == std::uint64_t{0});
    // Unlocked, it proves a working key again, and its next statement counts.
    world.NodeAt(1).isLocked = false;
    world.RunFor(3 * MINUTE);
    Assert::IsTrue(world.MissingAt(0, object, 1) == std::uint64_t{0});
  }

  // How far a list was read, and what of it was set aside, is remembered from one round to the next. What a locked
  // device answered must not stand there when the device itself comes: the round with it would pass over a withdrawal
  // and still say that the log was read to its end (ADR-144).
  static void RequireNotHidden(std::uint64_t _seed, std::function<Bytes(const Bytes&, Bytes)> (*_lie)(const Hash256&, const Hash256&))
  {
    SyncWorld world(_seed, 2);
    world.Cut(0, 1);
    world.StartAll();
    const Encoding::Credential hidden = SomeCertificate(0x41);
    const Encoding::Credential known = SomeCertificate(0x42);
    for (const Encoding::Credential& credential : {hidden, known})
    {
      SyncWorld::Require(1, world.Ask(1, Encoding::BrokerToStore{Encoding::CommitEntries{
                                           {Encoding::CommitCredentials{Written(Encoding::WriteCredentials({.items = {credential}}))}}}}));
    }
    // Whoever has a copy of its standing key answers as the device, locked.
    world.NodeAt(1).isLocked = true;
    world.NodeAt(0).rewriteAnswer = _lie(Encoding::NameOf(hidden), Encoding::NameOf(known));
    world.Cut(0, 1, false);
    world.RunFor(3 * MINUTE);
    Assert::IsTrue(world.Index(0)->HoldsRecord(Encoding::NameOf(known)), L"no round went over the locked session");
    Assert::IsFalse(world.Index(0)->HoldsRecord(Encoding::NameOf(hidden)));
    // Then the device itself comes, and keeps the rules.
    world.NodeAt(1).isLocked = false;
    world.NodeAt(0).rewriteAnswer = nullptr;
    const std::uint64_t readBefore = world.NodeAt(0).logsReadCount;
    world.RunFor(10 * MINUTE);
    Assert::IsTrue(world.NodeAt(0).logsReadCount > readBefore, L"no round with the device itself read its log to the end");
    Assert::IsTrue(world.Index(0)->HoldsRecord(Encoding::NameOf(hidden)),
                   L"the device's log counts as read to its end, without the record a locked session hid");
  }

  TEST_METHOD(ReviewARecordALockedDeviceLeftOutOfItsListIsReadFromTheDeviceItself)
  {
    RequireNotHidden(61,
                     [](const Hash256& _hidden, const Hash256& _known)
                     {
                       return Rewriting<Sync::RecordsListed>([_hidden, _known](Sync::RecordsListed& _listed)
                                                             { std::ranges::replace(_listed.names, _hidden, _known); });
                     });
  }

  TEST_METHOD(ReviewARecordALockedDeviceGaveWithABrokenSignatureIsReadFromTheDeviceItself)
  {
    RequireNotHidden(62,
                     [](const Hash256& _hidden, const Hash256&)
                     {
                       return Rewriting<Sync::RecordsFetched>(
                         [_hidden](Sync::RecordsFetched& _fetched)
                         {
                           for (Sync::FetchedRecord& record : _fetched.records)
                           {
                             if (record.signatures == SignaturesOver(_hidden))
                             {
                               record.signatures = ForgedSignaturesOver(_hidden);
                             }
                           }
                         });
                     });
  }

  // While a store waits for a record it asked another device for, the same record can come another way: a device hands
  // the event to the broker, or a round with a third device brings it. What the first device then answers is of a
  // record that is held, and what is held keeps the signature it was checked with.
  TEST_METHOD(ReviewASignatureThatComesLateDoesNotReplaceTheOneThatIsHeld)
  {
    SyncWorld world(
      63, 2, {.delayFirstNanoseconds = SECOND, .delayLastNanoseconds = SECOND, .patienceNanoseconds = 20 * SECOND, .silentPerMillion = 0});
    world.Cut(0, 1);
    world.StartAll();
    const Bytes event = KeyEventAfter({KeyEventName(world.InceptionEvent())}, 7);
    const Hash256 name = KeyEventName(event);
    const Encoding::BrokerToStore commit{
      Encoding::CommitEntries{{Encoding::CommitKeyEvent{event}, Encoding::CommitSignatures{SignaturesOver(name)}}}};
    SyncWorld::Require(1, world.Ask(1, commit));
    world.NodeAt(0).rewriteAnswer = Rewriting<Sync::RecordsFetched>(
      [name](Sync::RecordsFetched& _fetched)
      {
        for (Sync::FetchedRecord& record : _fetched.records)
        {
          record.signatures = record.signatures == SignaturesOver(name) ? ForgedSignaturesOver(name) : record.signatures;
        }
      });
    world.Cut(0, 1, false);
    const auto isOnItsWay = [&world, &event]
    {
      return std::ranges::any_of(
        world.Letters(),
        [&event](const Letter& _letter)
        {
          const auto* carried = _letter.to == 0 && _letter.isAnswer && _letter.answer.results
                                  ? std::get_if<Encoding::SyncCarried>(&*_letter.answer.results)
                                  : nullptr;
          const auto answer = carried ? Sync::ReadSyncAnswer(carried->message) : std::unexpected(Encoding::EncodingFault::Truncated);
          const auto* fetched = answer ? std::get_if<Sync::RecordsFetched>(&*answer) : nullptr;
          return fetched != nullptr &&
                 std::ranges::any_of(fetched->records, [&event](const Sync::FetchedRecord& _record) { return _record.record == event; });
        });
    };
    for (int step = 0; step != 6000 && !isOnItsWay(); ++step)
    {
      world.RunFor(50 * MILLISECOND);
    }
    Assert::IsTrue(isOnItsWay(), L"the event was never fetched");
    // The broker of the first machine was handed the event meanwhile, checked it, and has the store keep it.
    world.NodeAt(0).knownKeyEvents.insert(name);
    SyncWorld::Require(0, world.Ask(0, commit));
    Assert::IsTrue(isOnItsWay(), L"the answer came before the event was kept");
    Assert::IsTrue(*world.Index(0)->FindSignatures(name) == SignaturesOver(name));
    world.RunFor(5 * SECOND);
    const auto index = world.Index(0);
    const auto* held = index->FindSignatures(name);
    Assert::IsTrue(held != nullptr && *held == SignaturesOver(name), L"a forged signature took the place of the one that was checked");
  }

  // The same of a chain that is shown again: a signature that is held over its last link stays.
  TEST_METHOD(ReviewAChainShownAgainDoesNotReplaceASignatureThatIsHeld)
  {
    SyncWorld world(64, 3);
    world.Cut(0, 1);
    world.Cut(0, 2);
    world.Cut(1, 2);
    world.StartAll();
    static_cast<void>(world.MustCreate(1));
    Author& author = world.AuthorOf(1);
    const Encoding::ChainPlace place{.number = author.Last().number + 1, .previous = author.Last().hash};
    const Bytes event = Written(Encoding::WriteKeyEvent(
      {.restsOn = {},
       .hadSeen = {},
       .body = Encoding::SuspendDevice{
         .signer = {.device = author.Device(), .certificate = Name(0x12)}, .place = place, .device = world.NodeAt(2).device, .cut = {}}}));
    const Hash256 link = Encoding::LinkOf(author.Device(), place, Encoding::LinkKind::KeyEvent, KeyEventName(event));
    SyncWorld::Require(1, world.Ask(1, Encoding::BrokerToStore{Encoding::CommitEntries{
                                         {Encoding::CommitKeyEvent{event}, Encoding::CommitSignatures{SignaturesOver(link)}}}}));
    // What the chain was shown to be signed before counts, whatever is shown now, so that the store is tested alone.
    std::uint64_t known = 0;
    world.NodeAt(0).signedUpTo = [&known](const Encoding::TakeChain& _shown, std::uint64_t _honest)
    {
      known = std::max(known, _honest);
      return std::min<std::uint64_t>(known, _shown.stretch.start.number + _shown.stretch.items.size());
    };
    bool wasHeldBack = false;
    world.NodeAt(0).rewriteAnswer = [&wasHeldBack, link](const Bytes&, Bytes _answer)
    {
      auto answer = Sync::ReadSyncAnswer(_answer);
      if (auto* changes = answer ? std::get_if<Sync::ChangesFetched>(&*answer) : nullptr; changes != nullptr && !wasHeldBack)
      {
        wasHeldBack = true;
        changes->changes.clear();
        return Sync::WriteSyncAnswer(*answer).value_or(_answer);
      }
      if (auto* compared = answer ? std::get_if<Sync::ChainsCompared>(&*answer) : nullptr; compared != nullptr && wasHeldBack)
      {
        for (Sync::Stretch& stretch : compared->stretches)
        {
          stretch.signatures = stretch.signatures == SignaturesOver(link) ? ForgedSignaturesOver(link) : stretch.signatures;
        }
        return Sync::WriteSyncAnswer(*answer).value_or(_answer);
      }
      return _answer;
    };
    world.Cut(0, 1, false);
    world.RunFor(10 * MINUTE);
    const auto index = world.Index(0);
    Assert::IsTrue(wasHeldBack && index->HoldsRecord(KeyEventName(event)), L"the suspension did not come");
    const auto* held = index->FindSignatures(link);
    Assert::IsTrue(held != nullptr && *held == SignaturesOver(link),
                   L"a forged signature of a chain took the place of the one the suspension was taken with");
  }

  TEST_METHOD(ALaterStatementReplacesTheOneBeforeIt)
  {
    // A device whose store was set back to an older state says less than it said before, and is taken at its word.
    SyncWorld world(36, 2);
    world.StartAll();
    const Hash256 object = world.MustCreate(0);
    Assert::IsTrue(world.Write(0, object));
    Assert::IsTrue(world.RunUntilSame(60 * SECOND));
    world.RunFor(10 * SECOND);
    Assert::IsTrue(world.MissingAt(0, object, 1) == std::uint64_t{0});
    world.SwitchOff(1);
    const auto index = world.Index(0);
    Sync::CompareChains stated{
      .keyEvents = {}, .credentials = {}, .chains = ObjectStoreCore::StateChains(*index, {}, ObjectStoreCore::SharedObjects::Everything())};
    for (Sync::RecordDigest* digest : {&stated.keyEvents, &stated.credentials})
    {
      *digest = {};
    }
    // What it holds of the writer's chain is not in what it states now.
    std::erase_if(stated.chains, [&world](const Sync::ChainStatement& _chain) { return _chain.device == world.NodeAt(0).device; });
    const auto served = world.Ask(0, Encoding::BrokerToStore{Encoding::ServeSync{.device = world.NodeAt(1).device,
                                                                                 .message = Written(Sync::WriteSyncRequest(stated)),
                                                                                 .scope = Encoding::EveryObject{},
                                                                                 .isBelieved = true}});
    Assert::IsTrue(SyncWorld::ResultsOf<Encoding::SyncServed>(served) != nullptr);
    Assert::IsTrue(world.MissingAt(0, object, 1) == std::uint64_t{2}, L"what a device no longer states was still counted as held");
  }

  TEST_METHOD(ADeviceThatHoldsTheLinkButNotTheChangeLacksIt)
  {
    // The second device is told that the writer's second change is nothing a store keeps, so it keeps the link alone.
    SyncWorld world(34, 2);
    world.Cut(0, 1);
    world.StartAll();
    const Hash256 first = world.MustCreate(0);
    const Hash256 second = world.MustCreate(0);
    // Two writes, with the record of their epoch between: a chain of five items, of which a store states the first.
    Assert::IsTrue(world.Write(0, first));
    Assert::IsTrue(world.Write(0, first));
    world.NodeAt(1).rewriteAnswer = Without(second);
    world.Cut(0, 1, false);
    world.RunFor(3 * MINUTE);
    {
      const auto index = world.Index(1);
      const ObjectStoreCore::HeldChain* chain = index->FindChain(world.NodeAt(0).device);
      Assert::IsTrue(chain != nullptr && chain->line.size() == 5, L"the second device did not take the chain");
      Assert::IsTrue(index->FindChange(second) == nullptr);
      Assert::IsTrue(index->FindObject(first) != nullptr && index->FindObject(first)->writes.size() == 2);
    }
    // Its chain is as long as the writer's, and it still lacks the object whose creation it was not given.
    Assert::IsTrue(world.MissingAt(0, second, 1) == std::uint64_t{1}, L"a device was counted as holding a change it has only the link of");
    // What stands above the gap is not counted either: too high is the side a count may err on.
    Assert::IsTrue(world.MissingAt(0, first, 1) == std::uint64_t{2});
    // Once it is told what the item is, it takes it.
    world.NodeAt(1).rewriteAnswer = nullptr;
    Assert::IsTrue(world.RunUntilSame(10 * MINUTE), world.Difference().c_str());
    world.RunFor(10 * SECOND);
    Assert::IsTrue(world.MissingAt(0, second, 1) == std::uint64_t{0});
    Assert::IsTrue(world.MissingAt(0, first, 1) == std::uint64_t{0});
  }

  TEST_METHOD(AChangeAboveWhatTheOtherHoldsWholeIsNotCountedAsHeld)
  {
    // A third device made eight objects. The listener lacks the fifth and the speaker the seventh, so each holds seven
    // of the chain's items: as many as the other, and not the same.
    SyncWorld world(35, 3);
    world.Cut(0, 1);
    world.Cut(0, 2);
    world.Cut(1, 2);
    world.StartAll();
    std::vector<Hash256> objects;
    for (int count = 0; count != 8; ++count)
    {
      objects.push_back(world.MustCreate(2));
    }
    world.NodeAt(0).rewriteAnswer = Without(objects[4]);
    world.NodeAt(1).rewriteAnswer = Without(objects[6]);
    world.Cut(0, 2, false);
    world.Cut(1, 2, false);
    world.RunFor(3 * MINUTE);
    Assert::IsTrue(world.Index(0)->FindChange(objects[4]) == nullptr && world.Index(0)->FindChange(objects[6]) != nullptr);
    Assert::IsTrue(world.Index(1)->FindChange(objects[6]) == nullptr && world.Index(1)->FindChange(objects[4]) != nullptr);
    Assert::AreEqual(std::size_t{8}, world.Index(0)->FindChain(world.NodeAt(2).device)->line.size());
    Assert::AreEqual(std::size_t{8}, world.Index(1)->FindChain(world.NodeAt(2).device)->line.size());
    // Now the two hear each other, and the writer is gone.
    world.SwitchOff(2);
    world.Cut(0, 1, false);
    world.RunFor(3 * MINUTE);
    // The speaker lacks the seventh item, whatever the counts say.
    Assert::IsTrue(world.MissingAt(0, objects[6], 1) == std::uint64_t{1}, L"a change the other device lacks was counted as held");
    // Up to the fourth item the two hold the same, and that much is counted.
    Assert::IsTrue(world.MissingAt(0, objects[3], 1) == std::uint64_t{0});
    // And the other way round.
    Assert::IsTrue(world.MissingAt(1, objects[4], 0) == std::uint64_t{1});
    Assert::IsTrue(world.MissingAt(1, objects[3], 0) == std::uint64_t{0});
    // Each gave the other what it lacked, once neither is told otherwise.
    world.NodeAt(0).rewriteAnswer = nullptr;
    world.NodeAt(1).rewriteAnswer = nullptr;
    world.RunFor(5 * MINUTE);
    Assert::IsTrue(world.Index(0)->FindChange(objects[4]) != nullptr && world.Index(1)->FindChange(objects[6]) != nullptr);
    Assert::IsTrue(world.MissingAt(0, objects[6], 1) == std::uint64_t{0});
  }
};

namespace
{

/// Rewrites what a store answers to a fetch of items, as a store would answer that gave these versions' content up for
/// good and holds `_standsFor` whole in their place (ADR-130). The chunks in `_withheld` are not given either, and
/// nothing is said of them.
[[nodiscard]] std::function<Bytes(const Bytes&, Bytes)> AnswerGivenUp(std::set<Hash256> _old, Hash256 _standsFor,
                                                                      std::set<Hash256> _withheld = {})
{
  return [old = std::move(_old), _standsFor, withheld = std::move(_withheld)](const Bytes& _question, Bytes _answer)
  {
    const auto asked = Sync::ReadSyncRequest(_question);
    auto answer = Sync::ReadSyncAnswer(_answer);
    const auto* items = asked ? std::get_if<Sync::FetchItems>(&*asked) : nullptr;
    auto* fetched = answer ? std::get_if<Sync::ItemsFetched>(&*answer) : nullptr;
    if (items == nullptr || fetched == nullptr)
    {
      return _answer;
    }
    std::set<Hash256> named;
    for (const Sync::WantedPiece& wanted : items->wanted)
    {
      if (wanted.kind == Sync::NeededKind::Chunk && old.contains(wanted.change))
      {
        named.insert(wanted.change);
      }
    }
    std::erase_if(fetched->pieces, [&old, &withheld](const Sync::FetchedPiece& _piece)
                  { return _piece.kind == Sync::NeededKind::Chunk && (old.contains(_piece.change) || withheld.contains(_piece.change)); });
    fetched->givenUp.clear();
    for (const Hash256& change : named)
    {
      fetched->givenUp.push_back({.change = change, .standsFor = _standsFor});
    }
    return Written(Sync::WriteSyncAnswer(*answer));
  };
}

/// Rewrites what a store answers to a fetch of items, as a broker answers it in a lost device's place from a backup that
/// lacks the chunks of these versions (ADR-083).
[[nodiscard]] std::function<Bytes(const Bytes&, Bytes)> AnswerNotInBackup(std::set<Hash256> _lacking)
{
  return [lacking = std::move(_lacking)](const Bytes& _question, Bytes _answer)
  {
    const auto asked = Sync::ReadSyncRequest(_question);
    auto answer = Sync::ReadSyncAnswer(_answer);
    const auto* items = asked ? std::get_if<Sync::FetchItems>(&*asked) : nullptr;
    auto* fetched = answer ? std::get_if<Sync::ItemsFetched>(&*answer) : nullptr;
    if (items == nullptr || fetched == nullptr)
    {
      return _answer;
    }
    std::set<Hash256> named;
    for (const Sync::WantedPiece& wanted : items->wanted)
    {
      if (wanted.kind == Sync::NeededKind::Chunk && lacking.contains(wanted.change))
      {
        named.insert(wanted.change);
      }
    }
    std::erase_if(fetched->pieces, [&lacking](const Sync::FetchedPiece& _piece)
                  { return _piece.kind == Sync::NeededKind::Chunk && lacking.contains(_piece.change); });
    fetched->notInBackup.assign(named.begin(), named.end());
    return Written(Sync::WriteSyncAnswer(*answer));
  };
}

/// The changes of which a backup of this store says that it holds them without content. It names every change that is
/// here as held in one way or the other.
[[nodiscard]] std::set<Hash256> SaidWithoutContent(const ObjectStoreCore::StoreIndex& _index)
{
  std::set<Hash256> said;
  ObjectStoreCore::ItemReading reading;
  Encoding::BackupCursor from;
  for (bool isLast = false; !isLast;)
  {
    const auto part = std::get<Encoding::BackupPart>(ObjectStoreCore::AnswerForBackup(_index, Encoding::AskBackupPart{from}, reading));
    for (const Bytes& bytes : part.records)
    {
      const auto record = Encoding::ReadBackupRecord(bytes);
      const auto* chain = record ? std::get_if<Encoding::BackedChain>(&*record) : nullptr;
      for (const Encoding::BackedLink& link : chain != nullptr ? chain->items : std::vector<Encoding::BackedLink>{})
      {
        if (link.kind == Encoding::LinkKind::Change)
        {
          Assert::IsTrue((link.held != Encoding::BackedAs::NotHeld) == (_index.FindChange(link.name) != nullptr));
        }
        if (link.held == Encoding::BackedAs::HeldWithoutContent)
        {
          said.insert(link.name);
        }
      }
    }
    from = part.next;
    isLast = part.isLast;
  }
  return said;
}

/// Takes a version's chunks out of a store that notes nothing of it, as a disk that lost them.
void LoseContent(ObjectStoreCore::StoreIndex& _index, const Hash256& _version)
{
  const Hash256 name = _index.FindChange(_version)->manifest.value_or(Hash256{});
  _index.TakeCommit({.parts = {ObjectStoreCore::DroppedChunks{.names = _index.FindManifest(name)->chunks}}});
}

/// Two home devices and an app's value that the first decides. The second holds its first version, and is then away
/// while the first writes five more.
struct AwayFromAValue
{
  explicit AwayFromAValue(std::uint64_t _seed, const ObjectStoreCore::HistoryRule& _history = {})
    : world(_seed, 2, {}, ObjectStoreCore::HELD_BYTES_MAX, {}, {}, _history)
  {
    world.StartAll();
    object = world.MustCreateValue(0);
    Assert::IsTrue(world.Write(0, object));
    Assert::IsTrue(world.RunUntilHolds(1, object, 1, 5 * MINUTE));
    world.Cut(0, 1);
    for (std::size_t round = 0; round != 5; ++round)
    {
      Assert::IsTrue(world.Write(0, object));
    }
    writes = world.Index(0)->FindObject(object)->writes;
    Assert::AreEqual(std::size_t{6}, writes.size());
    old = {writes.begin() + 1, writes.begin() + 5};
  }

  /// Whether a version is on the second device with every chunk it names.
  [[nodiscard]] static bool IsWhole(const ObjectStoreCore::StoreIndex& _index, const Hash256& _version)
  {
    const ObjectStoreCore::HeldChange* change = _index.FindChange(_version);
    const ObjectStoreCore::HeldManifest* manifest =
      change == nullptr || !change->manifest ? nullptr : _index.FindManifest(change->manifest.value_or(Hash256{}));
    return manifest != nullptr && !manifest->chunks.empty() &&
           std::ranges::all_of(manifest->chunks,
                               [&_index](const Hash256& _chunk) { return _index.FindItem(Encoding::ItemKind::Chunk, _chunk) != nullptr; });
  }

  SyncWorld world;
  Hash256 object{};
  std::vector<Hash256> writes; // the six versions, in their order
  std::set<Hash256> old;       // the second to the fifth
};

} // namespace

TEST_CLASS(VersionsWithoutContentTests)
{
public:
  TEST_METHOD(VersionsThatAnotherDeviceGaveUpAreTakenInOneStepWithALaterOneThatIsWhole)
  {
    AwayFromAValue away(71);
    SyncWorld& world = away.world;
    world.NodeAt(1).rewriteAnswer = AnswerGivenUp(away.old, away.writes.back());
    world.Cut(0, 1, false);
    // Whenever the power might go, the value on the second device is the one it had or the newest: never a version
    // without content.
    bool hasArrived = false;
    for (std::uint32_t step = 0; step != 2400 && !hasArrived; ++step)
    {
      world.RunFor(SECOND / 8);
      const auto index = world.Index(1);
      const std::set<Hash256>& heads = index->FindObject(away.object)->heads;
      Assert::IsTrue(heads == std::set{away.writes.front()} || heads == std::set{away.writes.back()},
                     L"the value passed through a version that has no content here");
      Assert::IsTrue(AwayFromAValue::IsWhole(*index, *heads.begin()), L"the value is not whole here");
      hasArrived = index->FindObject(away.object)->writes.size() == away.writes.size();
    }
    Assert::IsTrue(hasArrived, L"the versions did not arrive");

    const auto index = world.Index(1);
    Assert::IsTrue(index->FindObject(away.object)->writes == away.writes);
    for (const Hash256& version : away.old)
    {
      const ObjectStoreCore::HeldVersionNotes* noted = index->FindVersionNotes(version);
      Assert::IsTrue(noted != nullptr && noted->content == ObjectStoreCore::VersionContent::WithoutContent);
      Assert::IsFalse(AwayFromAValue::IsWhole(*index, version));
    }
    Assert::IsNull(index->FindVersionNotes(away.writes.back()));
    // It vouches for no content of them, so that no cache device lets any go on its word.
    const auto spans = ObjectStoreCore::SpansWithoutContent(*index);
    const auto ofWriter = spans.find(world.NodeAt(0).device);
    Assert::IsTrue(ofWriter != spans.end() && !ofWriter->second.empty());
    for (const Hash256& version : away.old)
    {
      const std::uint64_t number = index->FindChange(version)->number;
      Assert::IsTrue(std::ranges::any_of(ofWriter->second, [number](const Sync::NumberSpan& _span)
                                         { return _span.first <= number && number <= _span.last; }));
    }
    // A backup takes them as complete: nothing more of them comes from this store, and the value is whole.
    ObjectStoreCore::ItemReading reading;
    const Encoding::AskBackupHeld every{.changes = away.writes, .records = {}};
    Assert::IsTrue(std::get<Encoding::BackupHeld>(ObjectStoreCore::AnswerForBackup(*index, every, reading)).missingCount == 0,
                   L"a backup would wait for content that was given up");
    // An heir's start: the writer's chain is held up to before the first version without content, or through the
    // newest where the broker admits that one, which is named for it. Below the newest there is nothing to count them by.
    const auto heldThrough = [&world](std::uint64_t _upTo)
    {
      const auto answer = world.Ask(1, Encoding::BrokerToStore{Encoding::ReadHeldThrough{.device = world.NodeAt(0).device, .upTo = _upTo}});
      const auto* ofBroker = answer ? std::get_if<Encoding::BrokerToStoreAnswer>(&*answer) : nullptr;
      const auto* read = ofBroker != nullptr && ofBroker->results ? std::get_if<Encoding::HeldThroughRead>(&*ofBroker->results) : nullptr;
      Assert::IsNotNull(read, L"the store did not say how far it holds the chain");
      return read == nullptr ? Encoding::HeldThroughRead{} : *read;
    };
    const std::uint64_t firstOld = index->FindChange(away.writes[1])->number;
    const std::uint64_t newest = index->FindChange(away.writes.back())->number;
    const Encoding::HeldThroughRead all = heldThrough(newest);
    Assert::AreEqual(firstOld - 1, all.through.number);
    Assert::AreEqual(newest, all.throughWithLater.number);
    Assert::IsTrue(all.later == std::vector<Bytes>{index->FindChange(away.writes.back())->bytes});
    const Encoding::HeldThroughRead below = heldThrough(newest - 1);
    Assert::AreEqual(firstOld - 1, below.through.number);
    Assert::IsTrue(below.throughWithLater == below.through && below.later.empty());
    // And it is a store that opens again.
    world.SwitchOff(1);
    Assert::IsFalse(world.NodeAt(1).storeExitStatus.has_value());
  }

  TEST_METHOD(OldVersionsThatABackupLacksAreTakenWithoutContentAndCountedApart)
  {
    AwayFromAValue away(83, {.isDroppingOn = true});
    SyncWorld& world = away.world;
    world.NodeAt(1).rewriteAnswer = AnswerNotInBackup(away.old);
    world.Cut(0, 1, false);
    Assert::IsTrue(world.RunUntilHolds(1, away.object, away.writes.size(), 10 * MINUTE), L"the versions did not arrive");
    const auto index = world.Index(1);
    Assert::IsTrue(index->FindObject(away.object)->heads == std::set{away.writes.back()});
    Assert::IsTrue(AwayFromAValue::IsWhole(*index, away.writes.back()));
    // None is missing, and those without content are named, once each, also where one is asked about twice.
    ObjectStoreCore::ItemReading reading;
    Encoding::AskBackupHeld every{.changes = away.writes, .records = {}};
    every.changes.push_back(away.writes[2]);
    const auto held = std::get<Encoding::BackupHeld>(ObjectStoreCore::AnswerForBackup(*index, every, reading));
    Assert::AreEqual(0U, held.missingCount);
    Assert::IsTrue(held.withoutContent == std::vector<Hash256>(away.old.begin(), away.old.end()));
    // Its own backup says the same of them, and of no other. The value's content is gone in one copy and an old version's
    // in the other: then they are held, and a restore finds what is missing.
    Assert::IsTrue(SaidWithoutContent(*index) == away.old);
    const auto valueLost = world.Index(1);
    LoseContent(*valueLost, away.writes.back());
    Assert::IsTrue(SaidWithoutContent(*valueLost).empty(), L"an old version goes for nothing where the value is not whole");
    const auto firstLost = world.Index(1);
    LoseContent(*firstLost, away.writes.front());
    Assert::IsFalse(AwayFromAValue::IsWhole(*firstLost, away.writes.front()));
    Assert::IsTrue(SaidWithoutContent(*firstLost) == away.old, L"a chunk that was lost is called content that was let go");
    Assert::IsFalse(world.NodeAt(1).storeExitStatus.has_value());
  }

  TEST_METHOD(WhileNothingIsDroppedAnOldVersionThatABackupLacksIsMissing)
  {
    // No device lets old versions go, so whoever runs the node withholds them or lost them.
    AwayFromAValue away(86, {.isDroppingOn = false});
    SyncWorld& world = away.world;
    world.NodeAt(1).rewriteAnswer = AnswerNotInBackup(away.old);
    world.Cut(0, 1, false);
    world.RunFor(5 * MINUTE);
    const auto index = world.Index(1);
    Assert::IsTrue(index->FindObject(away.object)->heads == std::set{away.writes.front()});
    Assert::IsTrue(index->VersionNotes().empty(), L"a version was taken without content where nothing is dropped");
    ObjectStoreCore::ItemReading reading;
    const Encoding::AskBackupHeld every{.changes = away.writes, .records = {}};
    const auto held = std::get<Encoding::BackupHeld>(ObjectStoreCore::AnswerForBackup(*index, every, reading));
    Assert::IsTrue(held.missingCount != 0 && held.withoutContent.empty());
    // Once the content comes, so does everything.
    world.NodeAt(1).rewriteAnswer = {};
    Assert::IsTrue(world.RunUntilHolds(1, away.object, away.writes.size(), 10 * MINUTE));
    Assert::IsTrue(world.Index(1)->VersionNotes().empty());
  }

  TEST_METHOD(AValueThatABackupLacksIsMissingAndNoOldVersion)
  {
    // The newest is not in the backup either, so nothing stands for the old ones: the value stays what it was, and
    // what a manifest names is not here. The backup is then not whole.
    AwayFromAValue away(84, {.isDroppingOn = true});
    SyncWorld& world = away.world;
    std::set<Hash256> lacking = away.old;
    lacking.insert(away.writes.back());
    world.NodeAt(1).rewriteAnswer = AnswerNotInBackup(lacking);
    world.Cut(0, 1, false);
    world.RunFor(5 * MINUTE);
    const auto index = world.Index(1);
    Assert::IsTrue(index->FindObject(away.object)->heads == std::set{away.writes.front()});
    Assert::IsTrue(index->VersionNotes().empty());
    ObjectStoreCore::ItemReading reading;
    const Encoding::AskBackupHeld every{.changes = away.writes, .records = {}};
    const auto held = std::get<Encoding::BackupHeld>(ObjectStoreCore::AnswerForBackup(*index, every, reading));
    Assert::AreEqual(5U, held.missingCount);
    Assert::IsTrue(held.withoutContent.empty());
    Assert::IsFalse(world.NodeAt(1).storeExitStatus.has_value());
  }

  TEST_METHOD(OfAnObjectThatKeepsEverythingWhatABackupLacksIsMissing)
  {
    SyncWorld world(85, 2, {}, ObjectStoreCore::HELD_BYTES_MAX, {}, {}, {.isDroppingOn = true});
    world.StartAll();
    const Hash256 object = world.MustCreate(0);
    Assert::IsTrue(world.Write(0, object));
    Assert::IsTrue(world.RunUntilHolds(1, object, 1, 5 * MINUTE));
    world.Cut(0, 1);
    for (std::size_t round = 0; round != 3; ++round)
    {
      Assert::IsTrue(world.Write(0, object));
    }
    const std::vector<Hash256> writes = world.Index(0)->FindObject(object)->writes;
    world.NodeAt(1).rewriteAnswer = AnswerNotInBackup({writes[2]});
    world.Cut(0, 1, false);
    world.RunFor(5 * MINUTE);
    // Nothing is taken without its content. What comes before the one that is missing is here.
    const auto index = world.Index(1);
    Assert::IsTrue(index->FindChange(writes[1]) != nullptr, L"the round ended before what the backup does hold");
    Assert::IsNull(index->FindChange(writes[2]));
    Assert::IsTrue(index->VersionNotes().empty());
    ObjectStoreCore::ItemReading reading;
    const Encoding::AskBackupHeld every{.changes = writes, .records = {}};
    const auto held = std::get<Encoding::BackupHeld>(ObjectStoreCore::AnswerForBackup(*index, every, reading));
    Assert::IsTrue(held.missingCount != 0 && held.withoutContent.empty());
    // Once the content comes, so does everything.
    world.NodeAt(1).rewriteAnswer = {};
    Assert::IsTrue(world.RunUntilHolds(1, object, writes.size(), 10 * MINUTE));
    Assert::IsFalse(world.NodeAt(1).storeExitStatus.has_value());
  }

  TEST_METHOD(WithNoLaterVersionThatIsWholeTheOldValueStays)
  {
    // The other store says that the versions are given up, and never gives the chunks of the one it names for them.
    AwayFromAValue away(72);
    SyncWorld& world = away.world;
    world.NodeAt(1).rewriteAnswer = AnswerGivenUp(away.old, away.writes.back(), {away.writes.back()});
    world.Cut(0, 1, false);
    world.RunFor(5 * MINUTE);
    const auto index = world.Index(1);
    Assert::IsTrue(index->FindObject(away.object)->heads == std::set{away.writes.front()});
    Assert::IsTrue(AwayFromAValue::IsWhole(*index, away.writes.front()));
    Assert::IsTrue(index->VersionNotes().empty(), L"a version was taken without content, and nothing stands for it here");
    for (const Hash256& version : away.old)
    {
      Assert::IsNull(index->FindChange(version));
    }
    Assert::IsFalse(world.NodeAt(1).storeExitStatus.has_value());

    // Once the chunks come, so does everything.
    world.NodeAt(1).rewriteAnswer = AnswerGivenUp(away.old, away.writes.back());
    Assert::IsTrue(world.RunUntilHolds(1, away.object, away.writes.size(), 10 * MINUTE));
    Assert::IsTrue(AwayFromAValue::IsWhole(*world.Index(1), away.writes.back()));
  }

  TEST_METHOD(TheVersionThatAStoreNamesForAGivenUpOneIsNoReasonToTakeIt)
  {
    // A store that lies names the version that is here and whole, for the one that follows it, and gives nothing of
    // the later ones. Were its word taken, the value here would be a version without content.
    AwayFromAValue away(74);
    SyncWorld& world = away.world;
    const std::set<Hash256> later(away.writes.begin() + 2, away.writes.end());
    world.NodeAt(1).rewriteAnswer = AnswerGivenUp({away.writes[1]}, away.writes.front(), later);
    world.Cut(0, 1, false);
    world.RunFor(5 * MINUTE);
    const auto index = world.Index(1);
    Assert::IsTrue(index->FindObject(away.object)->heads == std::set{away.writes.front()});
    Assert::IsNull(index->FindChange(away.writes[1]), L"a version was taken without content on the word of the other store");
    Assert::IsTrue(index->VersionNotes().empty());
    Assert::IsFalse(world.NodeAt(1).storeExitStatus.has_value());
  }

  TEST_METHOD(AWriteThatDoesNotCountForTheOrderClosesNothing)
  {
    // The second device is told that it is the writer's heir from the fifth version on, so the sixth is no part of the
    // order here. A store that says the four between are given up and sends the sixth whole would, were that one taken
    // as the later version, leave the fifth as the value, with nothing in it.
    AwayFromAValue away(78);
    SyncWorld& world = away.world;
    const std::uint64_t start = world.Index(0)->FindChange(away.writes[4])->number;
    SyncWorld::Require(1, world.Ask(1, Encoding::BrokerToStore{Encoding::StateHeirs{
                                         .self = world.NodeAt(1).device,
                                         .heirs = {{.device = world.NodeAt(0).device, .heir = world.NodeAt(1).device, .start = start}}}}));
    world.NodeAt(1).rewriteAnswer = AnswerGivenUp(away.old, away.writes.back());
    world.Cut(0, 1, false);
    world.RunFor(5 * MINUTE);
    const auto index = world.Index(1);
    Assert::IsTrue(index->FindObject(away.object)->heads == std::set{away.writes.front()}, L"the value is no longer the one it had");
    Assert::IsTrue(index->VersionNotes().empty(), L"versions were taken without content with a write that is not the value");
    Assert::IsFalse(world.NodeAt(1).storeExitStatus.has_value());
  }

  TEST_METHOD(ReviewALockedDeviceThatSaysAVersionIsGivenUpCostsNoContentThatAnotherDeviceKept)
  {
    // Behind a locked device's session there may be a thief (ADR-144), who says that old versions are given up.
    SyncWorld world(83, 3);
    world.StartAll();
    const Hash256 object = world.MustCreateValue(0);
    Assert::IsTrue(world.Write(0, object));
    Assert::IsTrue(world.RunUntilHolds(1, object, 1, 5 * MINUTE));
    world.Cut(0, 1);
    world.Cut(1, 2);
    for (std::size_t round = 0; round != 5; ++round)
    {
      Assert::IsTrue(world.Write(0, object));
    }
    Assert::IsTrue(world.RunUntilHolds(2, object, 6, 10 * MINUTE));
    const std::vector<Hash256> writes = world.Index(0)->FindObject(object)->writes;
    SyncWorld::Require(1, world.Ask(1, Encoding::RuntimeToStore{Encoding::StatePinned{}})); // as a runtime does when it starts
    world.NodeAt(0).isLocked = true;
    world.NodeAt(1).rewriteAnswer = AnswerGivenUp({writes.begin() + 1, writes.begin() + 5}, writes.back());
    world.Cut(0, 1, false);
    world.RunFor(5 * MINUTE);
    // A backup made now goes by that word: this device held them without content.
    const std::set<Hash256> old(writes.begin() + 1, writes.begin() + 5);
    Assert::IsTrue(SaidWithoutContent(*world.Index(1)) == old);
    // The thief is gone, and the device that kept everything is back.
    world.SwitchOff(0);
    world.NodeAt(1).rewriteAnswer = nullptr;
    world.Cut(1, 2, false);
    world.RunFor(20 * MINUTE);
    for (const Hash256& version : writes)
    {
      Assert::IsTrue(AwayFromAValue::IsWhole(*world.Index(1), version), L"content that another device kept never came");
    }
    // So the next backup takes the word back, and a restore from it misses what is not there.
    Assert::IsTrue(SaidWithoutContent(*world.Index(1)).empty(), L"the backup still says that the content was let go");
  }

  TEST_METHOD(WhatOnlyALockedDeviceKeptComesOnceItIsUnlocked)
  {
    // As above, and no other device has the content. It is away while whoever has the locked device says that it was
    // given up, and comes from the device itself when that is its owner's again.
    AwayFromAValue away(89);
    SyncWorld& world = away.world;
    SyncWorld::Require(1, world.Ask(1, Encoding::RuntimeToStore{Encoding::StatePinned{}}));
    world.NodeAt(0).isLocked = true;
    world.NodeAt(1).rewriteAnswer = AnswerGivenUp(away.old, away.writes.back());
    world.Cut(0, 1, false);
    world.RunFor(20 * MINUTE);
    Assert::IsTrue(SaidWithoutContent(*world.Index(1)) == away.old);
    Assert::IsTrue(AwayFromAValue::IsWhole(*world.Index(1), away.writes.back()), L"the value is not whole here");
    world.NodeAt(0).isLocked = false;
    world.NodeAt(1).rewriteAnswer = nullptr;
    world.RunFor(20 * MINUTE);
    for (const Hash256& version : away.writes)
    {
      Assert::IsTrue(AwayFromAValue::IsWhole(*world.Index(1), version), L"content that the unlocked device holds never came");
    }
    Assert::IsTrue(SaidWithoutContent(*world.Index(1)).empty());
  }

  TEST_METHOD(WhatWasHeldBackAndCameWholeFromAnotherDeviceIsNotNotedAsWithoutContent)
  {
    // The writer says its four old versions are given up and never gives the newest, so they are held back. A third
    // device that kept everything brings all of them whole. The writer's next round must not write over that.
    SyncWorld world(79, 3);
    world.StartAll();
    const Hash256 object = world.MustCreateValue(0);
    Assert::IsTrue(world.Write(0, object));
    Assert::IsTrue(world.RunUntilHolds(1, object, 1, 5 * MINUTE));
    world.Cut(0, 1);
    world.Cut(1, 2);
    for (std::size_t round = 0; round != 5; ++round)
    {
      Assert::IsTrue(world.Write(0, object));
    }
    Assert::IsTrue(world.RunUntilHolds(2, object, 6, 10 * MINUTE));
    const std::vector<Hash256> writes = world.Index(0)->FindObject(object)->writes;
    const std::set<Hash256> old(writes.begin() + 1, writes.begin() + 5);
    world.NodeAt(1).rewriteAnswer = AnswerGivenUp(old, writes.back(), {writes.back()});
    world.Cut(0, 1, false);
    world.RunFor(3 * MINUTE);
    Assert::AreEqual(std::size_t{1}, world.Index(1)->FindObject(object)->writes.size());
    world.Cut(0, 1);
    world.NodeAt(1).rewriteAnswer = {}; // the third device answers as it is
    world.Cut(1, 2, false);
    Assert::IsTrue(world.RunUntilHolds(1, object, 6, 10 * MINUTE));
    // The writer goes on, and still says that the old ones are given up.
    world.Cut(1, 2);
    Assert::IsTrue(world.Write(0, object));
    world.NodeAt(1).rewriteAnswer = AnswerGivenUp(old, writes.back());
    world.Cut(0, 1, false);
    Assert::IsTrue(world.RunUntilHolds(1, object, 7, 10 * MINUTE));
    const auto index = world.Index(1);
    Assert::IsTrue(index->VersionNotes().empty(), L"versions that are whole here were noted as without content");
    for (const Hash256& version : old)
    {
      Assert::IsTrue(AwayFromAValue::IsWhole(*index, version));
    }
    Assert::IsTrue(ObjectStoreCore::SpansWithoutContent(*index).empty());
  }

  TEST_METHOD(ContentThatAnotherDeviceKeptIsFetchedAndNotedAsHere)
  {
    // The second device takes four old versions without content from the writer, which gave them up. A third device
    // kept everything. Once the second meets it, the content comes after all, and the versions count as whole again.
    SyncWorld world(81, 3);
    world.StartAll();
    const Hash256 object = world.MustCreateValue(0);
    Assert::IsTrue(world.Write(0, object));
    Assert::IsTrue(world.RunUntilHolds(1, object, 1, 5 * MINUTE));
    world.Cut(0, 1);
    world.Cut(1, 2);
    for (std::size_t round = 0; round != 5; ++round)
    {
      Assert::IsTrue(world.Write(0, object));
    }
    Assert::IsTrue(world.RunUntilHolds(2, object, 6, 10 * MINUTE));
    const std::vector<Hash256> writes = world.Index(0)->FindObject(object)->writes;
    const std::set<Hash256> old(writes.begin() + 1, writes.begin() + 5);
    SyncWorld::Require(1, world.Ask(1, Encoding::RuntimeToStore{Encoding::StatePinned{}})); // as a runtime does when it starts
    world.NodeAt(1).rewriteAnswer = AnswerGivenUp(old, writes.back());
    world.Cut(0, 1, false);
    Assert::IsTrue(world.RunUntilHolds(1, object, 6, 10 * MINUTE));
    world.RunFor(MINUTE);
    for (const Hash256& version : old)
    {
      Assert::IsTrue(world.Index(1)->LacksContent(version), L"the writer gave nothing of it, and it is here");
    }
    Assert::IsFalse(ObjectStoreCore::SpansWithoutContent(*world.Index(1)).empty());

    world.Cut(0, 1);
    world.NodeAt(1).rewriteAnswer = {};
    world.Cut(1, 2, false);
    world.RunFor(10 * MINUTE);
    const auto index = world.Index(1);
    for (const Hash256& version : old)
    {
      Assert::IsTrue(AwayFromAValue::IsWhole(*index, version), L"a device that kept the content was met, and it did not come");
      const ObjectStoreCore::HeldVersionNotes* noted = index->FindVersionNotes(version);
      Assert::IsTrue(noted == nullptr || noted->content == ObjectStoreCore::VersionContent::Here,
                     L"the content is here, and the version is still noted as without it");
    }
    Assert::IsTrue(ObjectStoreCore::SpansWithoutContent(*index).empty());
    // It is in the store's records, and so it is after a start.
    world.SwitchOff(1);
    world.SwitchOn(1);
    world.RunFor(MINUTE);
    for (const Hash256& version : old)
    {
      const ObjectStoreCore::HeldVersionNotes* noted = world.Index(1)->FindVersionNotes(version);
      Assert::IsTrue(noted == nullptr || noted->content == ObjectStoreCore::VersionContent::Here);
    }
  }

  TEST_METHOD(ContentThatNobodyKeptDoesNotStandInTheWayOfContentThatSomebodyKept)
  {
    // Two large old versions are kept by nobody: the third device took them without content as well. Three small ones
    // it kept. The second device asks for more chunks than it asks for at once, and must get to the small ones.
    SyncWorld world(83, 3);
    world.StartAll();
    const Hash256 object = world.MustCreateValue(0);
    Assert::IsTrue(world.Write(0, object));
    Assert::IsTrue(world.RunUntilHolds(1, object, 1, 5 * MINUTE));
    Assert::IsTrue(world.RunUntilHolds(2, object, 1, 5 * MINUTE));
    world.Cut(0, 1);
    world.Cut(1, 2);
    world.Cut(0, 2);
    const std::size_t largeChunkCount = ObjectStoreCore::KEEPING_FETCH_MAX + 44;
    for (std::size_t large = 0; large != 2; ++large)
    {
      std::vector<Bytes> chunks;
      for (std::size_t chunk = 0; chunk != largeChunkCount; ++chunk)
      {
        chunks.push_back(ChunkOf(std::format("large {} chunk {}", large, chunk)));
      }
      Assert::IsTrue(world.Write(0, object, chunks));
    }
    for (std::size_t round = 0; round != 4; ++round)
    {
      Assert::IsTrue(world.Write(0, object));
    }
    const std::vector<Hash256> writes = world.Index(0)->FindObject(object)->writes;
    Assert::AreEqual(std::size_t{7}, writes.size());
    const std::set<Hash256> large(writes.begin() + 1, writes.begin() + 3);
    const std::set<Hash256> smallOnes(writes.begin() + 3, writes.begin() + 6);
    std::set<Hash256> old = large;
    old.insert(smallOnes.begin(), smallOnes.end());
    // The order of the names is the order in which the chunks are asked for: a small one has to lie behind a large one.
    Assert::IsTrue(*smallOnes.rbegin() > *large.begin(), L"this seed shows nothing: every small version is asked for first");

    world.NodeAt(2).rewriteAnswer = AnswerGivenUp(large, writes.back());
    world.Cut(0, 2, false);
    Assert::IsTrue(world.RunUntilHolds(2, object, 7, 20 * MINUTE));
    world.Cut(0, 2);
    SyncWorld::Require(1, world.Ask(1, Encoding::RuntimeToStore{Encoding::StatePinned{}}));
    world.NodeAt(1).rewriteAnswer = AnswerGivenUp(old, writes.back());
    world.Cut(0, 1, false);
    Assert::IsTrue(world.RunUntilHolds(1, object, 7, 20 * MINUTE));
    world.Cut(0, 1);
    world.NodeAt(1).rewriteAnswer = {};
    world.Cut(1, 2, false);
    world.RunFor(20 * MINUTE);
    const auto index = world.Index(1);
    for (const Hash256& version : smallOnes)
    {
      Assert::IsTrue(AwayFromAValue::IsWhole(*index, version), L"content that a device kept waits behind content that nobody kept");
    }
    for (const Hash256& version : large)
    {
      Assert::IsTrue(index->LacksContent(version));
    }
  }

  TEST_METHOD(ContentComesFromTheDeviceThatKeptItWhileAnotherThatGaveItUpAnswersToo)
  {
    // The writer gave its old versions up and says so at once. A third device kept them, and both are in reach. There
    // are more chunks than are asked for at once. A chunk must not make way because the writer has none.
    SyncWorld world(85, 3);
    world.StartAll();
    const Hash256 object = world.MustCreateValue(0);
    Assert::IsTrue(world.Write(0, object));
    Assert::IsTrue(world.RunUntilHolds(1, object, 1, 5 * MINUTE));
    world.Cut(0, 1);
    world.Cut(1, 2);
    const std::size_t largeChunkCount = ObjectStoreCore::KEEPING_FETCH_MAX + 44;
    for (std::size_t large = 0; large != 2; ++large)
    {
      std::vector<Bytes> chunks;
      for (std::size_t chunk = 0; chunk != largeChunkCount; ++chunk)
      {
        chunks.push_back(ChunkOf(std::format("kept {} chunk {}", large, chunk)));
      }
      Assert::IsTrue(world.Write(0, object, chunks));
    }
    Assert::IsTrue(world.Write(0, object));
    Assert::IsTrue(world.RunUntilHolds(2, object, 4, 20 * MINUTE));
    const std::vector<Hash256> writes = world.Index(0)->FindObject(object)->writes;
    const std::set<Hash256> old(writes.begin() + 1, writes.begin() + 3);
    SyncWorld::Require(1, world.Ask(1, Encoding::RuntimeToStore{Encoding::StatePinned{}}));
    world.NodeAt(1).rewriteAnswer = AnswerGivenUp(old, writes.back());
    world.NodeAt(1).rewriteFrom = 0;
    // The third device is slow to be met: the old versions are here without content first.
    constexpr std::size_t STEPS_MAX = 24; // two minutes; it takes one step here
    world.Cut(0, 1, false);
    Assert::IsTrue(world.RunUntilHolds(1, object, 4, 20 * MINUTE));
    Assert::IsTrue(std::ranges::all_of(old, [&world](const Hash256& _version) { return world.Index(1)->LacksContent(_version); }));
    world.Cut(1, 2, false);
    const auto isWhole = [&world, &old]
    { return std::ranges::all_of(old, [&world](const Hash256& _version) { return AwayFromAValue::IsWhole(*world.Index(1), _version); }); };
    std::size_t steps = 0;
    for (; steps != STEPS_MAX && !isWhole(); ++steps)
    {
      world.RunFor(5 * SECOND);
    }
    Logger::WriteMessage(std::format("whole after {} steps of five seconds", steps).c_str());
    const auto index = world.Index(1);
    for (const Hash256& version : old)
    {
      Assert::IsTrue(AwayFromAValue::IsWhole(*index, version), L"a device in reach kept the content, and it is not here in time");
      const ObjectStoreCore::HeldVersionNotes* noted = index->FindVersionNotes(version);
      Assert::IsTrue(noted == nullptr || noted->content == ObjectStoreCore::VersionContent::Here);
    }
  }

  TEST_METHOD(OneVersionMoreThanIsHeldBackStillArrives)
  {
    // Four versions come without content, and three are held back. The first three are then taken as they are, so
    // that a device that was away for long gets to the newest version at all; the fourth goes with the newest.
    AwayFromAValue away(75, {.heldBackChangesMax = 3, .heldBackBytesMax = std::size_t{16} << 20u});
    SyncWorld& world = away.world;
    world.NodeAt(1).rewriteAnswer = AnswerGivenUp(away.old, away.writes.back());
    world.Cut(0, 1, false);
    Assert::IsTrue(world.RunUntilHolds(1, away.object, away.writes.size(), 10 * MINUTE));
    const auto index = world.Index(1);
    Assert::IsTrue(index->FindObject(away.object)->writes == away.writes);
    Assert::IsTrue(index->FindObject(away.object)->heads == std::set{away.writes.back()});
    Assert::IsTrue(AwayFromAValue::IsWhole(*index, away.writes.back()));
    for (const Hash256& version : away.old)
    {
      const ObjectStoreCore::HeldVersionNotes* noted = index->FindVersionNotes(version);
      Assert::IsTrue(noted != nullptr && noted->content == ObjectStoreCore::VersionContent::WithoutContent);
    }
    world.SwitchOff(1);
    Assert::IsFalse(world.NodeAt(1).storeExitStatus.has_value());
  }

  TEST_METHOD(ManyObjectsWithGivenUpVersionsDoNotPassTheBoundTogether)
  {
    // Three values, each with one version given up and a newer one, and room to hold two changes back. A store that
    // gives none of the newest versions gets no version without content taken: what does not fit is forgotten.
    SyncWorld world(77, 2, {}, ObjectStoreCore::HELD_BYTES_MAX, {}, {},
                    {.heldBackChangesMax = 2, .heldBackBytesMax = std::size_t{16} << 20u});
    world.StartAll();
    std::vector<Hash256> objects;
    for (std::size_t count = 0; count != 3; ++count)
    {
      objects.push_back(world.MustCreateValue(0));
      Assert::IsTrue(world.Write(0, objects.back()));
      Assert::IsTrue(world.RunUntilHolds(1, objects.back(), 1, 5 * MINUTE));
    }
    world.Cut(0, 1);
    std::set<Hash256> old;
    std::set<Hash256> newest;
    for (std::size_t round = 0; round != 2; ++round)
    {
      for (const Hash256& object : objects)
      {
        Assert::IsTrue(world.Write(0, object));
        (round == 0 ? old : newest).insert(world.Index(0)->FindObject(object)->writes.back());
      }
    }
    world.NodeAt(1).rewriteAnswer = AnswerGivenUp(old, *newest.begin(), newest);
    world.Cut(0, 1, false);
    world.RunFor(5 * MINUTE);
    {
      const auto index = world.Index(1);
      Assert::IsTrue(index->VersionNotes().empty(), L"versions of several objects passed the bound together and were taken");
      for (const Hash256& object : objects)
      {
        Assert::AreEqual(std::size_t{1}, index->FindObject(object)->writes.size());
      }
      Assert::IsFalse(world.NodeAt(1).storeExitStatus.has_value());
    }
    // With a store that gives the newest versions, each object gets there, one after the other.
    world.NodeAt(1).rewriteAnswer = AnswerGivenUp(old, *newest.begin());
    for (const Hash256& object : objects)
    {
      Assert::IsTrue(world.RunUntilHolds(1, object, 3, 20 * MINUTE));
    }
    const auto index = world.Index(1);
    for (const Hash256& object : objects)
    {
      const std::set<Hash256>& heads = index->FindObject(object)->heads;
      Assert::IsTrue(heads.size() == 1 && newest.contains(*heads.begin()) && AwayFromAValue::IsWhole(*index, *heads.begin()));
    }
  }

  TEST_METHOD(TheBytesHeldBackAreBoundedToo)
  {
    AwayFromAValue away(76, {.heldBackChangesMax = 16384, .heldBackBytesMax = 1});
    SyncWorld& world = away.world;
    world.NodeAt(1).rewriteAnswer = AnswerGivenUp(away.old, away.writes.back());
    world.Cut(0, 1, false);
    Assert::IsTrue(world.RunUntilHolds(1, away.object, away.writes.size(), 10 * MINUTE));
    Assert::IsTrue(AwayFromAValue::IsWhole(*world.Index(1), away.writes.back()));
    Assert::IsFalse(world.NodeAt(1).storeExitStatus.has_value());
  }

  TEST_METHOD(GivenUpIsNoAnswerForAnObjectWhoseVersionsStay)
  {
    SyncWorld world(73, 2);
    world.Cut(0, 1);
    world.StartAll();
    const Hash256 object = world.MustCreate(0);
    Assert::IsTrue(world.Write(0, object));
    const Hash256 write = world.Index(0)->FindObject(object)->writes.front();
    world.NodeAt(1).rewriteAnswer = AnswerGivenUp({write}, Name(0x77));
    world.Cut(0, 1, false);
    world.RunFor(5 * MINUTE);
    const auto index = world.Index(1);
    Assert::IsNull(index->FindChange(write), L"a version of an object that drops nothing was taken without its content");
    Assert::IsTrue(index->VersionNotes().empty());
    Assert::IsFalse(world.NodeAt(1).storeExitStatus.has_value());
    // The same store, once it answers as the rules have it, is one to take the version from.
    world.NodeAt(1).rewriteAnswer = {};
    Assert::IsTrue(world.RunUntilHolds(1, object, 1, 20 * MINUTE));
  }
};

} // namespace Neuron::ObjectStoreCoreTests
