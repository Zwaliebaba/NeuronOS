// Tests/ObjectStoreCoreTests/LargeStoreTests.cpp
//
// A store that holds many times what its index may (ADR-080): what is in it is read back from the disk, its room is
// counted the same when it is written and when it is read again, and a record that can't be read back ends the store.
#include "pch.h"
#include "Encoding/LauncherRecords.h"
#include "ObjectStoreCore/ItemReading.h"
#include "ObjectStoreCore/ObjectStorage.h"
#include "Tests/ObjectStoreCoreTests/StoreFixtures.h"
#include "Tests/ObjectStoreCoreTests/StoreMachine.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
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

constexpr std::uint8_t DEVICE = 0x11;

[[nodiscard]] Bytes LargeChunk(std::size_t _number, std::size_t _bytes)
{
  Bytes content(_bytes, static_cast<std::uint8_t>(_number));
  content[0] = static_cast<std::uint8_t>(_number >> 8u);
  return ChunkOf(std::span<const std::uint8_t>(content));
}

[[nodiscard]] Step Commit(std::vector<Encoding::CommitEntry> _entries)
{
  return BrokerToStore{Encoding::CommitEntries{std::move(_entries)}};
}
[[nodiscard]] Step Keep(const Bytes& _chunk)
{
  return RuntimeToStore{Encoding::KeepChunk{.object = Name(0x01), .chunk = _chunk}};
}
[[nodiscard]] Step Read(const Hash256& _chunk)
{
  return RuntimeToStore{Encoding::ReadItem{.kind = Encoding::StoredItemKind::Chunk, .name = _chunk, .object = Name(0x01)}};
}

template <class Result, class Answer> [[nodiscard]] const Result* ResultIn(const Answer& _answer)
{
  return _answer.outcome == Outcome::Done && _answer.results ? std::get_if<Result>(&*_answer.results) : nullptr;
}

} // namespace

