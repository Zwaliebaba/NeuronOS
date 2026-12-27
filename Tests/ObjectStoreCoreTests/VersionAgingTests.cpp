// Tests/ObjectStoreCoreTests/VersionAgingTests.cpp
//
// What a store notes of how its versions grow old (ADR-130): the day a version became the head, and that one stood for
// the period. The test plays the days by writing the store's count.
#include "pch.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/StoreRecord.h"
#include "ObjectStoreCore/ContentKeeping.h"
#include "ObjectStoreCore/ItemFetching.h"
#include "ObjectStoreCore/ObjectStorage.h"
#include "ObjectStoreCore/SyncAnswers.h"
#include "ObjectStoreCore/VersionAging.h"
#include "Sync/SyncMessage.h"
#include "Tests/ObjectStoreCoreTests/StoreFixtures.h"
#include "Tests/ObjectStoreCoreTests/StoreMachine.h"

#include <cstdint>
#include <algorithm>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ObjectStoreCoreTests
{
namespace
{

using Encoding::VersionsVerdict;
using ObjectStoreCore::CommitOrigin;
using ObjectStoreCore::HeldVersionNotes;
using ObjectStoreCore::HistoryRule;
using ObjectStoreCore::VersionAging;

/// The turn of the identity that the broker names with its answers here.
[[nodiscard]] Hash256 Turn()
{
  return Name(0x70);
}

/// A home device's store that is open, the days it counts and the values another device writes to it.
struct Bench
{
  explicit Bench(const HistoryRule& _rule = {.isDroppingOn = true}, const ObjectStoreCore::RewriteRule& _rewrite = {})
    : machine(1),
      port(PortOf(machine)),
      storage(port, ObjectStoreCore::HELD_BYTES_MAX, _rewrite, {}, _rule),
      fetching(storage),
      keeping(storage, fetching),
      aging(storage, keeping, _rule)
  {
    storage.Open();
    while (!storage.IsOpen())
    {
      storage.Handle(port.Wait(Platform::WAIT_FOREVER));
    }
    GoToDay(0);
  }

  [[nodiscard]] static Platform::Port& PortOf(Machine& _machine)
  {
    SimulatedPlatform::Simulation& simulation = _machine.Simulation();
    simulation.AddProgram("ByHand", {});
    Platform::Port& opened = simulation.PortOf(simulation.Launch(_machine.Number(), "ByHand", {}));
    Assert::IsTrue(opened.OpenInstallation(TextBytes(INSTALLATION)).has_value());
    return opened;
  }

  /// The store's count says this day, and a look is taken.
  void GoToDay(std::uint64_t _day)
  {
    day = _day;
    Assert::IsTrue(
      storage
        .Commit(Encoding::StoreCommit{.entries = {Encoding::DayCountEntry{
                                        .dayCount = _day, .partNanoseconds = 0, .wallAtDayNanoseconds = 0, .wallHighestNanoseconds = 0}}},
                {}, CommitOrigin::Own)
        .has_value());
    Look();
    Look(); // what the first one noted is gone by at the second
  }

  void Look()
  {
    now += 2 * ObjectStoreCore::AGING_LOOK_NANOSECONDS;
    aging.Advance(now);
  }

  [[nodiscard]] MadeChange Create()
  {
    const MadeChange creation = writer.CreateValue();
    const FixtureEpoch epoch = EpochOf(creation.name);
    Assert::IsTrue(storage.KeepItem(Encoding::ItemKind::EpochRecord, epoch.record).has_value());
    items[{Encoding::ItemKind::EpochRecord, epoch.name}] = epoch.record;
    Put(creation);
    return creation;
  }

  /// The next version of the value, after these.
  [[nodiscard]] MadeChange Write(const MadeChange& _creation, std::vector<Hash256> _follows)
  {
    const Bytes chunk = ChunkOf(std::format("content {}", ++contentCount));
    Assert::IsTrue(storage.KeepItem(Encoding::ItemKind::Chunk, chunk).has_value());
    items[{Encoding::ItemKind::Chunk, ChunkName(chunk)}] = chunk;
    const MadeChange write = writer.WriteValue(_creation.name, std::move(_follows), {ChunkName(chunk)});
    Put(write);
    return write;
  }

  /// The next version, of so many chunks that no other version names.
  [[nodiscard]] MadeChange WriteOf(const MadeChange& _creation, std::vector<Hash256> _follows, std::size_t _chunkCount)
  {
    std::vector<Hash256> names;
    for (std::size_t count = 0; count != _chunkCount; ++count)
    {
      const Bytes chunk = ChunkOf(std::format("content {}", ++contentCount));
      Assert::IsTrue(storage.KeepItem(Encoding::ItemKind::Chunk, chunk).has_value());
      names.push_back(ChunkName(chunk));
    }
    const MadeChange write = writer.WriteValue(_creation.name, std::move(_follows), names);
    Put(write);
    return write;
  }

  void Put(const MadeChange& _change)
  {
    std::vector<Bytes> manifests;
    if (!_change.entry.manifest.empty())
    {
      items[{Encoding::ItemKind::Manifest, Encoding::NameOfItem(Encoding::ItemKind::Manifest, _change.entry.manifest)}] =
        _change.entry.manifest;
      manifests.push_back(_change.entry.manifest);
    }
    Assert::IsTrue(storage
                     .Commit(Encoding::StoreCommit{.entries = {Encoding::ChangeEntry{_change.entry.change}}}, std::move(manifests),
                             CommitOrigin::Settled)
                     .has_value());
  }

  /// The broker's answer to the question that is due, which has to be about this version.
  void Answer(const MadeChange& _version, const MadeChange& _head, Encoding::VersionsVerdict _verdict,
              std::optional<Hash256> _identityTurn = Turn())
  {
    const auto question = aging.NextQuestion();
    const Encoding::JudgeVersions asked = question.value_or(Encoding::JudgeVersions{});
    Assert::IsTrue(question.has_value(), L"the broker was not asked");
    Assert::IsTrue(asked.version == _version.name && asked.head == _head.name, L"it was asked about another stretch");
    const Encoding::VersionsJudged judged{.verdict = _verdict, .view = 1, .value = {}, .identityTurn = _identityTurn};
    aging.TakeAnswer(&judged, now);
  }

  /// One turn of writing the store anew, as the store's service has it. False once nothing is under way.
  [[nodiscard]] bool TurnRewrite()
  {
    const bool isMore = storage.AdvanceRewrite(port.MonotonicNanoseconds());
    storage.WriteWaiting();
    Assert::IsFalse(storage.Failure().has_value());
    if (isMore)
    {
      return true;
    }
    if (!storage.IsRewriting() && storage.IsDurable(storage.Receipt()))
    {
      return false;
    }
    storage.Handle(port.Wait(Platform::WAIT_FOREVER));
    return true;
  }

  /// Everything is durable, and what the keeping wants read back is, as the store's service does it.
  void ReadBack()
  {
    storage.WriteWaiting();
    while (!storage.IsDurable(storage.Receipt()))
    {
      storage.Handle(port.Wait(Platform::WAIT_FOREVER));
      storage.WriteWaiting();
    }
    keeping.State({});
    for (const auto& [name, held] : storage.Index().Objects())
    {
      for (const Hash256& head : held.heads)
      {
        keeping.WantReadBack(head); // as the aging asks once something beside it is due
      }
    }
    now += 2 * ObjectStoreCore::KEEPING_LOOK_NANOSECONDS;
    keeping.Advance(now, [] { return ObjectStoreCore::ContentKeeping::ShownNumbers{}; });
    for (auto item = keeping.NextToReadBack(); item; item = keeping.NextToReadBack())
    {
      keeping.NoteReadBack(*item, items.at(*item));
    }
  }

  [[nodiscard]] bool IsWhole(const MadeChange& _version) const
  {
    const ObjectStoreCore::HeldChange* change = storage.Index().FindChange(_version.name);
    const ObjectStoreCore::HeldManifest* manifest =
      change == nullptr || !change->manifest ? nullptr : storage.Index().FindManifest(change->manifest.value_or(Hash256{}));
    return manifest != nullptr && std::ranges::all_of(manifest->chunks, [this](const Hash256& _chunk)
                                                      { return storage.Index().FindItem(Encoding::ItemKind::Chunk, _chunk) != nullptr; });
  }

  [[nodiscard]] Hash256 FirstChunkOf(const MadeChange& _version) const
  {
    const ObjectStoreCore::HeldChange* change = storage.Index().FindChange(_version.name);
    const ObjectStoreCore::HeldManifest* manifest =
      change == nullptr ? nullptr : storage.Index().FindManifest(change->manifest.value_or(Hash256{}));
    Assert::IsTrue(manifest != nullptr && !manifest->chunks.empty());
    return manifest == nullptr ? Hash256{} : *manifest->chunks.begin();
  }

  [[nodiscard]] bool IsGivenUp(const MadeChange& _version) const
  {
    const HeldVersionNotes* noted = Noted(_version);
    return noted != nullptr && noted->content == ObjectStoreCore::VersionContent::GivenUp;
  }

  [[nodiscard]] std::optional<std::uint64_t> CountBegan(const MadeChange& _version) const
  {
    const HeldVersionNotes* noted = Noted(_version);
    return noted == nullptr ? std::nullopt : noted->countBeganDay;
  }

  /// A value with so many versions, each after the one before, the first of them seen as a head, on day 1 at the earliest.
  [[nodiscard]] std::vector<MadeChange> ValueOf(std::size_t _versionCount)
  {
    const MadeChange value = Create();
    std::vector<MadeChange> versions{Write(value, {value.name})};
    if (day == 0)
    {
      GoToDay(1);
    }
    Look();
    Look();
    while (versions.size() != _versionCount)
    {
      versions.push_back(Write(value, {versions.back().name}));
    }
    object = value;
    return versions;
  }

  [[nodiscard]] const HeldVersionNotes* Noted(const MadeChange& _version) const
  {
    return storage.Index().FindVersionNotes(_version.name);
  }

  [[nodiscard]] bool HasStoodLong(const MadeChange& _version) const
  {
    const HeldVersionNotes* noted = Noted(_version);
    return noted != nullptr && noted->hasStoodLong;
  }

  Machine machine;
  Platform::Port& port;
  ObjectStoreCore::ObjectStorage storage;
  ObjectStoreCore::ItemFetching fetching;
  ObjectStoreCore::ContentKeeping keeping;
  VersionAging aging;
  DeviceChain writer{0x13};
  std::uint64_t now = 1;
  std::uint64_t contentCount = 0;
  /// The object's head, as the store has it.
  [[nodiscard]] MadeChange Head() const
  {
    MadeChange head;
    head.name = *storage.Index().FindObject(object.name)->heads.begin();
    return head;
  }

  MadeChange object;                                             // of ValueOf
  std::map<std::pair<Encoding::ItemKind, Hash256>, Bytes> items; // what was stored, by name
  std::uint64_t day = 0;
};

} // namespace

TEST_CLASS(VersionAgingTests)
{
public:
  TEST_METHOD(AHeadIsNotedWithTheDayItWasTaken)
  {
    Bench bench;
    const MadeChange value = bench.Create();
    bench.GoToDay(3);
    Assert::IsTrue(bench.storage.Index().VersionNotes().empty(), L"a creation is no version");
    const MadeChange first = bench.Write(value, {value.name});
    bench.GoToDay(5);
    Assert::IsTrue(bench.Noted(first) != nullptr && bench.Noted(first)->headSinceDay == 5);
    // The day stays what it was, whatever day it is at a later look.
    bench.GoToDay(9);
    Assert::IsTrue(bench.Noted(first)->headSinceDay == 5);
  }

  TEST_METHOD(AVersionThatWasCurrentForThePeriodStaysAndAShorterOneDoesNot)
  {
    Bench bench;
    const MadeChange value = bench.Create();
    const MadeChange first = bench.Write(value, {value.name});
    bench.GoToDay(1);
    const MadeChange second = bench.Write(value, {first.name});
    bench.GoToDay(10);
    const MadeChange third = bench.Write(value, {second.name});
    bench.GoToDay(100);
    Assert::IsTrue(bench.Noted(second)->headSinceDay == 10 && bench.Noted(third)->headSinceDay == 100);
    Assert::IsTrue(bench.HasStoodLong(second), L"it was current for ninety days");
    const MadeChange fourth = bench.Write(value, {third.name});
    bench.GoToDay(189);
    Assert::IsFalse(bench.HasStoodLong(third), L"eighty-nine days are less than the period");
    // However late the store looks again, the days it was current are those between the two notes.
    bench.GoToDay(400);
    Assert::IsFalse(bench.HasStoodLong(third));
    Assert::IsFalse(bench.HasStoodLong(fourth), L"the head is not kept by this note: it is the head");
  }

  TEST_METHOD(TheHeadAStoreFirstSeesOfAnObjectStaysForGood)
  {
    // Nobody saw here how long it stood before: a new device, or one on which dropping was switched on later.
    Bench bench;
    const MadeChange value = bench.Create();
    const MadeChange first = bench.Write(value, {value.name});
    const MadeChange second = bench.Write(value, {first.name});
    bench.GoToDay(2);
    Assert::IsTrue(bench.HasStoodLong(second));
    Assert::IsTrue(bench.Noted(first) == nullptr, L"a version that was never the head here has no day");
    const MadeChange third = bench.Write(value, {second.name});
    bench.GoToDay(3);
    Assert::IsFalse(bench.HasStoodLong(third), L"only the first head that is seen is kept so");
  }

  TEST_METHOD(AHeadBesideASecondHeadIsNotNoted)
  {
    Bench bench;
    const MadeChange value = bench.Create();
    const MadeChange first = bench.Write(value, {value.name});
    bench.GoToDay(1);
    const MadeChange one = bench.Write(value, {first.name});
    const MadeChange other = bench.Write(value, {first.name});
    bench.GoToDay(50);
    Assert::IsTrue(bench.Noted(one) == nullptr && bench.Noted(other) == nullptr);
    const MadeChange joined = bench.Write(value, {one.name, other.name});
    bench.GoToDay(60);
    Assert::IsTrue(bench.Noted(joined)->headSinceDay == 60);
    Assert::IsTrue(bench.Noted(one) == nullptr && bench.Noted(other) == nullptr, L"those days count for neither");
  }

  TEST_METHOD(TheCountOfAReplacedVersionBeginsWithTheBrokersFirstYes)
  {
    Bench bench;
    // The first stays for good as the head the store first saw, so the second is the oldest that may go.
    const std::vector<MadeChange> versions = bench.ValueOf(4);
    bench.GoToDay(4);
    Assert::IsFalse(bench.CountBegan(versions[1]).has_value(), L"nothing counts before the broker said yes");
    bench.Answer(versions[1], versions[3], VersionsVerdict::Admitted);
    Assert::IsTrue(bench.CountBegan(versions[1]) == 4 && bench.CountBegan(versions[2]) == 4,
                   L"a yes for the stretch is a yes for each in it");
    Assert::IsFalse(bench.CountBegan(versions[0]).has_value(), L"what stays for good has no count");
    Assert::IsFalse(bench.CountBegan(versions[3]).has_value(), L"the head never grows old");
    // Nothing is left to ask, and the day stays.
    bench.GoToDay(9);
    Assert::IsFalse(bench.aging.NextQuestion().has_value());
    Assert::IsTrue(bench.CountBegan(versions[1]) == 4);
    // A version that is replaced later is asked about, from the oldest again, and counts from that day.
    const MadeChange fifth = bench.Write(bench.object, {versions[3].name});
    bench.GoToDay(12);
    bench.Answer(versions[1], fifth, VersionsVerdict::Admitted);
    Assert::IsTrue(bench.CountBegan(versions[1]) == 4 && bench.CountBegan(versions[3]) == 12);
  }

  TEST_METHOD(ANoStopsTheCountAndTheNextYesBeginsItAnew)
  {
    // A version that was held and is admitted after a lift counts from the lift.
    Bench bench;
    const std::vector<MadeChange> versions = bench.ValueOf(3);
    bench.GoToDay(2);
    bench.Answer(versions[1], versions[2], VersionsVerdict::Admitted);
    const MadeChange fourth = bench.Write(bench.object, {versions[2].name});
    bench.GoToDay(40);
    bench.Answer(versions[1], fourth, VersionsVerdict::NotAdmitted);
    Assert::IsFalse(bench.CountBegan(versions[1]).has_value(), L"something in the stretch is held, and the count ran on");
    Assert::IsFalse(bench.CountBegan(versions[2]).has_value());
    bench.GoToDay(41);
    bench.Answer(versions[1], fourth, VersionsVerdict::NotYet);
    Assert::IsFalse(bench.CountBegan(versions[1]).has_value(), L"not yet is no yes");
    bench.GoToDay(70);
    bench.Answer(versions[1], fourth, VersionsVerdict::Admitted);
    Assert::IsTrue(bench.CountBegan(versions[1]) == 70 && bench.CountBegan(versions[2]) == 70);
  }

  TEST_METHOD(AnObjectWithACountIsAskedAboutAgainAfterSevenDaysAndANoStopsTheCount)
  {
    Bench bench;
    const std::vector<MadeChange> versions = bench.ValueOf(3);
    bench.GoToDay(2);
    bench.Answer(versions[1], versions[2], VersionsVerdict::Admitted);
    bench.GoToDay(8);
    Assert::IsFalse(bench.aging.NextQuestion().has_value(), L"asked again before seven days passed");
    bench.GoToDay(9);
    bench.Answer(versions[1], versions[2], VersionsVerdict::Admitted);
    Assert::IsTrue(bench.CountBegan(versions[1]) == 2, L"a yes during the count began it anew");
    bench.GoToDay(15);
    Assert::IsFalse(bench.aging.NextQuestion().has_value(), L"the seven days do not count from the last answer");
    // Not yet is no verdict: the question comes again at the next look.
    bench.GoToDay(16);
    bench.Answer(versions[1], versions[2], VersionsVerdict::NotYet);
    Assert::IsTrue(bench.CountBegan(versions[1]) == 2);
    bench.GoToDay(17);
    bench.Answer(versions[1], versions[2], VersionsVerdict::NotAdmitted);
    Assert::IsFalse(bench.CountBegan(versions[1]).has_value(), L"the version is held and its count ran on");
  }

  TEST_METHOD(AStoreThatStartsAsksAboutEveryObjectWithACount)
  {
    Bench bench;
    const std::vector<MadeChange> versions = bench.ValueOf(3);
    bench.GoToDay(2);
    bench.Answer(versions[1], versions[2], VersionsVerdict::Admitted);
    // Another life of the part that asks, over the same store.
    VersionAging again(bench.storage, bench.keeping, HistoryRule{.isDroppingOn = true});
    again.Advance(bench.now);
    const auto question = again.NextQuestion();
    Assert::IsTrue(question.has_value() && question->version == versions[1].name, L"the day of the last verdict outlived the life");
  }

  TEST_METHOD(AnAnswerIsThrownAwayIfTheStoreWroteAnythingSinceItAsked)
  {
    Bench bench;
    const std::vector<MadeChange> versions = bench.ValueOf(3);
    bench.GoToDay(2);
    const auto question = bench.aging.NextQuestion();
    Assert::IsTrue(question.has_value());
    const Bytes chunk = ChunkOf("anything");
    Assert::IsTrue(bench.storage.KeepItem(Encoding::ItemKind::Chunk, chunk).has_value());
    const Encoding::VersionsJudged yes{.verdict = VersionsVerdict::Admitted, .view = 1, .value = {}, .identityTurn = Turn()};
    bench.aging.TakeAnswer(&yes, bench.now);
    Assert::IsFalse(bench.CountBegan(versions[1]).has_value());
    // It is asked again at the next look.
    bench.GoToDay(3);
    bench.Answer(versions[1], versions[2], VersionsVerdict::Admitted);
    Assert::IsTrue(bench.CountBegan(versions[1]) == 3);
  }

  TEST_METHOD(AnotherTurnOfTheIdentityStartsEveryCountAgain)
  {
    Bench bench;
    const std::vector<MadeChange> versions = bench.ValueOf(3);
    bench.GoToDay(2);
    bench.Answer(versions[1], versions[2], VersionsVerdict::Admitted, Name(0x71));
    Assert::IsTrue(bench.CountBegan(versions[1]) == 2);
    // A second object, asked about after a contest of the identity has ended: the first one's count is gone as well.
    const std::vector<MadeChange> others = bench.ValueOf(3);
    bench.GoToDay(80);
    bench.Answer(others[1], others[2], VersionsVerdict::Admitted, Name(0x72));
    Assert::IsTrue(bench.CountBegan(others[1]) == 80);
    Assert::IsFalse(bench.CountBegan(versions[1]).has_value(), L"the days of a contest were counted");
    bench.GoToDay(81);
    bench.Answer(versions[1], versions[2], VersionsVerdict::Admitted, Name(0x72));
    Assert::IsTrue(bench.CountBegan(versions[1]) == 81 && bench.CountBegan(others[1]) == 80);
  }

  TEST_METHOD(ASecondHeadStopsTheCount)
  {
    Bench bench;
    const std::vector<MadeChange> versions = bench.ValueOf(3);
    bench.GoToDay(2);
    bench.Answer(versions[1], versions[2], VersionsVerdict::Admitted);
    static_cast<void>(bench.Write(bench.object, {versions[1].name}));
    bench.GoToDay(30);
    Assert::IsFalse(bench.CountBegan(versions[1]).has_value(), L"the object has two heads, and a version below them grows old");
    Assert::IsFalse(bench.aging.NextQuestion().has_value(), L"nothing is asked of an object with two heads");
  }

  TEST_METHOD(TheBrokerIsAskedOnceForAnObjectAndForSixteenObjectsAfterALook)
  {
    Bench bench;
    std::vector<std::vector<MadeChange>> values;
    for (std::size_t value = 0; value != ObjectStoreCore::AGING_ASKS_MAX + 3; ++value)
    {
      values.push_back(bench.ValueOf(4));
    }
    bench.GoToDay(2);
    const Encoding::VersionsJudged yes{.verdict = VersionsVerdict::Admitted, .view = 1, .value = {}, .identityTurn = Turn()};
    std::set<Hash256> asked;
    std::size_t count = 0;
    for (auto question = bench.aging.NextQuestion(); question; question = bench.aging.NextQuestion(), ++count)
    {
      Assert::IsTrue(asked.insert(question->object).second, L"an object was asked about twice");
      bench.aging.TakeAnswer(&yes, bench.now);
    }
    Assert::AreEqual(ObjectStoreCore::AGING_ASKS_MAX, count);
    // The rest have their turn after the next look.
    bench.GoToDay(3);
    for (auto question = bench.aging.NextQuestion(); question; question = bench.aging.NextQuestion())
    {
      Assert::IsTrue(asked.insert(question->object).second, L"an object was asked about again while others wait");
      bench.aging.TakeAnswer(&yes, bench.now);
    }
    Assert::AreEqual(values.size(), asked.size());
  }

  TEST_METHOD(AVersionGoesOnceItsCountHasRunAndTheBrokerSaysYesAgain)
  {
    Bench bench;
    const std::vector<MadeChange> versions = bench.ValueOf(4);
    bench.GoToDay(2);
    bench.Answer(versions[1], versions[3], VersionsVerdict::Admitted);
    bench.GoToDay(91);
    // Asked again during the count, and the yes lets nothing go: eighty-nine days have passed.
    bench.Answer(versions[1], versions[3], VersionsVerdict::Admitted);
    Assert::IsTrue(bench.IsWhole(versions[1]) && !bench.IsGivenUp(versions[1]), L"a version went before its count had run");
    bench.GoToDay(92);
    // The head was stored in this life and never read back: nothing goes on the first yes.
    bench.Answer(versions[1], versions[3], VersionsVerdict::Admitted);
    Assert::IsTrue(bench.IsWhole(versions[1]) && !bench.IsGivenUp(versions[1]), L"a version went beside a head that was not read back");
    bench.ReadBack();
    bench.GoToDay(93);
    bench.Answer(versions[1], versions[3], VersionsVerdict::Admitted);
    Assert::IsTrue(bench.IsGivenUp(versions[1]) && bench.IsGivenUp(versions[2]));
    Assert::IsFalse(bench.IsWhole(versions[1]) || bench.IsWhole(versions[2]), L"the content is given up and still here");
    Assert::IsTrue(bench.IsWhole(versions[0]), L"the version that stays for good went");
    Assert::IsTrue(bench.IsWhole(versions[3]), L"the head went");
    Assert::IsTrue(bench.storage.Index().IsGivenUpChunk(bench.FirstChunkOf(versions[1])));
    // Nothing is left to ask.
    bench.GoToDay(200);
    Assert::IsFalse(bench.aging.NextQuestion().has_value());
  }

  TEST_METHOD(NothingGoesOnANoOrNotYetOrAnotherTurnOfTheIdentity)
  {
    Bench bench;
    const std::vector<MadeChange> versions = bench.ValueOf(3);
    bench.GoToDay(2);
    bench.Answer(versions[1], versions[2], VersionsVerdict::Admitted, Name(0x71));
    bench.ReadBack();
    bench.GoToDay(100);
    bench.Answer(versions[1], versions[2], VersionsVerdict::NotYet, Name(0x71));
    Assert::IsTrue(bench.IsWhole(versions[1]) && bench.CountBegan(versions[1]) == 2, L"not yet only waits");
    bench.GoToDay(101);
    bench.Answer(versions[1], versions[2], VersionsVerdict::Admitted, Name(0x72));
    Assert::IsTrue(bench.IsWhole(versions[1]), L"a contest ended meanwhile, and the version went");
    Assert::IsTrue(bench.CountBegan(versions[1]) == 101, L"the count begins again with the turn");
    bench.GoToDay(150);
    bench.Answer(versions[1], versions[2], VersionsVerdict::Admitted, Name(0x72));
    Assert::IsTrue(bench.IsWhole(versions[1]) && bench.CountBegan(versions[1]) == 101, L"a yes during the count changed it");
    bench.GoToDay(191);
    bench.Answer(versions[1], versions[2], VersionsVerdict::NotAdmitted, Name(0x72));
    Assert::IsTrue(bench.IsWhole(versions[1]) && !bench.CountBegan(versions[1]).has_value(), L"a no stops the count and drops nothing");
  }

  TEST_METHOD(NothingGoesOfAnObjectThatWasUsedLatelyOrWhileTheAnswerIsOld)
  {
    Bench bench;
    const std::vector<MadeChange> versions = bench.ValueOf(3);
    bench.GoToDay(2);
    bench.Answer(versions[1], versions[2], VersionsVerdict::Admitted);
    bench.ReadBack();
    bench.GoToDay(100);
    bench.keeping.NoteUse(bench.object.name, bench.now);
    bench.Answer(versions[1], versions[2], VersionsVerdict::Admitted);
    Assert::IsTrue(bench.IsWhole(versions[1]), L"something of the object was read a moment ago");
    // The store writes something between the question and the answer.
    bench.now += 2 * ObjectStoreCore::KEEPING_USED_NANOSECONDS;
    bench.GoToDay(101);
    Assert::IsTrue(bench.aging.NextQuestion().has_value());
    const Bytes chunk = ChunkOf("anything");
    Assert::IsTrue(bench.storage.KeepItem(Encoding::ItemKind::Chunk, chunk).has_value());
    const Encoding::VersionsJudged yes{.verdict = VersionsVerdict::Admitted, .view = 1, .value = {}, .identityTurn = Turn()};
    bench.aging.TakeAnswer(&yes, bench.now);
    Assert::IsTrue(bench.IsWhole(versions[1]), L"the answer was older than what the store holds");
    bench.ReadBack();
    bench.GoToDay(102);
    bench.Answer(versions[1], versions[2], VersionsVerdict::Admitted);
    Assert::IsFalse(bench.IsWhole(versions[1]));
  }

  TEST_METHOD(AChunkThatAKeptVersionNamesStays)
  {
    // The head of a second object names the chunk of an old version of the first. Giving that version up takes the
    // note and leaves the chunk.
    Bench bench;
    const std::vector<MadeChange> versions = bench.ValueOf(3);
    const Hash256 shared = bench.FirstChunkOf(versions[1]);
    const MadeChange other = bench.Create();
    bench.Put(bench.writer.WriteValue(other.name, {other.name}, {shared}));
    bench.GoToDay(2);
    bench.Answer(versions[1], versions[2], VersionsVerdict::Admitted);
    bench.ReadBack();
    bench.GoToDay(100);
    bench.Answer(versions[1], versions[2], VersionsVerdict::Admitted);
    Assert::IsTrue(bench.IsGivenUp(versions[1]));
    Assert::IsTrue(bench.storage.Index().FindItem(Encoding::ItemKind::Chunk, shared) != nullptr, L"a chunk went that a kept version names");
  }

  TEST_METHOD(AVersionGivenUpThatIsTheValueAgainIsAskedForAgain)
  {
    Bench bench;
    const std::vector<MadeChange> versions = bench.ValueOf(4);
    bench.GoToDay(2);
    bench.Answer(versions[1], versions[3], VersionsVerdict::Admitted);
    bench.ReadBack();
    bench.GoToDay(100);
    bench.Answer(versions[1], versions[3], VersionsVerdict::Admitted);
    Assert::IsTrue(bench.IsGivenUp(versions[1]) && bench.IsGivenUp(versions[2]));
    // An heir's order ends at the third version: it and what lies above it count again, and what lies below does not.
    bench.aging.NoteValue(bench.object.name, versions[2].name);
    Assert::IsTrue(bench.IsGivenUp(versions[1]));
    Assert::IsTrue(bench.Noted(versions[2])->content == ObjectStoreCore::VersionContent::WithoutContent);
    Assert::IsTrue(bench.storage.Index().LacksContent(versions[2].name));
    // So it is where dropping was on once and is off now: what went is still asked for when it is the value again.
    VersionAging off(bench.storage, bench.keeping, HistoryRule{});
    off.NoteValue(bench.object.name, versions[1].name);
    Assert::IsTrue(bench.Noted(versions[1])->content == ObjectStoreCore::VersionContent::WithoutContent,
                   L"with dropping off a version that was given up is never asked for again");
  }

  TEST_METHOD(AYesThatNamesNoTurnOfTheIdentityBeginsNoCount)
  {
    Bench bench;
    const std::vector<MadeChange> versions = bench.ValueOf(3);
    bench.GoToDay(2);
    bench.Answer(versions[1], versions[2], VersionsVerdict::Admitted, std::nullopt);
    Assert::IsFalse(bench.CountBegan(versions[1]).has_value(), L"a count began on a yes that says nothing of the identity");
    bench.GoToDay(3);
    bench.Answer(versions[1], versions[2], VersionsVerdict::Admitted);
    Assert::IsTrue(bench.CountBegan(versions[1]) == 3);
  }

  TEST_METHOD(ADropIsCutToTheChunksOneRecordHoldsAndTheRestGoesAtTheNextAnswer)
  {
    // Two versions are due, and together they name more chunks than a record gives up.
    const std::size_t chunkCount = Encoding::DROPPED_CHUNKS_MAX / 2 + 100;
    Bench bench;
    const MadeChange value = bench.Create();
    const MadeChange first = bench.Write(value, {value.name});
    bench.GoToDay(1);
    const MadeChange second = bench.WriteOf(value, {first.name}, chunkCount);
    const MadeChange third = bench.WriteOf(value, {second.name}, chunkCount);
    const MadeChange head = bench.Write(value, {third.name});
    bench.object = value;
    bench.GoToDay(2);
    bench.Answer(second, head, VersionsVerdict::Admitted);
    bench.ReadBack();
    bench.GoToDay(100);
    bench.Answer(second, head, VersionsVerdict::Admitted);
    Assert::IsTrue(bench.IsGivenUp(second) && !bench.IsWhole(second), L"nothing goes where not all that is due fits one record");
    Assert::IsTrue(bench.IsWhole(third) && !bench.IsGivenUp(third));
    bench.GoToDay(101);
    bench.Answer(third, head, VersionsVerdict::Admitted);
    Assert::IsTrue(bench.IsGivenUp(third) && !bench.IsWhole(third));
    Assert::IsTrue(bench.IsWhole(first) && bench.IsWhole(head));
  }

  TEST_METHOD(AVersionOfMoreChunksThanARecordGivesUpStaysAndIsNotAskedAbout)
  {
    Bench bench;
    const MadeChange value = bench.Create();
    const MadeChange first = bench.Write(value, {value.name});
    bench.GoToDay(1);
    const MadeChange large = bench.WriteOf(value, {first.name}, Encoding::DROPPED_CHUNKS_MAX + 1);
    const MadeChange head = bench.Write(value, {large.name});
    bench.object = value;
    bench.GoToDay(2);
    Assert::IsFalse(bench.aging.NextQuestion().has_value(), L"the broker is asked about a version that can never go");
    // A smaller one after it goes as any other.
    const MadeChange small = bench.Write(value, {head.name});
    const MadeChange last = bench.Write(value, {small.name});
    bench.GoToDay(3);
    bench.Answer(head, last, VersionsVerdict::Admitted);
    Assert::IsTrue(bench.CountBegan(head) == 3 && bench.CountBegan(small) == 3 && !bench.CountBegan(large).has_value());
  }

  TEST_METHOD(NothingIsAskedWhileDroppingIsOffAndNothingNotedForAnObjectThatKeepsEverything)
  {
    // With dropping off a home device still notes the days of its heads: the devices beside it go by what it says.
    Bench off(HistoryRule{});
    const std::vector<MadeChange> versions = off.ValueOf(3);
    off.GoToDay(7);
    const HeldVersionNotes* noted = off.storage.Index().FindVersionNotes(versions[2].name);
    Assert::IsTrue(noted != nullptr && noted->headSinceDay.has_value(), L"a device that keeps everything notes no day");
    Assert::IsFalse(off.aging.NextQuestion().has_value(), L"the broker is asked although nothing is to go");
    Assert::IsFalse(off.CountBegan(versions[1]).has_value());

    Bench bench;
    const MadeChange kept = bench.writer.Create(Encoding::DecidedByOneDevice{bench.writer.Device()});
    const FixtureEpoch epoch = EpochOf(kept.name);
    Assert::IsTrue(bench.storage.KeepItem(Encoding::ItemKind::EpochRecord, epoch.record).has_value());
    bench.Put(kept);
    const Bytes chunk = ChunkOf("kept");
    Assert::IsTrue(bench.storage.KeepItem(Encoding::ItemKind::Chunk, chunk).has_value());
    bench.Put(bench.writer.Write(kept.name, {kept.name}, {ChunkName(chunk)}));
    bench.GoToDay(7);
    Assert::IsTrue(bench.storage.Index().VersionNotes().empty());
  }

  // ── While the store is written anew ──

  TEST_METHOD(NothingGoesWhileTheStoreIsWrittenAnewAndADropThatIsForcedThenEndsTheCopy)
  {
    // The copy is checked against the store item by item, and holds that only a cache device's store drops any
    // (ObjectStorage::CopyIndex). So a home device gives nothing up while one is made.
    constexpr ObjectStoreCore::RewriteRule EAGER{.storeBytesMin = 1, .deadPercentMin = 0, .growthPercent = 10, .turnBytesMax = 200};
    Bench bench({.isDroppingOn = true}, EAGER);
    const std::vector<MadeChange> versions = bench.ValueOf(5);
    bench.GoToDay(2);
    while (bench.TurnRewrite())
    {
    }
    bench.Answer(versions[1], versions[4], VersionsVerdict::Admitted);
    bench.ReadBack();
    // Days pass until a copy is under way, and it goes on until it holds the chunk of the version that is due.
    std::uint64_t day = 93;
    const std::uint64_t copiesBefore = bench.storage.RewriteCount();
    for (; !bench.storage.IsRewriting(); ++day)
    {
      Assert::IsTrue(day < 400, L"no copy began");
      bench.GoToDay(day);
      static_cast<void>(bench.TurnRewrite());
    }
    const Bytes chunk = bench.items.at({Encoding::ItemKind::Chunk, bench.FirstChunkOf(versions[1])});
    const auto storedCount = [&bench, &chunk]
    {
      std::size_t count = 0;
      for (const std::string_view name : {Encoding::OBJECT_STORE_NAME, Encoding::OBJECT_STORE_OTHER_NAME})
      {
        for (const auto& record : bench.machine.StoredAs(name))
        {
          count += std::ranges::search(record, chunk).empty() ? 0 : 1;
        }
      }
      return count;
    };
    while (bench.storage.IsRewriting() && !bench.storage.IsQuiet() && storedCount() < 2)
    {
      Assert::IsTrue(bench.TurnRewrite());
    }
    Assert::IsTrue(bench.storage.IsRewriting() && !bench.storage.IsQuiet() && storedCount() == 2, L"the copy never held the chunk");
    bench.GoToDay(day);
    Assert::AreEqual(copiesBefore, bench.storage.RewriteCount());
    // The broker says yes, the count has run, the head is read back: and nothing goes.
    bench.Answer(versions[1], versions[4], VersionsVerdict::Admitted);
    Assert::IsTrue(bench.storage.IsRewriting(), L"the copy ended before the answer came");
    Assert::IsTrue(bench.IsWhole(versions[1]) && !bench.IsGivenUp(versions[1]), L"a version went while the store was written anew");

    // Were one given up all the same, the copy would hold an item the store has no more, and is given up for it.
    Assert::IsTrue(bench.storage
                     .Commit(
                       Encoding::StoreCommit{
                         .entries = {Encoding::VersionNotesEntry{
                           .notes = {{.version = versions[1].name, .kind = Encoding::VersionNoteKind::GivenUp, .day = 0, .device = {}}},
                           .chunks = {bench.FirstChunkOf(versions[1])},
                           .identityTurn = {}}}},
                       {}, CommitOrigin::Own)
                     .has_value(),
                   L"the store itself refuses the entry, and the test shows nothing");
    while (bench.storage.IsRewriting())
    {
      Assert::IsTrue(bench.TurnRewrite());
    }
    const auto report = bench.storage.TakeRewriteReport();
    Assert::IsTrue(report && report->outcome == ObjectStoreCore::RewriteReport::Outcome::NotTheSame,
                   L"a copy that holds what the store dropped was taken for the store");
    Assert::AreEqual(copiesBefore, bench.storage.RewriteCount());

    // Once no copy is under way the next yes lets the others go.
    while (bench.TurnRewrite())
    {
    }
    bench.GoToDay(day + 1);
    if (!bench.storage.IsRewriting())
    {
      bench.Answer(versions[2], versions[4], VersionsVerdict::Admitted);
      Assert::IsTrue(bench.IsGivenUp(versions[2]) && bench.IsGivenUp(versions[3]));
    }
  }

  // ── What another device says stood long ──

  TEST_METHOD(AVersionThatAnotherDeviceSaysStoodLongStaysAlsoWhereThisStoreCountedLess)
  {
    Bench bench;
    const std::vector<MadeChange> versions = bench.ValueOf(4);
    bench.GoToDay(2);
    bench.Answer(versions[1], versions[3], VersionsVerdict::Admitted);
    Assert::IsTrue(bench.CountBegan(versions[1]) == 2 && bench.CountBegan(versions[2]) == 2);
    // This store saw the second version as the value for no time at all. On the other device it stood for the period.
    bench.aging.TakeWords(Name(0x31), {versions[1].name});
    const HeldVersionNotes* noted = bench.storage.Index().FindVersionNotes(versions[1].name);
    Assert::IsTrue(noted != nullptr && noted->stoodLongBy == std::set{Name(0x31)}, L"the word was not noted");
    bench.ReadBack();
    bench.GoToDay(93);
    bench.Answer(versions[2], versions[3], VersionsVerdict::Admitted);
    bench.GoToDay(94);
    Assert::IsTrue(bench.IsWhole(versions[1]) && !bench.IsGivenUp(versions[1]), L"a version went that stood long on another device");
    Assert::IsTrue(bench.IsGivenUp(versions[2]), L"the version beside it, of which nobody said so, stayed");
  }

  TEST_METHOD(AWordWaitsUntilItsVersionIsHereAndKeepsItThen)
  {
    Bench bench;
    const std::vector<MadeChange> versions = bench.ValueOf(2);
    // The word comes with the change that ended the version, in a round that brings the version itself later.
    const Bytes chunk = ChunkOf("comes later");
    Assert::IsTrue(bench.storage.KeepItem(Encoding::ItemKind::Chunk, chunk).has_value());
    const MadeChange third = bench.writer.WriteValue(bench.object.name, {versions[1].name}, {ChunkName(chunk)});
    bench.aging.TakeWords(Name(0x31), {third.name});
    Assert::IsTrue(bench.storage.Index().FindVersionNotes(third.name) == nullptr);
    bench.Put(third);
    static_cast<void>(bench.Write(bench.object, {third.name}));
    bench.GoToDay(3);
    const HeldVersionNotes* noted = bench.storage.Index().FindVersionNotes(third.name);
    Assert::IsTrue(noted != nullptr && noted->stoodLongBy == std::set{Name(0x31)},
                   L"the word was forgotten while its version was on the way");
    // Only the versions that nothing keeps are asked about.
    bench.Answer(versions[1], bench.Head(), VersionsVerdict::Admitted);
    Assert::IsFalse(bench.CountBegan(third).has_value(), L"a version that stays for good began to grow old");
  }

  TEST_METHOD(OfOneDevicesWordsTheSixteenLatestStandAndNoneOfAnotherDeviceIsPutOut)
  {
    Bench bench;
    const std::vector<MadeChange> versions = bench.ValueOf(20);
    const auto wordsOf = [&](std::uint8_t _device)
    {
      std::vector<std::size_t> places;
      for (std::size_t place = 0; place != versions.size(); ++place)
      {
        const HeldVersionNotes* noted = bench.storage.Index().FindVersionNotes(versions[place].name);
        if (noted != nullptr && noted->stoodLongBy.contains(Name(_device)))
        {
          places.push_back(place);
        }
      }
      return places;
    };
    bench.aging.TakeWords(Name(0x32), {versions[0].name});
    std::vector<Hash256> said;
    for (std::size_t place = 0; place != 17; ++place)
    {
      said.push_back(versions[place].name);
    }
    bench.aging.TakeWords(Name(0x31), said);
    std::vector<std::size_t> latest;
    for (std::size_t place = 1; place != 17; ++place)
    {
      latest.push_back(place);
    }
    Assert::IsTrue(wordsOf(0x31) == latest, L"not the sixteen latest of what it said");
    Assert::IsTrue(wordsOf(0x32) == std::vector<std::size_t>{0}, L"one device's words put out another's");
    // A later one puts out its own earliest, and an earlier one than all that stand is not taken.
    bench.aging.TakeWords(Name(0x31), {versions[18].name});
    latest.erase(latest.begin());
    latest.push_back(18);
    Assert::IsTrue(wordsOf(0x31) == latest);
    bench.aging.TakeWords(Name(0x31), {versions[0].name});
    Assert::IsTrue(wordsOf(0x31) == latest, L"an earlier version took the place of a later one");
    Assert::IsTrue(wordsOf(0x32) == std::vector<std::size_t>{0});
  }

  TEST_METHOD(ADeviceSaysWithTheChangeThatEndedAVersionThatItStoodLong)
  {
    Bench bench;
    const std::vector<MadeChange> versions = bench.ValueOf(2);
    const auto fetch = [&bench](const Hash256& _change)
    {
      ObjectStoreCore::RecordPlaces places;
      places.CatchUp(bench.storage.Index());
      ObjectStoreCore::ItemReading reading;
      const ObjectStoreCore::SyncServed served = ObjectStoreCore::AnswerSync(
        bench.storage.Index(), places, Sync::FetchChanges{.names = {_change}}, ObjectStoreCore::SharedObjects::Everything(), reading, 90);
      const auto* fetched = std::get_if<Sync::ChangesFetched>(&served.answer);
      Assert::IsTrue(fetched != nullptr && fetched->changes.size() == 1);
      return fetched == nullptr ? std::vector<Hash256>{} : fetched->stoodLong;
    };
    // The second version is noted as the value on day 2. The third comes on day 95, and is asked for at once: before any
    // look has noted its day.
    bench.GoToDay(2);
    bench.GoToDay(95);
    const MadeChange third = bench.Write(bench.object, {versions[1].name});
    Assert::IsTrue(fetch(third.name) == std::vector{versions[1].name}, L"the version it ended stood long and that is not said");
    // The first version is the head this store first saw. It keeps it for good and says nothing of it: nobody counted
    // its days here, and what is said stays on every device.
    Assert::IsTrue(bench.HasStoodLong(versions[0]));
    Assert::IsTrue(fetch(versions[1].name).empty(), L"a version whose days nobody counted is said to have stood long");
    // And a short one is not spoken of, noted or not.
    bench.GoToDay(100);
    const MadeChange fourth = bench.Write(bench.object, {third.name});
    Assert::IsTrue(fetch(fourth.name).empty(), L"five days are said to be long");
    bench.GoToDay(101);
    Assert::IsTrue(fetch(fourth.name).empty());
    Assert::IsTrue(fetch(third.name) == std::vector{versions[1].name});
  }
};

} // namespace Neuron::ObjectStoreCoreTests
