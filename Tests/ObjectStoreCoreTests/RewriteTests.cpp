// Tests/ObjectStoreCoreTests/RewriteTests.cpp
//
// The store written anew under its other name (ADR-114): what the new one holds, which of two a start takes for the
// store, and what it refuses to choose between. And the store's half of forgetting intents (ADR-115), which only a store
// that is written anew makes room by.
#include "pch.h"
#include "Encoding/LauncherRecords.h"
#include "ObjectStoreCore/IndexRecords.h"
#include "ObjectStoreCore/ItemReading.h"
#include "ObjectStoreCore/ObjectStorage.h"
#include "Tests/ObjectStoreCoreTests/StoreFixtures.h"
#include "Tests/ObjectStoreCoreTests/StoreMachine.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ObjectStoreCoreTests
{
namespace
{

using Encoding::BrokerToStore;
using Encoding::ItemKind;
using Encoding::RuntimeToStore;
using Encoding::StoreCommit;
using ObjectStoreCore::CommitOrigin;
using ObjectStoreCore::ObjectStorage;
using ObjectStoreCore::RewriteReport;
using ObjectStoreCore::RewriteRule;
using ObjectStoreCore::StoreFault;
using ObjectStoreCore::StoreIndex;
using PCode::Outcome;

constexpr std::uint8_t DEVICE = 0x11;

/// Written anew as soon as a third of a store of any size is of no use, a little in each turn.
constexpr RewriteRule EAGER{.storeBytesMin = 1, .deadPercentMin = 30, .growthPercent = 10, .turnBytesMax = 3000};
constexpr RewriteRule NEVER{.storeBytesMin = std::numeric_limits<std::uint64_t>::max()};

[[nodiscard]] Bytes Filling(std::uint8_t _byte, std::size_t _size = 6000)
{
  return Bytes(_size, _byte);
}

[[nodiscard]] Bytes Commits(const Encoding::StoreEntry& _entry)
{
  return Written(Encoding::WriteStoreRecord(StoreCommit{.entries = {_entry}}));
}

[[nodiscard]] Step Commit(std::vector<Encoding::CommitEntry> _entries)
{
  return BrokerToStore{Encoding::CommitEntries{std::move(_entries)}};
}

template <class Result, class Answer> [[nodiscard]] const Result* ResultIn(const Answer& _answer)
{
  return _answer.outcome == Outcome::Done && _answer.results ? std::get_if<Result>(&*_answer.results) : nullptr;
}

/// Work that leaves much behind that is of no use: values that are replaced and forgotten, beside what stays.
struct DyingWork
{
  Script script;
  Script reads;
  Hash256 object{};
  std::vector<Hash256> chunks;
};

[[nodiscard]] DyingWork SomeDyingWork()
{
  DyingWork work;
  DeviceChain device(DEVICE);
  const Bytes inception = Inception();
  work.script.push_back(Commit({Encoding::CommitKeyEvent{inception}, Encoding::CommitSignatures{SignaturesOver(KeyEventName(inception))}}));
  const MadeChange creation = device.Create(Encoding::DecidedByOneDevice{device.Device()});
  work.object = creation.name;
  work.script.push_back(Commit({creation.entry, Encoding::CommitSignatures{SignaturesOver(creation.link)}}));
  work.script.push_back(Commit(EpochEntries(creation.name)));
  Hash256 head = creation.name;
  for (std::uint8_t round = 0; round != 6; ++round)
  {
    const Bytes chunk = ChunkOf(std::string(200, static_cast<char>('a' + round)));
    work.chunks.push_back(ChunkName(chunk));
    work.script.emplace_back(RuntimeToStore{Encoding::KeepChunk{.object = creation.name, .chunk = chunk}});
    const MadeChange write = device.Write(creation.name, {head}, work.chunks, Name(static_cast<std::uint8_t>(0x70 + round)));
    head = write.name;
    work.script.push_back(Commit({write.entry, Encoding::CommitSignatures{SignaturesOver(write.link)},
                                  Encoding::CommitServedIntent{Served(static_cast<std::uint8_t>(0x70 + round))}}));
    // A value that is replaced by the next round's, and one that is forgotten.
    work.script.emplace_back(RuntimeToStore{Encoding::CommitKeptValues{
      .set = {{Name(0x02), Filling(round)}, {Name(static_cast<std::uint8_t>(0x20 + round)), Filling(round)}}, .forget = {}}});
    work.script.emplace_back(
      RuntimeToStore{Encoding::CommitKeptValues{.set = {}, .forget = {Name(static_cast<std::uint8_t>(0x20 + round))}}});
    work.script.push_back(Commit({Encoding::CommitKeptValue{Encoding::KeptValueOwner::Broker, {Name(0x01), Filling(round, 3000)}}}));
  }
  work.script.push_back(Commit({device.Link(0x42, Encoding::LinkKind::Call)}));
  work.reads.emplace_back(RuntimeToStore{Encoding::ReadChanges{.object = creation.name, .start = 0}});
  for (const Hash256& chunk : work.chunks)
  {
    work.reads.emplace_back(
      RuntimeToStore{Encoding::ReadItem{.kind = Encoding::StoredItemKind::Chunk, .name = chunk, .object = creation.name}});
  }
  work.reads.emplace_back(BrokerToStore{Encoding::ReadChain{.device = Name(DEVICE), .after = 0}});
  work.reads.emplace_back(BrokerToStore{
    Encoding::ReadEpoch{.epoch = EpochOf(creation.name).name, .keyGroup = Name(0x57), .signedBy = DeviceChain(DEVICE).Device()}});
  return work;
}

[[nodiscard]] StoreIndex IndexOf(const Records& _records)
{
  StoreIndex index;
  for (const Bytes& record : _records)
  {
    Assert::IsTrue(index.TakeRecord(record).has_value(), L"a record is not taken again");
  }
  return index;
}

[[nodiscard]] std::uint64_t BytesOf(const Records& _records)
{
  std::uint64_t bytes = 0;
  for (const Bytes& record : _records)
  {
    bytes += record.size();
  }
  return bytes;
}

[[nodiscard]] bool WasSaid(Machine& _machine, std::string_view _text)
{
  return std::ranges::any_of(_machine.Simulation().ConsoleLines(),
                             [_text](const auto& _line) { return _line.text.find(_text) != std::string::npos; });
}

/// The storage by itself on a machine, with the test in the place of the service.
class ByHand
{
public:
  explicit ByHand(Machine& _machine, const RewriteRule& _rule = NEVER)
  {
    _machine.Simulation().AddProgram("ByHand", {});
    m_port = &_machine.Simulation().PortOf(_machine.Simulation().Launch(_machine.Number(), "ByHand", {}));
    Assert::IsTrue(m_port->OpenInstallation(TextBytes(INSTALLATION)).has_value());
    m_storage = std::make_unique<ObjectStorage>(*m_port, ObjectStoreCore::HELD_BYTES_MAX, _rule);
    m_storage->Open();
    while (!m_storage->IsOpen() && !m_storage->Failure())
    {
      HandOn();
    }
  }

  [[nodiscard]] ObjectStorage& Storage()
  {
    return *m_storage;
  }

  void HandOn()
  {
    m_storage->Handle(m_port->Wait(Platform::WAIT_FOREVER));
  }

  /// One turn as the service has it. False once nothing is under way.
  [[nodiscard]] bool Turn()
  {
    const bool isMore = m_storage->AdvanceRewrite(m_port->MonotonicNanoseconds());
    m_storage->WriteWaiting();
    if (m_storage->Failure())
    {
      return false;
    }
    if (isMore)
    {
      return true;
    }
    if (!m_storage->IsRewriting() && m_storage->IsDurable(m_storage->Receipt()))
    {
      return false;
    }
    HandOn();
    return true;
  }

  /// Until everything is durable and no store is being written.
  void Settle()
  {
    while (Turn())
    {
    }
    if (const auto& failure = m_storage->Failure())
    {
      Assert::Fail(std::format(L"the storage failed: {} {}", failure->index(),
                               std::holds_alternative<Platform::PortFault>(*failure)
                                 ? static_cast<std::uint32_t>(std::get<Platform::PortFault>(*failure))
                                 : static_cast<std::uint32_t>(std::get<StoreFault>(*failure)))
                     .c_str());
    }
  }

  [[nodiscard]] Hash256 Keep(const Bytes& _chunk)
  {
    const auto name = m_storage->KeepItem(ItemKind::Chunk, _chunk);
    Assert::IsTrue(name.has_value());
    return *name;
  }

  void Commit(const Encoding::StoreEntry& _entry, CommitOrigin _origin = CommitOrigin::Own)
  {
    Assert::IsTrue(m_storage->Commit(StoreCommit{.entries = {_entry}}, {}, _origin).has_value());
  }

  /// Reads an item back from the store as it is now.
  [[nodiscard]] std::optional<Bytes> Read(ItemKind _kind, const Hash256& _name)
  {
    const ObjectStoreCore::HeldItem* held = m_storage->Index().FindItem(_kind, _name);
    if (held == nullptr)
    {
      return std::nullopt;
    }
    ObjectStoreCore::ItemReading reading;
    const Bytes* bytes = reading.Find(_kind, _name, *held);
    while (bytes == nullptr)
    {
      m_storage->ReadFor(reading);
      if (reading.IsLacking())
      {
        HandOn();
      }
      Assert::IsFalse(m_storage->Failure().has_value());
      bytes = reading.Find(_kind, _name, *held);
    }
    m_storage->StopReading();
    return *bytes;
  }

private:
  Platform::Port* m_port = nullptr;
  std::unique_ptr<ObjectStorage> m_storage;
};

[[nodiscard]] Encoding::KeptValueEntry Value(std::uint8_t _name, Bytes _value)
{
  return {.service = Encoding::KeepingService::Runtime, .name = Name(_name), .value = std::move(_value)};
}

/// The first record of a copy and its last, for a store that holds nothing between them.
[[nodiscard]] Records EmptyCopy(std::uint64_t _generation, bool _isWhole)
{
  Records records{Commits(Encoding::CopyBegunEntry{.generation = _generation})};
  if (_isWhole)
  {
    records.push_back(Commits(Encoding::CopyWholeEntry{.generation = _generation, .recordCount = 1}));
  }
  return records;
}

/// Starts the store on a machine, and gives how it ended if it did.
[[nodiscard]] std::optional<std::uint32_t> StartAndAsk(Machine& _machine)
{
  _machine.Start({BrokerToStore{Encoding::ReadChain{.device = Name(DEVICE), .after = 0}}});
  Assert::IsTrue(_machine.RunUntilAnswered());
  Assert::IsTrue(_machine.Told().storeExitStatus.has_value() || _machine.Told().brokerAnswers.size() == 1,
                 L"the store neither ended nor answered");
  return _machine.Told().storeExitStatus;
}

} // namespace

TEST_CLASS(RewriteTests)
{
public:
  TEST_METHOD(AnIndexWritesItselfAsCommitsThatMakeTheSameIndex)
  {
    Machine machine(1, {}, ObjectStoreCore::HELD_BYTES_MAX, NEVER);
    const DyingWork work = SomeDyingWork();
    machine.Start(work.script, {.waitsForEach = true});
    Assert::IsTrue(machine.RunUntilAnswered());
    RequireAllDone(machine.Told());
    const Records records = machine.Stored();
    const StoreIndex index = IndexOf(records);

    StoreIndex copy;
    Assert::IsTrue(copy.TakeRecord(Commits(Encoding::CopyBegunEntry{.generation = 1})).has_value());
    for (const auto& [item, held] : index.Items())
    {
      const auto bytes = ItemIn(records, index, item.first, item.second);
      if (!bytes)
      {
        Assert::Fail(L"an item of the index is not in the store");
        return;
      }
      copy.TakeCopiedItem(item.first, item.second, *bytes, 1);
    }
    ObjectStoreCore::IndexRecords writer(index);
    std::uint64_t writtenBytes = 0;
    for (;;)
    {
      const auto record = writer.Next();
      Assert::IsTrue(record.has_value());
      if (!*record)
      {
        break;
      }
      writtenBytes += (*record)->size();
      Assert::IsTrue(copy.TakeRecord(**record).has_value(), L"the index does not take what an index wrote");
    }
    Assert::IsTrue(copy.HoldsTheSameAs(index));
    Assert::IsTrue(copy.IsHalfCopied());
    Assert::IsTrue(copy.TakeRecord(Commits(Encoding::CopyWholeEntry{.generation = 1, .recordCount = copy.ReadCount()})).has_value());
    Assert::IsFalse(copy.IsHalfCopied());
    // The values that were replaced and forgotten are most of what was stored, and none of what is written.
    Assert::IsTrue(writtenBytes * 3 < BytesOf(records));
    Assert::IsTrue(copy.FindKeptValue(Encoding::KeepingService::Runtime, Name(0x02)) != nullptr &&
                   *copy.FindKeptValue(Encoding::KeepingService::Runtime, Name(0x02)) == Filling(5));
    Assert::IsTrue(copy.FindKeptValue(Encoding::KeepingService::Runtime, Name(0x21)) == nullptr);
  }

  TEST_METHOD(ARecordOfACopyStandsOnlyWhereACopyHasIt)
  {
    const Bytes begun = Commits(Encoding::CopyBegunEntry{.generation = 3});
    const Bytes value = Commits(Value(0x01, {1}));
    const auto whole = [](std::uint64_t _generation, std::uint64_t _count)
    { return Commits(Encoding::CopyWholeEntry{.generation = _generation, .recordCount = _count}); };
    {
      StoreIndex index;
      Assert::IsTrue(index.TakeRecord(value).has_value());
      Assert::IsTrue(index.TakeRecord(begun) == std::unexpected(StoreFault::CopyOutOfPlace), L"a copy began after the first record");
    }
    {
      StoreIndex index;
      Assert::IsTrue(index.TakeRecord(value).has_value());
      Assert::IsTrue(index.TakeRecord(whole(1, 1)) == std::unexpected(StoreFault::CopyOutOfPlace), L"a copy ended that never began");
    }
    {
      StoreIndex index;
      Assert::IsTrue(index.TakeRecord(begun).has_value() && index.TakeRecord(value).has_value());
      Assert::AreEqual(std::uint64_t{3}, index.Generation());
      Assert::IsTrue(index.IsHalfCopied());
      StoreIndex other = index;
      StoreIndex third = index;
      Assert::IsTrue(index.TakeRecord(whole(2, 2)) == std::unexpected(StoreFault::CopyOutOfPlace), L"another copy's end");
      Assert::IsTrue(other.TakeRecord(whole(3, 1)) == std::unexpected(StoreFault::CopyOutOfPlace), L"a record is missing before it");
      Assert::IsTrue(third.TakeRecord(whole(3, 2)).has_value());
      Assert::IsFalse(third.IsHalfCopied());
      Assert::IsTrue(third.TakeRecord(whole(3, 3)) == std::unexpected(StoreFault::CopyOutOfPlace), L"a copy ended twice");
    }
    // Nobody commits one: only the store writes them.
    Machine machine(2);
    ByHand hand(machine);
    Assert::IsFalse(
      hand.Storage().Commit(StoreCommit{.entries = {Encoding::CopyBegunEntry{.generation = 1}}}, {}, CommitOrigin::Own).has_value());
    Assert::IsFalse(
      hand.Storage()
        .Commit(StoreCommit{.entries = {Encoding::CopyWholeEntry{.generation = 1, .recordCount = 1}}}, {}, CommitOrigin::Settled)
        .has_value());
    Assert::IsFalse(hand.Storage()
                      .Commit(StoreCommit{.entries = {Encoding::ChainSignaturesKeptEntry{.subjects = {Name(0x01)}}}}, {}, CommitOrigin::Own)
                      .has_value());
  }

  TEST_METHOD(AStoreIsWrittenAnewAndHoldsWhatItHeld)
  {
    const DyingWork work = SomeDyingWork();
    Machine plain(3, {}, ObjectStoreCore::HELD_BYTES_MAX, NEVER);
    plain.Start(work.script, {.waitsForEach = true});
    Assert::IsTrue(plain.RunUntilAnswered());
    RequireAllDone(plain.Told());

    Machine machine(3, {}, ObjectStoreCore::HELD_BYTES_MAX, EAGER);
    machine.Start(work.script, {.waitsForEach = true});
    Assert::IsTrue(machine.RunUntilAnswered());
    RequireAllDone(machine.Told());
    machine.Simulation().RunFor(MINUTE);
    Assert::IsTrue(WasSaid(machine, "written anew"), L"the store was never written anew");
    Assert::IsFalse(machine.Told().storeExitStatus.has_value());

    const TwoStores stores = machine.BothStores();
    Assert::IsTrue(stores.isWhole[0] != stores.isWhole[1], L"the old store was not removed");
    Assert::IsTrue(stores.records[stores.isWhole[0] ? 1 : 0].empty());
    const StoreIndex& index = stores.indexes[stores.isWhole[0] ? 0 : 1];
    Assert::IsTrue(index.Generation() >= 1);
    Assert::IsTrue(index.HoldsTheSameAs(IndexOf(plain.Stored())), L"the store that was written anew holds something else");
    Assert::IsTrue(BytesOf(machine.Stored()) * 2 < BytesOf(plain.Stored()));

    // Whoever asks is answered the same from both, after a start and after one more. A machine starts its services
    // once in a life, so each round begins with it switched off.
    for (int round = 0; round < 2; ++round)
    {
      machine.SwitchOff();
      plain.SwitchOff();
      plain.Start(work.reads);
      machine.Start(work.reads);
      Assert::IsTrue(plain.RunUntilAnswered() && machine.RunUntilAnswered());
      RequireAllDone(machine.Told());
      RequireAllDone(plain.Told());
      Assert::IsFalse(machine.Told().storeExitStatus.has_value() || plain.Told().storeExitStatus.has_value());
      Assert::AreEqual(work.reads.size(), machine.Told().runtimeAnswers.size() + machine.Told().brokerAnswers.size());
      Assert::IsTrue(machine.Told().runtimeAnswers == plain.Told().runtimeAnswers);
      Assert::IsTrue(machine.Told().brokerAnswers == plain.Told().brokerAnswers);
    }
  }

  TEST_METHOD(TheGrantsOfTwoDevicesForOneEpochAreEachFoundByTheirSignerInAStoreWrittenAnew)
  {
    // ADR-137: a store keeps one grant of an epoch's key for each device that signed one. Two devices granted the same
    // key group. After the store was written anew, each grant is still the one its signer is given.
    DyingWork work = SomeDyingWork();
    DeviceChain device(0x31);
    const MadeChange creation = device.Create(Encoding::DecidedByOneDevice{device.Device()});
    const FixtureEpoch epoch = EpochOf(creation.name);
    const FixtureEpoch own = GrantOf(epoch, Name(0x57));
    Encoding::KeyGrant later = *Encoding::ReadKeyGrant(own.record);
    later.head.signer.device = Name(0x99);
    later.reader.bytes.front() ^= 1U;
    const Bytes other = Written(Encoding::WriteKeyGrant(later));
    work.script.push_back(Commit({creation.entry}));
    work.script.push_back(Commit(EpochEntries(creation.name)));
    work.script.push_back(BrokerToStore{Encoding::KeepKeyGrant{own.record}});
    work.script.push_back(BrokerToStore{Encoding::KeepKeyGrant{other}});
    const auto read = [&epoch](const Hash256& _signedBy)
    { return BrokerToStore{Encoding::ReadEpoch{.epoch = epoch.name, .keyGroup = Name(0x57), .signedBy = _signedBy}}; };
    const Script reads{read(epoch.link.device), read(Name(0x99))};

    Machine machine(3, {}, ObjectStoreCore::HELD_BYTES_MAX, EAGER);
    machine.Start(work.script, {.waitsForEach = true});
    Assert::IsTrue(machine.RunUntilAnswered());
    Assert::IsFalse(machine.Told().storeExitStatus.has_value(), L"the store ended");
    Assert::AreEqual(work.script.size(), machine.Told().AnsweredCount(), L"not every step was answered");
    RequireAllDone(machine.Told());
    machine.Simulation().RunFor(MINUTE);
    Assert::IsTrue(WasSaid(machine, "written anew"), L"the store was never written anew");
    const TwoStores stores = machine.BothStores();
    Assert::IsTrue(stores.isWhole[0] != stores.isWhole[1], L"the old store was not removed");
    const StoreIndex& index = stores.indexes[stores.isWhole[0] ? 0 : 1];
    Assert::IsTrue(index.Generation() >= 1);

    // Read at two starts of the store that was written anew.
    for (int start = 0; start < 2; ++start)
    {
      machine.SwitchOff();
      machine.Start(reads);
      Assert::IsTrue(machine.RunUntilAnswered());
      Assert::IsFalse(machine.Told().storeExitStatus.has_value(), L"the store ended");
      Assert::AreEqual(reads.size(), machine.Told().brokerAnswers.size(), L"not every question was answered");
      RequireAllDone(machine.Told());
      const auto& answers = machine.Told().brokerAnswers;
      const auto grantOf = [&answers](std::size_t _answer) -> std::optional<Bytes>
      {
        const auto* results = answers.at(_answer).results ? std::get_if<Encoding::EpochRead>(&*answers.at(_answer).results) : nullptr;
        return results != nullptr ? std::optional(results->grant) : std::nullopt;
      };
      Assert::IsTrue(grantOf(0) == std::optional(own.record), L"the device's own grant is not the one it is given after the rewrite");
      Assert::IsTrue(grantOf(1) == std::optional(other), L"the other device's grant is not the one it is given after the rewrite");
    }
  }

  TEST_METHOD(WhatIsOfNoUseGoesAndWhatMayBeNamedStays)
  {
    Machine machine(4);
    const Bytes orphan = ChunkOf("that no change names");
    const Bytes wanted = ChunkOf("that somebody stores again");
    Hash256 object{};
    Hash256 named{};
    {
      ByHand hand(machine);
      DeviceChain device(DEVICE);
      const MadeChange creation = device.Create(Encoding::DecidedByOneDevice{device.Device()});
      object = creation.name;
      hand.Commit(Encoding::ChangeEntry{creation.entry.change});
      for (const Encoding::CommitEntry& entry : EpochEntries(object))
      {
        if (const auto* record = std::get_if<Encoding::CommitKeyRecord>(&entry))
        {
          Assert::IsTrue(hand.Storage().KeepItem(ItemKind::EpochRecord, record->record).has_value());
        }
      }
      named = hand.Keep(ChunkOf("that a change names"));
      static_cast<void>(hand.Keep(orphan));
      static_cast<void>(hand.Keep(wanted));
      const MadeChange write = device.Write(object, {object}, {named});
      Assert::IsTrue(
        hand.Storage()
          .Commit(StoreCommit{.entries = {Encoding::ChangeEntry{write.entry.change}}}, {write.entry.manifest}, CommitOrigin::Own)
          .has_value());
      hand.Settle();
      machine.SwitchOff();
    }
    ByHand hand(machine, EAGER);
    // In this life of the store: one chunk is stored again, and one is new. Either may be named by the next commit.
    Assert::IsTrue(hand.Keep(wanted) == ChunkName(wanted));
    const Bytes fresh = ChunkOf("that was stored just now");
    static_cast<void>(hand.Keep(fresh));
    for (std::uint8_t round = 0; round != 8; ++round)
    {
      hand.Commit(Value(0x05, Filling(round)));
    }
    const std::uint64_t receipt = hand.Storage().Receipt();
    hand.Settle();
    Assert::AreEqual(std::uint64_t{1}, hand.Storage().RewriteCount());
    Assert::IsTrue(hand.Storage().Receipt() >= receipt && hand.Storage().IsDurable(hand.Storage().Receipt()));
    Assert::AreEqual(std::uint64_t{0}, hand.Storage().OpenedCount(), L"nothing of the new store was read");
    const StoreIndex& index = hand.Storage().Index();
    Assert::IsTrue(index.FindItem(ItemKind::Chunk, ChunkName(orphan)) == nullptr, L"a chunk that nothing names was copied");
    Assert::IsTrue(hand.Read(ItemKind::Chunk, named) == ChunkOf("that a change names"));
    Assert::IsTrue(hand.Read(ItemKind::Chunk, ChunkName(wanted)) == wanted);
    Assert::IsTrue(hand.Read(ItemKind::Chunk, ChunkName(fresh)) == fresh);
    Assert::IsTrue(index.FindObject(object) != nullptr && index.FindObject(object)->writes.size() == 1);
    Assert::IsTrue(*index.FindKeptValue(Encoding::KeepingService::Runtime, Name(0x05)) == Filling(7));
    // The store goes on as any other, and what was wanted once stays wanted when it is written anew again.
    for (std::uint8_t round = 0; round != 8; ++round)
    {
      hand.Commit(Value(0x05, Filling(static_cast<std::uint8_t>(0x40 + round))));
      hand.Settle();
    }
    Assert::IsTrue(hand.Storage().RewriteCount() >= 2);
    Assert::IsTrue(hand.Read(ItemKind::Chunk, ChunkName(fresh)) == fresh);
    Assert::IsTrue(hand.Read(ItemKind::Chunk, ChunkName(wanted)) == wanted);
    machine.SwitchOff();
    const StoreIndex after = IndexOf(machine.Stored());
    Assert::IsTrue(after.Generation() >= 2);
    Assert::IsTrue(*after.FindKeptValue(Encoding::KeepingService::Runtime, Name(0x05)) == Filling(0x47));
  }

  TEST_METHOD(ACacheDevicesStoreGetsItsRoomBack)
  {
    Machine machine(5);
    ByHand hand(machine, RewriteRule{.storeBytesMin = 1, .deadPercentMin = 60, .growthPercent = 10, .turnBytesMax = 3000});
    hand.Commit(Encoding::CacheStoreEntry{}, CommitOrigin::Settled);
    std::vector<Hash256> names;
    for (std::uint8_t number = 0; number != 12; ++number)
    {
      names.push_back(hand.Keep(ChunkOf(std::string(4000, static_cast<char>('a' + number)))));
    }
    hand.Settle();
    Assert::AreEqual(std::uint64_t{0}, hand.Storage().RewriteCount());
    const std::uint64_t before = hand.Storage().StoreBytes();
    hand.Commit(Encoding::DropChunksEntry{.names =
                                            [&names]
                                          {
                                            std::vector<Hash256> dropped(names.begin() + 2, names.end());
                                            std::ranges::sort(dropped);
                                            return dropped;
                                          }()},
                CommitOrigin::Settled);
    hand.Settle();
    Assert::AreEqual(std::uint64_t{1}, hand.Storage().RewriteCount());
    Assert::IsTrue(hand.Storage().StoreBytes() * 4 < before, L"the dropped chunks are still on the disk");
    Assert::IsTrue(hand.Storage().Index().IsCacheStore());
    Assert::IsTrue(hand.Read(ItemKind::Chunk, names[0]).has_value() && hand.Read(ItemKind::Chunk, names[1]).has_value());
    Assert::IsTrue(hand.Storage().Index().FindItem(ItemKind::Chunk, names[5]) == nullptr);
    machine.SwitchOff();
    Assert::IsTrue(IndexOf(machine.Stored()).IsCacheStore());
    Assert::IsTrue(BytesOf(machine.Stored()) * 4 < before);
  }

  TEST_METHOD(ACopyThatFailsIsGivenUpAndTheStoreGoesOn)
  {
    Machine machine(6);
    ByHand hand(machine, EAGER);
    for (std::uint8_t round = 0; round != 8; ++round)
    {
      hand.Commit(Value(0x05, Filling(round)));
    }
    for (std::uint8_t number = 0; number != 20; ++number)
    {
      static_cast<void>(hand.Keep(ChunkOf(std::string(2000, static_cast<char>('a' + number)))));
    }
    // Until the copy has its first items, and then its store fails: as when the disk has no room for both.
    while (machine.StoredAs(Encoding::OBJECT_STORE_OTHER_NAME).size() < 3)
    {
      Assert::IsTrue(hand.Turn());
    }
    machine.Simulation().FailStore(machine.Number(), INSTALLATION, Encoding::OBJECT_STORE_OTHER_NAME, Platform::PortFault::Exhausted);
    hand.Settle();
    Assert::AreEqual(std::uint64_t{0}, hand.Storage().RewriteCount());
    const auto report = hand.Storage().TakeRewriteReport();
    Assert::IsTrue(report && report->outcome == RewriteReport::Outcome::NoRoom);
    Assert::IsTrue(machine.StoredAs(Encoding::OBJECT_STORE_OTHER_NAME).empty(), L"what was written of the copy is still there");
    // It is not tried again at once, and is once the store has grown.
    hand.Commit(Value(0x06, {1}));
    hand.Settle();
    Assert::AreEqual(std::uint64_t{0}, hand.Storage().RewriteCount());
    for (std::uint8_t round = 0; round != 4; ++round)
    {
      hand.Commit(Value(0x05, Filling(static_cast<std::uint8_t>(0x40 + round))));
    }
    hand.Settle();
    Assert::AreEqual(std::uint64_t{1}, hand.Storage().RewriteCount());
    Assert::IsTrue(*hand.Storage().Index().FindKeptValue(Encoding::KeepingService::Runtime, Name(0x05)) == Filling(0x43));
    Assert::IsTrue(*hand.Storage().Index().FindKeptValue(Encoding::KeepingService::Runtime, Name(0x06)) == Bytes{1});
  }

  TEST_METHOD(NothingIsTakenWhileTheLastOfACopyIsWritten)
  {
    Machine machine(7);
    ByHand hand(machine, EAGER);
    for (std::uint8_t round = 0; round != 8; ++round)
    {
      hand.Commit(Value(0x05, Filling(round)));
    }
    bool wasQuiet = false;
    std::uint64_t receipt = hand.Storage().Receipt();
    while (hand.Turn())
    {
      Assert::IsTrue(hand.Storage().Receipt() >= receipt, L"a receipt went down");
      receipt = hand.Storage().Receipt();
      if (hand.Storage().IsQuiet())
      {
        wasQuiet = true;
        const auto kept = hand.Storage().KeepItem(ItemKind::Chunk, ChunkOf("while nothing is taken"));
        Assert::IsTrue(!kept && kept.error().fault == StoreFault::TooMuchWaiting);
        const auto committed = hand.Storage().Commit(StoreCommit{.entries = {Value(0x07, {7})}}, {}, CommitOrigin::Own);
        Assert::IsTrue(!committed && committed.error().fault == StoreFault::TooMuchWaiting);
      }
      else if (hand.Storage().IsRewriting() && hand.Storage().RewriteCount() == 0)
      {
        // Items are being copied, and commits go on.
        hand.Commit(Value(0x08, {static_cast<std::uint8_t>(receipt)}));
      }
    }
    Assert::IsTrue(wasQuiet);
    Assert::AreEqual(std::uint64_t{1}, hand.Storage().RewriteCount());
    Assert::IsTrue(hand.Storage().Index().FindKeptValue(Encoding::KeepingService::Runtime, Name(0x07)) == nullptr);
    Assert::IsTrue(hand.Storage().Index().FindKeptValue(Encoding::KeepingService::Runtime, Name(0x08)) != nullptr);
    hand.Commit(Value(0x07, {7}));
    hand.Settle();
    machine.SwitchOff();
    const StoreIndex index = IndexOf(machine.Stored());
    Assert::IsTrue(index.FindKeptValue(Encoding::KeepingService::Runtime, Name(0x07)) != nullptr &&
                   index.FindKeptValue(Encoding::KeepingService::Runtime, Name(0x08)) != nullptr);
  }

  // ── Which of the two a start takes ──

  TEST_METHOD(HalfACopyBesideTheStoreIsRemoved)
  {
    Machine machine(10);
    machine.WriteToStore(Encoding::OBJECT_STORE_NAME, {Commits(Value(0x01, {1}))});
    Records half = EmptyCopy(1, false);
    half.push_back(Commits(Value(0x02, {2})));
    machine.WriteToStore(Encoding::OBJECT_STORE_OTHER_NAME, half);
    Assert::IsFalse(StartAndAsk(machine).has_value());
    RequireAllDone(machine.Told());
    Assert::IsTrue(machine.StoredAs(Encoding::OBJECT_STORE_OTHER_NAME).empty());
    Assert::AreEqual(std::size_t{1}, machine.StoredAs(Encoding::OBJECT_STORE_NAME).size());
  }

  TEST_METHOD(OfTwoWholeStoresTheOneWrittenLastIsTheStore)
  {
    for (const bool isOtherLater : {true, false})
    {
      Machine machine(11);
      const std::string_view later = isOtherLater ? Encoding::OBJECT_STORE_OTHER_NAME : Encoding::OBJECT_STORE_NAME;
      const std::string_view earlier = isOtherLater ? Encoding::OBJECT_STORE_NAME : Encoding::OBJECT_STORE_OTHER_NAME;
      machine.WriteToStore(earlier, EmptyCopy(4, true));
      machine.WriteToStore(later, EmptyCopy(5, true));
      Assert::IsFalse(StartAndAsk(machine).has_value());
      RequireAllDone(machine.Told());
      Assert::IsTrue(machine.StoredAs(earlier).empty(), L"the older store was not removed");
      Assert::AreEqual(std::size_t{2}, machine.StoredAs(later).size());
    }
  }

  TEST_METHOD(AStoreUnderTheOtherNameAloneIsTheStore)
  {
    Machine machine(12);
    Records store = EmptyCopy(1, true);
    store.push_back(Commits(Value(0x02, {2})));
    machine.WriteToStore(Encoding::OBJECT_STORE_OTHER_NAME, store);
    Assert::IsFalse(StartAndAsk(machine).has_value());
    RequireAllDone(machine.Told());
    Assert::IsTrue(machine.Stored() == store);
  }

  TEST_METHOD(HalfACopyWithNoStoreBesideItIsNotOpened)
  {
    Machine machine(13);
    Records half = EmptyCopy(1, false);
    half.push_back(Commits(Value(0x02, {2})));
    machine.WriteToStore(Encoding::OBJECT_STORE_OTHER_NAME, half);
    Assert::IsTrue(StartAndAsk(machine) == Encoding::STATUS_STORE_UNREAD);
    Assert::IsTrue(machine.StoredAs(Encoding::OBJECT_STORE_OTHER_NAME) == half, L"something was changed");
    Assert::IsTrue(WasSaid(machine, "do not belong together"));
  }

  TEST_METHOD(TwoStoresThatWereNotMadeFromEachOtherAreNotChosenBetween)
  {
    {
      Machine machine(14);
      machine.WriteToStore(Encoding::OBJECT_STORE_NAME, {Commits(Value(0x01, {1}))});
      machine.WriteToStore(Encoding::OBJECT_STORE_OTHER_NAME, EmptyCopy(5, true));
      Assert::IsTrue(StartAndAsk(machine) == Encoding::STATUS_STORE_UNREAD);
      Assert::AreEqual(std::size_t{1}, machine.StoredAs(Encoding::OBJECT_STORE_NAME).size());
      Assert::AreEqual(std::size_t{2}, machine.StoredAs(Encoding::OBJECT_STORE_OTHER_NAME).size());
    }
    {
      // Half a copy that is not one of the store beside it.
      Machine machine(15);
      machine.WriteToStore(Encoding::OBJECT_STORE_NAME, {Commits(Value(0x01, {1}))});
      machine.WriteToStore(Encoding::OBJECT_STORE_OTHER_NAME, EmptyCopy(7, false));
      Assert::IsTrue(StartAndAsk(machine) == Encoding::STATUS_STORE_UNREAD);
      Assert::AreEqual(std::size_t{1}, machine.StoredAs(Encoding::OBJECT_STORE_OTHER_NAME).size());
    }
    {
      Machine machine(16);
      machine.WriteToStore(Encoding::OBJECT_STORE_NAME, EmptyCopy(2, false));
      machine.WriteToStore(Encoding::OBJECT_STORE_OTHER_NAME, EmptyCopy(3, false));
      Assert::IsTrue(StartAndAsk(machine) == Encoding::STATUS_STORE_UNREAD);
    }
  }

  TEST_METHOD(ADamagedStoreIsNotOpenedWhateverIsBesideIt)
  {
    // Beside half a copy: the store that the copy was made from is the damaged one, and the copy is no store.
    {
      Machine machine(17);
      machine.WriteToStore(Encoding::OBJECT_STORE_NAME, {Commits(Value(0x01, {1}))});
      Records half = EmptyCopy(1, false);
      half.push_back(Commits(Value(0x01, {1})));
      machine.WriteToStore(Encoding::OBJECT_STORE_OTHER_NAME, half);
      machine.Simulation().DamageRecord(machine.Number(), INSTALLATION, Encoding::OBJECT_STORE_NAME, 0);
      Assert::IsTrue(StartAndAsk(machine) == Encoding::STATUS_STORE_DAMAGED);
      Assert::IsTrue(machine.StoredAs(Encoding::OBJECT_STORE_OTHER_NAME).size() == 2, L"half a copy was touched");
      Assert::IsTrue(WasSaid(machine, "\"Objects\" is damaged"));
      Assert::IsFalse(WasSaid(machine, "holds everything"), L"half a copy was said to hold everything");
    }
    // Beside nothing, under the other name.
    {
      Machine machine(18);
      machine.WriteToStore(Encoding::OBJECT_STORE_OTHER_NAME, EmptyCopy(1, true));
      machine.Simulation().DamageRecord(machine.Number(), INSTALLATION, Encoding::OBJECT_STORE_OTHER_NAME, 1);
      Assert::IsTrue(StartAndAsk(machine) == Encoding::STATUS_STORE_DAMAGED);
      Assert::IsTrue(WasSaid(machine, "\"Objects2\" is damaged"));
      Assert::IsFalse(WasSaid(machine, "holds everything"));
    }
    // Beside a whole store: it is still not opened, and a person is told that the whole one lacks nothing.
    {
      Machine machine(19);
      machine.WriteToStore(Encoding::OBJECT_STORE_NAME, {Commits(Value(0x01, {1}))});
      Records half = EmptyCopy(1, false);
      half.push_back(Commits(Value(0x01, {1})));
      machine.WriteToStore(Encoding::OBJECT_STORE_OTHER_NAME, half);
      machine.Simulation().DamageRecord(machine.Number(), INSTALLATION, Encoding::OBJECT_STORE_OTHER_NAME, 1);
      Assert::IsTrue(StartAndAsk(machine) == Encoding::STATUS_STORE_DAMAGED);
      Assert::AreEqual(std::size_t{1}, machine.StoredAs(Encoding::OBJECT_STORE_NAME).size());
      Assert::IsTrue(WasSaid(machine, "\"Objects2\" is damaged"));
      Assert::IsTrue(WasSaid(machine, "holds everything"));
    }
  }
};

namespace
{

constexpr std::uint64_t SECOND_NANOSECONDS = 1'000'000'000;

[[nodiscard]] Encoding::ServedIntentEntry ServedUntil(std::uint8_t _intent, std::uint64_t _endsAtNanoseconds)
{
  Encoding::ServedIntent served = Served(_intent);
  served.endsAtNanoseconds = _endsAtNanoseconds;
  return {.served = std::move(served)};
}

[[nodiscard]] Encoding::ForgetIntentsEntry Forget(std::uint64_t _mark, std::vector<Hash256> _intents, std::vector<Hash256> _values = {})
{
  return {.forgottenThroughSeconds = _mark, .intents = std::move(_intents), .values = std::move(_values)};
}

[[nodiscard]] std::optional<StoreFault> FaultOf(ByHand& _hand, const Encoding::StoreEntry& _entry, CommitOrigin _origin = CommitOrigin::Own)
{
  const auto committed = _hand.Storage().Commit(StoreCommit{.entries = {_entry}}, {}, _origin);
  return committed ? std::nullopt : std::optional(committed.error().fault);
}

[[nodiscard]] bool IsIntentIn(const Records& _records, const Hash256& _intent)
{
  return std::ranges::any_of(_records,
                             [&_intent](const Bytes& _record)
                             {
                               const auto record = Encoding::ReadStoreRecord(_record);
                               const auto* commit = record ? std::get_if<StoreCommit>(&*record) : nullptr;
                               return commit != nullptr &&
                                      std::ranges::any_of(commit->entries,
                                                          [&_intent](const Encoding::StoreEntry& _entry)
                                                          {
                                                            const auto* served = std::get_if<Encoding::ServedIntentEntry>(&_entry);
                                                            return served != nullptr && served->served.intent == _intent;
                                                          });
                             });
}

} // namespace

TEST_CLASS(ForgettingTests)
{
public:
  TEST_METHOD(TheCountOfDaysIsKeptByTheHourOutlivesAStartAndIsCarriedIntoANewStore)
  {
    constexpr std::uint64_t HOUR = ObjectStoreCore::DAY_NANOSECONDS / 24;
    constexpr std::int64_t WALL = 1'800'000'000'000'000'000;
    const auto wallAfter = [](std::uint64_t _nanoseconds) { return WALL + static_cast<std::int64_t>(_nanoseconds); };
    Machine machine(32);
    {
      ByHand hand(machine);
      hand.Storage().CountDays(0, WALL);
      hand.Storage().CountDays(HOUR / 2, wallAfter(HOUR / 2));
      hand.Settle();
      Assert::IsFalse(hand.Storage().Index().DayCountKept().has_value(), L"a count was kept before an hour had passed");
      hand.Storage().CountDays(2 * HOUR, wallAfter(2 * HOUR));
      hand.Storage().CountDays((2 * HOUR) + (HOUR / 2), wallAfter((2 * HOUR) + (HOUR / 2)));
      Assert::IsTrue(hand.Storage().Index().DayCountKept().has_value());
      Assert::AreEqual(2 * HOUR, hand.Storage().Index().DayCountKept().value_or(Encoding::DayCountEntry{}).partNanoseconds);
      Assert::AreEqual(std::uint64_t{0}, hand.Storage().Days());
      hand.Storage().CountDays(25 * HOUR, wallAfter(25 * HOUR));
      Assert::AreEqual(std::uint64_t{1}, hand.Storage().Days());
      hand.Settle();
      machine.SwitchOff();
    }
    {
      // Three days later, in a store that is written anew as soon as it may be. A day more is run, and two of the three
      // days away are credited beyond it.
      ByHand hand(machine, EAGER);
      const std::uint64_t away = 72 * HOUR;
      hand.Storage().CountDays(0, wallAfter((25 * HOUR) + away));
      Assert::AreEqual(std::uint64_t{1}, hand.Storage().Days());
      hand.Storage().CountDays(23 * HOUR, wallAfter((48 * HOUR) + away));
      Assert::AreEqual(std::uint64_t{4}, hand.Storage().Days());
      for (std::uint8_t round = 0; round != 8; ++round)
      {
        hand.Commit(Value(0x05, Filling(round)));
      }
      hand.Settle();
      Assert::AreEqual(std::uint64_t{1}, hand.Storage().RewriteCount());
      machine.SwitchOff();
    }
    const StoreIndex after = IndexOf(machine.Stored());
    Assert::AreEqual(std::uint64_t{4}, after.DayCountKept().value_or(Encoding::DayCountEntry{}).dayCount);
    // A count that goes down is not the store's own.
    ByHand hand(machine);
    Assert::IsTrue(
      FaultOf(hand, Encoding::DayCountEntry{.dayCount = 3, .partNanoseconds = 0, .wallAtDayNanoseconds = 0, .wallHighestNanoseconds = 0}) ==
      StoreFault::Unreadable);
  }

  TEST_METHOD(AnIntentIsForgottenOnlyWithAMarkThatCoversIt)
  {
    Machine machine(30);
    ByHand hand(machine);
    const StoreIndex& index = hand.Storage().Index();
    hand.Commit(ServedUntil(0x71, 5'000));                        // ends within the first second
    hand.Commit(ServedUntil(0x72, (3 * SECOND_NANOSECONDS) + 1)); // ends within the fourth
    hand.Commit(Value(0x05, {5}));
    hand.Commit(Value(0x06, {6}));
    Assert::AreEqual(std::uint64_t{0}, index.ForgottenThroughSeconds());

    // The mark and what is forgotten under it are one entry: either both are there afterwards or neither.
    Assert::IsTrue(FaultOf(hand, Forget(3, {Name(0x71), Name(0x72)}, {Name(0x05)})) == StoreFault::IntentNotEnded);
    Assert::IsTrue(index.FindIntent(Name(0x71)) != nullptr && index.FindIntent(Name(0x72)) != nullptr);
    Assert::IsTrue(index.FindKeptValue(Encoding::KeepingService::Runtime, Name(0x05)) != nullptr);
    Assert::AreEqual(std::uint64_t{0}, index.ForgottenThroughSeconds());

    Assert::IsFalse(FaultOf(hand, Forget(1, {Name(0x71)}, {Name(0x05)})).has_value());
    Assert::IsTrue(index.FindIntent(Name(0x71)) == nullptr && index.FindIntent(Name(0x72)) != nullptr);
    Assert::IsTrue(index.FindKeptValue(Encoding::KeepingService::Runtime, Name(0x05)) == nullptr);
    Assert::IsTrue(index.FindKeptValue(Encoding::KeepingService::Runtime, Name(0x06)) != nullptr);
    Assert::AreEqual(std::uint64_t{1}, index.ForgottenThroughSeconds());

    Assert::IsFalse(FaultOf(hand, Forget(4, {Name(0x72)})).has_value());
    Assert::IsTrue(index.FindIntent(Name(0x72)) == nullptr);
    Assert::AreEqual(std::uint64_t{4}, index.ForgottenThroughSeconds());
    // The mark never goes down, and what is gone already is forgotten again without harm.
    Assert::IsFalse(FaultOf(hand, Forget(2, {Name(0x71)})).has_value());
    Assert::AreEqual(std::uint64_t{4}, index.ForgottenThroughSeconds());
    // It may go up with nothing to forget: the runtime forgets records of its own under it.
    Assert::IsFalse(FaultOf(hand, Forget(6, {})).has_value());
    Assert::AreEqual(std::uint64_t{6}, index.ForgottenThroughSeconds());
    // Another service's values are not the runtime's to forget.
    hand.Commit(Encoding::KeptValueEntry{.service = Encoding::KeepingService::Broker, .name = Name(0x06), .value = Bytes{9}});
    Assert::IsFalse(FaultOf(hand, Forget(6, {}, {Name(0x06)})).has_value());
    Assert::IsTrue(index.FindKeptValue(Encoding::KeepingService::Broker, Name(0x06)) != nullptr);
    Assert::IsTrue(index.FindKeptValue(Encoding::KeepingService::Runtime, Name(0x06)) == nullptr);

    hand.Settle();
    machine.SwitchOff();
    const StoreIndex after = IndexOf(machine.Stored());
    Assert::AreEqual(std::uint64_t{6}, after.ForgottenThroughSeconds());
    Assert::IsTrue(after.FindIntent(Name(0x71)) == nullptr && after.FindIntent(Name(0x72)) == nullptr);
  }

  TEST_METHOD(TheRuntimeIsToldTheMarkAndWhatHasEndedAndForgetsThroughACall)
  {
    Machine machine(33);
    {
      ByHand hand(machine);
      hand.Commit(ServedUntil(0x71, 5'000));                        // ends within the first second
      hand.Commit(ServedUntil(0x72, (3 * SECOND_NANOSECONDS) + 1)); // ends within the fourth
      hand.Commit(ServedUntil(0x73, 9 * SECOND_NANOSECONDS));
      hand.Commit(Value(0x05, {5}));
      hand.Settle();
      machine.SwitchOff();
    }
    const auto listed = [](const Encoding::RuntimeToStoreAnswer& _answer) -> const Encoding::ServedIntentsListed&
    {
      Assert::IsTrue(_answer.outcome == PCode::Outcome::Done && _answer.results.has_value());
      return std::get<Encoding::ServedIntentsListed>(*_answer.results);
    };
    machine.Start(
      {RuntimeToStore{Encoding::ListServedIntents{}}, RuntimeToStore{Encoding::ListServedIntents{.endedBySeconds = 3, .after = {}}},
       RuntimeToStore{Encoding::ListServedIntents{.endedBySeconds = 4, .after = {}}},
       RuntimeToStore{Encoding::ListServedIntents{.endedBySeconds = 4, .after = Name(0x71)}},
       // The mark has to cover what is named, or nothing goes.
       RuntimeToStore{Encoding::ForgetIntents{.forgottenThroughSeconds = 3, .intents = {Name(0x71), Name(0x72)}, .values = {}}},
       RuntimeToStore{Encoding::ListServedIntents{.endedBySeconds = 9, .after = {}}},
       RuntimeToStore{Encoding::ForgetIntents{.forgottenThroughSeconds = 4, .intents = {Name(0x71), Name(0x72)}, .values = {Name(0x05)}}},
       RuntimeToStore{Encoding::ListServedIntents{.endedBySeconds = 9, .after = {}}},
       RuntimeToStore{Encoding::ReadKeptValue{.name = Name(0x05)}},
       // A lower mark leaves the higher one.
       RuntimeToStore{Encoding::ForgetIntents{.forgottenThroughSeconds = 2, .intents = {}, .values = {}}}},
      {.waitsForEach = true});
    Assert::IsTrue(machine.RunUntilAnswered());
    const auto resultsOf = [](const Encoding::RuntimeToStoreAnswer& _answer)
    { return _answer.results.has_value() ? &*_answer.results : nullptr; };
    const auto forgotThrough = [&resultsOf](const Encoding::RuntimeToStoreAnswer& _answer) -> std::optional<std::uint64_t>
    {
      const auto* forgotten = std::get_if<Encoding::IntentsForgotten>(resultsOf(_answer));
      return forgotten != nullptr ? std::optional(forgotten->forgottenThroughSeconds) : std::nullopt;
    };
    const auto& answers = machine.Told().runtimeAnswers;
    Assert::AreEqual(std::size_t{10}, answers.size());
    Assert::IsFalse(machine.Told().storeExitStatus.has_value());

    Assert::IsTrue(listed(answers[0]) == Encoding::ServedIntentsListed{.forgottenThroughSeconds = 0, .intents = {}, .isLast = true});
    Assert::IsTrue(listed(answers[1]).intents == std::vector<Encoding::EndedIntent>{{.intent = Name(0x71), .endsAtNanoseconds = 5'000}});
    Assert::AreEqual(std::size_t{2}, listed(answers[2]).intents.size());
    Assert::IsTrue(listed(answers[3]).intents ==
                   std::vector<Encoding::EndedIntent>{{.intent = Name(0x72), .endsAtNanoseconds = (3 * SECOND_NANOSECONDS) + 1}});
    Assert::IsTrue(answers[4].outcome == PCode::Outcome::Rejected &&
                   answers[4].detail == static_cast<std::uint32_t>(Encoding::ServiceDetail::IntentNotEnded));
    Assert::AreEqual(std::size_t{3}, listed(answers[5]).intents.size());
    Assert::AreEqual(std::uint64_t{0}, listed(answers[5]).forgottenThroughSeconds);
    Assert::IsTrue(forgotThrough(answers[6]) == std::optional<std::uint64_t>(4));
    Assert::IsTrue(listed(answers[7]) ==
                   Encoding::ServedIntentsListed{.forgottenThroughSeconds = 4,
                                                 .intents = {{.intent = Name(0x73), .endsAtNanoseconds = 9 * SECOND_NANOSECONDS}},
                                                 .isLast = true});
    const auto* read = std::get_if<Encoding::KeptValueRead>(resultsOf(answers[8]));
    Assert::IsTrue(read != nullptr && !read->bytes.has_value());
    Assert::IsTrue(forgotThrough(answers[9]) == std::optional<std::uint64_t>(4));

    // What the call forgot is gone from a store that is opened again, and the mark is there.
    machine.SwitchOff();
    const StoreIndex after = IndexOf(machine.Stored());
    Assert::AreEqual(std::uint64_t{4}, after.ForgottenThroughSeconds());
    Assert::IsTrue(after.FindIntent(Name(0x71)) == nullptr && after.FindIntent(Name(0x72)) == nullptr &&
                   after.FindIntent(Name(0x73)) != nullptr);
  }

  TEST_METHOD(AnIntentThatMayHaveBeenForgottenIsNotServedAgain)
  {
    Machine machine(31);
    {
      ByHand hand(machine);
      hand.Commit(ServedUntil(0x71, 2 * SECOND_NANOSECONDS));
      Assert::IsFalse(FaultOf(hand, Forget(2, {Name(0x71)})).has_value());
      // The same intent again, and any other that ends no later: its record may be the one that is gone.
      Assert::IsTrue(FaultOf(hand, ServedUntil(0x71, 2 * SECOND_NANOSECONDS)) == StoreFault::IntentForgotten);
      Assert::IsTrue(FaultOf(hand, ServedUntil(0x73, SECOND_NANOSECONDS)) == StoreFault::IntentForgotten);
      Assert::IsTrue(FaultOf(hand, ServedUntil(0x73, (3 * SECOND_NANOSECONDS) - 1)) == StoreFault::IntentForgotten);
      Assert::IsTrue(hand.Storage().Index().FindIntent(Name(0x73)) == nullptr);
      // One that ends later was never forgotten.
      Assert::IsFalse(FaultOf(hand, ServedUntil(0x74, 3 * SECOND_NANOSECONDS)).has_value());
      // What another device settled and sync brings stands, whenever it ended.
      Assert::IsFalse(FaultOf(hand, ServedUntil(0x75, SECOND_NANOSECONDS), CommitOrigin::Settled).has_value());
      hand.Settle();
      machine.SwitchOff();
    }
    {
      // After a start it is as it was, and so it is in a store that was written anew: the record is gone from the disk, and
      // the mark is not.
      ByHand hand(machine, EAGER);
      Assert::IsTrue(FaultOf(hand, ServedUntil(0x71, 2 * SECOND_NANOSECONDS)) == StoreFault::IntentForgotten);
      Assert::IsTrue(IsIntentIn(machine.Stored(), Name(0x71)));
      for (std::uint8_t round = 0; round != 8; ++round)
      {
        hand.Commit(Value(0x05, Filling(round)));
      }
      hand.Settle();
      Assert::AreEqual(std::uint64_t{1}, hand.Storage().RewriteCount());
      Assert::AreEqual(std::uint64_t{2}, hand.Storage().Index().ForgottenThroughSeconds());
      Assert::IsTrue(FaultOf(hand, ServedUntil(0x71, 2 * SECOND_NANOSECONDS)) == StoreFault::IntentForgotten);
      Assert::IsTrue(hand.Storage().Index().FindIntent(Name(0x74)) != nullptr);
      machine.SwitchOff();
    }
    const Records records = machine.Stored();
    Assert::IsFalse(IsIntentIn(records, Name(0x71)), L"a forgotten intent is still on the disk");
    Assert::IsTrue(IsIntentIn(records, Name(0x74)));
    Assert::AreEqual(std::uint64_t{2}, IndexOf(records).ForgottenThroughSeconds());
    ByHand hand(machine);
    Assert::IsTrue(FaultOf(hand, ServedUntil(0x71, 2 * SECOND_NANOSECONDS)) == StoreFault::IntentForgotten);
  }
};

} // namespace Neuron::ObjectStoreCoreTests
