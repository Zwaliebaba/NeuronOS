// Tests/ObjectStoreCoreTests/CommitJudgeTests.cpp
#include "pch.h"
#include "ObjectStoreCore/CommitJudge.h"
#include "ObjectStoreCore/ChainShape.h"
#include "ObjectStoreCore/IndexRecords.h"
#include "ObjectStoreCore/ItemReading.h"
#include "ObjectStoreCore/SyncAnswers.h"
#include "Tests/ObjectStoreCoreTests/StoreFixtures.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <initializer_list>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <variant>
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
    auto judged = ObjectStoreCore::JudgeCommit(index, _commit, _origin, _manifests, inheritedHeads, periodDays, self);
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
    chunks.try_emplace(name, chunk);
    return name;
  }

  /// Notes on versions, as the store makes them itself.
  [[nodiscard]] std::expected<std::size_t, Refusal> Note(std::vector<Encoding::VersionNote> _notes, std::vector<Hash256> _chunks = {},
                                                         std::optional<Hash256> _identityTurn = {})
  {
    return Put(StoreCommit{
      .entries = {Encoding::VersionNotesEntry{.notes = std::move(_notes), .chunks = std::move(_chunks), .identityTurn = _identityTurn}}});
  }

  void CountDaysTo(std::uint64_t _day)
  {
    Assert::IsTrue(Put(StoreCommit{.entries = {Encoding::DayCountEntry{
                                     .dayCount = _day, .partNanoseconds = 0, .wallAtDayNanoseconds = 0, .wallHighestNanoseconds = 0}}})
                     .has_value());
  }

  StoreIndex index;
  std::map<Hash256, Bytes> chunks;                // every chunk that was kept, by its name
  std::uint64_t takenCount = 0;                   // of items, each as one record of a store there is none of
  ObjectStoreCore::InheritedHeads inheritedHeads; // what the broker states with the commits that follow
  std::uint64_t periodDays = 0;                   // how long a version has to have grown old before it is given up
  std::optional<Hash256> self;                    // the device this store is of, where it knows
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

using Encoding::VersionNoteKind;
using ObjectStoreCore::VersionContent;

[[nodiscard]] Encoding::VersionNote NoteOf(const Hash256& _version, VersionNoteKind _kind, std::uint64_t _day = 0,
                                           std::optional<Hash256> _device = {})
{
  return {.version = _version, .kind = _kind, .day = _day, .device = _device};
}

/// An app's value with two versions: the first names chunks a and b, and the second, which is the head, b and c.
struct ValueOfTwo
{
  explicit ValueOfTwo(Bench& _bench)
    : a(_bench.KeepChunk("a")),
      b(_bench.KeepChunk("b")),
      c(_bench.KeepChunk("c")),
      creation(device.CreateValue()),
      first(device.WriteValue(creation.name, {creation.name}, {a, b})),
      second(device.WriteValue(creation.name, {first.name}, {b, c}))
  {
    RequireTaken(_bench.Put({creation}));
    RequireTaken(_bench.Put({first}));
    RequireTaken(_bench.Put({second}));
    RequireTaken(_bench.Put(HomeDevicesAdded(2)));
    _bench.self = HomeDevice(1); // the store of another device than the one that decides the value, until a test says otherwise
  }

  /// The device that decides the value says that its first version did not stand long there.
  void LetGo(Bench& _bench) const
  {
    RequireTaken(_bench.Note({NoteOf(first.name, VersionNoteKind::NotLongByWord, 0, device.Device())}));
  }

  DeviceChain device{HomeDevice(0)};
  Hash256 a;
  Hash256 b;
  Hash256 c;
  MadeChange creation;
  MadeChange first;
  MadeChange second;
};

} // namespace

