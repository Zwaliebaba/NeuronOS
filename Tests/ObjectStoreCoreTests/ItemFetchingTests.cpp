// Tests/ObjectStoreCoreTests/ItemFetchingTests.cpp
//
// Fetching an item in pieces from devices of which some do not keep the rules (ADR-117). The test plays the devices.
#include "pch.h"
#include "Encoding/LauncherRecords.h"
#include "ObjectStoreCore/ContentKeeping.h"
#include "ObjectStoreCore/ItemFetching.h"
#include "ObjectStoreCore/ObjectStorage.h"
#include "Tests/ObjectStoreCoreTests/StoreFixtures.h"
#include "Tests/ObjectStoreCoreTests/StoreMachine.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <set>
#include <optional>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ObjectStoreCoreTests
{
namespace
{

using ObjectStoreCore::FetchUrgency;
using ObjectStoreCore::ItemFetching;
using ObjectStoreCore::NeededItem;

constexpr std::array<Hash256, 2> DEVICES{Hash256{0x21}, Hash256{0x22}};
constexpr Hash256 CHANGE{0x31};

[[nodiscard]] Bytes LargeChunk(std::uint8_t _number, std::size_t _bytes)
{
  return ChunkOf(std::span<const std::uint8_t>(Bytes(_bytes, _number)));
}

/// A store that is open, and what it fetches.
struct Bench
{
  Bench()
    : machine(1),
      port(PortOf(machine)),
      storage(port),
      fetching(storage)
  {
    storage.Open();
    while (!storage.IsOpen())
    {
      storage.Handle(port.Wait(Platform::WAIT_FOREVER));
    }
  }

  [[nodiscard]] static Platform::Port& PortOf(Machine& _machine)
  {
    SimulatedPlatform::Simulation& simulation = _machine.Simulation();
    simulation.AddProgram("ByHand", {});
    Platform::Port& opened = simulation.PortOf(simulation.Launch(_machine.Number(), "ByHand", {}));
    Assert::IsTrue(opened.OpenInstallation(TextBytes(INSTALLATION)).has_value());
    return opened;
  }

  [[nodiscard]] static NeededItem ItemOf(const Hash256& _chunk, const Hash256& _object = Hash256{0x41})
  {
    return {.kind = Sync::NeededKind::Chunk, .name = _chunk, .change = CHANGE, .object = _object};
  }

  void Want(const Hash256& _chunk)
  {
    Assert::IsTrue(fetching.Want(ItemOf(_chunk), FetchUrgency::Waited));
  }

  [[nodiscard]] bool MayCome(const Hash256& _chunk) const
  {
    return fetching.MayStillCome({Sync::NeededKind::Chunk, _chunk}, DEVICES);
  }

  [[nodiscard]] bool Holds(const Hash256& _chunk) const
  {
    return storage.Index().FindItem(Encoding::ItemKind::Chunk, _chunk) != nullptr;
  }

  /// What the device is asked now, if anything.
  [[nodiscard]] std::vector<Sync::WantedPiece> Asked(std::size_t _device)
  {
    const auto ask = fetching.AskOf(DEVICES.at(_device), false);
    const auto* fetch = ask ? std::get_if<Sync::FetchItems>(&ask->request) : nullptr;
    return fetch == nullptr ? std::vector<Sync::WantedPiece>{} : fetch->wanted;
  }

  /// Has the device give so many bytes of the one item it is asked for.
  void Give(std::size_t _device, const Bytes& _of, std::size_t _count)
  {
    const auto asked = Asked(_device);
    Assert::AreEqual(std::size_t{1}, asked.size(), L"it was to be asked for one item");
    fetching.TakeAnswer(DEVICES.at(_device),
                        {.pieces = {PieceOf(asked.front(), _of, _count)}, .givenUp = {}, .stoodLong = {}, .notInBackup = {}});
  }

  void GiveNothing(std::size_t _device)
  {
    Assert::IsFalse(Asked(_device).empty(), L"it was not asked");
    fetching.TakeAnswer(DEVICES.at(_device), {});
  }

  [[nodiscard]] static Sync::FetchedPiece PieceOf(const Sync::WantedPiece& _asked, const Bytes& _of, std::size_t _count)
  {
    const auto from = _of.begin() + _asked.offsetBytes;
    return {.change = _asked.change,
            .kind = _asked.kind,
            .name = _asked.name,
            .itemBytes = static_cast<std::uint32_t>(_of.size()),
            .offsetBytes = _asked.offsetBytes,
            .bytes = Bytes(from, from + static_cast<std::ptrdiff_t>(_count))};
  }

  Machine machine;
  Platform::Port& port;
  ObjectStoreCore::ObjectStorage storage;
  ItemFetching fetching;
};

} // namespace

TEST_CLASS(ItemFetchingTests)
{
public:
  TEST_METHOD(AChunkOfAVersionWithoutContentMakesWayOnlyOnceNoDeviceInReachMayGiveIt)
  {
    // A version that was taken without its content names more chunks than are asked for at once (ADR-130). The first
    // device gave them up and says so at once. The second, which kept them, has not answered yet.
    Bench bench;
    ObjectStoreCore::ContentKeeping keeping(bench.storage, bench.fetching);
    DeviceChain other(0x13);
    const MadeChange creation = other.CreateValue();
    std::vector<Hash256> names;
    for (std::size_t chunk = 0; chunk != ObjectStoreCore::KEEPING_FETCH_MAX + 40; ++chunk)
    {
      names.push_back(ChunkName(ChunkOf(std::format("old chunk {}", chunk))));
    }
    const MadeChange old = other.WriteValue(creation.name, {creation.name}, names);
    const Bytes headChunk = ChunkOf("head");
    const MadeChange head = other.WriteValue(creation.name, {old.name}, {ChunkName(headChunk)});
    const FixtureEpoch epoch = EpochOf(creation.name);
    Assert::IsTrue(bench.storage.KeepItem(Encoding::ItemKind::EpochRecord, epoch.record).has_value());
    Assert::IsTrue(bench.storage.KeepItem(Encoding::ItemKind::Chunk, headChunk).has_value());
    using Encoding::StoreCommit;
    Assert::IsTrue(
      bench.storage
        .Commit(StoreCommit{.entries = {Encoding::ChangeEntry{creation.entry.change}}}, {}, ObjectStoreCore::CommitOrigin::Settled)
        .has_value());
    Assert::IsTrue(
      bench.storage
        .Commit(
          StoreCommit{
            .entries = {Encoding::VersionNotesEntry{
                          .notes = {{.version = old.name, .kind = Encoding::VersionNoteKind::WithoutContent, .day = 0, .device = {}}},
                          .chunks = {},
                          .identityTurn = {}},
                        Encoding::ChangeEntry{old.entry.change}, Encoding::ChangeEntry{head.entry.change}}},
          {old.entry.manifest, head.entry.manifest}, ObjectStoreCore::CommitOrigin::Settled)
        .has_value());
    Assert::IsTrue(bench.storage.Index().LacksContent(old.name));

    keeping.State({});
    keeping.NoteReachable({DEVICES.begin(), DEVICES.end()});
    std::uint64_t now = 1;
    const auto look = [&keeping, &now]
    {
      now += 2 * ObjectStoreCore::KEEPING_LOOK_NANOSECONDS;
      keeping.Advance(now, [] { return ObjectStoreCore::ContentKeeping::ShownNumbers{}; });
    };
    look();
    const std::vector<Sync::WantedPiece> first = bench.Asked(0);
    Assert::IsFalse(first.empty(), L"nothing of a version without content is asked for");
    bench.fetching.TakeAnswer(DEVICES[0], {});
    keeping.NoteFetchAnswered();
    look();
    // The second device is asked for what the first could not give, and not for what comes after it.
    const std::vector<Sync::WantedPiece> second = bench.Asked(1);
    Assert::IsTrue(std::ranges::any_of(second, [&first](const Sync::WantedPiece& _piece) { return _piece.name == first.front().name; }),
                   L"a chunk made way before the device that kept it was asked");
    // Once it has none either, the next ones have their turn with both.
    bench.fetching.TakeAnswer(DEVICES[1], {});
    while (!bench.Asked(1).empty())
    {
      bench.fetching.TakeAnswer(DEVICES[1], {});
    }
    while (!bench.Asked(0).empty())
    {
      bench.fetching.TakeAnswer(DEVICES[0], {});
    }
    keeping.NoteFetchAnswered();
    look();
    std::set<Hash256> before;
    for (const Sync::WantedPiece& piece : first)
    {
      before.insert(piece.name);
    }
    const std::vector<Sync::WantedPiece> next = bench.Asked(0);
    Assert::IsFalse(next.empty(), L"what nobody has stands in the way of the rest");
    Assert::IsTrue(std::ranges::none_of(next, [&](const Sync::WantedPiece& _piece) { return before.contains(_piece.name); }));
  }

  TEST_METHOD(AnItemIsPutTogetherFromTwoDevices)
  {
    Bench bench;
    const Bytes chunk = LargeChunk(1, 1000);
    const Hash256 name = ChunkName(chunk);
    bench.Want(name);
    bench.Give(0, chunk, 300);
    bench.fetching.NoteNotReached(DEVICES[0]);
    Assert::IsTrue(bench.MayCome(name));
    bench.Give(1, chunk, chunk.size() - 300);
    Assert::IsTrue(bench.Holds(name));
    Assert::IsFalse(bench.MayCome(name), L"nothing is wanted any more");
  }

  TEST_METHOD(AnItemThatNoDeviceHasMayNotComeUntilOneIsHeardFrom)
  {
    Bench bench;
    const Hash256 name = ChunkName(LargeChunk(1, 1000));
    bench.Want(name);
    bench.GiveNothing(0);
    Assert::IsTrue(bench.MayCome(name));
    Assert::IsTrue(bench.Asked(0).empty(), L"it was asked again at once");
    bench.fetching.NoteNotReached(DEVICES[1]);
    Assert::IsFalse(bench.MayCome(name));
    bench.fetching.NoteHeard(DEVICES[1]);
    Assert::IsTrue(bench.MayCome(name));
  }

  TEST_METHOD(ADeviceThatGivesAllOfItWrongIsNotAskedForItAgain)
  {
    Bench bench;
    const Bytes chunk = LargeChunk(1, 1000);
    const Bytes other = LargeChunk(2, 1000);
    const Hash256 name = ChunkName(chunk);
    bench.Want(name);
    bench.Give(0, other, other.size());
    bench.fetching.NoteHeard(DEVICES[0]);
    Assert::IsTrue(bench.Asked(0).empty());
    bench.Give(1, chunk, chunk.size());
    Assert::IsTrue(bench.Holds(name));
  }

  TEST_METHOD(AfterWrongPiecesFromSeveralTheWholeIsTakenFromOne)
  {
    Bench bench;
    const Bytes chunk = LargeChunk(1, 1000);
    const Bytes other = LargeChunk(2, 1000);
    const Hash256 name = ChunkName(chunk);
    bench.Want(name);
    bench.Give(0, other, 300); // a lie that nobody can see yet
    bench.Give(1, chunk, chunk.size() - 300);
    Assert::IsFalse(bench.Holds(name));

    // The liar begins again, and nobody else goes on with what it gave.
    bench.Give(0, other, 300);
    Assert::IsTrue(bench.Asked(1).empty());
    // It says it has no more. So the other device is asked for all of it.
    bench.GiveNothing(0);
    Assert::IsTrue(bench.MayCome(name));
    bench.Give(1, chunk, chunk.size());
    Assert::IsTrue(bench.Holds(name));
  }

  TEST_METHOD(APieceFromAnotherPlaceIsNotAskedForAgainAtOnce)
  {
    Bench bench;
    const Bytes chunk = LargeChunk(1, 1000);
    const Hash256 name = ChunkName(chunk);
    bench.Want(name);
    auto piece = Bench::PieceOf(bench.Asked(0).front(), chunk, 100);
    piece.offsetBytes = 5;
    bench.fetching.TakeAnswer(DEVICES[0], {.pieces = {piece}, .givenUp = {}, .stoodLong = {}, .notInBackup = {}});
    Assert::IsTrue(bench.Asked(0).empty());

    // And whoever answers something it was not asked has nothing for now.
    piece = Bench::PieceOf(bench.Asked(1).front(), chunk, 100);
    piece.name = Hash256{0x77};
    bench.fetching.TakeAnswer(DEVICES[1], {.pieces = {piece}, .givenUp = {}, .stoodLong = {}, .notInBackup = {}});
    Assert::IsFalse(bench.MayCome(name));
  }

  TEST_METHOD(ASizeThatChangesOrIsTooLargeIsNotBelieved)
  {
    Bench bench;
    const Bytes chunk = LargeChunk(1, 1000);
    const Hash256 name = ChunkName(chunk);
    bench.Want(name);
    auto piece = Bench::PieceOf(bench.Asked(0).front(), chunk, 100);
    piece.itemBytes = static_cast<std::uint32_t>(ObjectStoreCore::CeilingOf(Sync::NeededKind::Chunk) + 1);
    bench.fetching.TakeAnswer(DEVICES[0], {.pieces = {piece}, .givenUp = {}, .stoodLong = {}, .notInBackup = {}});
    Assert::IsTrue(bench.Asked(0).empty());

    bench.Give(1, chunk, 100);
    piece = Bench::PieceOf(bench.Asked(1).front(), chunk, 100);
    ++piece.itemBytes;
    bench.fetching.TakeAnswer(DEVICES[1], {.pieces = {piece}, .givenUp = {}, .stoodLong = {}, .notInBackup = {}});
    Assert::IsFalse(bench.MayCome(name));
  }

  TEST_METHOD(ItemsThatAreLostEverywhereLeaveRoomForOthers)
  {
    Bench bench;
    const auto lost = [](std::size_t _number)
    { return Hash256{0x51, static_cast<std::uint8_t>(_number), static_cast<std::uint8_t>(_number >> 8u)}; };
    for (std::size_t number = 0; number != ObjectStoreCore::FETCH_ITEMS_MAX; ++number)
    {
      bench.Want(lost(number));
    }
    const Bytes chunk = LargeChunk(1, 1000);
    Assert::IsFalse(bench.fetching.Want(Bench::ItemOf(ChunkName(chunk)), FetchUrgency::Waited), L"all of these may still come");
    bench.fetching.NoteNotReached(DEVICES[0]);
    bench.fetching.NoteNotReached(DEVICES[1]);
    Assert::IsFalse(bench.fetching.Want(Bench::ItemOf(ChunkName(chunk)), FetchUrgency::Behind));
    bench.Want(ChunkName(chunk));
    bench.Give(0, chunk, chunk.size());
    Assert::IsTrue(bench.Holds(ChunkName(chunk)));
  }

  TEST_METHOD(ItemsThatWereBegunWithADeviceThatWentAwayLeaveRoomForOthers)
  {
    Bench bench;
    const std::size_t chunkBytes = Encoding::CHUNK_BYTES_MAX - 200;
    std::uint64_t begunBytes = 0;
    for (std::uint8_t number = 1; begunBytes < ObjectStoreCore::FETCH_BEGUN_BYTES_MAX; ++number)
    {
      const Bytes chunk = LargeChunk(number, chunkBytes);
      bench.Want(ChunkName(chunk));
      const auto asked = bench.Asked(0);
      const auto wanted = std::ranges::find(asked, ChunkName(chunk), &Sync::WantedPiece::name);
      Assert::IsTrue(wanted != asked.end());
      bench.fetching.TakeAnswer(DEVICES[0],
                                {.pieces = {Bench::PieceOf(*wanted, chunk, 10)}, .givenUp = {}, .stoodLong = {}, .notInBackup = {}});
      begunBytes += chunk.size();
    }
    bench.fetching.NoteNotReached(DEVICES[0]);
    const Bytes small = LargeChunk(0xee, 100);
    bench.Want(ChunkName(small));
    const auto asked = bench.Asked(1);
    Assert::IsTrue(std::ranges::contains(asked, ChunkName(small), &Sync::WantedPiece::name));
  }

  TEST_METHOD(ADeviceThatHostsSomeObjectsIsAskedForOneAtATime)
  {
    Bench bench;
    Assert::IsTrue(bench.fetching.Want(Bench::ItemOf(Hash256{0x51}, Hash256{0x41}), FetchUrgency::Behind));
    Assert::IsTrue(bench.fetching.Want(Bench::ItemOf(Hash256{0x52}, Hash256{0x42}), FetchUrgency::Behind));
    const auto ask = bench.fetching.AskOf(DEVICES[0], true);
    Assert::IsTrue(ask.has_value() && ask->objects.size() == 1);
    Assert::IsFalse(bench.fetching.AskOf(DEVICES[0], true).has_value(), L"one question at a time");
    const auto other = bench.fetching.AskOf(DEVICES[1], false);
    Assert::IsTrue(other.has_value() && other->objects.size() == 1, L"what one device was asked for, no other is");
  }
};

} // namespace Neuron::ObjectStoreCoreTests
