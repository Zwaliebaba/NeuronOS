// Tests/ObjectStoreCoreTests/CacheDeviceTests.cpp
//
// A cache device's store: what it takes of a version, how it fetches a chunk that a program wants, what gives way, and when
// it says that a task is ready for when there is no network (ADR-117).
#include "pch.h"
#include "ObjectStoreCore/ChainShape.h"
#include "ObjectStoreCore/ContentKeeping.h"
#include "ObjectStoreCore/ObjectStore.h"
#include "Sync/SyncMessage.h"
#include "Tests/ObjectStoreCoreTests/SyncWorld.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ObjectStoreCoreTests
{
namespace
{

using Encoding::OfflineState;
using PCode::Outcome;

constexpr std::size_t KIB = 1024;
constexpr std::uint64_t NO_LIMIT = std::uint64_t{1} << 40u;
constexpr Hash256 TASK{0x71};

/// Content that no two calls with different numbers give alike.
[[nodiscard]] Bytes Content(std::size_t _sizeBytes, std::uint32_t _number)
{
  Bytes content(_sizeBytes);
  std::uint32_t state = (_number * 2'654'435'761U) + 1;
  for (std::uint8_t& byte : content)
  {
    state = (state * 1'664'525U) + 1'013'904'223U;
    byte = static_cast<std::uint8_t>(state >> 24u);
  }
  return ChunkOf(std::span<const std::uint8_t>(content));
}

/// Home devices first, and one cache device last, on a network that loses nothing.
struct Household
{
  explicit Household(std::uint64_t _seed, std::size_t _homeCount = 1, const ObjectStoreCore::RewriteRule& _rule = {})
    : phone(_homeCount),
      world(_seed, _homeCount + 1, {.patienceNanoseconds = 5 * SECOND, .silentPerMillion = 0}, ObjectStoreCore::HELD_BYTES_MAX,
            {_homeCount}, _rule)
  {
    world.StartAll();
  }

  /// An object written on a device, whose version is these chunks, once the phone knows of it.
  [[nodiscard]] Hash256 Written(const std::vector<Bytes>& _chunks, std::size_t _on = 0)
  {
    const Hash256 object = world.MustCreate(_on);
    WriteTo(object, _chunks, 1, _on);
    return object;
  }

  void WriteTo(const Hash256& _object, const std::vector<Bytes>& _chunks, std::size_t _writeCount, std::size_t _on = 0)
  {
    Assert::IsTrue(world.Write(_on, _object, _chunks));
    for (std::size_t node = 0; node != world.NodeCount(); ++node)
    {
      Assert::IsTrue(world.IsCut(_on, node) || world.RunUntilHolds(node, _object, _writeCount, 5 * MINUTE), L"a version did not arrive");
    }
  }

  [[nodiscard]] std::optional<StoreAnswer> Read(const Hash256& _object, const Hash256& _chunk)
  {
    return world.Ask(
      phone, Encoding::RuntimeToStore{Encoding::ReadItem{.kind = Encoding::StoredItemKind::Chunk, .name = _chunk, .object = _object}});
  }

  void RequireRead(const Hash256& _object, const Bytes& _chunk)
  {
    const auto answer = Read(_object, ChunkName(_chunk));
    SyncWorld::Require(phone, answer);
    const auto* read = SyncWorld::ResultsOf<Encoding::ItemRead>(answer);
    Assert::IsTrue(read != nullptr && read->bytes == _chunk, L"another chunk was read");
  }

  void RequireNotAvailable(const Hash256& _object, const Bytes& _chunk)
  {
    const auto answer = Read(_object, ChunkName(_chunk));
    const auto* runtime = answer ? std::get_if<Encoding::RuntimeToStoreAnswer>(&*answer) : nullptr;
    Assert::IsTrue(runtime != nullptr, L"nobody said anything");
    Assert::IsTrue(runtime != nullptr && runtime->outcome == Outcome::NotAvailableOffline, L"it was said to be something else");
  }

  void Pin(std::vector<Hash256> _objects, std::uint64_t _pinnedBytesMax = NO_LIMIT, std::uint64_t _recentBytesMax = NO_LIMIT)
  {
    std::ranges::sort(_objects);
    Encoding::StatePinned pinned{.tasks = {}, .pinnedBytesMax = _pinnedBytesMax, .recentBytesMax = _recentBytesMax};
    if (!_objects.empty())
    {
      pinned.tasks.push_back({.task = TASK, .objects = std::move(_objects)});
    }
    State(std::move(pinned));
  }

  void State(Encoding::StatePinned _pinned)
  {
    SyncWorld::Require(phone, world.Ask(phone, Encoding::RuntimeToStore{std::move(_pinned)}));
  }

  [[nodiscard]] Encoding::OfflineStateRead StateOf(const Hash256& _task = TASK)
  {
    const auto answer = world.Ask(phone, Encoding::RuntimeToStore{Encoding::ReadOfflineState{.task = _task}});
    const auto* read = SyncWorld::ResultsOf<Encoding::OfflineStateRead>(answer);
    Assert::IsTrue(read != nullptr, L"the store did not say how a task stands");
    return read == nullptr ? Encoding::OfflineStateRead{} : *read;
  }

  void RequireState(OfflineState _expected, const wchar_t* _message, const Hash256& _task = TASK)
  {
    const Encoding::OfflineStateRead read = StateOf(_task);
    Assert::IsTrue(read.state == _expected,
                   std::format(L"{}: state {}, {} of {} items ready, {} keys missing", _message, static_cast<std::uint32_t>(read.state),
                               read.readyCount, read.neededCount, read.missingKeys.size())
                     .c_str());
  }

  /// Gives the phone the key to an object's one epoch, as its broker does when a home device handed it over.
  void HandKey(const Hash256& _object)
  {
    SyncWorld::Require(phone, world.Ask(phone, Encoding::BrokerToStore{Encoding::KeepKeyGrant{Grant(_object)}}));
  }

  /// A grant of the key to an object's one epoch for the phone, from the first device. Or the same, but for what it wraps:
  /// nothing here can tell which of the two opens.
  [[nodiscard]] Bytes Grant(const Hash256& _object, bool _isJunk = false)
  {
    const auto epoch = world.EpochFor(phone, _object);
    const auto group = Encoding::NameOf(SomeKeys(static_cast<std::uint8_t>(0x60 + phone)));
    Assert::IsTrue(epoch.has_value() && group.has_value(), L"there is no epoch to hand the key of");
    if (!epoch || !group)
    {
      return {};
    }
    FixtureEpoch fixture = EpochOf(_object);
    fixture.name = *epoch;
    Bytes real = GrantOf(fixture, *group).record;
    auto junk = Encoding::ReadKeyGrant(real);
    if (!_isJunk || !junk)
    {
      return real;
    }
    junk->reader.bytes.assign(16, 0xEE);
    return ObjectStoreCoreTests::Written(Encoding::WriteKeyGrant(*junk));
  }

  [[nodiscard]] bool Holds(const Bytes& _chunk) const
  {
    return world.Index(phone)->FindItem(Encoding::ItemKind::Chunk, ChunkName(_chunk)) != nullptr;
  }

  [[nodiscard]] std::size_t NoticeCount() const
  {
    std::size_t count = 0;
    for (const Encoding::StoreToRuntime& notice : world.Notices(phone))
    {
      const auto* changed = std::get_if<Encoding::OfflineStateChanged>(&notice);
      count += changed != nullptr && changed->task == TASK ? 1 : 0;
    }
    return count;
  }

  std::size_t phone;
  SyncWorld world;
};

/// A piece of an item, as it reached the phone.
struct SeenPiece
{
  std::uint32_t offsetBytes = 0;
  std::size_t sizeBytes = 0;
};

} // namespace

TEST_CLASS(CacheDeviceTests)
{
public:
  TEST_METHOD(ACacheDeviceTakesEveryVersionAndFetchesAChunkWhenItIsRead)
  {
    Household house(1);
    const Bytes small = Content(3 * KIB, 1);
    const Bytes large = Content(3 * KIB * KIB, 2); // more than travels in one piece
    const Hash256 object = house.Written({small, large});
    Assert::IsTrue(house.world.Index(house.phone)->IsCacheStore());
    Assert::IsFalse(house.Holds(small) || house.Holds(large), L"a chunk came that nobody asked for");

    house.RequireRead(object, large);
    house.RequireRead(object, small);
    Assert::IsTrue(house.Holds(small) && house.Holds(large), L"what was read is kept");
    house.world.Cut(0, house.phone);
    house.RequireRead(object, large);
    // Another start reads the same store.
    house.world.SwitchOff(house.phone);
    house.world.SwitchOn(house.phone);
    house.RequireRead(object, small);
  }

  TEST_METHOD(AHomeDeviceTakesEverything)
  {
    Household house(2, 2);
    const Bytes chunk = Content(KIB, 1);
    static_cast<void>(house.Written({chunk}));
    Assert::IsTrue(house.world.Index(1)->FindItem(Encoding::ItemKind::Chunk, ChunkName(chunk)) != nullptr);
    Assert::IsFalse(house.world.Index(1)->IsCacheStore());
  }

  TEST_METHOD(AFetchGoesOnWithAnotherDeviceWhereItStopped)
  {
    Household house(3, 2);
    const Bytes chunk = Content((4 * KIB * KIB) - 100, 1); // two pieces
    const Hash256 object = house.Written({chunk});
    std::vector<SeenPiece> seen;
    house.world.NodeAt(house.phone).rewriteAnswer = [&](const Bytes&, Bytes _answer)
    {
      const auto answer = Sync::ReadSyncAnswer(_answer);
      const auto* fetched = answer ? std::get_if<Sync::ItemsFetched>(&*answer) : nullptr;
      if (fetched != nullptr && !fetched->pieces.empty())
      {
        seen.push_back({.offsetBytes = fetched->pieces.front().offsetBytes, .sizeBytes = fetched->pieces.front().bytes.size()});
        if (seen.size() == 1)
        {
          house.world.Cut(0, house.phone); // the first piece has arrived, and nothing more comes from there
        }
      }
      return _answer;
    };
    house.RequireRead(object, chunk);
    Assert::AreEqual(std::size_t{2}, seen.size(), L"each piece came once");
    Assert::AreEqual(seen.front().sizeBytes, std::size_t{seen.back().offsetBytes});
  }

  TEST_METHOD(AChunkThatNoReachableDeviceHoldsIsNotAvailableOffline)
  {
    Household house(4);
    const Bytes chunk = Content(KIB, 1);
    const Hash256 object = house.Written({chunk});
    house.world.Cut(0, house.phone);
    const std::uint64_t asked = house.world.Simulation().NowNanoseconds();
    house.RequireNotAvailable(object, chunk);
    Assert::IsTrue(house.world.Simulation().NowNanoseconds() - asked < 40 * SECOND, L"it took too long to say so");
    house.RequireNotAvailable(Name(0x77), chunk);       // an object nobody has heard of
    house.RequireNotAvailable(object, Content(KIB, 9)); // and a chunk that no version names
    house.world.Cut(0, house.phone, false);
    house.RequireRead(object, chunk);
  }

  TEST_METHOD(ACallerHearsThatAChunkIsNotAvailableBeforeItsTimeIsUp)
  {
    Household house(5);
    const Bytes chunk = Content(KIB, 1);
    const Hash256 object = house.Written({chunk});
    // The question is lost, and nobody says anything for longer than the caller waits.
    house.world.SetHabits({.lossPerMillion = 1'000'000, .patienceNanoseconds = 20 * SECOND, .silentPerMillion = 0});
    house.world.NodeAt(house.phone).callNanoseconds = 2 * SECOND;
    house.RequireNotAvailable(object, chunk);
    house.world.SetHabits({.patienceNanoseconds = 5 * SECOND, .silentPerMillion = 0});
    house.world.NodeAt(house.phone).callNanoseconds.reset();
    house.world.RunFor(MINUTE); // until the question that was lost is given up
    house.RequireRead(object, chunk);
  }

  TEST_METHOD(ADeviceThatGivesSomethingElseIsPassedOver)
  {
    // One device answers something else for every piece, the other the truth, and the network says who comes when.
    for (std::uint64_t seed = 10; seed != 12; ++seed)
    {
      Household house(seed, 2);
      const Bytes chunk = Content((4 * KIB * KIB) - 100, 1);
      const Hash256 object = house.Written({chunk});
      bool wasLiedTo = false;
      bool isLieNext = seed % 2 == 0;
      house.world.NodeAt(house.phone).rewriteAnswer = [&](const Bytes&, Bytes _answer)
      {
        auto answer = Sync::ReadSyncAnswer(_answer);
        auto* fetched = answer ? std::get_if<Sync::ItemsFetched>(&*answer) : nullptr;
        if (fetched == nullptr || fetched->pieces.empty())
        {
          return _answer;
        }
        // The first two answers with a piece are wrong now and then, and then everybody keeps the rules.
        if (std::exchange(isLieNext, false) || !wasLiedTo)
        {
          wasLiedTo = true;
          fetched->pieces.front().bytes.back() ^= 1U;
          return Sync::WriteSyncAnswer(*answer).value_or(_answer);
        }
        return _answer;
      };
      house.RequireRead(object, chunk);
      Assert::IsTrue(wasLiedTo);
      Assert::IsFalse(house.world.NodeAt(house.phone).storeExitStatus.has_value());
    }
  }

  TEST_METHOD(WhatWasUsedLongestAgoGivesWay)
  {
    Household house(20);
    std::vector<Bytes> chunks;
    std::vector<Hash256> objects;
    for (std::uint32_t number = 0; number != 4; ++number)
    {
      chunks.push_back(Content(100 * KIB, number));
      objects.push_back(house.Written({chunks.back()}));
      house.RequireRead(objects.back(), chunks.back());
      house.world.RunFor(2 * SECOND);
    }
    house.RequireRead(objects[0], chunks[0]); // used again, and so the last
    house.Pin({objects[2]}, NO_LIMIT, 250 * KIB);
    house.world.RunFor(10 * SECOND);
    Assert::IsTrue(house.Holds(chunks[1]), L"nothing that was used a moment ago gives way");
    house.world.RunFor(2 * MINUTE);
    Assert::IsTrue(house.Holds(chunks[0]) && house.Holds(chunks[3]));
    Assert::IsTrue(house.Holds(chunks[2]), L"what is pinned stays");
    Assert::IsFalse(house.Holds(chunks[1]), L"what was used longest ago stayed");
    house.RequireRead(objects[1], chunks[1]);
    Assert::IsTrue(house.Holds(chunks[1]), L"it comes again when it is wanted");
  }

  TEST_METHOD(AChunkOfAnObjectInUseStaysThoughAnotherNamesItToo)
  {
    Household house(23);
    const Bytes shared = Content(100 * KIB, 1);
    const Hash256 unused = house.Written({shared});
    const Hash256 used = house.Written({shared});
    house.RequireRead(used, shared);
    house.Pin({}, NO_LIMIT, 0);
    house.world.RunFor(10 * SECOND);
    Assert::IsTrue(house.Holds(shared), L"it gave way through the object that nobody used");
    house.world.RunFor(2 * MINUTE);
    Assert::IsFalse(house.Holds(shared));
    house.RequireRead(unused, shared);
  }

  TEST_METHOD(WhatNoOtherHomeDeviceHasShownStays)
  {
    // Written here while no other device can be reached.
    Household house(21, 2);
    const Bytes own = Content(100 * KIB, 1);
    house.world.Cut(0, house.phone);
    house.world.Cut(1, house.phone);
    const Hash256 object = house.world.MustCreate(house.phone);
    Assert::IsTrue(house.world.Write(house.phone, object, {own}));
    house.Pin({}, NO_LIMIT, 0);
    house.world.RunFor(3 * MINUTE);
    Assert::IsTrue(house.Holds(own), L"the only copy there is was dropped");

    // One home device takes it, and shows so.
    house.world.Cut(0, house.phone, false);
    Assert::IsTrue(house.world.RunUntilHolds(0, object, 1, 5 * MINUTE));
    house.world.RunFor(3 * MINUTE);
    Assert::IsFalse(house.Holds(own), L"it gives way once another home device has it");
    house.RequireRead(object, own);
  }

  TEST_METHOD(AHomeDeviceThatVouchesForNoContentIsNoReasonToLetItGo)
  {
    // The home device takes the phone's version, and is then switched off, so that what it states is what the test says.
    Household house(24);
    const Bytes own = Content(100 * KIB, 1);
    const Hash256 object = house.world.MustCreate(house.phone);
    Assert::IsTrue(house.world.Write(house.phone, object, {own}));
    Assert::IsTrue(house.world.RunUntilHolds(0, object, 1, 5 * MINUTE));
    Sync::CompareChains stated{.keyEvents = {},
                               .credentials = {},
                               .chains =
                                 ObjectStoreCore::StateChains(*house.world.Index(0), {}, ObjectStoreCore::SharedObjects::Everything())};
    const Hash256 home = house.world.NodeAt(0).device;
    house.world.SwitchOff(0);
    const auto state = [&house, &home](const Sync::CompareChains& _stated)
    {
      const auto served =
        house.world.Ask(house.phone, Encoding::BrokerToStore{Encoding::ServeSync{
                                       .device = home,
                                       .message = ObjectStoreCoreTests::Written(Sync::WriteSyncRequest(_stated)),
                                       .scope = Encoding::EveryObject{},
                                       .isBelieved = true}}); // it is the device itself that states it, and not a locked one (ADR-144)
      Assert::IsTrue(SyncWorld::ResultsOf<Encoding::SyncServed>(served) != nullptr);
    };

    // It holds the change, and says that it vouches for no content on the phone's chain (ADR-130).
    Sync::CompareChains without = stated;
    for (Sync::ChainStatement& chain : without.chains)
    {
      if (chain.device == house.world.NodeAt(house.phone).device)
      {
        chain.withoutContent = {{.first = 1, .last = chain.line.front().number}};
      }
    }
    state(without);
    house.Pin({}, NO_LIMIT, 0);
    house.world.RunFor(3 * MINUTE);
    Assert::IsTrue(house.world.MissingAt(house.phone, object, 0) == std::optional<std::uint64_t>(0), L"the home device has the version");
    Assert::IsTrue(house.Holds(own), L"content was let go on the word of a device that does not vouch for it");

    // Once it vouches for the content, the phone lets go.
    state(stated);
    house.world.RunFor(3 * MINUTE);
    Assert::IsFalse(house.Holds(own));
  }

  TEST_METHOD(AnotherCacheDevicesWordIsNotEnough)
  {
    SyncWorld world(22, 2, {.silentPerMillion = 0}, ObjectStoreCore::HELD_BYTES_MAX, {0, 1});
    world.StartAll();
    const Bytes own = Content(100 * KIB, 1);
    const Hash256 object = world.MustCreate(0);
    Assert::IsTrue(world.Write(0, object, {own}));
    SyncWorld::Require(0, world.Ask(0, Encoding::RuntimeToStore{Encoding::StatePinned{}}));
    Assert::IsTrue(world.RunUntilHolds(1, object, 1, 5 * MINUTE));
    world.RunFor(3 * MINUTE);
    Assert::IsTrue(world.MissingAt(0, object, 1) == std::optional<std::uint64_t>(0), L"the other one has the version");
    Assert::IsTrue(world.Index(0)->FindItem(Encoding::ItemKind::Chunk, ChunkName(own)) != nullptr, L"and not its chunk");
  }

  TEST_METHOD(ACrashWhileChunksComeAndGoLeavesAStoreThatOpens)
  {
    static_cast<void>(CrashWhileChunksComeAndGo(24, 4, {}));
  }

  TEST_METHOD(ACrashWhileChunksComeAndGoAndTheStoreIsWrittenAnewLeavesAStoreThatOpens)
  {
    // The phone's store is written anew as soon as a third of it is chunks that gave way, and the phone goes down over that
    // as well (ADR-114).
    const std::size_t writtenAnewCount =
      CrashWhileChunksComeAndGo(24, 12, {.storeBytesMin = 1, .deadPercentMin = 30, .growthPercent = 10, .turnBytesMax = 8000});
    Assert::IsTrue(writtenAnewCount > 12, L"the phone's store was hardly ever written anew");
  }

  /// Gives how often a store was written anew.
  [[nodiscard]] static std::size_t CrashWhileChunksComeAndGo(std::uint64_t _roundCount, std::uint64_t _stepsForRound,
                                                             const ObjectStoreCore::RewriteRule& _rule)
  {
    std::size_t writtenAnewCount = 0;
    // The phone goes down after more and more steps, over fetches and over chunks that give way.
    for (std::uint64_t round = 0; round != _roundCount; ++round)
    {
      Household house(100 + round, 1, _rule);
      const Bytes first = Content(60 * KIB, 1);
      const Bytes second = Content(60 * KIB, 2);
      const Hash256 one = house.Written({first});
      const Hash256 other = house.Written({second});
      house.RequireRead(one, first);
      house.world.RunFor(MINUTE + (30 * SECOND));
      house.Pin({other}, NO_LIMIT, 10 * KIB); // the first gives way, and the second comes
      house.world.PlanCrash(house.phone, round * _stepsForRound);
      house.world.RunFor(20 * SECOND);
      Assert::IsFalse(house.world.IsOn(house.phone));
      house.world.RequireWhole(house.phone);
      const auto index = house.world.Index(house.phone);
      Assert::IsTrue(index->IsCacheStore() && index->FindObject(one) != nullptr && index->FindObject(other) != nullptr);
      house.world.SwitchOn(house.phone);
      house.world.StateSelf(house.phone);
      house.RequireRead(one, first);
      house.RequireRead(other, second);
      writtenAnewCount +=
        static_cast<std::size_t>(std::ranges::count_if(house.world.Simulation().ConsoleLines(), [](const auto& _line)
                                                       { return _line.text.find("was written anew") != std::string::npos; }));
    }
    return writtenAnewCount;
  }

  // ── Ready for when there is no network ──

  TEST_METHOD(ATaskIsReadyOnceEverythingWasReadBack)
  {
    Household house(30);
    const Bytes chunk = Content(3 * KIB * KIB, 1);
    const Hash256 object = house.Written({chunk, Content(KIB, 2)});
    house.HandKey(object);
    house.Pin({object});
    house.RequireState(OfflineState::Arriving, L"its chunks are not here yet");
    house.world.RunFor(20 * SECOND);
    house.RequireState(OfflineState::Ready, L"everything came");
    Assert::AreEqual(std::uint64_t{5}, house.StateOf().neededCount, L"a manifest, two chunks, an epoch's record, a grant");
    Assert::AreEqual(std::size_t{1}, house.NoticeCount(), L"the runtime was told");

    // It is so again after a start, once the task is stated again and the broker opened the grant again, and without any
    // other device.
    house.world.Cut(0, house.phone);
    house.world.SwitchOff(house.phone);
    house.world.SwitchOn(house.phone);
    house.world.StateSelf(house.phone);
    house.Pin({object});
    house.world.RunFor(5 * SECOND);
    house.RequireState(OfflineState::KeyMissing, L"nobody has opened its grant since the start");
    house.HandKey(object);
    house.world.RunFor(5 * SECOND);
    house.RequireState(OfflineState::Ready, L"it was all here");
    house.RequireRead(object, chunk);
  }

  TEST_METHOD(ATaskIsNotReadyWithoutEachThingItNeeds)
  {
    Household house(31);
    const Bytes chunk = Content(50 * KIB, 1);
    const Hash256 object = house.Written({chunk});

    house.Pin({object, Name(0x77)});
    house.RequireState(OfflineState::Unknown, L"one of its objects is not known here");

    house.world.Cut(0, house.phone);
    house.Pin({object});
    house.world.RunFor(MINUTE);
    house.RequireState(OfflineState::Arriving, L"nobody can be asked for its chunk");

    house.world.Cut(0, house.phone, false);
    house.world.RunFor(2 * MINUTE);
    house.RequireState(OfflineState::KeyMissing, L"this device was not handed its key");
    const auto epoch = house.world.EpochFor(house.phone, object);
    const std::vector<Encoding::MissingKey> missing = house.StateOf().missingKeys;
    Assert::IsTrue(missing.size() == 1 && missing.front().object == object && missing.front().epoch == epoch);

    house.HandKey(object);
    house.world.RunFor(5 * SECOND);
    house.RequireState(OfflineState::Ready, L"nothing is missing");

    house.Pin({object}, 49 * KIB);
    house.RequireState(OfflineState::OverBudget, L"it is larger than what may be pinned");

    const auto unpinned = house.world.Ask(house.phone, Encoding::RuntimeToStore{Encoding::ReadOfflineState{.task = Name(0x72)}});
    Assert::IsTrue(SyncWorld::ResultsOf<Encoding::OfflineStateRead>(unpinned) == nullptr, L"nothing is said of a task nobody pinned");
  }

  TEST_METHOD(AGrantThatOpensNothingIsNoKey)
  {
    Household house(35);
    const Hash256 object = house.Written({Content(KIB, 1)});
    const Bytes real = house.Grant(object);
    const Bytes junk = house.Grant(object, true);
    house.Pin({object});
    house.world.RunFor(20 * SECOND);
    house.RequireState(OfflineState::KeyMissing, L"there is no grant");

    // Alone, it makes nothing ready.
    const auto comeBack = [&]
    {
      house.world.SwitchOn(house.phone);
      house.world.StateSelf(house.phone);
      house.Pin({object});
      house.world.RunFor(5 * SECOND);
    };
    house.world.SwitchOff(house.phone);
    house.world.PutItem(house.phone, Encoding::ItemKind::KeyGrant, junk);
    comeBack();
    house.RequireState(OfflineState::KeyMissing, L"a grant that nobody opened counted");
    house.HandKey(object);
    house.world.RunFor(5 * SECOND);
    house.RequireState(OfflineState::Ready, L"the real one came");

    // After the real one, it takes nothing away and gives nothing.
    const auto epoch = house.world.EpochFor(house.phone, object).value_or(Hash256{});
    const Hash256 group = Encoding::NameOf(SomeKeys(static_cast<std::uint8_t>(0x60 + house.phone))).value_or(Hash256{});
    auto later = Encoding::ReadKeyGrant(junk);
    Assert::IsTrue(later.has_value());
    if (later)
    {
      later->reader.bytes.assign(16, 0xEF);
      house.world.SwitchOff(house.phone);
      house.world.PutItem(house.phone, Encoding::ItemKind::KeyGrant, Written(Encoding::WriteKeyGrant(*later)));
    }
    comeBack();
    house.RequireState(OfflineState::KeyMissing, L"what is in the store counted by being there");
    house.HandKey(object);
    house.world.RunFor(5 * SECOND);
    house.RequireState(OfflineState::Ready, L"the one that opens is there");
    // And the broker is given the one that it opened, though another came after it.
    const auto answer =
      house.world.Ask(house.phone, Encoding::BrokerToStore{Encoding::ReadEpoch{.epoch = epoch, .keyGroup = group, .signedBy = Name(0x7F)}});
    const auto* read = SyncWorld::ResultsOf<Encoding::EpochRead>(answer);
    Assert::IsTrue(read != nullptr && read->grant == real, L"another grant stood before it");
  }

  TEST_METHOD(AnActiveObjectNeedsItsApp)
  {
    Household house(32);
    const Bytes code = Content(20 * KIB, 1);
    const Hash256 app = house.Written({code});
    Author& author = house.world.AuthorOf(0);
    const MadeChange creation = author.CreateActive({.app = app, .component = Name(0x78), .exportedInterface = Name(0x79)});
    Assert::IsTrue(house.world.Commit(0, creation));
    house.WriteTo(creation.name, {Content(KIB, 2)}, 1);
    house.HandKey(creation.name);
    house.Pin({creation.name});
    house.world.RunFor(20 * SECOND);
    house.RequireState(OfflineState::KeyMissing, L"the key of the app is missing");
    Assert::IsTrue(house.Holds(code), L"the app came, though the task did not name it");
    house.HandKey(app);
    house.world.RunFor(5 * SECOND);
    house.RequireState(OfflineState::Ready, L"the object and its app are here");
  }

  TEST_METHOD(ReadyIsWithdrawnWhenANewVersionComes)
  {
    Household house(33);
    const Hash256 object = house.Written({Content(KIB, 1)});
    house.HandKey(object);
    house.Pin({object});
    house.world.RunFor(20 * SECOND);
    house.RequireState(OfflineState::Ready, L"everything came");

    // The other device gives the new version and then none of its chunks.
    house.world.NodeAt(house.phone).rewriteAnswer = [](const Bytes&, Bytes _answer)
    {
      auto answer = Sync::ReadSyncAnswer(_answer);
      auto* fetched = answer ? std::get_if<Sync::ItemsFetched>(&*answer) : nullptr;
      if (fetched == nullptr)
      {
        return _answer;
      }
      std::erase_if(fetched->pieces, [](const Sync::FetchedPiece& _piece) { return _piece.kind == Sync::NeededKind::Chunk; });
      return Sync::WriteSyncAnswer(*answer).value_or(_answer);
    };
    const std::size_t toldCount = house.NoticeCount();
    house.WriteTo(object, {Content(KIB, 2)}, 2);
    house.RequireState(OfflineState::Arriving, L"the new version is not whole here");
    house.world.RunFor(5 * SECOND);
    Assert::AreEqual(toldCount + 1, house.NoticeCount(), L"the runtime was told");
    house.world.NodeAt(house.phone).rewriteAnswer = nullptr;
    house.world.RunFor(3 * MINUTE);
    house.RequireState(OfflineState::Ready, L"the rest came");
  }

  TEST_METHOD(TheTaskThatMattersMostIsPinnedAndTheOtherIsNotHalfPinned)
  {
    Household house(34);
    const Bytes wanted = Content(60 * KIB, 1);
    const Bytes half = Content(30 * KIB, 2);
    const Bytes rest = Content(30 * KIB, 3);
    const Hash256 first = house.Written({wanted});
    const Hash256 second = house.Written({half, rest});
    house.HandKey(first);
    house.HandKey(second);
    const Hash256 lesser = Name(0x72);
    house.State({.tasks = {{.task = TASK, .objects = {first}}, {.task = lesser, .objects = {second}}},
                 .pinnedBytesMax = 100 * KIB,
                 .recentBytesMax = 0});
    house.world.RunFor(3 * MINUTE);
    house.RequireState(OfflineState::Ready, L"the first fits");
    house.RequireState(OfflineState::OverBudget, L"the second does not fit beside it", lesser);
    Assert::IsTrue(house.Holds(wanted));
    Assert::IsFalse(house.Holds(half) || house.Holds(rest), L"what came of a task that does not fit gives way");
    const std::uint64_t carried = house.world.NodeAt(house.phone).carriedCount;
    house.world.RunFor(10 * MINUTE);
    Assert::IsFalse(house.Holds(half) || house.Holds(rest), L"it is not fetched again and again");
    Assert::IsTrue(house.world.NodeAt(house.phone).carriedCount - carried < 200);
  }

  TEST_METHOD(ManySmallObjectsAreReadyTogether)
  {
    Household house(35);
    std::vector<Hash256> objects;
    for (std::uint32_t number = 0; number != 40; ++number)
    {
      const Hash256 object = house.world.MustCreate(0);
      Assert::IsTrue(house.world.Write(0, object, {Content(200, number), Content(300, 1000 + number)}));
      objects.push_back(object);
    }
    Assert::IsTrue(house.world.RunUntilHolds(house.phone, objects.back(), 1, 5 * MINUTE));
    for (const Hash256& object : objects)
    {
      house.HandKey(object);
    }
    house.Pin(objects);
    house.world.RunFor(20 * SECOND);
    house.RequireState(OfflineState::Ready, L"they all came");
  }
};

} // namespace Neuron::ObjectStoreCoreTests