TEST_CLASS(VersionNotesTests)
{
public:
  TEST_METHOD(ANoteIsOfAVersionOfAnObjectWhoseOldVersionsGo)
  {
    Bench bench;
    bench.CountDaysTo(5);
    ValueOfTwo value(bench);
    DeviceChain& device = value.device;
    const MadeChange creation = device.Create(Encoding::DecidedByOneDevice{device.Device()});
    RequireTaken(bench.Put({creation}));
    const MadeChange write = device.Write(creation.name, {creation.name}, {bench.KeepChunk("one")});
    RequireTaken(bench.Put({write}));

    RequireRefused(StoreFault::NoOldVersions, bench.Note({NoteOf(write.name, VersionNoteKind::CountBegan, 5)}));
    RequireRefused(StoreFault::NoOldVersions, bench.Note({NoteOf(write.name, VersionNoteKind::WithoutContent)}));
    RequireRefused(StoreFault::NoOldVersions, bench.Note({NoteOf(Name(0x99), VersionNoteKind::StoodLong)}));
    // A creation is no version: it has no content.
    RequireRefused(StoreFault::NoOldVersions, bench.Note({NoteOf(value.creation.name, VersionNoteKind::StoodLong)}));
    Assert::IsTrue(bench.index.VersionNotes().empty());

    // A change that is yet to come may be noted as one that comes without content, and nothing else may be said of it.
    RequireTaken(bench.Note({NoteOf(Name(0x99), VersionNoteKind::WithoutContent)}));
    Assert::IsTrue(bench.index.FindVersionNotes(Name(0x99))->content == VersionContent::WithoutContent);
  }

  TEST_METHOD(ADayIsTheDayOfTheStoresOwnCount)
  {
    Bench bench;
    const ValueOfTwo value(bench);
    const Hash256& version = value.first.name;
    RequireRefused(StoreFault::NoteOutOfPlace, bench.Note({NoteOf(version, VersionNoteKind::CountBegan, 0)}));
    bench.CountDaysTo(5);
    RequireRefused(StoreFault::NoteOutOfPlace, bench.Note({NoteOf(version, VersionNoteKind::CountBegan, 4)}));
    RequireRefused(StoreFault::NoteOutOfPlace, bench.Note({NoteOf(version, VersionNoteKind::BecameHead, 6)}));
    Assert::IsNull(bench.index.FindVersionNotes(version));

    RequireTaken(bench.Note({NoteOf(version, VersionNoteKind::BecameHead, 5), NoteOf(version, VersionNoteKind::CountBegan, 5)}));
    bench.CountDaysTo(9);
    // The day a version first became the head stands. A count that begins again begins on the later day.
    RequireTaken(bench.Note({NoteOf(version, VersionNoteKind::BecameHead, 9), NoteOf(version, VersionNoteKind::CountBegan, 9)}));
    const auto* noted = bench.index.FindVersionNotes(version);
    Assert::IsNotNull(noted);
    Assert::IsTrue(noted->headSinceDay == std::uint64_t{5} && noted->countBeganDay == std::uint64_t{9});

    RequireTaken(bench.Note({NoteOf(version, VersionNoteKind::CountStopped)}));
    Assert::IsFalse(bench.index.FindVersionNotes(version)->countBeganDay.has_value());
    // A version of which nothing is left to say is not held.
    RequireTaken(bench.Note({NoteOf(value.second.name, VersionNoteKind::CountBegan, 9)}));
    const std::uint64_t heldWith = bench.index.HeldBytes();
    RequireTaken(bench.Note({NoteOf(value.second.name, VersionNoteKind::CountStopped)}));
    Assert::IsNull(bench.index.FindVersionNotes(value.second.name));
    Assert::AreEqual(heldWith - ObjectStoreCore::VERSION_NOTES_BYTES, bench.index.HeldBytes());
  }

  TEST_METHOD(AVersionIsGivenUpOnlyWhenItMayGoAndTakesOnlyItsOwnChunks)
  {
    Bench bench;
    bench.CountDaysTo(5);
    const ValueOfTwo value(bench);
    value.LetGo(bench);
    const Hash256& old = value.first.name;
    const auto giveUp = [&bench](const Hash256& _version, std::vector<Hash256> _chunks)
    { return bench.Note({NoteOf(_version, VersionNoteKind::GivenUp)}, std::move(_chunks)); };

    // Never the head, and nothing that was not counted.
    RequireTaken(bench.Note({NoteOf(value.second.name, VersionNoteKind::CountBegan, 5)}));
    RequireRefused(StoreFault::NoteOutOfPlace, giveUp(value.second.name, {}));
    RequireRefused(StoreFault::NoteOutOfPlace, giveUp(old, {value.a}));
    RequireTaken(bench.Note({NoteOf(old, VersionNoteKind::CountBegan, 5)}));

    // The head names b, a chunk that is not this version's is not its to take, and one that was stored again is wanted.
    RequireRefused(StoreFault::ChunkNamed, giveUp(old, {value.a, value.b}));
    RequireRefused(StoreFault::ChunkNamed, giveUp(old, {bench.KeepChunk("d")}));
    RequireRefused(StoreFault::ChunkNamed, giveUp(old, {Name(0x99)}));
    Bench storedAgain = bench;
    storedAgain.index.MarkWanted(value.a, ObjectStoreCore::WANTED_FOR_LIFE);
    RequireRefused(StoreFault::ChunkNamed, storedAgain.Note({NoteOf(old, VersionNoteKind::GivenUp)}, {value.a}));
    Assert::IsTrue(bench.index.FindVersionNotes(old)->content == VersionContent::Here);

    // What stood long stays, by this store's count or on a device's word, until that device's word is put out.
    RequireTaken(bench.Note({NoteOf(old, VersionNoteKind::StoodLongByWord, 0, Name(0x12))}));
    RequireRefused(StoreFault::NoteOutOfPlace, giveUp(old, {value.a}));
    RequireTaken(bench.Note({NoteOf(old, VersionNoteKind::WordPutOut, 0, Name(0x12))}));

    const std::uint64_t chunkBytes = bench.index.ChunkBytes();
    RequireTaken(giveUp(old, {value.a}));
    Assert::IsTrue(bench.index.FindVersionNotes(old)->content == VersionContent::GivenUp);
    // A read of its chunk can say that the content was not kept, and of any other that it is not here.
    Assert::IsTrue(bench.index.IsGivenUpChunk(value.a));
    Assert::IsFalse(bench.index.IsGivenUpChunk(value.b));
    Assert::IsFalse(bench.index.IsGivenUpChunk(Name(0x7e)));
    // That its content is here again is said only once it is: of a version that lacks nothing it is out of place.
    Assert::IsTrue(bench.index.LacksContent(old));
    RequireRefused(StoreFault::NoteOutOfPlace, bench.Note({NoteOf(old, VersionNoteKind::ContentIsHere)}));
    RequireRefused(StoreFault::NoteOutOfPlace, bench.Note({NoteOf(value.second.name, VersionNoteKind::ContentIsHere)}));
    Bench again = bench;
    Assert::IsTrue(again.KeepChunk("a") == value.a);
    Assert::IsFalse(again.index.LacksContent(old), L"the chunks came, and the version still counts as without content");
    RequireTaken(again.Note({NoteOf(old, VersionNoteKind::ContentIsHere)}));
    Assert::IsTrue(again.index.FindVersionNotes(old) == nullptr || again.index.FindVersionNotes(old)->content == VersionContent::Here);
    Assert::IsNull(bench.index.FindItem(Encoding::ItemKind::Chunk, value.a));
    Assert::IsNotNull(bench.index.FindItem(Encoding::ItemKind::Chunk, value.b));
    Assert::IsNotNull(bench.index.FindItem(Encoding::ItemKind::Chunk, value.c));
    Assert::IsTrue(bench.index.ChunkBytes() < chunkBytes);
    // The change, its manifest and its place in the object stay.
    const auto* kept = bench.index.FindChange(old);
    Assert::IsTrue(kept != nullptr && kept->manifest && bench.index.FindManifest(kept->manifest.value_or(Hash256{})) != nullptr);
    Assert::IsTrue(bench.index.FindObject(value.creation.name)->writes == std::vector{old, value.second.name});
  }

  TEST_METHOD(AVersionIsNotGivenUpBeforeItsCountHasRunForThePeriod)
  {
    Bench bench;
    bench.periodDays = 10;
    bench.CountDaysTo(5);
    const ValueOfTwo value(bench);
    value.LetGo(bench);
    const Hash256& old = value.first.name;
    RequireTaken(bench.Note({NoteOf(old, VersionNoteKind::CountBegan, 5)}));
    RequireRefused(StoreFault::NoteOutOfPlace, bench.Note({NoteOf(old, VersionNoteKind::GivenUp)}, {value.a}));
    bench.CountDaysTo(14);
    RequireRefused(StoreFault::NoteOutOfPlace, bench.Note({NoteOf(old, VersionNoteKind::GivenUp)}, {value.a}));
    Assert::IsTrue(bench.index.FindVersionNotes(old)->content == VersionContent::Here);
    bench.CountDaysTo(15);
    RequireTaken(bench.Note({NoteOf(old, VersionNoteKind::GivenUp)}, {value.a}));
    Assert::IsTrue(bench.index.FindVersionNotes(old)->content == VersionContent::GivenUp);
  }

  TEST_METHOD(OnADeviceThatDoesNotDecideAVersionIsGivenUpOnlyOnTheDecidersWord)
  {
    Bench bench; // the store of another home device
    bench.CountDaysTo(5);
    const ValueOfTwo value(bench);
    const Hash256& old = value.first.name;
    const Hash256 decider = value.device.Device();
    RequireTaken(bench.Note({NoteOf(old, VersionNoteKind::CountBegan, 5)}));
    RequireRefused(StoreFault::NoteOutOfPlace, bench.Note({NoteOf(old, VersionNoteKind::GivenUp)}, {value.a}));
    // Not on the word of a device that does not decide the object, and not for the head.
    RequireRefused(StoreFault::NoteOutOfPlace, bench.Note({NoteOf(old, VersionNoteKind::NotLongByWord, 0, Name(0x56))}));
    RequireRefused(StoreFault::NoteOutOfPlace, bench.Note({NoteOf(value.second.name, VersionNoteKind::NotLongByWord, 0, decider)}));
    RequireTaken(bench.Note({NoteOf(old, VersionNoteKind::NotLongByWord, 0, decider)}));
    Assert::IsTrue(bench.index.FindVersionNotes(old)->notLongBy == decider);
    // Another turn of the identity takes the word away with the count.
    Bench turned = bench;
    RequireTaken(turned.Note({}, {}, Name(0x92)));
    Assert::IsFalse(turned.index.FindVersionNotes(old) != nullptr && turned.index.FindVersionNotes(old)->notLongBy.has_value());
    RequireTaken(turned.Note({NoteOf(old, VersionNoteKind::CountBegan, 5)}));
    RequireRefused(StoreFault::NoteOutOfPlace, turned.Note({NoteOf(old, VersionNoteKind::GivenUp)}, {value.a}));
    RequireTaken(bench.Note({NoteOf(old, VersionNoteKind::GivenUp)}, {value.a}));
  }

  TEST_METHOD(TheDecidingDeviceLetsAVersionGoOnlyWhereItsOwnDaysSayThatItDidNotStandLong)
  {
    Bench bench;
    bench.periodDays = 10;
    bench.CountDaysTo(5);
    const ValueOfTwo value(bench);
    const Hash256& old = value.first.name;
    const Hash256 decider = value.device.Device();
    bench.self = decider;
    const auto itsWord = [&old, &decider](Bench& _bench) { return _bench.Note({NoteOf(old, VersionNoteKind::NotLongByWord, 0, decider)}); };
    RequireTaken(bench.Note({NoteOf(old, VersionNoteKind::BecameHead, 5), NoteOf(old, VersionNoteKind::CountBegan, 5)}));

    // Its count has run, and the days it became the value and stopped being it are those of a look: as in a store that
    // came back from a backup, or that began before days were noted.
    Bench found = bench;
    found.CountDaysTo(6);
    RequireTaken(found.Note({NoteOf(value.second.name, VersionNoteKind::BecameHead, 6)}));
    found.CountDaysTo(50);
    RequireRefused(StoreFault::NoteOutOfPlace, itsWord(found));
    RequireRefused(StoreFault::NoteOutOfPlace, found.Note({NoteOf(old, VersionNoteKind::GivenUp)}, {value.a}));

    // Written here on the fifth day, and the next one nine or ten days later.
    RequireTaken(bench.Note({NoteOf(old, VersionNoteKind::WrittenHere, 5)}));
    for (const std::uint64_t replacedDay : {14, 15})
    {
      Bench wrote = bench;
      wrote.CountDaysTo(replacedDay);
      RequireRefused(StoreFault::NoteOutOfPlace, itsWord(wrote));
      RequireTaken(wrote.Note({NoteOf(value.second.name, VersionNoteKind::WrittenHere, replacedDay)}));
      wrote.CountDaysTo(50);
      RequireRefused(StoreFault::NoteOutOfPlace, wrote.Note({NoteOf(old, VersionNoteKind::GivenUp)}, {value.a}));
      if (replacedDay == 15)
      {
        RequireRefused(StoreFault::NoteOutOfPlace, itsWord(wrote));
        continue;
      }
      RequireTaken(itsWord(wrote));
      RequireTaken(wrote.Note({NoteOf(old, VersionNoteKind::GivenUp)}, {value.a}));
    }
  }

  TEST_METHOD(OnlyTheStoreOfAHomeDeviceGivesAVersionUp)
  {
    Bench bench;
    bench.CountDaysTo(5);
    const ValueOfTwo value(bench);
    value.LetGo(bench);
    RequireTaken(bench.Note({NoteOf(value.first.name, VersionNoteKind::CountBegan, 5)}));
    const Bytes node = StorageNodeAdded();
    RequireTaken(bench.Put(KeyEventAlone(node)));
    // A storage node's, one whose key event is not here, and one that does not know whose it is.
    for (const std::optional<Hash256>& self : {std::optional(KeyEventName(node)), std::optional(Name(0x55)), std::optional<Hash256>{}})
    {
      Bench other = bench;
      other.self = self;
      RequireRefused(StoreFault::NoteOutOfPlace, other.Note({NoteOf(value.first.name, VersionNoteKind::GivenUp)}, {value.a}));
    }
    RequireTaken(bench.Note({NoteOf(value.first.name, VersionNoteKind::GivenUp)}, {value.a}));
  }

  TEST_METHOD(OnlyAWriteOfThisDeviceIsNotedAsWrittenHereAndOnlyWithTodaysDay)
  {
    Bench bench;
    bench.CountDaysTo(5);
    const ValueOfTwo value(bench);
    bench.self = value.device.Device();
    const Hash256& version = value.second.name;
    RequireRefused(StoreFault::NoteOutOfPlace, bench.Note({NoteOf(version, VersionNoteKind::WrittenHere, 4)}));
    for (const std::optional<Hash256>& self : {std::optional(Name(0x55)), std::optional<Hash256>{}})
    {
      Bench other = bench;
      other.self = self;
      RequireRefused(StoreFault::NoteOutOfPlace, other.Note({NoteOf(version, VersionNoteKind::WrittenHere, 5)}));
    }
    RequireTaken(bench.Note({NoteOf(version, VersionNoteKind::WrittenHere, 5)}));
    // It is the day it became the value as well, and the first day stands.
    Assert::IsTrue(bench.index.FindVersionNotes(version)->writtenDay == std::uint64_t{5});
    Assert::IsTrue(bench.index.FindVersionNotes(version)->headSinceDay == std::uint64_t{5});
    bench.CountDaysTo(6);
    RequireTaken(bench.Note({NoteOf(version, VersionNoteKind::WrittenHere, 6)}));
    Assert::IsTrue(bench.index.FindVersionNotes(version)->writtenDay == std::uint64_t{5});
  }

  TEST_METHOD(AVersionThatStoodLongByThisStoresCountIsNotGivenUp)
  {
    Bench bench;
    bench.CountDaysTo(5);
    const ValueOfTwo value(bench);
    value.LetGo(bench);
    RequireTaken(
      bench.Note({NoteOf(value.first.name, VersionNoteKind::CountBegan, 5), NoteOf(value.first.name, VersionNoteKind::StoodLong)}));
    RequireRefused(StoreFault::NoteOutOfPlace, bench.Note({NoteOf(value.first.name, VersionNoteKind::GivenUp)}, {value.a}));
  }

  TEST_METHOD(AChunkThatAnyManifestOfAVersionThatStaysNamesIsNotTaken)
  {
    Bench bench;
    bench.CountDaysTo(5);
    const ValueOfTwo value(bench);
    value.LetGo(bench);
    RequireTaken(bench.Note({NoteOf(value.first.name, VersionNoteKind::CountBegan, 5)}));

    // A manifest that is here before its change: the version it is of is on its way.
    DeviceChain other(0x13);
    const MadeChange creation = other.Create(Encoding::DecidedByOneDevice{other.Device()});
    const MadeChange write = other.Write(creation.name, {creation.name}, {value.a});
    bench.index.TakeItem(Encoding::ItemKind::Manifest, Encoding::NameOfItem(Encoding::ItemKind::Manifest, write.entry.manifest),
                         write.entry.manifest, ++bench.takenCount);
    RequireRefused(StoreFault::ChunkNamed, bench.Note({NoteOf(value.first.name, VersionNoteKind::GivenUp)}, {value.a}));
    // And so with its change, in an object that is another one and drops nothing itself.
    RequireTaken(bench.Put({creation}, CommitOrigin::Settled));
    RequireTaken(bench.Put({write}, CommitOrigin::Settled));
    RequireRefused(StoreFault::ChunkNamed, bench.Note({NoteOf(value.first.name, VersionNoteKind::GivenUp)}, {value.a}));
    Assert::IsNotNull(bench.index.FindItem(Encoding::ItemKind::Chunk, value.a));
  }

  TEST_METHOD(NothingIsGivenUpOnACacheDeviceOrBelowAHeadThatIsNotWhole)
  {
    Bench bench;
    bench.CountDaysTo(5);
    const ValueOfTwo value(bench);
    value.LetGo(bench);
    RequireTaken(bench.Note({NoteOf(value.first.name, VersionNoteKind::CountBegan, 5)}));
    Bench home = bench;
    RequireTaken(home.Note({NoteOf(value.first.name, VersionNoteKind::GivenUp)}, {value.a}));

    // A cache device lets content go by another rule (ADR-117), and may hold its head without the chunks.
    RequireTaken(bench.Put(StoreCommit{.entries = {Encoding::CacheStoreEntry{}}}));
    RequireRefused(StoreFault::NoteOutOfPlace, bench.Note({NoteOf(value.first.name, VersionNoteKind::GivenUp)}, {value.a}));
    RequireTaken(bench.Put(StoreCommit{.entries = {Encoding::DropChunksEntry{.names = {value.c}}}}));
    RequireRefused(StoreFault::NoteOutOfPlace, bench.Note({NoteOf(value.first.name, VersionNoteKind::GivenUp)}, {value.a}));
    Assert::IsNotNull(bench.index.FindItem(Encoding::ItemKind::Chunk, value.a));
  }

  TEST_METHOD(AnotherTurnOfTheIdentityStartsEveryCountAgain)
  {
    Bench bench;
    bench.CountDaysTo(5);
    const ValueOfTwo value(bench);
    value.LetGo(bench);
    const Hash256& old = value.first.name;
    RequireTaken(bench.Note({NoteOf(old, VersionNoteKind::BecameHead, 5), NoteOf(old, VersionNoteKind::CountBegan, 5)}, {}, Name(0x91)));
    // The count that comes with the turn stands, and the same turn named again changes nothing.
    Assert::IsTrue(bench.index.FindVersionNotes(old)->countBeganDay == std::uint64_t{5});
    RequireTaken(bench.Note({}, {}, Name(0x91)));
    Assert::IsTrue(bench.index.FindVersionNotes(old)->countBeganDay == std::uint64_t{5});

    RequireTaken(bench.Note({}, {}, Name(0x92)));
    Assert::IsTrue(bench.index.IdentityTurn() == Name(0x92));
    Assert::IsFalse(bench.index.FindVersionNotes(old)->countBeganDay.has_value());
    Assert::IsTrue(bench.index.FindVersionNotes(old)->headSinceDay == std::uint64_t{5});
    RequireRefused(StoreFault::NoteOutOfPlace, bench.Note({NoteOf(old, VersionNoteKind::GivenUp)}, {value.a}));
  }

  TEST_METHOD(AVersionNotedAsWithoutContentIsTakenWithoutItsChunks)
  {
    Bench bench;
    DeviceChain other(0x13);
    const MadeChange creation = other.CreateValue();
    const MadeChange old = other.WriteValue(creation.name, {creation.name}, {Name(0x98)});
    const MadeChange head = other.WriteValue(creation.name, {old.name}, {bench.KeepChunk("head")});
    RequireTaken(bench.Put({creation}, CommitOrigin::Settled));
    RequireRefused(StoreFault::ChunkMissing, bench.Put({old}, CommitOrigin::Settled));

    const auto withNote = [&bench](const MadeChange& _change, CommitOrigin _origin)
    {
      StoreCommit commit{.entries = {Encoding::VersionNotesEntry{
                                       .notes = {NoteOf(_change.name, VersionNoteKind::WithoutContent)}, .chunks = {}, .identityTurn = {}},
                                     Encoding::ChangeEntry{_change.entry.change}}};
      const FixtureEpoch epoch = EpochOf(Encoding::ReadManifest(_change.entry.manifest)->object);
      bench.index.TakeItem(Encoding::ItemKind::EpochRecord, epoch.name, epoch.record, ++bench.takenCount);
      return bench.Put(commit, {{Encoding::NameOfItem(Encoding::ItemKind::Manifest, _change.entry.manifest), _change.entry.manifest}},
                       _origin);
    };
    RequireTaken(withNote(old, CommitOrigin::Settled));
    RequireTaken(bench.Put({head}, CommitOrigin::Settled));
    Assert::IsTrue(bench.index.FindVersionNotes(old.name)->content == VersionContent::WithoutContent);
    Assert::IsTrue(bench.index.FindObject(creation.name)->heads == std::set{head.name});

    // The note is no way to take a version of any other object without its chunks, nor to write one's own so.
    DeviceChain plain(0x14);
    const MadeChange log = plain.Create(Encoding::SingleWriter{plain.Device()});
    RequireTaken(bench.Put({log}, CommitOrigin::Settled));
    RequireRefused(StoreFault::ChunkMissing, withNote(plain.Write(log.name, {log.name}, {Name(0x97)}), CommitOrigin::Settled));
    DeviceChain own(0x11);
    const MadeChange mine = own.CreateValue();
    RequireTaken(bench.Put({mine}));
    RequireRefused(StoreFault::ChunkMissing, withNote(own.WriteValue(mine.name, {mine.name}, {Name(0x96)}), CommitOrigin::Own));
  }

  TEST_METHOD(ARecordOfTheNotesGivesTheSameIndexWithTheNotesBeforeTheChanges)
  {
    Bench bench;
    bench.CountDaysTo(5);
    const ValueOfTwo value(bench);
    const Hash256& old = value.first.name;
    RequireTaken(bench.Note({NoteOf(old, VersionNoteKind::BecameHead, 5), NoteOf(old, VersionNoteKind::CountBegan, 5)}, {}, Name(0x91)));
    value.LetGo(bench); // the turn would have taken it away
    RequireTaken(bench.Note({NoteOf(old, VersionNoteKind::GivenUp)}, {value.a}));
    RequireTaken(
      bench.Note({NoteOf(value.second.name, VersionNoteKind::BecameHead, 5), NoteOf(value.second.name, VersionNoteKind::StoodLong),
                  NoteOf(value.second.name, VersionNoteKind::StoodLongByWord, 0, Name(0x12)),
                  NoteOf(value.second.name, VersionNoteKind::StoodLongByWord, 0, Name(0x13))}));

    // As a store is written anew: the items that are here, then what the index holds beside them.
    const auto withItems = [&bench, &value]()
    {
      StoreIndex index;
      std::uint64_t taken = 0;
      for (const auto& [name, chunk] : bench.chunks)
      {
        if (bench.index.FindItem(Encoding::ItemKind::Chunk, name) != nullptr)
        {
          index.TakeItem(Encoding::ItemKind::Chunk, name, chunk, ++taken);
        }
      }
      const FixtureEpoch epoch = EpochOf(value.creation.name);
      index.TakeItem(Encoding::ItemKind::EpochRecord, epoch.name, epoch.record, ++taken);
      for (const MadeChange* write : {&value.first, &value.second})
      {
        index.TakeItem(Encoding::ItemKind::Manifest, Encoding::NameOfItem(Encoding::ItemKind::Manifest, write->entry.manifest),
                       write->entry.manifest, ++taken);
      }
      return index;
    };
    // The fault that stops the records, or none. `_isWithNotes` false leaves the notes out.
    const auto take = [&bench](StoreIndex& _index, bool _isWithNotes) -> std::optional<StoreFault>
    {
      ObjectStoreCore::IndexRecords writer(bench.index);
      for (auto record = writer.Next(); record && *record; record = writer.Next())
      {
        const auto read = Encoding::ReadStoreRecord(**record);
        const auto* commit = read ? std::get_if<StoreCommit>(&*read) : nullptr;
        if (!_isWithNotes && commit != nullptr && std::holds_alternative<Encoding::VersionNotesEntry>(commit->entries.front()))
        {
          continue;
        }
        if (const auto taken = _index.TakeRecord(**record); !taken)
        {
          return taken.error();
        }
      }
      return std::nullopt;
    };
    StoreIndex copy = withItems();
    Assert::IsFalse(take(copy, true).has_value(), L"the index does not take what an index wrote");
    Assert::IsTrue(copy.HoldsTheSameAs(bench.index));
    Assert::IsTrue(copy.FindVersionNotes(old)->content == VersionContent::GivenUp);
    Assert::IsTrue(copy.IdentityTurn() == Name(0x91));

    // Without the notes the same records are no store: a version on a home device lacks a chunk.
    StoreIndex bare = withItems();
    Assert::IsTrue(take(bare, false) == StoreFault::ChunkMissing);
  }

  TEST_METHOD(AStatementSaysWhereNoContentIsVouchedForInSixteenSpansAtMost)
  {
    Bench bench;
    DeviceChain device(0x11);
    const Hash256 chunk = bench.KeepChunk("one");
    const MadeChange creation = device.CreateValue();
    RequireTaken(bench.Put({creation}));
    Assert::IsTrue(ObjectStoreCore::SpansWithoutContent(bench.index).empty());
    // Forty versions, the numbers 2 to 41 of the chain. Of the first three every one is taken without content, and
    // after them every second, which is more spans than a statement has room for.
    std::set<std::uint64_t> without;
    Hash256 head = creation.name;
    for (std::uint64_t number = 2; number != 42; ++number)
    {
      // One without content names a chunk that is not here, and comes with the note that says so.
      const bool isWithout = number <= 4 || number % 2 == 0;
      const MadeChange write = device.WriteValue(creation.name, {head}, {isWithout ? Name(0x98) : chunk});
      head = write.name;
      if (!isWithout)
      {
        RequireTaken(bench.Put({write}, CommitOrigin::Settled));
        continue;
      }
      const FixtureEpoch epoch = EpochOf(creation.name);
      if (bench.index.FindItem(Encoding::ItemKind::EpochRecord, epoch.name) == nullptr)
      {
        bench.index.TakeItem(Encoding::ItemKind::EpochRecord, epoch.name, epoch.record, ++bench.takenCount);
      }
      RequireTaken(bench.Put(
        StoreCommit{.entries = {Encoding::VersionNotesEntry{
                                  .notes = {NoteOf(write.name, VersionNoteKind::WithoutContent)}, .chunks = {}, .identityTurn = {}},
                                Encoding::ChangeEntry{write.entry.change}}},
        {{Encoding::NameOfItem(Encoding::ItemKind::Manifest, write.entry.manifest), write.entry.manifest}}, CommitOrigin::Settled));
      without.insert(number);
    }
    const auto spans = ObjectStoreCore::SpansWithoutContent(bench.index);
    Assert::AreEqual(std::size_t{1}, spans.size());
    const std::vector<Sync::NumberSpan>& chain = spans.at(device.Device());
    Assert::AreEqual(Sync::CONTENT_SPANS_MAX, chain.size());
    Assert::IsTrue(chain.front().first == 2 && chain.back().last == 40);
    for (const std::uint64_t number : without)
    {
      Assert::IsTrue(
        std::ranges::any_of(chain, [number](const Sync::NumberSpan& _span) { return _span.first <= number && number <= _span.last; }),
        L"a version without content lies in no span");
    }
    // It is what the statement carries, and a statement that the reader takes.
    const Sync::CompareChains stated{.keyEvents = {},
                                     .credentials = {},
                                     .chains = ObjectStoreCore::StateChains(bench.index, {}, ObjectStoreCore::SharedObjects::Everything())};
    Assert::IsTrue(stated.chains.size() == 1 && stated.chains.front().withoutContent == chain);
    Assert::IsTrue(Sync::WriteSyncRequest(stated).has_value());
  }

  TEST_METHOD(AFetchOfAChunkThatWasGivenUpIsAnsweredWithTheVersionThatStandsForIt)
  {
    Bench bench;
    bench.CountDaysTo(5);
    const ValueOfTwo value(bench);
    value.LetGo(bench);
    const auto fetch = [&bench](const Hash256& _change, const Hash256& _chunk)
    {
      ObjectStoreCore::RecordPlaces places;
      places.CatchUp(bench.index);
      ObjectStoreCore::ItemReading reading;
      const Sync::FetchItems asked{.wanted = {{.change = _change, .kind = Sync::NeededKind::Chunk, .name = _chunk, .offsetBytes = 0}}};
      return ObjectStoreCore::AnswerSync(bench.index, places, asked, ObjectStoreCore::SharedObjects::Everything(), reading, 90, {});
    };
    const auto givenUpIn = [](const ObjectStoreCore::SyncServed& _served)
    {
      const auto* fetched = std::get_if<Sync::ItemsFetched>(&_served.answer);
      return fetched == nullptr ? std::vector<Sync::GivenUpVersion>{} : fetched->givenUp;
    };
    Assert::IsTrue(givenUpIn(fetch(value.first.name, value.a)).empty());
    RequireTaken(bench.Note({NoteOf(value.first.name, VersionNoteKind::CountBegan, 5)}));
    RequireTaken(bench.Note({NoteOf(value.first.name, VersionNoteKind::GivenUp)}, {value.a}));

    const ObjectStoreCore::SyncServed served = fetch(value.first.name, value.a);
    Assert::IsTrue(givenUpIn(served) == std::vector<Sync::GivenUpVersion>{{.change = value.first.name, .standsFor = value.second.name}});
    Assert::IsTrue(served.objects == std::vector{value.creation.name}, L"the broker is not told which object the answer is of");
    // Not for a chunk that the version does not name, nor for one of a version that is here.
    Assert::IsTrue(givenUpIn(fetch(value.first.name, value.c)).empty());
    Assert::IsTrue(givenUpIn(fetch(value.second.name, Name(0x99))).empty());
  }
};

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
