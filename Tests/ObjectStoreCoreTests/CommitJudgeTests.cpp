// Tests/ObjectStoreCoreTests/CommitJudgeTests.cpp
#include "pch.h"
#include "ObjectStoreCore/CommitJudge.h"
#include "Tests/ObjectStoreCoreTests/StoreFixtures.h"

#include <cstdint>
#include <format>
#include <initializer_list>
#include <set>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ObjectStoreCoreTests
{
namespace
{

using Encoding::StoreCommit;
using ObjectStoreCore::CommitOrigin;
using ObjectStoreCore::ManifestsByName;
using ObjectStoreCore::Refusal;
using ObjectStoreCore::StoreFault;
using ObjectStoreCore::StoreIndex;

/// An index, and commits put to it as the storage puts them.
struct Bench
{
  [[nodiscard]] std::expected<std::size_t, Refusal> Put(const StoreCommit& _commit, const ManifestsByName& _manifests = {},
                                                        CommitOrigin _origin = CommitOrigin::Own)
  {
    auto judged = ObjectStoreCore::JudgeCommit(index, _commit, _origin, _manifests, inheritedHeads);
    if (!judged)
    {
      return std::unexpected(std::move(judged.error()));
    }
    for (const auto& [name, manifest] : _manifests)
    {
      index.TakeItem(Encoding::ItemKind::Manifest, name, manifest, ++takenCount);
    }
    const std::size_t partCount = judged->parts.size();
    index.TakeCommit(std::move(*judged));
    return partCount;
  }

  [[nodiscard]] std::expected<std::size_t, Refusal> Put(std::initializer_list<MadeChange> _changes,
                                                        CommitOrigin _origin = CommitOrigin::Own)
  {
    StoreCommit commit;
    ManifestsByName manifests;
    for (const MadeChange& made : _changes)
    {
      commit.entries.emplace_back(Encoding::ChangeEntry{made.entry.change});
      if (!made.entry.manifest.empty())
      {
        manifests.try_emplace(Encoding::NameOfItem(Encoding::ItemKind::Manifest, made.entry.manifest), made.entry.manifest);
        if (hasEpochs)
        {
          const FixtureEpoch epoch = EpochOf(Encoding::ReadManifest(made.entry.manifest)->object);
          index.TakeItem(Encoding::ItemKind::EpochRecord, epoch.name, epoch.record, ++takenCount);
        }
      }
    }
    return Put(commit, manifests, _origin);
  }

  [[nodiscard]] Hash256 KeepChunk(std::string_view _text)
  {
    const Bytes chunk = ChunkOf(_text);
    const Hash256 name = ChunkName(chunk);
    index.TakeItem(Encoding::ItemKind::Chunk, name, chunk, ++takenCount);
    return name;
  }

  StoreIndex index;
  std::uint64_t takenCount = 0;                   // of items, each as one record of a store there is none of
  ObjectStoreCore::InheritedHeads inheritedHeads; // what the broker states with the commits that follow
  bool hasEpochs = true;                          // the record of each written object's epoch is here before its first write
};

void RequireTaken(const std::expected<std::size_t, Refusal>& _put)
{
  Assert::IsTrue(_put.has_value(), std::format(L"refused with {}", _put ? 0u : static_cast<std::uint32_t>(_put.error().fault)).c_str());
}

Refusal RequireRefused(StoreFault _fault, std::expected<std::size_t, Refusal> _put)
{
  Assert::IsFalse(_put.has_value(), L"it was taken");
  Assert::AreEqual(static_cast<std::uint32_t>(_fault), static_cast<std::uint32_t>(_put.error().fault));
  return std::move(_put.error());
}

} // namespace

TEST_CLASS(CommitJudgeTests)
{
public:
  TEST_METHOD(AWriteMovesTheHead)
  {
    Bench bench;
    DeviceChain device(0x11);
    const MadeChange creation = device.Create(Encoding::DecidedByOneDevice{device.Device()});
    RequireTaken(bench.Put({creation}));
    const MadeChange write = device.Write(creation.name, {creation.name}, {bench.KeepChunk("one")});
    RequireTaken(bench.Put({write}));

    const auto* object = bench.index.FindObject(creation.name);
    Assert::IsNotNull(object);
    Assert::IsTrue(object->heads == std::set{write.name});
    Assert::IsTrue(object->writes == std::vector{write.name});
  }

  TEST_METHOD(ACreationAndItsFirstWritesInOneCommit)
  {
    Bench bench;
    DeviceChain device(0x11);
    const Hash256 chunk = bench.KeepChunk("one");
    const MadeChange creation = device.Create(Encoding::SingleWriter{device.Device()});
    const MadeChange first = device.Write(creation.name, {creation.name}, {chunk});
    const MadeChange second = device.Write(creation.name, {first.name}, {chunk});
    RequireTaken(bench.Put({creation, first, second}));
    Assert::IsTrue(bench.index.FindObject(creation.name)->heads == std::set{second.name});
  }

  TEST_METHOD(OneEntryThatDoesNotFitRefusesThemAll)
  {
    Bench bench;
    DeviceChain device(0x11);
    const MadeChange creation = device.Create(Encoding::MergeMode{});
    const MadeChange write = device.Write(creation.name, {creation.name}, {Name(0x99)});
    RequireRefused(StoreFault::ChunkMissing, bench.Put({creation, write}));
    Assert::IsNull(bench.index.FindObject(creation.name));
    Assert::IsNull(bench.index.FindChain(device.Device()));
  }

  TEST_METHOD(ADecidedObjectIsWrittenInOneOrder)
  {
    Bench bench;
    DeviceChain device(0x11);
    const Hash256 chunk = bench.KeepChunk("one");
    const MadeChange creation = device.Create(Encoding::DecidedByOneDevice{device.Device()});
    RequireTaken(bench.Put({creation}));
    const auto before = device.Last();
    const MadeChange first = device.Write(creation.name, {creation.name}, {chunk});
    RequireTaken(bench.Put({first}));

    const auto refusal = RequireRefused(StoreFault::HeadsMoved, bench.Put({device.Write(creation.name, {creation.name}, {chunk})}));
    Assert::IsTrue(refusal.present.heads == std::vector{first.name});

    // The same place on the chain a second time.
    device.GoBackTo(before);
    const auto moved = RequireRefused(StoreFault::ChainMoved, bench.Put({device.Write(creation.name, {creation.name}, {chunk})}));
    Assert::IsTrue(moved.present.chainEnd == Encoding::ItemLink{.number = 2, .hash = first.link});
  }

  TEST_METHOD(AnObjectDecidedElsewhereIsNotWrittenHere)
  {
    Bench bench;
    DeviceChain device(0x11);
    const MadeChange creation = device.Create(Encoding::DecidedByOneDevice{Name(0x22)});
    RequireTaken(bench.Put({creation}));
    RequireRefused(StoreFault::NotDecidedHere, bench.Put({device.Write(creation.name, {creation.name}, {bench.KeepChunk("one")})}));
  }

  TEST_METHOD(AnHeirWritesAfterTheEntryItsBrokerNames)
  {
    Bench bench;
    DeviceChain removed(0x11);
    DeviceChain heir(0x22);
    const Hash256 chunk = bench.KeepChunk("one");
    const MadeChange creation = removed.Create(Encoding::DecidedByOneDevice{removed.Device()});
    RequireTaken(bench.Put({creation}));
    const MadeChange last = removed.Write(creation.name, {creation.name}, {chunk});
    RequireTaken(bench.Put({last}));

    // Without the broker's word a store knows of no heir.
    const auto start = heir.Last();
    const MadeChange first = heir.Write(creation.name, {last.name}, {chunk});
    RequireRefused(StoreFault::NotDecidedHere, bench.Put({first}));

    // With it, the write follows the one entry that is named and no other.
    bench.inheritedHeads = {{first.name, creation.name}};
    const auto refusal = RequireRefused(StoreFault::HeadsMoved, bench.Put({first}));
    Assert::IsTrue(refusal.present.heads == std::vector{last.name});
    bench.inheritedHeads = {{first.name, last.name}};
    RequireTaken(bench.Put({first}));

    // Its writes move the heads once the broker has said who inherits.
    Assert::IsTrue(bench.index.FindObject(creation.name)->heads == std::set{last.name});
    bench.index.StateHeirs({{.device = removed.Device(), .heir = heir.Device(), .start = 2}});
    Assert::IsTrue(bench.index.FindObject(creation.name)->heads == std::set{first.name});

    // A second write after the same entry would be a second order.
    const MadeChange again = heir.Write(creation.name, {last.name}, {chunk});
    bench.inheritedHeads = {{again.name, last.name}};
    RequireRefused(StoreFault::HeadsMoved, bench.Put({again}));
    heir.GoBackTo(start);
    static_cast<void>(heir.Write(creation.name, {last.name}, {chunk}));
    const MadeChange next = heir.Write(creation.name, {first.name}, {chunk});
    bench.inheritedHeads = {{next.name, first.name}};
    RequireTaken(bench.Put({next}));
  }

  TEST_METHOD(TwoWritesOfAnHeirInOneCommitFollowEachOther)
  {
    Bench bench;
    DeviceChain removed(0x11);
    DeviceChain heir(0x22);
    const Hash256 chunk = bench.KeepChunk("one");
    const MadeChange creation = removed.Create(Encoding::DecidedByOneDevice{removed.Device()});
    RequireTaken(bench.Put({creation}));
    const auto start = heir.Last();
    const MadeChange first = heir.Write(creation.name, {creation.name}, {chunk});
    const MadeChange beside = heir.Write(creation.name, {creation.name}, {chunk});
    bench.inheritedHeads = {{first.name, creation.name}, {beside.name, creation.name}};
    RequireRefused(StoreFault::HeadsMoved, bench.Put({first, beside}));
    Assert::IsNull(bench.index.FindChain(heir.Device()));

    heir.GoBackTo(start);
    const MadeChange one = heir.Write(creation.name, {creation.name}, {chunk});
    const MadeChange two = heir.Write(creation.name, {one.name}, {chunk});
    bench.inheritedHeads = {{one.name, creation.name}, {two.name, one.name}};
    RequireTaken(bench.Put({one, two}));
  }

  TEST_METHOD(AWriteOfAnotherDeviceDoesNotMoveTheDecidersHead)
  {
    Bench bench;
    DeviceChain device(0x11);
    DeviceChain stranger(0x22);
    const Hash256 chunk = bench.KeepChunk("one");
    const MadeChange creation = device.Create(Encoding::DecidedByOneDevice{device.Device()});
    const MadeChange first = device.Write(creation.name, {creation.name}, {chunk});
    RequireTaken(bench.Put({creation, first}));
    const MadeChange stray = stranger.Write(creation.name, {first.name}, {chunk});
    RequireTaken(bench.Put({stray}, CommitOrigin::Settled));

    // It is held and handed on, and changes nothing about where the order ends.
    const auto* object = bench.index.FindObject(creation.name);
    Assert::IsTrue(object->writes == std::vector{first.name, stray.name});
    Assert::IsTrue(object->heads == std::set{first.name});
    const MadeChange second = device.Write(creation.name, {first.name}, {chunk});
    RequireTaken(bench.Put({second}));
    Assert::IsTrue(object->heads == std::set{second.name});
  }

  TEST_METHOD(TheLineOfHeirsSaysWhoseWritesMoveTheHeads)
  {
    Bench bench;
    DeviceChain first(0x11);
    DeviceChain second(0x22);
    DeviceChain third(0x33);
    const Hash256 chunk = bench.KeepChunk("one");
    const MadeChange creation = first.Create(Encoding::SingleWriter{first.Device()});
    const MadeChange kept = first.Write(creation.name, {creation.name}, {chunk});
    const MadeChange held = first.Write(creation.name, {kept.name}, {chunk});
    const MadeChange next = second.Write(creation.name, {kept.name}, {chunk});
    const MadeChange last = third.Write(creation.name, {next.name}, {chunk});
    RequireTaken(bench.Put({creation, kept, held, next, last}, CommitOrigin::Settled));
    const auto* object = bench.index.FindObject(creation.name);
    const Encoding::DeviceHeir toSecond{.device = first.Device(), .heir = second.Device(), .start = 2};
    const Encoding::DeviceHeir toThird{.device = second.Device(), .heir = third.Device(), .start = 1};
    Assert::IsTrue(object->heads == std::set{held.name});
    bench.index.StateHeirs({toSecond});
    Assert::IsTrue(object->heads == std::set{next.name}, L"a write above the start still counts");
    bench.index.StateHeirs({toThird, toSecond});
    Assert::IsTrue(object->heads == std::set{last.name});

    // What was stated is taken back, and a line that leads back to where it began has an end.
    bench.index.StateHeirs({});
    Assert::IsTrue(object->heads == std::set{held.name});
    bench.index.StateHeirs({toSecond, {.device = second.Device(), .heir = first.Device(), .start = 0}});
    Assert::IsFalse(bench.index.CountsForTheOrder(object->creation, third.Device(), 1));
  }

  TEST_METHOD(AMergedObjectHasSeveralHeads)
  {
    Bench bench;
    DeviceChain device(0x11);
    const Hash256 chunk = bench.KeepChunk("one");
    const MadeChange creation = device.Create(Encoding::MergeMode{});
    const MadeChange one = device.Write(creation.name, {creation.name}, {chunk});
    const MadeChange other = device.Write(creation.name, {creation.name}, {chunk});
    RequireTaken(bench.Put({creation, one, other}));
    Assert::IsTrue(bench.index.FindObject(creation.name)->heads == std::set{one.name, other.name});
    const MadeChange merge = device.Write(creation.name, {one.name, other.name}, {chunk});
    RequireTaken(bench.Put({merge}));
    Assert::IsTrue(bench.index.FindObject(creation.name)->heads == std::set{merge.name});
  }

  TEST_METHOD(WhatAWriteNamesIsHere)
  {
    Bench bench;
    DeviceChain device(0x11);
    const Hash256 chunk = bench.KeepChunk("one");
    const auto start = device.Last();
    RequireRefused(StoreFault::ObjectMissing, bench.Put({device.Write(Name(0x77), {Name(0x77)}, {chunk})}));

    device.GoBackTo(start);
    const MadeChange creation = device.Create(Encoding::MergeMode{});
    const MadeChange other = device.Create(Encoding::DecidedByOneDevice{device.Device()});
    RequireTaken(bench.Put({creation, other}));
    const auto after = device.Last();
    RequireRefused(StoreFault::FollowedMissing, bench.Put({device.Write(creation.name, {other.name}, {chunk})}));

    device.GoBackTo(after);
    MadeChange bare = device.Write(creation.name, {creation.name}, {chunk});
    bare.entry.manifest.clear();
    RequireRefused(StoreFault::ManifestMissing, bench.Put({bare}));
  }

  TEST_METHOD(AVersionIsUnderAnEpochOfItsObjectWhoseRecordIsHere)
  {
    for (const CommitOrigin origin : {CommitOrigin::Own, CommitOrigin::Settled})
    {
      Bench bench;
      bench.hasEpochs = false;
      DeviceChain device(0x11);
      const Hash256 chunk = bench.KeepChunk("one");
      const MadeChange creation = device.Create(Encoding::MergeMode{});
      const MadeChange other = device.Create(Encoding::MergeMode{});
      RequireTaken(bench.Put({creation, other}, origin));
      const Encoding::ItemLink before = device.Last();
      // Nobody could ever read it: the key's record is what a reader opens it with.
      RequireRefused(StoreFault::EpochMissing, bench.Put({device.Write(creation.name, {creation.name}, {chunk})}, origin));
      device.GoBackTo(before);
      const FixtureEpoch others = EpochOf(other.name);
      bench.index.TakeItem(Encoding::ItemKind::EpochRecord, others.name, others.record, ++bench.takenCount);
      RequireRefused(StoreFault::EpochMissing, bench.Put({device.Write(creation.name, {creation.name}, {chunk}, {}, others.name)}, origin));
      device.GoBackTo(before);
      const FixtureEpoch own = EpochOf(creation.name);
      bench.index.TakeItem(Encoding::ItemKind::EpochRecord, own.name, own.record, ++bench.takenCount);
      RequireTaken(bench.Put({device.Write(creation.name, {creation.name}, {chunk})}, origin));
      Assert::IsTrue(*bench.index.FindEpochObject(own.name) == creation.name);
      Assert::IsTrue(*bench.index.EpochsOf(creation.name) == std::vector{own.name});
    }
  }

  TEST_METHOD(AManifestIsOfTheVersionThatNamesIt)
  {
    Bench bench;
    DeviceChain device(0x11);
    const MadeChange creation = device.Create(Encoding::MergeMode{});
    RequireTaken(bench.Put({creation}));
    const Bytes manifest = Written(Encoding::WriteManifest({.object = creation.name,
                                                            .device = device.Device(),
                                                            .number = 3, // and the write is number 2
                                                            .objectType = OBJECT_TYPE,
                                                            .contentVersion = 1,
                                                            .chunks = {}}));
    const Hash256 name = Encoding::NameOfItem(Encoding::ItemKind::Manifest, manifest);
    const Bytes change = Written(
      Encoding::WriteChange({.signer = {.device = device.Device(), .certificate = Name(0x12)},
                             .place = {.number = 2, .previous = device.Last().hash},
                             .position = {Name(0x61)},
                             .delegation = {},
                             .intent = {},
                             .body = Encoding::WriteObject{.object = creation.name, .follows = {creation.name}, .manifest = name}}));
    RequireRefused(StoreFault::ManifestDiffers, bench.Put({.entries = {Encoding::ChangeEntry{change}}}, {{name, manifest}}));
  }

  TEST_METHOD(AKeyEventComesSignedAndAfterThoseItHadSeen)
  {
    Bench bench;
    const Bytes inception = Inception();
    const Hash256 first = KeyEventName(inception);
    const Bytes next = KeyEventAfter({first}, 1'000);
    const Encoding::SignatureEntry signedNext{SignaturesOver(KeyEventName(next))};
    RequireRefused(StoreFault::KeyEventMissing, bench.Put({.entries = {Encoding::KeyEventEntry{next}, signedNext}}));
    RequireRefused(StoreFault::Unsigned, bench.Put({.entries = {Encoding::KeyEventEntry{inception}}}));
    RequireTaken(bench.Put({.entries = {Encoding::KeyEventEntry{inception}, Encoding::SignatureEntry{SignaturesOver(first)},
                                        Encoding::KeyEventEntry{next}, signedNext}}));
    Assert::AreEqual(std::size_t{2}, bench.index.KeyEvents().size());

    // Again, it adds nothing but the signatures that came with it.
    RequireTaken(bench.Put({.entries = {Encoding::KeyEventEntry{next}, signedNext}}));
    Assert::AreEqual(std::size_t{2}, bench.index.KeyEvents().size());
  }

  TEST_METHOD(ASuspensionIsALinkOfItsSignersChain)
  {
    Bench bench;
    const Bytes root = Inception();
    const Bytes signer = DeviceAddedAfter(KeyEventName(root), 0x61);
    const Bytes suspended = DeviceAddedAfter(KeyEventName(root), 0x63);
    DeviceChain device(KeyEventName(signer));
    RequireTaken(bench.Put({device.Create(Encoding::MergeMode{})}));
    RequireTaken(bench.Put(KeyEventAlone(root)));

    const auto suspend = [&device, &suspended](std::uint64_t _number)
    {
      return Written(
        Encoding::WriteKeyEvent({.restsOn = {},
                                 .hadSeen = {},
                                 .body = Encoding::SuspendDevice{.signer = {.device = device.Device(), .certificate = Name(0x12)},
                                                                 .place = {.number = _number, .previous = device.Last().hash},
                                                                 .device = KeyEventName(suspended),
                                                                 .cut = {}}}));
    };
    // It rests on the events that added its signer and the device it suspends, and waits for both.
    const Bytes early = suspend(2);
    const Encoding::StoreCommit earlyCommit{
      .entries = {Encoding::KeyEventEntry{early},
                  Encoding::SignatureEntry{SignaturesOver(Encoding::LinkOf(device.Device(), {.number = 2, .previous = device.Last().hash},
                                                                           Encoding::LinkKind::KeyEvent, KeyEventName(early)))}}};
    RequireRefused(StoreFault::KeyEventMissing, bench.Put(earlyCommit));
    RequireTaken(bench.Put(KeyEventAlone(signer)));
    RequireRefused(StoreFault::KeyEventMissing, bench.Put(earlyCommit));
    RequireTaken(bench.Put(KeyEventAlone(suspended)));
    const Bytes tooFar = suspend(3);
    RequireRefused(StoreFault::ChainMoved, bench.Put({.entries = {Encoding::KeyEventEntry{tooFar},
                                                                  Encoding::SignatureEntry{SignaturesOver(KeyEventName(tooFar))}}}));
    const Bytes event = suspend(2);
    const Hash256 link =
      Encoding::LinkOf(device.Device(), {.number = 2, .previous = device.Last().hash}, Encoding::LinkKind::KeyEvent, KeyEventName(event));
    // What has a place on a chain is signed by its link, and a signature over its name does not count.
    RequireRefused(StoreFault::Unsigned,
                   bench.Put({.entries = {Encoding::KeyEventEntry{event}, Encoding::SignatureEntry{SignaturesOver(KeyEventName(event))}}}));
    RequireTaken(bench.Put({.entries = {Encoding::KeyEventEntry{event}, Encoding::SignatureEntry{SignaturesOver(link)}}}));
    const auto* chain = bench.index.FindChain(device.Device());
    Assert::AreEqual(std::size_t{2}, chain->line.size());
    Assert::IsTrue(chain->line.back().item == KeyEventName(event));
    Assert::IsTrue(chain->latestSigned.at(Name(0x31)) == Encoding::ItemLink{.number = 2, .hash = link});
    Assert::IsTrue(bench.index.KeyEvents().back().subject == link);
  }

  TEST_METHOD(ADroppedKeyEventIsGoneAndMayComeAgain)
  {
    Bench bench;
    const Bytes inception = Inception();
    const Hash256 root = KeyEventName(inception);
    const Bytes parent = KeyEventAfter({root}, 1'000);
    const Bytes child = KeyEventAfter({KeyEventName(parent)}, 2'000);
    const Bytes other = KeyEventAfter({root}, 3'000);
    for (const Bytes& event : {inception, parent, child, other})
    {
      RequireTaken(bench.Put(KeyEventAlone(event)));
    }
    RequireRefused(StoreFault::RestedOn, bench.Put(DropOf({KeyEventName(parent)})));
    Assert::AreEqual(std::uint64_t{0}, bench.index.KeyEventDropCount());

    // Together they may go, and a name that is not here is passed over.
    RequireTaken(bench.Put(DropOf({KeyEventName(parent), KeyEventName(child), Name(0x01)})));
    Assert::AreEqual(std::uint64_t{1}, bench.index.KeyEventDropCount());
    Assert::AreEqual(std::size_t{2}, bench.index.KeyEvents().size());
    Assert::IsFalse(bench.index.HoldsRecord(KeyEventName(parent)));
    Assert::IsNull(bench.index.FindSignatures(KeyEventName(parent)));
    RequireRefused(StoreFault::KeyEventMissing, bench.Put(KeyEventAlone(child)));
    RequireTaken(bench.Put(DropOf({KeyEventName(parent)})));
    Assert::AreEqual(std::uint64_t{1}, bench.index.KeyEventDropCount(), L"nothing was left to drop");

    RequireTaken(bench.Put(KeyEventAlone(parent)));
    RequireTaken(bench.Put(KeyEventAlone(child)));
    Assert::AreEqual(std::size_t{4}, bench.index.KeyEvents().size());
    Assert::IsTrue(bench.index.KeyEvents().back().name == KeyEventName(child));
    Assert::IsNotNull(bench.index.FindSignatures(KeyEventName(parent)));
  }

  TEST_METHOD(ASuspensionKeepsItsSignatureWhenLaterLinksAreSigned)
  {
    const Bytes root = Inception();
    const Bytes signer = DeviceAddedAfter(KeyEventName(root), 0x61);
    const Bytes suspended = DeviceAddedAfter(KeyEventName(root), 0x63);
    DeviceChain device(KeyEventName(signer));
    const Bytes event =
      Written(Encoding::WriteKeyEvent({.restsOn = {},
                                       .hadSeen = {},
                                       .body = Encoding::SuspendDevice{.signer = {.device = device.Device(), .certificate = Name(0x12)},
                                                                       .place = {.number = 1, .previous = {}},
                                                                       .device = KeyEventName(suspended),
                                                                       .cut = {}}}));
    const Hash256 link =
      Encoding::LinkOf(device.Device(), {.number = 1, .previous = {}}, Encoding::LinkKind::KeyEvent, KeyEventName(event));
    const Encoding::ChainEntry next{.number = 2, .kind = Encoding::LinkKind::Call, .item = Name(0x42), .previous = link};
    const Hash256 nextLink = ObjectStoreCore::LinkOf(device.Device(), next);
    // Read as the store reads its records at a start.
    StoreIndex index;
    for (const Encoding::StoreCommit& commit :
         {KeyEventAlone(root), KeyEventAlone(signer), KeyEventAlone(suspended),
          Encoding::StoreCommit{.entries = {Encoding::KeyEventEntry{event}, Encoding::SignatureEntry{SignaturesOver(link)}}},
          Encoding::StoreCommit{.entries = {Encoding::ChainLinkEntry{.device = device.Device(), .link = next},
                                            Encoding::SignatureEntry{SignaturesOver(nextLink)}}}})
    {
      Assert::IsTrue(index.TakeRecord(Written(Encoding::WriteStoreRecord(commit))).has_value());
    }
    Assert::IsTrue(index.FindChain(device.Device())->latestSigned.at(Name(0x31)).number == 2);
    const Bytes* held = index.FindSignatures(index.KeyEvents().back().subject);
    Assert::IsTrue(held != nullptr && *held == SignaturesOver(link));
  }

  TEST_METHOD(ADroppedSuspensionLeavesItsLink)
  {
    Bench bench;
    const Bytes root = Inception();
    const Bytes signer = DeviceAddedAfter(KeyEventName(root), 0x61);
    const Bytes suspended = DeviceAddedAfter(KeyEventName(root), 0x63);
    DeviceChain device(KeyEventName(signer));
    const MadeChange creation = device.Create(Encoding::MergeMode{});
    RequireTaken(bench.Put({creation}));
    for (const Bytes& event : {root, signer, suspended})
    {
      RequireTaken(bench.Put(KeyEventAlone(event)));
    }
    const Bytes event =
      Written(Encoding::WriteKeyEvent({.restsOn = {},
                                       .hadSeen = {},
                                       .body = Encoding::SuspendDevice{.signer = {.device = device.Device(), .certificate = Name(0x12)},
                                                                       .place = {.number = 2, .previous = device.Last().hash},
                                                                       .device = KeyEventName(suspended),
                                                                       .cut = {}}}));
    const Hash256 link =
      Encoding::LinkOf(device.Device(), {.number = 2, .previous = device.Last().hash}, Encoding::LinkKind::KeyEvent, KeyEventName(event));
    RequireTaken(bench.Put({.entries = {Encoding::KeyEventEntry{event}, Encoding::SignatureEntry{SignaturesOver(link)}}}));
    // While it is here, the events it rests on stay.
    RequireRefused(StoreFault::RestedOn, bench.Put(DropOf({KeyEventName(suspended)})));
    RequireTaken(bench.Put(DropOf({KeyEventName(event)})));

    // The chain goes on over it, and its signature is all there is for the links up to it.
    Assert::AreEqual(std::size_t{2}, bench.index.FindChain(device.Device())->line.size());
    Assert::IsTrue(bench.index.HoldsLink(link));
    Assert::IsNotNull(bench.index.FindSignatures(link));

    // Until a later one is signed.
    const Encoding::ChainEntry next{.number = 3, .kind = Encoding::LinkKind::Call, .item = Name(0x42), .previous = link};
    RequireTaken(bench.Put({.entries = {Encoding::ChainLinkEntry{.device = device.Device(), .link = next},
                                        Encoding::SignatureEntry{SignaturesOver(ObjectStoreCore::LinkOf(device.Device(), next))}}}));
    Assert::IsNull(bench.index.FindSignatures(link));
    Assert::AreEqual(std::size_t{3}, bench.index.FindChain(device.Device())->line.size());

    // The event may come back to the place its link has kept, but not without its signature: the broker checks every event
    // again at its next start.
    RequireRefused(StoreFault::Unsigned,
                   bench.Put({.entries = {Encoding::KeyEventEntry{event}}}, {}, ObjectStoreCore::CommitOrigin::Settled));
    RequireTaken(bench.Put({.entries = {Encoding::KeyEventEntry{event}, Encoding::SignatureEntry{SignaturesOver(link)}}}, {},
                           ObjectStoreCore::CommitOrigin::Settled));
    Assert::IsNotNull(bench.index.FindSignatures(link));
    Assert::IsTrue(bench.index.HoldsRecord(KeyEventName(event)));
    Assert::AreEqual(std::size_t{3}, bench.index.FindChain(device.Device())->line.size());
    // The signature over that link says nothing of another suspension at the same place.
    const Bytes other =
      Written(Encoding::WriteKeyEvent({.restsOn = {},
                                       .hadSeen = {},
                                       .body = Encoding::SuspendDevice{.signer = {.device = device.Device(), .certificate = Name(0x12)},
                                                                       .place = {.number = 2, .previous = device.Last().hash},
                                                                       .device = KeyEventName(signer),
                                                                       .cut = {}}}));
    RequireRefused(StoreFault::Unsigned,
                   bench.Put({.entries = {Encoding::KeyEventEntry{other}}}, {}, ObjectStoreCore::CommitOrigin::Settled));
  }

  TEST_METHOD(SignaturesAreOverWhatIsHere)
  {
    Bench bench;
    RequireRefused(StoreFault::SubjectMissing, bench.Put({.entries = {Encoding::SignatureEntry{SignaturesOver(Name(0x42))}}}));
    DeviceChain device(0x11);
    const auto link = device.Link(0x42, Encoding::LinkKind::Call);
    const Hash256 subject = ObjectStoreCore::LinkOf(link.device, link.entry);
    RequireTaken(bench.Put({.entries = {Encoding::ChainLinkEntry{.device = link.device, .link = link.entry},
                                        Encoding::SignatureEntry{SignaturesOver(subject)}}}));
    Assert::IsNotNull(bench.index.FindSignatures(subject));
  }

  TEST_METHOD(AnIntentIsServedOnce)
  {
    Bench bench;
    RequireTaken(bench.Put({.entries = {Encoding::ServedIntentEntry{Served(0x72, "first")}}}));
    const auto refusal =
      RequireRefused(StoreFault::IntentKnown, bench.Put({.entries = {Encoding::ServedIntentEntry{Served(0x72, "second")}}}));
    Assert::IsTrue(refusal.present.knownIntent == Served(0x72, "first"));
    RequireRefused(StoreFault::IntentKnown,
                   bench.Put({.entries = {Encoding::ServedIntentEntry{Served(0x73)}, Encoding::ServedIntentEntry{Served(0x73)}}}));
    Assert::IsNull(bench.index.FindIntent(Name(0x73)));
  }

  TEST_METHOD(ARecordThatDoesNotReadIsRefused)
  {
    Bench bench;
    DeviceChain device(0x11);
    MadeChange creation = device.Create(Encoding::MergeMode{});
    MadeChange cut = creation;
    cut.entry.change.pop_back();
    RequireRefused(StoreFault::Unreadable, bench.Put({cut}));
    creation.entry.change[0] = 0xFF; // its version
    RequireRefused(StoreFault::UnsupportedVersion, bench.Put({creation}));
  }

  TEST_METHOD(ChangesOfAnotherDeviceComeWithGaps)
  {
    // What sync brings is settled: it has its place already, and two changes with one number are a fork to be kept.
    Bench bench;
    DeviceChain device(0x22);
    const MadeChange creation = device.Create(Encoding::MergeMode{});
    const Hash256 chunk = bench.KeepChunk("one");
    const auto afterCreation = device.Last();
    const MadeChange second = device.Write(creation.name, {creation.name}, {chunk});
    const MadeChange third = device.Write(creation.name, {creation.name}, {chunk});
    RequireTaken(bench.Put({creation}, CommitOrigin::Settled));
    RequireTaken(bench.Put({third}, CommitOrigin::Settled));
    Assert::AreEqual(std::size_t{1}, bench.index.FindChain(device.Device())->line.size());
    RequireTaken(bench.Put({second}, CommitOrigin::Settled));
    Assert::AreEqual(std::size_t{3}, bench.index.FindChain(device.Device())->line.size());

    device.GoBackTo(afterCreation);
    const MadeChange fork = device.Write(creation.name, {second.name}, {chunk});
    RequireTaken(bench.Put({fork}, CommitOrigin::Settled));
    const auto* chain = bench.index.FindChain(device.Device());
    Assert::AreEqual(std::size_t{2}, chain->entries.at(2).size());
    Assert::IsTrue(chain->line[1].item == second.name);

    const auto again = bench.Put({fork}, CommitOrigin::Settled);
    Assert::IsTrue(again == std::size_t{0}, L"what is held already was taken again");
  }
};

} // namespace Neuron::ObjectStoreCoreTests
