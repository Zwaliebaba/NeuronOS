// Tests/ObjectStoreCoreTests/VersionAgingTests.cpp
//
// What a store notes of how its versions grow old (ADR-130): the day a version became the head, and that one stood for
// the period. The test plays the days by writing the store's count.
#include "pch.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/StoreRecord.h"
#include "ObjectStoreCore/ObjectStorage.h"
#include "ObjectStoreCore/VersionAging.h"
#include "Tests/ObjectStoreCoreTests/StoreFixtures.h"
#include "Tests/ObjectStoreCoreTests/StoreMachine.h"

#include <cstdint>
#include <format>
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

/// A home device's store that is open, the days it counts and the values another device writes to it.
struct Bench
{
  explicit Bench(const HistoryRule& _rule = {.isDroppingOn = true})
    : machine(1),
      port(PortOf(machine)),
      storage(port),
      aging(storage, _rule)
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
    Put(creation);
    return creation;
  }

  /// The next version of the value, after these.
  [[nodiscard]] MadeChange Write(const MadeChange& _creation, std::vector<Hash256> _follows)
  {
    const Bytes chunk = ChunkOf(std::format("content {}", ++contentCount));
    Assert::IsTrue(storage.KeepItem(Encoding::ItemKind::Chunk, chunk).has_value());
    const MadeChange write = writer.WriteValue(_creation.name, std::move(_follows), {ChunkName(chunk)});
    Put(write);
    return write;
  }

  void Put(const MadeChange& _change)
  {
    std::vector<Bytes> manifests;
    if (!_change.entry.manifest.empty())
    {
      manifests.push_back(_change.entry.manifest);
    }
    Assert::IsTrue(storage
                     .Commit(Encoding::StoreCommit{.entries = {Encoding::ChangeEntry{_change.entry.change}}}, std::move(manifests),
                             CommitOrigin::Settled)
                     .has_value());
  }

  /// The broker's answer to the question that is due, which has to be about this version.
  void Answer(const MadeChange& _version, const MadeChange& _head, Encoding::VersionsVerdict _verdict,
              std::optional<Hash256> _identityTurn = {})
  {
    const auto question = aging.NextQuestion();
    const Encoding::JudgeVersions asked = question.value_or(Encoding::JudgeVersions{});
    Assert::IsTrue(question.has_value(), L"the broker was not asked");
    Assert::IsTrue(asked.version == _version.name && asked.head == _head.name, L"it was asked about another stretch");
    const Encoding::VersionsJudged judged{.verdict = _verdict, .view = 1, .value = {}, .identityTurn = _identityTurn};
    aging.TakeAnswer(&judged);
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
  VersionAging aging;
  DeviceChain writer{0x13};
  std::uint64_t now = 1;
  std::uint64_t contentCount = 0;
  MadeChange object; // of ValueOf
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

  TEST_METHOD(AnAnswerIsThrownAwayIfTheStoreWroteAnythingSinceItAsked)
  {
    Bench bench;
    const std::vector<MadeChange> versions = bench.ValueOf(3);
    bench.GoToDay(2);
    const auto question = bench.aging.NextQuestion();
    Assert::IsTrue(question.has_value());
    const Bytes chunk = ChunkOf("anything");
    Assert::IsTrue(bench.storage.KeepItem(Encoding::ItemKind::Chunk, chunk).has_value());
    const Encoding::VersionsJudged yes{.verdict = VersionsVerdict::Admitted, .view = 1, .value = {}, .identityTurn = {}};
    bench.aging.TakeAnswer(&yes);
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
    const Encoding::VersionsJudged yes{.verdict = VersionsVerdict::Admitted, .view = 1, .value = {}, .identityTurn = {}};
    std::set<Hash256> asked;
    std::size_t count = 0;
    for (auto question = bench.aging.NextQuestion(); question; question = bench.aging.NextQuestion(), ++count)
    {
      Assert::IsTrue(asked.insert(question->object).second, L"an object was asked about twice");
      bench.aging.TakeAnswer(&yes);
    }
    Assert::AreEqual(ObjectStoreCore::AGING_ASKS_MAX, count);
    // The rest have their turn after the next look.
    bench.GoToDay(3);
    for (auto question = bench.aging.NextQuestion(); question; question = bench.aging.NextQuestion())
    {
      Assert::IsTrue(asked.insert(question->object).second, L"an object was asked about again while others wait");
      bench.aging.TakeAnswer(&yes);
    }
    Assert::AreEqual(values.size(), asked.size());
  }

  TEST_METHOD(NothingIsNotedWhileDroppingIsOffOrForAnObjectThatKeepsEverything)
  {
    Bench off(HistoryRule{});
    const MadeChange value = off.Create();
    static_cast<void>(off.Write(value, {value.name}));
    off.GoToDay(7);
    Assert::IsTrue(off.storage.Index().VersionNotes().empty());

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
};

} // namespace Neuron::ObjectStoreCoreTests
