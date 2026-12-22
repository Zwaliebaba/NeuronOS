// Tests/SimulatedPlatformTests/StoreTests.cpp
//
// Byte stores, and what is left of one when its process or its machine stops. What every port does alike of reading back
// and removing is in Tests/PlatformTests/StoreContract.h.
#include "pch.h"

#include "Tests/PlatformTests/StoreContract.h"
#include "Tests/SimulatedPlatformTests/HandDriven.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SimulatedPlatformTests
{

namespace
{

struct OpenedStore
{
  Platform::StoreId store;
  std::vector<std::string> records;
  std::uint64_t cutBytes;
};

OpenedStore Open(Platform::Port& _port, std::string_view _name)
{
  OpenedStore opened{*_port.OpenStore(_name), {}, 0};
  ExpectFault(_port.Append(opened.store, Bytes("too early")), Platform::PortFault::Invalid);
  for (;;)
  {
    const Platform::Event event = _port.Wait(_port.MonotonicNanoseconds() + EVENT_WAIT_NANOSECONDS);
    if (const auto* const record = std::get_if<Platform::RecordRead>(&event))
    {
      opened.records.push_back(Text(record->bytes));
      continue;
    }
    const auto* const end = std::get_if<Platform::StoreOpened>(&event);
    Assert::IsNotNull(end, L"the store did not open");
    Assert::AreEqual<std::uint64_t>(opened.records.size(), end->recordCount);
    opened.cutBytes = end->cutBytes;
    return opened;
  }
}

/// A simulated machine, for StoreContract.h.
class SimulatedWorld
{
public:
  explicit SimulatedWorld(std::uint64_t _seed)
    : m_driven(_seed),
      m_process(m_driven.LauncherNumber())
  {
  }

  [[nodiscard]] Platform::Port& Port()
  {
    return m_driven.Simulation().PortOf(m_process);
  }

  void StartAgain()
  {
    m_driven.Simulation().Crash(m_process);
    m_process = m_driven.OpenLauncher();
  }

  void Damage(std::string_view _name, std::uint64_t _number, Platform::RecordPlace /*_place*/)
  {
    m_driven.Simulation().DamageRecord(m_driven.Machine(), INSTALLATION, _name, _number);
  }

private:
  HandDriven m_driven;
  SimulatedPlatform::ProcessNumber m_process;
};

/// Runs a part of the contract in many simulated worlds, each of which orders things in its own way.
template <typename Fn> void InManyWorlds(Fn _part)
{
  constexpr std::uint64_t WORLD_COUNT = 20;
  for (std::uint64_t seed = 0; seed < WORLD_COUNT; ++seed)
  {
    SimulatedWorld world(seed);
    _part(world);
  }
}

namespace Contract = PlatformTests::StoreContract;

} // namespace

TEST_CLASS(StoreTests)
{
public:
  TEST_METHOD(RecordsAreReadBackByTheirPlaces)
  {
    SimulatedWorld world(1); // one, because the largest record is slow to copy
    Contract::RecordsAreReadBackByTheirPlaces(world);
  }

  TEST_METHOD(OnlyAPlaceInAnOpenStoreIsRead)
  {
    InManyWorlds([](SimulatedWorld& _world) { Contract::OnlyAPlaceInAnOpenStoreIsRead(_world); });
  }

  TEST_METHOD(ADamagedRecordIsRefusedAndSoIsItsStore)
  {
    InManyWorlds([](SimulatedWorld& _world) { Contract::ADamagedRecordIsRefusedAndSoIsItsStore(_world); });
  }

  TEST_METHOD(ARemovedStoreIsGoneAndItsNameIsFree)
  {
    InManyWorlds([](SimulatedWorld& _world) { Contract::ARemovedStoreIsGoneAndItsNameIsFree(_world); });
  }

  TEST_METHOD(ARemovalNobodyWaitsForLeavesTheStoreWholeOrGone)
  {
    InManyWorlds([](SimulatedWorld& _world) { Contract::ARemovalNobodyWaitsForLeavesTheStoreWholeOrGone(_world); });
  }

  TEST_METHOD(DamageToARecordThatWasNotDurableEndsTheStore)
  {
    std::uint64_t cutCount = 0;
    for (std::uint64_t seed = 0; seed < 50; ++seed)
    {
      HandDriven driven(seed);
      Platform::Port& port = driven.Launcher();
      const OpenedStore opened = Open(port, "objects");
      for (const std::string_view record : {"0", "1", "2", "3"})
        Assert::IsTrue(port.Append(opened.store, Bytes(record)).has_value());
      driven.Simulation().DamageRecord(driven.Machine(), INSTALLATION, "objects", 1);
      driven.Simulation().Crash(driven.LauncherNumber());
      const OpenedStore after = Open(driven.Simulation().PortOf(driven.OpenLauncher()), "objects");
      Assert::IsTrue(after.records.size() <= 1);
      cutCount += after.cutBytes != 0 ? 1u : 0u;
    }
    Assert::IsTrue(cutCount > 10);
  }

  TEST_METHOD(WhatIsDurableIsReadBackInOrder)
  {
    HandDriven driven;
    Platform::Port& port = driven.Launcher();
    const OpenedStore made = Open(port, "objects");
    Assert::IsTrue(made.records.empty());
    for (const std::string_view record : {"one", "", "three"})
      Assert::IsTrue(port.Append(made.store, Bytes(record)).has_value());
    Assert::IsTrue(port.Flush(made.store).has_value());
    Assert::AreEqual<std::uint64_t>(3, Next<Platform::StoreDurable>(port).recordCount);
    port.CloseStore(made.store);
    ExpectFault(port.Append(made.store, {}), Platform::PortFault::Invalid);
    const OpenedStore again = Open(port, "objects");
    Assert::IsTrue(again.records == std::vector<std::string>{"one", "", "three"});
    Assert::IsTrue(again.store != made.store);
    Assert::IsTrue(Open(port, "Objects").records.empty()); // case is part of a name
  }

  TEST_METHOD(AStoreIsNamedAndOpenedOnce)
  {
    HandDriven driven;
    Platform::Port& port = driven.Launcher();
    for (const std::string_view name :
         {std::string_view(""), std::string_view("a.b"), std::string_view("ThirtyThreeCharactersIsOneTooMany")})
      ExpectFault(port.OpenStore(name), Platform::PortFault::Invalid);
    const auto store = port.OpenStore("objects");
    Assert::IsTrue(store.has_value());
    ExpectFault(port.OpenStore("objects"), Platform::PortFault::Invalid);
    for (std::size_t count = 1; count < Platform::STORE_COUNT_MAX; ++count)
      Assert::IsTrue(port.OpenStore("other" + std::to_string(count)).has_value());
    ExpectFault(port.OpenStore("onemore"), Platform::PortFault::Exhausted);

    Platform::Port& other = driven.Simulation().PortOf(driven.OpenLauncher());
    const auto taken = other.OpenStore("objects");
    Assert::IsTrue(taken.has_value());
    const auto failed = Next<Platform::StoreFailed>(other);
    Assert::IsTrue(failed.store == *taken && failed.fault == Platform::PortFault::Failed);
    ExpectFault(other.Append(*taken, {}), Platform::PortFault::Invalid);
  }

  TEST_METHOD(AStoreWithTooMuchWaitingAnswersFullAndThenSaysWhenItHasRoom)
  {
    HandDriven driven;
    Platform::Port& port = driven.Launcher();
    const OpenedStore opened = Open(port, "objects");
    const auto largest = Pattern(Platform::STORE_RECORD_BYTES_MAX, 1);
    ExpectFault(port.Append(opened.store, Pattern(Platform::STORE_RECORD_BYTES_MAX + 1, 1)), Platform::PortFault::Invalid);
    int appended = 0;
    while (port.Append(opened.store, largest).has_value())
      ++appended;
    Assert::AreEqual(3, appended); // each counts for a few bytes more than its own
    ExpectFault(port.Append(opened.store, largest), Platform::PortFault::Full);
    Assert::IsTrue(Next<Platform::StoreWritable>(port).store == opened.store);
    Assert::IsTrue(port.Append(opened.store, largest).has_value());
  }

  TEST_METHOD(ACrashKeepsWhatWasDurableAndPerhapsTheNextOnes)
  {
    std::vector<bool> kept(5, false);
    bool torn = false;
    for (std::uint64_t seed = 0; seed < 100; ++seed)
    {
      HandDriven driven(seed);
      Platform::Port& port = driven.Launcher();
      const OpenedStore opened = Open(port, "objects");
      Assert::IsTrue(port.Append(opened.store, Bytes("0")).has_value() && port.Append(opened.store, Bytes("1")).has_value());
      Assert::IsTrue(port.Flush(opened.store).has_value());
      static_cast<void>(Next<Platform::StoreDurable>(port));
      Assert::IsTrue(port.Append(opened.store, Bytes("2")).has_value() && port.Append(opened.store, Bytes("3")).has_value());
      if (seed % 2 == 0)
        driven.Simulation().Crash(driven.LauncherNumber());
      else
        driven.Simulation().CutPower(driven.Machine());

      Platform::Port& next = driven.Simulation().PortOf(driven.OpenLauncher());
      const OpenedStore after = Open(next, "objects");
      Assert::IsTrue(after.records.size() >= 2 && after.records.size() <= 4);
      for (std::size_t index = 0; index < after.records.size(); ++index)
        Assert::AreEqual(std::to_string(index), after.records[index]);
      kept[after.records.size()] = true;
      torn = torn || after.cutBytes != 0;
      Assert::IsTrue(after.records.size() < 4 || after.cutBytes == 0);

      // What was read back is durable, whatever it was before.
      driven.Simulation().CutPower(driven.Machine());
      Assert::IsTrue(Open(driven.Simulation().PortOf(driven.OpenLauncher()), "objects").records == after.records);
    }
    Assert::IsTrue(kept[2] && kept[3] && kept[4] && torn);
  }

  TEST_METHOD(AStoreThatFailsIsOpenedAgain)
  {
    HandDriven driven;
    Platform::Port& port = driven.Launcher();
    const OpenedStore opened = Open(port, "objects");
    Assert::IsTrue(port.Append(opened.store, Bytes("0")).has_value() && port.Flush(opened.store).has_value());
    static_cast<void>(Next<Platform::StoreDurable>(port));
    driven.Simulation().FailStore(driven.Machine(), INSTALLATION, "objects", Platform::PortFault::Exhausted);
    Assert::IsTrue(port.Append(opened.store, Bytes("1")).has_value() && port.Flush(opened.store).has_value());
    driven.Simulation().RunFor(SECOND_NANOSECONDS);
    ExpectFault(port.Append(opened.store, Bytes("2")), Platform::PortFault::Closed);
    ExpectFault(port.Flush(opened.store), Platform::PortFault::Closed);
    const auto failed = Next<Platform::StoreFailed>(port);
    Assert::IsTrue(failed.store == opened.store && failed.fault == Platform::PortFault::Exhausted);
    ExpectFault(port.Append(opened.store, Bytes("2")), Platform::PortFault::Invalid);
    ExpectQuiet(port);
    const auto records = Open(port, "objects").records;
    Assert::IsTrue(!records.empty() && records.size() <= 2 && records[0] == "0");
  }
};

} // namespace Neuron::SimulatedPlatformTests