TEST_CLASS(LargeStoreTests)
{
public:
  TEST_METHOD(AStoreLargerThanItsMemoryIsWrittenReadAndOpenedAgain)
  {
    constexpr std::uint64_t HELD = std::uint64_t{64} << 10u;
    constexpr std::size_t CHUNK_COUNT = 24;
    Machine machine(1, {}, HELD);
    DeviceChain device(DEVICE);
    const MadeChange creation = device.Create(Encoding::DecidedByOneDevice{device.Device()});
    Script script{Commit({creation.entry}), Commit(EpochEntries(creation.name))};
    std::vector<Bytes> chunks;
    std::vector<Hash256> names;
    std::uint64_t chunkBytes = 0;
    Hash256 head = creation.name;
    for (std::size_t number = 0; number != CHUNK_COUNT; ++number)
    {
      chunks.push_back(LargeChunk(number, std::size_t{64} << 10u));
      names.push_back(ChunkName(chunks.back()));
      chunkBytes += chunks.back().size();
      script.push_back(Keep(chunks.back()));
      const MadeChange write = device.Write(creation.name, {head}, names);
      head = write.name;
      script.push_back(Commit({write.entry}));
    }
    machine.Start(script, {.waitsForEach = true});
    Assert::IsTrue(machine.RunUntilAnswered());
    RequireAllDone(machine.Told());
    Assert::IsTrue(chunkBytes > 20 * HELD);

    Script reads{RuntimeToStore{Encoding::ReadChanges{.object = creation.name, .start = 0}},
                 BrokerToStore{Encoding::ReadEpoch{.epoch = EpochOf(creation.name).name, .keyGroup = Name(0x57), .signedBy = Name(0x11)}}};
    for (const Hash256& name : names)
    {
      reads.push_back(Read(name));
    }
    machine.SwitchOff();
    machine.Start(reads);
    Assert::IsTrue(machine.RunUntilAnswered());
    RequireAllDone(machine.Told());
    const auto* changes = ResultIn<Encoding::ChangesRead>(machine.Told().runtimeAnswers.at(0));
    Assert::IsTrue(changes != nullptr && changes->isLast && changes->versions.size() == CHUNK_COUNT);
    const auto last = Encoding::ReadManifest(changes->versions.back().manifest);
    Assert::IsTrue(last.has_value() && last->chunks.size() == CHUNK_COUNT);
    const auto* epoch = ResultIn<Encoding::EpochRead>(machine.Told().brokerAnswers.at(0));
    Assert::IsTrue(epoch != nullptr && epoch->record == EpochOf(creation.name).record);
    for (std::size_t number = 0; number != CHUNK_COUNT; ++number)
    {
      const auto* item = ResultIn<Encoding::ItemRead>(machine.Told().runtimeAnswers.at(number + 1));
      Assert::IsTrue(item != nullptr && item->bytes == chunks[number]);
    }
  }

  TEST_METHOD(AnItemIsReadBeforeAndAfterThePortHasIt)
  {
    // The storage by itself, so that the test says when its records go to the port.
    Machine machine(7);
    SimulatedPlatform::Simulation& simulation = machine.Simulation();
    simulation.AddProgram("ByHand", {});
    Platform::Port& port = simulation.PortOf(simulation.Launch(machine.Number(), "ByHand", {}));
    Assert::IsTrue(port.OpenInstallation(TextBytes(INSTALLATION)).has_value());
    ObjectStoreCore::ObjectStorage storage(port);
    storage.Open();
    const auto handOn = [&] { storage.Handle(port.Wait(Platform::WAIT_FOREVER)); };
    while (!storage.IsOpen())
    {
      handOn();
    }
    // More items than the port reads back at once, and one of several pieces.
    std::vector<Bytes> chunks{LargeChunk(0, Encoding::CHUNK_CONTENT_BYTES_MAX - Crypto::CONTENT_TAG_BYTES)};
    for (std::size_t number = 1; number <= Platform::STORE_READ_COUNT_MAX + 10; ++number)
    {
      chunks.push_back(LargeChunk(number, 100));
    }
    std::vector<Hash256> names;
    for (const Bytes& chunk : chunks)
    {
      const auto name = storage.KeepItem(Encoding::ItemKind::Chunk, chunk);
      Assert::IsTrue(name.has_value());
      names.push_back(*name);
    }
    const auto areAllRead = [&](ObjectStoreCore::ItemReading& _reading)
    {
      bool isAll = true;
      for (std::size_t number = 0; number != names.size(); ++number)
      {
        const ObjectStoreCore::HeldItem* item = storage.Index().FindItem(Encoding::ItemKind::Chunk, names[number]);
        Assert::IsNotNull(item);
        const Bytes* bytes = _reading.Find(Encoding::ItemKind::Chunk, names[number], *item);
        Assert::IsTrue(bytes == nullptr || *bytes == chunks[number]);
        isAll = isAll && bytes != nullptr;
      }
      return isAll;
    };
    ObjectStoreCore::ItemReading before;
    Assert::IsFalse(areAllRead(before));
    storage.ReadFor(before);
    Assert::IsTrue(areAllRead(before), L"the port was needed for what it does not have yet");
    storage.StopReading();

    storage.WriteWaiting();
    ObjectStoreCore::ItemReading after;
    Assert::IsFalse(areAllRead(after));
    storage.ReadFor(after);
    Assert::IsFalse(areAllRead(after));
    while (!areAllRead(after))
    {
      handOn();
      storage.ReadFor(after);
    }
    Assert::IsFalse(storage.Failure().has_value());
  }

  TEST_METHOD(AStoreThatWasFilledOpensAgain)
  {
    // Links count for more than the records that bring them, so the last commit that is let in passes the bound.
    constexpr std::uint64_t HELD = std::uint64_t{64} << 10u;
    Machine machine(3, {}, HELD);
    DeviceChain device(DEVICE);
    Script script;
    for (std::uint32_t commit = 0; commit != 12; ++commit)
    {
      std::vector<Encoding::CommitEntry> entries;
      for (std::uint32_t link = 0; link != 16; ++link)
      {
        entries.emplace_back(device.Link(static_cast<std::uint8_t>((commit * 16) + link + 1), Encoding::LinkKind::Call));
      }
      script.push_back(Commit(std::move(entries)));
      script.push_back(Keep(LargeChunk(commit, 100)));
    }
    for (std::uint32_t chunk = 0; chunk != 60; ++chunk)
    {
      script.push_back(Keep(LargeChunk(200 + chunk, 100)));
    }
    machine.Start(script, {.waitsForEach = true});
    Assert::IsTrue(machine.RunUntilAnswered());
    Assert::IsTrue(std::ranges::any_of(
      machine.Told().brokerAnswers, [](const auto& _answer)
      { return _answer.outcome == Outcome::NotCommitted && _answer.detail == static_cast<std::uint32_t>(ServiceDetail::NoRoom); }));
    const auto& last = machine.Told().runtimeAnswers.back();
    Assert::IsTrue(last.outcome == Outcome::NotCommitted && last.detail == static_cast<std::uint32_t>(ServiceDetail::NoRoom));
    machine.SwitchOff();
    machine.Start({Read(ChunkName(LargeChunk(0, 100))), Keep(LargeChunk(99, 100))}, {.waitsForEach = true});
    Assert::IsTrue(machine.RunUntilAnswered());
    Assert::IsFalse(machine.Told().storeExitStatus.has_value(), L"a store that was filled does not open");
    Assert::IsTrue(machine.Told().runtimeAnswers.at(0).outcome == Outcome::Done);
    Assert::IsTrue(machine.Told().runtimeAnswers.at(1).outcome == Outcome::NotCommitted);
  }

  TEST_METHOD(ARecordThatIsDamagedEndsTheStoreUnanswered)
  {
    const Bytes chunk = LargeChunk(1, 1000);
    Machine machine(1);
    machine.Start({Keep(chunk), Read(ChunkName(chunk))}, {.waitsForEach = true});
    Assert::IsTrue(machine.Simulation().RunUntil([&machine] { return machine.Told().AnsweredCount() == 1; }, MINUTE));
    // It is damaged while the store is open, so only reading it back finds that out.
    machine.Simulation().DamageRecord(machine.Number(), INSTALLATION, Encoding::OBJECT_STORE_NAME, 0);
    Assert::IsTrue(
      machine.Simulation().RunUntil([&machine] { return machine.Told().storeExitStatus || machine.Told().AnsweredCount() > 1; }, MINUTE));
    Assert::AreEqual(Encoding::STATUS_STORE_DAMAGED, machine.Told().storeExitStatus.value_or(0));
    Assert::AreEqual(std::size_t{1}, machine.Told().AnsweredCount());
  }
};

} // namespace Neuron::ObjectStoreCoreTests
