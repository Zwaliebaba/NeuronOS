// Tests/ObjectStoreCoreTests/VersionAgingTests.cpp
//
// What a store notes of how its versions grow old (ADR-130): the day a version became the head, and that one stood for
// the period. The test plays the days by writing the store's count.
#include "pch.h"
#include "Encoding/StoreRecord.h"
#include "ObjectStoreCore/ObjectStorage.h"
#include "ObjectStoreCore/VersionAging.h"
#include "Tests/ObjectStoreCoreTests/StoreFixtures.h"
#include "Tests/ObjectStoreCoreTests/StoreMachine.h"

#include <cstdint>
#include <format>
#include <string>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ObjectStoreCoreTests
{
namespace
{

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
