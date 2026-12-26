// Tests/ObjectStoreCoreTests/ObjectStoreTests.cpp
//
// The object store as its neighbors see it, call by call.
#include "pch.h"
#include "ObjectStoreCore/ObjectStore.h"
#include "ObjectStoreCore/StoreAnswers.h"
#include "Tests/ObjectStoreCoreTests/StoreFixtures.h"
#include "Tests/ObjectStoreCoreTests/StoreMachine.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ObjectStoreCoreTests
{
namespace
{

using Encoding::BrokerToStore;
using Encoding::RuntimeToStore;
using Encoding::ServiceDetail;
using PCode::Outcome;

[[nodiscard]] Step Commit(std::vector<Encoding::CommitEntry> _entries)
{
  return BrokerToStore{Encoding::CommitEntries{std::move(_entries)}};
}
[[nodiscard]] Step Keep(Bytes _chunk)
{
  return RuntimeToStore{Encoding::KeepChunk{.object = Name(0x01), .chunk = std::move(_chunk)}};
}

/// The calls of a test, and what each was answered.
struct Conversation
{
  explicit Conversation(Script _script)
    : machine(1)
  {
    machine.Start(std::move(_script), {.waitsForEach = true});
    Assert::IsTrue(machine.RunUntilAnswered());
    Assert::IsFalse(machine.Told().storeExitStatus.has_value(), L"the store ended");
  }

  template <class Result> [[nodiscard]] const Result& Broker(std::size_t _index) const
  {
    return ResultOf<Result>(machine.Told().brokerAnswers.at(_index));
  }
  template <class Result> [[nodiscard]] const Result& Runtime(std::size_t _index) const
  {
    return ResultOf<Result>(machine.Told().runtimeAnswers.at(_index));
  }

  Machine machine;

private:
  template <class Result, class Answer> [[nodiscard]] static const Result& ResultOf(const Answer& _answer)
  {
    const Result* result = _answer.results ? std::get_if<Result>(&*_answer.results) : nullptr;
    Assert::IsTrue(result != nullptr, L"the answer is of another call");
    return *result;
  }
};

template <class Answer, class Detail> void RequireAnswered(Outcome _outcome, Detail _detail, const Answer& _answer)
{
  Assert::AreEqual(static_cast<std::uint32_t>(_outcome), static_cast<std::uint32_t>(_answer.outcome));
  Assert::AreEqual(static_cast<std::uint32_t>(_detail), _answer.detail);
}

} // namespace

TEST_CLASS(ObjectStoreTests)
{
public:
  TEST_METHOD(WhatWasWrittenIsRead)
  {
    DeviceChain device(0x11);
    const Bytes chunk = ChunkOf("one");
    const MadeChange creation = device.Create(Encoding::DecidedByOneDevice{device.Device()});
    const MadeChange write = device.Write(creation.name, {creation.name}, {ChunkName(chunk)});
    const Conversation talk(
      {Keep(chunk), Commit({creation.entry}), Commit(EpochEntries(creation.name)),
       Commit({write.entry, Encoding::CommitSignatures{SignaturesOver(write.link)}}), BrokerToStore{Encoding::ReadCreation{creation.name}},
       BrokerToStore{Encoding::ReadChain{.device = device.Device(), .after = 1}}, RuntimeToStore{Encoding::ReadObject{creation.name}},
       RuntimeToStore{Encoding::ReadChanges{.object = creation.name, .start = 0}},
       RuntimeToStore{Encoding::ReadItem{.kind = Encoding::StoredItemKind::Chunk, .name = ChunkName(chunk), .object = creation.name}}});
    RequireAllDone(talk.machine.Told());
    Assert::IsTrue(talk.Runtime<Encoding::ChunkKept>(0).name == ChunkName(chunk));
    Assert::IsTrue(talk.Broker<Encoding::CreationRead>(3).change == creation.entry.change);
    const auto& chain = talk.Broker<Encoding::ChainRead>(4);
    Assert::IsTrue(chain.stretch == Encoding::ChainStretch{.start = {.number = 1, .hash = creation.link},
                                                           .items = {{.kind = Encoding::LinkKind::Change, .name = write.name}}});
    Assert::IsTrue(chain.signatures == Records{SignaturesOver(write.link)});
    Assert::IsTrue(chain.isLast);
    Assert::IsTrue(talk.Runtime<Encoding::ObjectRead>(1) ==
                   Encoding::ObjectRead{.creation = creation.entry.change, .heads = {write.name}, .changeCount = 1});
    Assert::IsTrue(talk.Runtime<Encoding::ChangesRead>(2) ==
                   Encoding::ChangesRead{.versions = {{.change = write.entry.change, .manifest = write.entry.manifest}}, .isLast = true});
    Assert::IsTrue(talk.Runtime<Encoding::ItemRead>(3).bytes == chunk);
  }

  TEST_METHOD(AChunkOfTheBrokersOwnIsKeptAsTheRuntimesAre)
  {
    // The audit log's (ADR-091): the broker seals it, and commits the version that names it next.
    DeviceChain device(0x11);
    const Bytes chunk = ChunkOf("what an agent did");
    const Bytes open = TextBytes("for nobody else to read");
    const MadeChange creation = device.Create(Encoding::DecidedByOneDevice{device.Device()});
    const MadeChange write = device.Write(creation.name, {creation.name}, {ChunkName(chunk)});
    const Conversation talk(
      {BrokerToStore{Encoding::KeepLogChunk{.chunk = open}}, BrokerToStore{Encoding::KeepLogChunk{.chunk = chunk}},
       Commit({creation.entry}), Commit(EpochEntries(creation.name)), Commit({write.entry}),
       RuntimeToStore{Encoding::ReadItem{.kind = Encoding::StoredItemKind::Chunk, .name = ChunkName(chunk), .object = creation.name}}});
    const auto& answers = talk.machine.Told().brokerAnswers;
    Assert::IsTrue(answers.at(0).outcome == Outcome::Rejected, L"the store took what is not sealed");
    for (std::size_t index = 1; index < 5; ++index)
    {
      RequireAnswered(Outcome::Done, ServiceDetail::None, answers.at(index));
    }
    Assert::IsTrue(talk.Runtime<Encoding::ItemRead>(0).bytes == chunk);
  }

  TEST_METHOD(TheEpochsWithoutAGrantThatADeviceSignedItselfAreListed)
  {
    // What a device that came back asks, to wrap for itself what was wrapped for lost devices only (ADR-137).
    DeviceChain device(0x11);
    const MadeChange creation = device.Create(Encoding::DecidedByOneDevice{device.Device()});
    const FixtureEpoch epoch = EpochOf(creation.name);
    const FixtureEpoch grant = GrantOf(epoch, Name(0x57));
    const Hash256 signer = epoch.link.device;
    const auto list = [](std::uint8_t _keyGroup, const Hash256& _signedBy, const Hash256& _after)
    { return BrokerToStore{Encoding::ListEpochsWithoutGrant{.keyGroup = Name(_keyGroup), .signedBy = _signedBy, .after = _after}}; };
    const Conversation talk({Commit({creation.entry}), list(0x57, signer, {}), Commit(EpochEntries(creation.name)), list(0x57, signer, {}),
                             BrokerToStore{Encoding::KeepKeyGrant{grant.record}}, list(0x57, signer, {}), list(0x58, signer, {}),
                             list(0x58, signer, epoch.name), list(0x57, Name(0x99), {})});
    const Encoding::EpochsWithoutGrantListed none{.epochs = {}, .through = {}, .isLast = true};
    const Encoding::EpochsWithoutGrantListed one{
      .epochs = {{.object = creation.name, .epoch = epoch.name}}, .through = epoch.name, .isLast = true};
    const Encoding::EpochsWithoutGrantListed passed{.epochs = {}, .through = epoch.name, .isLast = true};
    Assert::IsTrue(talk.Broker<Encoding::EpochsWithoutGrantListed>(1) == none);
    Assert::IsTrue(talk.Broker<Encoding::EpochsWithoutGrantListed>(3) == one);
    // With a grant to that key group that the device signed it is listed no more, and still for another group.
    Assert::IsTrue(talk.Broker<Encoding::EpochsWithoutGrantListed>(5) == passed);
    Assert::IsTrue(talk.Broker<Encoding::EpochsWithoutGrantListed>(6) == one);
    Assert::IsTrue(talk.Broker<Encoding::EpochsWithoutGrantListed>(7) == passed);
    // A grant that another device signed does not count for this one (finding 45).
    Assert::IsTrue(talk.Broker<Encoding::EpochsWithoutGrantListed>(8) == one);
  }

  TEST_METHOD(AnotherDevicesGrantNeverTakesThePlaceOfTheOneADeviceSignedItself)
  {
    // Finding 46. A grant to the same key group comes later from another device. It may open nothing.
    DeviceChain device(0x11);
    const MadeChange creation = device.Create(Encoding::DecidedByOneDevice{device.Device()});
    const FixtureEpoch epoch = EpochOf(creation.name);
    const FixtureEpoch grant = GrantOf(epoch, Name(0x57));
    Encoding::KeyGrant later = *Encoding::ReadKeyGrant(grant.record);
    later.head.signer.device = Name(0x99);
    later.reader.bytes.front() ^= 1U;
    const Bytes other = Written(Encoding::WriteKeyGrant(later));
    const auto read = [&epoch](const Hash256& _signedBy)
    { return BrokerToStore{Encoding::ReadEpoch{.epoch = epoch.name, .keyGroup = Name(0x57), .signedBy = _signedBy}}; };
    for (const bool isOwnFirst : {true, false})
    {
      const Conversation talk({Commit({creation.entry}), Commit(EpochEntries(creation.name)),
                               BrokerToStore{Encoding::KeepKeyGrant{isOwnFirst ? grant.record : other}},
                               BrokerToStore{Encoding::KeepKeyGrant{isOwnFirst ? other : grant.record}}, read(epoch.link.device),
                               read(Name(0x99)), read(Name(0x98))});
      Assert::IsTrue(talk.Broker<Encoding::EpochRead>(4).grant == grant.record,
                     L"another device's grant stands in front of the device's own");
      Assert::IsTrue(talk.Broker<Encoding::EpochRead>(5).grant == other);
      // A device that signed none is given the one that came last, as before.
      Assert::IsTrue(talk.Broker<Encoding::EpochRead>(6).grant == (isOwnFirst ? other : grant.record));
    }
  }

  TEST_METHOD(AnEpochsRecordAndAGrantOfItsKeyAreKeptAndRead)
  {
    DeviceChain device(0x11);
    const Bytes chunk = ChunkOf("one");
    const MadeChange creation = device.Create(Encoding::DecidedByOneDevice{device.Device()});
    const MadeChange early = device.Write(creation.name, {creation.name}, {ChunkName(chunk)});
    const FixtureEpoch epoch = EpochOf(creation.name);
    const FixtureEpoch grant = GrantOf(epoch, Name(0x57));
    const FixtureEpoch stray = GrantOf(EpochOf(Name(0x77)), Name(0x57));
    const Encoding::ListEpochs list{.object = creation.name, .start = 0};
    const Encoding::ReadEpoch read{.epoch = epoch.name, .keyGroup = Name(0x57), .signedBy = epoch.link.device};
    const Conversation talk(
      {Keep(chunk), Commit({creation.entry}), BrokerToStore{list}, BrokerToStore{read}, Commit({early.entry}),
       Commit(EpochEntries(creation.name)), BrokerToStore{list}, BrokerToStore{read}, BrokerToStore{Encoding::KeepKeyGrant{stray.record}},
       BrokerToStore{Encoding::KeepKeyGrant{grant.record}}, BrokerToStore{read},
       BrokerToStore{Encoding::ReadEpoch{.epoch = epoch.name, .keyGroup = Name(0x58), .signedBy = epoch.link.device}},
       Commit({Encoding::CommitKeyRecord{.kind = Encoding::KeyRecordKind::Grant, .record = grant.record},
               Encoding::CommitSignatures{SignaturesOver(ObjectStoreCore::LinkOf(grant.link.device, grant.link.link))}}),
       BrokerToStore{Encoding::ReadChain{.device = epoch.link.device, .after = 0}}});
    const auto& answers = talk.machine.Told().brokerAnswers;
    Assert::IsTrue(talk.Broker<Encoding::EpochsListed>(1) == Encoding::EpochsListed{.epochs = {}, .isLast = true});
    RequireAnswered(Outcome::Rejected, ServiceDetail::NotHere, answers.at(2));
    // A version nobody here could read is not taken.
    RequireAnswered(Outcome::Rejected, ServiceDetail::EpochMissing, answers.at(3));
    RequireAnswered(Outcome::Done, ServiceDetail::None, answers.at(4));
    Assert::IsTrue(talk.Broker<Encoding::EpochsListed>(5) == Encoding::EpochsListed{.epochs = {epoch.name}, .isLast = true});
    Assert::IsTrue(talk.Broker<Encoding::EpochRead>(6) == Encoding::EpochRead{.record = epoch.record, .grant = {}});
    // A grant is of an epoch that is here.
    Assert::IsTrue(answers.at(7).outcome == Outcome::Rejected);
    RequireAnswered(Outcome::Done, ServiceDetail::None, answers.at(8));
    Assert::IsTrue(talk.Broker<Encoding::EpochRead>(9) == Encoding::EpochRead{.record = epoch.record, .grant = grant.record});
    Assert::IsTrue(talk.Broker<Encoding::EpochRead>(10).grant.empty(), L"a reader was given another's grant");
    RequireAnswered(Outcome::Done, ServiceDetail::None, answers.at(11));
    Assert::IsTrue(talk.Broker<Encoding::ChainRead>(12).stretch.items ==
                   std::vector<Encoding::LinkedItem>{{.kind = Encoding::LinkKind::EpochRecord, .name = epoch.name},
                                                     {.kind = Encoding::LinkKind::KeyGrant, .name = grant.name}});
  }

  TEST_METHOD(AChunkThatIsNotSealedIsRefused)
  {
    // What the first stage wrote: two bytes that say "not encrypted", and the content as it is.
    Bytes open{0, 0};
    const Bytes content = TextBytes("for nobody else to read");
    open.insert(open.end(), content.begin(), content.end());
    const Conversation talk({Keep(open), Keep(content)});
    for (const auto& answer : talk.machine.Told().runtimeAnswers)
    {
      RequireAnswered(Outcome::Rejected, PCode::Detail::BadValue, answer);
    }
    Assert::AreEqual(std::size_t{0}, talk.machine.Stored().size(), L"the store holds what is not sealed");
  }

  TEST_METHOD(WhatIsNotHereIsSaidToBeSo)
  {
    const Conversation talk(
      {RuntimeToStore{Encoding::ReadObject{Name(0x77)}}, RuntimeToStore{Encoding::ReadChanges{.object = Name(0x77), .start = 0}},
       RuntimeToStore{Encoding::ReadItem{.kind = Encoding::StoredItemKind::Component, .name = Name(0x78), .object = Name(0x77)}},
       RuntimeToStore{Encoding::ReadServedIntent{Name(0x72)}}, RuntimeToStore{Encoding::ReadKeptValue{Name(0x01)}},
       BrokerToStore{Encoding::ReadCreation{Name(0x77)}}, BrokerToStore{Encoding::ReadChain{.device = Name(0x11), .after = 5}}});
    const auto& told = talk.machine.Told();
    for (std::size_t index = 0; index < 3; ++index)
    {
      RequireAnswered(Outcome::NotAvailableOffline, ServiceDetail::NotHere, told.runtimeAnswers.at(index));
    }
    Assert::IsFalse(talk.Runtime<Encoding::ServedIntentRead>(3).served.has_value());
    Assert::IsFalse(talk.Runtime<Encoding::KeptValueRead>(4).bytes.has_value());
    RequireAnswered(Outcome::Rejected, ServiceDetail::NotHere, told.brokerAnswers.at(0));
    Assert::IsTrue(talk.Broker<Encoding::ChainRead>(1) == Encoding::ChainRead{.stretch = {}, .signatures = {}, .isLast = true});
  }

  TEST_METHOD(KeyEventsAreDroppedOnceTheirCauseIsHere)
  {
    const Bytes inception = Inception();
    const Bytes spent = KeyEventAfter({KeyEventName(inception)}, 1'000);
    const Bytes cause = KeyEventAfter({KeyEventName(inception)}, 2'000);
    const auto commitEvent = [](const Bytes& _event)
    { return Commit({Encoding::CommitKeyEvent{_event}, Encoding::CommitSignatures{SignaturesOver(KeyEventName(_event))}}); };
    const auto drop = Commit({Encoding::DropKeyEvents{.after = {KeyEventName(cause)}, .names = {KeyEventName(spent)}}});
    const Conversation talk({commitEvent(inception), commitEvent(spent), drop, commitEvent(cause), drop, drop,
                             Commit({Encoding::DropKeyEvents{.after = {}, .names = {KeyEventName(inception)}}}),
                             BrokerToStore{Encoding::ReadKeyEvents{.start = 0}}});
    const auto& answers = talk.machine.Told().brokerAnswers;
    RequireAnswered(Outcome::Rejected, ServiceDetail::NotHere, answers.at(2));
    Assert::IsTrue(answers.at(4).outcome == Outcome::Done && answers.at(5).outcome == Outcome::Done);
    RequireAnswered(Outcome::Rejected, PCode::Detail::BadValue, answers.at(6));
    const auto& read = talk.Broker<Encoding::KeyEventsRead>(7);
    Assert::AreEqual(std::size_t{2}, read.events.size());
    Assert::IsTrue(read.events[0].record == inception && read.events[1].record == cause);
  }

  TEST_METHOD(ADeviceThatSaidNothingLacksEverything)
  {
    DeviceChain device(0x11);
    const Bytes chunk = ChunkOf("one");
    const MadeChange creation = device.Create(Encoding::DecidedByOneDevice{device.Device()});
    const MadeChange first = device.Write(creation.name, {creation.name}, {ChunkName(chunk)});
    const MadeChange second = device.Write(creation.name, {first.name}, {ChunkName(chunk)});
    const Conversation talk({Keep(chunk), Commit({creation.entry}), Commit(EpochEntries(creation.name)),
                             Commit({first.entry, second.entry}),
                             RuntimeToStore{Encoding::ReadSyncState{.object = creation.name, .devices = {Name(0x21), Name(0x22)}}},
                             RuntimeToStore{Encoding::ReadSyncState{.object = Name(0x77), .devices = {Name(0x21)}}}});
    Assert::IsTrue(talk.Runtime<Encoding::SyncStateRead>(1) == Encoding::SyncStateRead{.heldCount = 3, .missingCounts = {3, 3}});
    RequireAnswered(Outcome::Rejected, ServiceDetail::NotHere, talk.machine.Told().runtimeAnswers.at(2));
  }

  TEST_METHOD(ObjectsAreListedByTheirType)
  {
    DeviceChain device(0x11);
    std::vector<Hash256> made;
    std::vector<Encoding::CommitEntry> entries;
    for (std::size_t index = 0; index < 3; ++index)
    {
      const MadeChange creation = device.Create(Encoding::MergeMode{});
      made.push_back(creation.name);
      entries.emplace_back(creation.entry);
    }
    std::ranges::sort(made);
    const auto list = [](std::uint32_t _type, std::optional<Hash256> _after)
    { return RuntimeToStore{Encoding::ListObjects{.objectType = _type, .after = _after}}; };
    const Conversation talk({Commit(std::move(entries)), list(OBJECT_TYPE, {}), list(OBJECT_TYPE, made[1]), list(OBJECT_TYPE, made[2]),
                             list(OBJECT_TYPE + 1, {})});
    Assert::IsTrue(talk.Runtime<Encoding::ObjectsListed>(0) == Encoding::ObjectsListed{.objects = made, .isLast = true});
    Assert::IsTrue(talk.Runtime<Encoding::ObjectsListed>(1) == Encoding::ObjectsListed{.objects = {made[2]}, .isLast = true});
    Assert::IsTrue(talk.Runtime<Encoding::ObjectsListed>(2) == Encoding::ObjectsListed{.objects = {}, .isLast = true});
    Assert::IsTrue(talk.Runtime<Encoding::ObjectsListed>(3) == Encoding::ObjectsListed{.objects = {}, .isLast = true});
  }

  TEST_METHOD(AnHeirsWriteIsTakenWithItsBrokersWordAndTheOrderIsReadBack)
  {
    DeviceChain removed(0x11);
    DeviceChain heir(0x22);
    const Bytes chunk = ChunkOf("one");
    const MadeChange creation = removed.Create(Encoding::DecidedByOneDevice{removed.Device()});
    const MadeChange first = removed.Write(creation.name, {creation.name}, {ChunkName(chunk)});
    MadeChange second = heir.Write(creation.name, {first.name}, {ChunkName(chunk)});
    const Encoding::CommitChange unstated = second.entry;
    second.entry.inheritedHead = first.name;
    const Conversation talk(
      {Keep(chunk), Commit({creation.entry}), Commit(EpochEntries(creation.name)), Commit({first.entry}), Commit({unstated}),
       Commit({second.entry}), BrokerToStore{Encoding::ReadWrites{.object = creation.name, .start = 0}},
       BrokerToStore{Encoding::ReadWrites{.object = creation.name, .start = 1}},
       BrokerToStore{Encoding::ReadWrites{.object = creation.name, .start = 9}},
       BrokerToStore{Encoding::ReadWrites{.object = Name(0x77), .start = 0}},
       BrokerToStore{Encoding::ReadHeldThrough{.device = removed.Device(), .upTo = 9}},
       BrokerToStore{Encoding::ReadHeldThrough{.device = removed.Device(), .upTo = 1}},
       BrokerToStore{Encoding::ReadHeldThrough{.device = Name(0x77), .upTo = 9}}, RuntimeToStore{Encoding::ReadObject{creation.name}},
       BrokerToStore{Encoding::StateOrderHead{.object = creation.name, .head = first.name}},
       RuntimeToStore{Encoding::ReadObject{creation.name}},
       BrokerToStore{Encoding::StateOrderHead{.object = creation.name, .head = Name(0x77)}},
       BrokerToStore{Encoding::StateHeirs{.self = {}, .heirs = {{.device = removed.Device(), .heir = heir.Device(), .start = 2}}}},
       RuntimeToStore{Encoding::ReadObject{creation.name}}});
    // The heir's write is the head by itself. A broker may state another, and one that is no write of the object is not given.
    Assert::IsTrue(talk.Runtime<Encoding::ObjectRead>(1).heads == std::vector{second.name});
    Assert::IsTrue(talk.Runtime<Encoding::ObjectRead>(2).heads == std::vector{first.name});
    Assert::IsTrue(talk.Runtime<Encoding::ObjectRead>(3).heads == std::vector{second.name});
    const auto& answers = talk.machine.Told().brokerAnswers;
    RequireAnswered(Outcome::Rejected, ServiceDetail::NotDecidedHere, answers.at(3));
    RequireAnswered(Outcome::Done, ServiceDetail::None, answers.at(4));
    Assert::IsTrue(talk.Broker<Encoding::WritesRead>(5) ==
                   Encoding::WritesRead{.changes = {first.entry.change, second.entry.change}, .count = 2, .isLast = true});
    Assert::IsTrue(talk.Broker<Encoding::WritesRead>(6) ==
                   Encoding::WritesRead{.changes = {second.entry.change}, .count = 2, .isLast = true});
    Assert::IsTrue(talk.Broker<Encoding::WritesRead>(7) == Encoding::WritesRead{.changes = {}, .count = 2, .isLast = true});
    RequireAnswered(Outcome::Rejected, ServiceDetail::NotHere, answers.at(8));
    Assert::IsTrue(talk.Broker<Encoding::HeldThroughRead>(9).through == Encoding::ItemLink{.number = 2, .hash = first.link});
    Assert::IsTrue(talk.Broker<Encoding::HeldThroughRead>(10).through == Encoding::ItemLink{.number = 1, .hash = creation.link});
    Assert::IsTrue(talk.Broker<Encoding::HeldThroughRead>(11).through == Encoding::ItemLink{});
  }

  // P48: a call that the removed device sent is a link whose item no other store keeps. The heir goes on after the
  // device's last write all the same.
  TEST_METHOD(AnHeirsStartPassesOverACallThatTheRemovedDeviceSent)
  {
    DeviceChain removed(0x11);
    const Bytes chunk = ChunkOf("one");
    const MadeChange creation = removed.Create(Encoding::DecidedByOneDevice{removed.Device()});
    const Encoding::CommitLink call = removed.Link(0x42, Encoding::LinkKind::Call);
    const MadeChange write = removed.Write(creation.name, {creation.name}, {ChunkName(chunk)});
    const Conversation talk({Keep(chunk), Commit({creation.entry}), Commit(EpochEntries(creation.name)), Commit({call}),
                             Commit({write.entry}), BrokerToStore{Encoding::ReadHeldThrough{.device = removed.Device(), .upTo = 9}}});
    Assert::IsTrue(talk.Broker<Encoding::HeldThroughRead>(4).through == Encoding::ItemLink{.number = 3, .hash = write.link},
                   L"the heir gets nothing that was written after the first call");
  }

  // And so it does past a grant of a key and past the manifest of a backup, which stand on the chain as a call does.
  TEST_METHOD(AnHeirsStartPassesOverAKeyGrantAndABackupManifest)
  {
    DeviceChain removed(0x11);
    const Bytes chunk = ChunkOf("one");
    const MadeChange creation = removed.Create(Encoding::DecidedByOneDevice{removed.Device()});
    const Encoding::CommitLink grant = removed.Link(0x43, Encoding::LinkKind::KeyGrant);
    const Encoding::CommitLink manifest = removed.Link(0x44, Encoding::LinkKind::BackupManifest);
    const Encoding::CommitLink record = removed.Link(0x45, Encoding::LinkKind::EpochRecord);
    const MadeChange write = removed.Write(creation.name, {creation.name}, {ChunkName(chunk)});
    const Conversation talk({Keep(chunk), Commit({creation.entry}), Commit(EpochEntries(creation.name)), Commit({grant, manifest, record}),
                             Commit({write.entry}), BrokerToStore{Encoding::ReadHeldThrough{.device = removed.Device(), .upTo = 9}}});
    Assert::IsTrue(talk.Broker<Encoding::HeldThroughRead>(4).through == Encoding::ItemLink{.number = 5, .hash = write.link},
                   L"the heir gets nothing that was written after a grant or a backup");
  }

  // A change that no store here can show still ends the start: what it did to an object is not known, so the heir
  // does not write over it. The device that holds it has to show it, or the owner cuts the chain below it.
  TEST_METHOD(AnHeirsStartEndsAtAChangeThatNobodyShows)
  {
    DeviceChain removed(0x11);
    const Bytes chunk = ChunkOf("one");
    const MadeChange creation = removed.Create(Encoding::DecidedByOneDevice{removed.Device()});
    const Encoding::CommitLink lacked = removed.Link(0x42, Encoding::LinkKind::Change);
    const MadeChange write = removed.Write(creation.name, {creation.name}, {ChunkName(chunk)});
    const Conversation talk({Keep(chunk), Commit({creation.entry}), Commit(EpochEntries(creation.name)), Commit({lacked}),
                             Commit({write.entry}), BrokerToStore{Encoding::ReadHeldThrough{.device = removed.Device(), .upTo = 9}}});
    Assert::IsTrue(talk.Broker<Encoding::HeldThroughRead>(4).through == Encoding::ItemLink{.number = 1, .hash = creation.link},
                   L"the heir started above a change that it was never shown");
  }

  // A device that signs a change as if it were a call does not get it past the heir: the heir starts above the link,
  // and the change has no place on the chain afterwards, because its link is another one.
  TEST_METHOD(AChangeThatWasSignedAsACallNeverCounts)
  {
    DeviceChain removed(0x11);
    DeviceChain honest = removed;
    const Bytes chunk = ChunkOf("one");
    const MadeChange creation = removed.Create(Encoding::DecidedByOneDevice{removed.Device()});
    static_cast<void>(honest.Create(Encoding::DecidedByOneDevice{removed.Device()}));
    // What the device would have signed had it said what the item is, which it does not show yet.
    const MadeChange hidden = honest.Write(creation.name, {creation.name}, {ChunkName(chunk)});
    const Encoding::ChainEntry asCall{.number = 2, .kind = Encoding::LinkKind::Call, .item = hidden.name, .previous = creation.link};
    const Hash256 link = ObjectStoreCore::LinkOf(removed.Device(), asCall);
    Assert::IsTrue(link != hidden.link, L"the kind is not in the link");
    const Conversation talk({Keep(chunk), Commit({creation.entry}), Commit(EpochEntries(creation.name)),
                             Commit({Encoding::CommitLink{.device = removed.Device(), .entry = asCall}}),
                             BrokerToStore{Encoding::ReadHeldThrough{.device = removed.Device(), .upTo = 9}}, Commit({hidden.entry}),
                             RuntimeToStore{Encoding::ReadObject{creation.name}},
                             BrokerToStore{Encoding::ReadHeldThrough{.device = removed.Device(), .upTo = 9}}});
    Assert::IsTrue(talk.Broker<Encoding::HeldThroughRead>(3).through == Encoding::ItemLink{.number = 2, .hash = link});
    RequireAnswered(Outcome::Rejected, ServiceDetail::ChainMoved, talk.machine.Told().brokerAnswers.at(4));
    Assert::IsTrue(talk.Runtime<Encoding::ObjectRead>(1).heads == std::vector{creation.name}, L"the change counts after all");
    Assert::IsTrue(talk.Broker<Encoding::HeldThroughRead>(5).through == Encoding::ItemLink{.number = 2, .hash = link});
  }

  TEST_METHOD(WhoeverReadsIsGivenTheHeirsVersionOnceTheHeirIsStated)
  {
    DeviceChain removed(0x11);
    DeviceChain heir(0x22);
    const Bytes chunk = ChunkOf("one");
    const MadeChange creation = removed.Create(Encoding::DecidedByOneDevice{removed.Device()});
    const MadeChange first = removed.Write(creation.name, {creation.name}, {ChunkName(chunk)});
    const MadeChange held = removed.Write(creation.name, {first.name}, {ChunkName(chunk)});
    const BrokerToStore read{Encoding::ReadWrites{.object = creation.name, .start = 0}};
    const Conversation talk({Keep(chunk), Commit({creation.entry}), Commit(EpochEntries(creation.name)), Commit({first.entry, held.entry}),
                             RuntimeToStore{Encoding::ReadObject{creation.name}},
                             BrokerToStore{Encoding::StateHeirs{.self = {}, .heirs = {{removed.Device(), heir.Device(), 2}}}},
                             RuntimeToStore{Encoding::ReadObject{creation.name}}, read});
    Assert::IsTrue(talk.Runtime<Encoding::ObjectRead>(1).heads == std::vector{held.name});
    Assert::IsTrue(talk.Runtime<Encoding::ObjectRead>(2).heads == std::vector{first.name});
    Assert::AreEqual(std::uint64_t{2}, talk.Runtime<Encoding::ObjectRead>(2).changeCount);
    RequireAnswered(Outcome::Done, ServiceDetail::None, talk.machine.Told().brokerAnswers.at(3));
    Assert::AreEqual(std::size_t{2}, talk.Broker<Encoding::WritesRead>(4).changes.size());
  }

  TEST_METHOD(ARefusalSaysWhatThePresentStateIs)
  {
    DeviceChain device(0x11);
    const Bytes chunk = ChunkOf("one");
    const MadeChange creation = device.Create(Encoding::DecidedByOneDevice{device.Device()});
    const MadeChange write = device.Write(creation.name, {creation.name}, {ChunkName(chunk)});
    const MadeChange late = device.Write(creation.name, {creation.name}, {ChunkName(chunk)});
    const Conversation talk({Keep(chunk), Commit({creation.entry}), Commit(EpochEntries(creation.name)), Commit({write.entry}),
                             Commit({late.entry}), Commit({write.entry}), Commit({Encoding::CommitServedIntent{Served(0x72, "first")}}),
                             Commit({Encoding::CommitServedIntent{Served(0x72, "second")}})});
    const auto& answers = talk.machine.Told().brokerAnswers;
    RequireAnswered(Outcome::Conflict, ServiceDetail::HeadsMoved, answers.at(3));
    Assert::IsTrue(talk.Broker<Encoding::EntriesCommitted>(3).refusal.heads == std::vector{write.name});
    RequireAnswered(Outcome::Rejected, ServiceDetail::ChainMoved, answers.at(4));
    Assert::IsTrue(talk.Broker<Encoding::EntriesCommitted>(4).refusal.chainEnd == Encoding::ItemLink{.number = 2, .hash = write.link});
    RequireAnswered(Outcome::Rejected, ServiceDetail::IntentKnown, answers.at(6));
    Assert::IsTrue(talk.Broker<Encoding::EntriesCommitted>(6).refusal.knownIntent == Served(0x72, "first"));
  }

  TEST_METHOD(ACommitThatIsLargerThanARecordUsesNoNumber)
  {
    DeviceChain device(0x11);
    const Encoding::CommitLink link = device.Link(0x42, Encoding::LinkKind::Call);
    std::vector<Encoding::CommitEntry> entries{link};
    for (std::uint8_t name = 1; name <= 4; ++name)
    {
      entries.emplace_back(
        Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Broker, .value = {Name(name), Bytes(Encoding::KEPT_BYTES_MAX, name)}});
    }
    const Conversation talk({Commit(std::move(entries)), Commit({link})});
    RequireAnswered(Outcome::Rejected, PCode::Detail::TooLarge, talk.machine.Told().brokerAnswers.at(0));
    RequireAnswered(Outcome::Done, ServiceDetail::None, talk.machine.Told().brokerAnswers.at(1));
  }

  TEST_METHOD(AServiceSeesItsOwnValues)
  {
    using Owner = Encoding::KeptValueOwner;
    const Conversation talk(
      {Commit({Encoding::CommitKeptValue{Owner::Broker, {Name(0x01), {1}}}, Encoding::CommitKeptValue{Owner::Broker, {Name(0x02), {2}}},
               Encoding::CommitKeptValue{Owner::Runtime, {Name(0x03), {3}}}}),
       Commit({Encoding::ForgetKeptValue{Name(0x01)}}), BrokerToStore{Encoding::ListKeptValues{}},
       RuntimeToStore{Encoding::ListKeptValues{}}, RuntimeToStore{Encoding::ReadKeptValue{Name(0x02)}},
       RuntimeToStore{Encoding::CommitKeptValues{.set = {{Name(0x04), {4}}}, .forget = {Name(0x03)}}},
       RuntimeToStore{Encoding::ListKeptValues{}}, RuntimeToStore{Encoding::ListKeptValues{.after = Name(0x04)}}});
    RequireAllDone(talk.machine.Told());
    Assert::IsTrue(talk.Broker<Encoding::KeptValuesListed>(2).names == std::vector{Name(0x02)});
    Assert::IsTrue(talk.Runtime<Encoding::KeptValuesListed>(0).names == std::vector{Name(0x03)});
    Assert::IsFalse(talk.Runtime<Encoding::KeptValueRead>(1).bytes.has_value());
    Assert::IsTrue(talk.Runtime<Encoding::KeptValuesListed>(3).names == std::vector{Name(0x04)});
    Assert::IsTrue(talk.Runtime<Encoding::KeptValuesListed>(4).names.empty());
  }

  TEST_METHOD(ReviewAMachineWithoutDeviceKeysKeepsAHandedLogInParts)
  {
    // What BrokerCore/Joiner asks of a store that holds nothing but the machine's keys: the log in parts of 30 events,
    // and with the last part the certificate, the device's keys and an end to the machine's. The power goes in between.
    constexpr std::size_t EVENT_COUNT = 70;
    constexpr std::size_t PART_COUNT = 30;
    const Hash256 machineKeys = Name(0x05);
    const Hash256 deviceKeys = Name(0x01);
    std::vector<Bytes> events{Inception()};
    while (events.size() < EVENT_COUNT)
    {
      events.push_back(KeyEventAfter({KeyEventName(events.back())}, events.size()));
    }
    const auto partFrom = [&](std::size_t _first)
    {
      std::vector<Encoding::CommitEntry> part;
      for (std::size_t index = _first; index < std::min(_first + PART_COUNT, EVENT_COUNT); ++index)
      {
        part.emplace_back(Encoding::CommitKeyEvent{events[index]});
        part.emplace_back(Encoding::CommitSignatures{SignaturesOver(KeyEventName(events[index]))});
      }
      return part;
    };
    const auto keep = [](const Hash256& _name)
    { return Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Broker, .value = {.name = _name, .bytes = {1, 2, 3}}}; };
    const Step readEvents = BrokerToStore{Encoding::ReadKeyEvents{.start = 0}};

    Conversation talk({Commit({keep(machineKeys)}), Commit(partFrom(0)), Commit(partFrom(PART_COUNT))});
    RequireAllDone(talk.machine.Told());
    talk.machine.SwitchOff();

    // The next start finds the events, the machine's keys and no device's.
    talk.machine.Start(
      {readEvents, BrokerToStore{Encoding::ReadKeptValue{machineKeys}}, BrokerToStore{Encoding::ReadKeptValue{deviceKeys}}},
      {.waitsForEach = true});
    Assert::IsTrue(talk.machine.RunUntilAnswered());
    RequireAllDone(talk.machine.Told());
    Assert::AreEqual(2 * PART_COUNT, talk.Broker<Encoding::KeyEventsRead>(0).events.size());
    Assert::IsTrue(talk.Broker<Encoding::KeptValueRead>(1).bytes.has_value());
    Assert::IsFalse(talk.Broker<Encoding::KeptValueRead>(2).bytes.has_value());
    talk.machine.SwitchOff();

    std::vector<Encoding::CommitEntry> last = partFrom(2 * PART_COUNT);
    last.emplace_back(Encoding::CommitCredentials{Written(Encoding::WriteCredentials({.items = {SomeCertificate(0x41)}}))});
    last.emplace_back(keep(deviceKeys));
    last.emplace_back(Encoding::ForgetKeptValue{machineKeys});
    talk.machine.Start({Commit(std::move(last)), readEvents, BrokerToStore{Encoding::ReadKeptValue{machineKeys}},
                        BrokerToStore{Encoding::ReadKeptValue{deviceKeys}}},
                       {.waitsForEach = true});
    Assert::IsTrue(talk.machine.RunUntilAnswered());
    RequireAllDone(talk.machine.Told());
    const auto& all = talk.Broker<Encoding::KeyEventsRead>(1);
    Assert::AreEqual(EVENT_COUNT, all.events.size());
    for (std::size_t index = 0; index < EVENT_COUNT; ++index)
    {
      Assert::IsTrue(all.events[index].record == events[index]);
      Assert::IsTrue(all.events[index].signatures == SignaturesOver(KeyEventName(events[index])));
    }
    Assert::IsFalse(talk.Broker<Encoding::KeptValueRead>(2).bytes.has_value());
    Assert::IsTrue(talk.Broker<Encoding::KeptValueRead>(3).bytes.has_value());
  }

  TEST_METHOD(ALongListComesInParts)
  {
    const Bytes inception = Inception();
    std::vector<Encoding::CommitEntry> events{Encoding::CommitKeyEvent{inception},
                                              Encoding::CommitSignatures{SignaturesOver(KeyEventName(inception))}};
    Hash256 last = KeyEventName(inception);
    for (std::uint64_t time = 1; time <= 9; ++time)
    {
      const Bytes event = KeyEventAfter({last}, time);
      last = KeyEventName(event);
      events.emplace_back(Encoding::CommitKeyEvent{event});
      events.emplace_back(Encoding::CommitSignatures{SignaturesOver(last)});
    }
    std::vector<Encoding::Credential> certificates{SomeCertificate(0x41), SomeCertificate(0x42), SomeCertificate(0x43)};
    std::ranges::sort(certificates, {}, [](const Encoding::Credential& _one) { return Encoding::NameOf(_one); });
    const Bytes credentials = Written(Encoding::WriteCredentials({.items = certificates}));
    const Conversation talk({Commit(std::move(events)), Commit({Encoding::CommitCredentials{credentials}}),
                             BrokerToStore{Encoding::ReadKeyEvents{.start = 0}}, BrokerToStore{Encoding::ReadKeyEvents{.start = 8}},
                             BrokerToStore{Encoding::ReadKeyEvents{.start = 99}},
                             BrokerToStore{Encoding::ReadStoredCredentials{.start = 0}}});
    RequireAllDone(talk.machine.Told());
    const auto& all = talk.Broker<Encoding::KeyEventsRead>(2);
    Assert::AreEqual(std::size_t{10}, all.events.size());
    Assert::IsTrue(all.isLast && all.events[0].record == inception);
    Assert::IsTrue(all.events[9].signatures == SignaturesOver(last));
    Assert::AreEqual(std::size_t{2}, talk.Broker<Encoding::KeyEventsRead>(3).events.size());
    Assert::IsTrue(talk.Broker<Encoding::KeyEventsRead>(4) == Encoding::KeyEventsRead{.events = {}, .isLast = true});
    Assert::IsTrue(talk.Broker<Encoding::StoredCredentialsRead>(5) ==
                   Encoding::StoredCredentialsRead{.credentials = credentials, .next = 3, .isLast = true});
  }

  TEST_METHOD(AnItemOfSeveralRecordsComesBackWhole)
  {
    // The largest chunk there is takes two records.
    Bytes content(Encoding::CHUNK_CONTENT_BYTES_MAX - Crypto::CONTENT_TAG_BYTES, 0x5A);
    content.back() = 0x5B;
    const Bytes chunk = ChunkOf(std::span<const std::uint8_t>(content));
    const Hash256 name = ChunkName(chunk);
    const Encoding::ReadItem read{.kind = Encoding::StoredItemKind::Chunk, .name = name, .object = Name(0x01)};
    // The client leaves room for a mebibyte, so what it hears first is that this is more.
    Conversation talk({Keep(chunk), Keep(chunk), RuntimeToStore{read}});
    RequireAnswered(Outcome::Rejected, PCode::Detail::ResultTooLarge, talk.machine.Told().runtimeAnswers.at(2));
    Assert::AreEqual(std::size_t{2}, talk.machine.Stored().size(), L"it is stored twice");

    talk.machine.SwitchOff();
    ObjectStoreCore::StoreIndex index;
    const Records records = talk.machine.Stored();
    for (const Bytes& record : records)
    {
      Assert::IsTrue(index.TakeRecord(record).has_value());
    }
    Assert::IsTrue(ItemIn(records, index, Encoding::ItemKind::Chunk, name) == chunk);
  }

  TEST_METHOD(AStoreItCannotReadIsLeftAsItIs)
  {
    Machine machine(1);
    machine.WriteToStore(TextBytes("what a later build wrote"));
    const Records before = machine.Stored();
    machine.Start({Keep(ChunkOf("one"))});
    Assert::IsTrue(machine.RunUntilAnswered());
    Assert::AreEqual(Encoding::STATUS_STORE_UNREAD, machine.Told().storeExitStatus.value_or(0));
    Assert::IsTrue(machine.Stored() == before);
    Assert::AreEqual(std::size_t{1}, machine.Simulation().ConsoleLines().size());
  }

  // P48: before the kind of an item was in its link, a link was the hash of less. A store that was written then holds
  // signatures over links that no chain has now, and it does not open: it is not read as if nothing had been signed.
  TEST_METHOD(AStoreFromBeforeTheKindWasInTheLinkDoesNotOpen)
  {
    DeviceChain device(0x11);
    const MadeChange creation = device.Create(Encoding::MergeMode{});
    Bytes before(device.Device().begin(), device.Device().end());
    before.resize(before.size() + 8);
    before[device.Device().size()] = 1; // the number, and after it the link before, which the first has none of
    before.insert(before.end(), Crypto::HASH256_BYTES, 0);
    before.insert(before.end(), creation.name.begin(), creation.name.end());
    const Hash256 linkBefore = Crypto::HashOf(Crypto::HashKind::ChainLink, before);
    Assert::IsTrue(linkBefore != creation.link);
    Machine machine(1);
    machine.WriteToStore(Written(Encoding::WriteStoreRecord(Encoding::StoreCommit{
      .entries = {Encoding::ChangeEntry{creation.entry.change}, Encoding::SignatureEntry{SignaturesOver(linkBefore)}}})));
    const Records stored = machine.Stored();
    machine.Start({Keep(ChunkOf("one"))});
    Assert::IsTrue(machine.RunUntilAnswered());
    Assert::AreEqual(Encoding::STATUS_STORE_UNREAD, machine.Told().storeExitStatus.value_or(0));
    Assert::AreEqual(std::size_t{0}, machine.Told().AnsweredCount(), L"it answered from a store of another format");
    Assert::IsTrue(machine.Stored() == stored);
    Assert::AreEqual(std::size_t{1}, machine.Simulation().ConsoleLines().size());
  }

  TEST_METHOD(ADamagedStoreIsRefusedAndLeftAsItIs)
  {
    Machine machine(1);
    machine.Start({Keep(ChunkOf("one")), Keep(ChunkOf("two")), Keep(ChunkOf("three"))});
    Assert::IsTrue(machine.RunUntilAnswered());
    machine.SwitchOff();
    const Records before = machine.Stored();
    machine.Simulation().DamageRecord(machine.Number(), ObjectStoreCoreTests::INSTALLATION, Encoding::OBJECT_STORE_NAME, 0);
    machine.Start({Keep(ChunkOf("four"))});
    Assert::IsTrue(machine.RunUntilAnswered());
    Assert::AreEqual(Encoding::STATUS_STORE_DAMAGED, machine.Told().storeExitStatus.value_or(0));
    Assert::AreEqual(std::size_t{0}, machine.Told().AnsweredCount(), L"it answered from a damaged store");
    Assert::AreEqual(before.size(), machine.Stored().size());
    Assert::AreEqual(std::size_t{1}, machine.Simulation().ConsoleLines().size());
  }

  TEST_METHOD(AProcessThatIsNotStartedAsAServiceEnds)
  {
    Machine machine(1);
    const auto process = machine.Simulation().Launch(machine.Number(), "ObjectStore", "nonsense");
    machine.Simulation().RunFor(MINUTE);
    Assert::AreEqual(ObjectStoreCore::EXIT_NOT_STARTED, machine.Simulation().ExitStatus(process).value_or(0));
  }
};

} // namespace Neuron::ObjectStoreCoreTests
