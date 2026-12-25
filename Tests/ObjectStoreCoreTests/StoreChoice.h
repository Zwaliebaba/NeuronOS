// Tests/ObjectStoreCoreTests/StoreChoice.h
//
// Which of the object store's two byte stores is the store (ADR-114), found by the tests for themselves: the whole one
// that was written last. It holds the choice to what the design promises of it.
#pragma once

#include "CppUnitTest.h"

#include "Encoding/StoreRecord.h"
#include "ObjectStoreCore/StoreIndex.h"
#include "Platform/Event.h"
#include "Platform/Port.h"
#include "Tests/ObjectStoreCoreTests/StoreFixtures.h"
#include "Tools/SimulatedPlatform/Simulation.h"

#include <array>
#include <cstddef>
#include <limits>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::ObjectStoreCoreTests
{

/// What is under the two names on a machine.
struct TwoStores
{
  std::array<std::vector<Bytes>, 2> records;
  std::array<ObjectStoreCore::StoreIndex, 2> indexes;
  std::array<bool, 2> isRead{true, true}; // false if a record is one the index does not take
  std::array<bool, 2> isWhole{};          // it has records, and they are no half copy

  [[nodiscard]] bool IsHalf(std::size_t _store) const
  {
    return isRead[_store] && !records[_store].empty() && !isWhole[_store];
  }
};

[[nodiscard]] inline TwoStores TwoStoresOf(const SimulatedPlatform::Simulation& _simulation, SimulatedPlatform::MachineNumber _machine,
                                           std::string_view _installation)
{
  TwoStores stores;
  stores.records = {_simulation.StoreRecords(_machine, _installation, Encoding::OBJECT_STORE_NAME),
                    _simulation.StoreRecords(_machine, _installation, Encoding::OBJECT_STORE_OTHER_NAME)};
  for (std::size_t store = 0; store != stores.records.size(); ++store)
  {
    for (const Bytes& record : stores.records[store])
    {
      stores.isRead[store] = stores.isRead[store] && stores.indexes[store].TakeRecord(record).has_value();
    }
    stores.isWhole[store] = stores.isRead[store] && !stores.records[store].empty() && !stores.indexes[store].IsHalfCopied();
  }
  return stores;
}

/// The records of the store. It fails the test if there are records and no whole store, or two whole stores that do not
/// hold the same. A store with a record that does not read is given as it is: what a start makes of it is the test's.
[[nodiscard]] inline std::vector<Bytes> StoreOf(const SimulatedPlatform::Simulation& _simulation, SimulatedPlatform::MachineNumber _machine,
                                                std::string_view _installation)
{
  using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  TwoStores stores = TwoStoresOf(_simulation, _machine, _installation);
  if (!stores.isRead[0] || !stores.isRead[1])
  {
    return std::move(stores.records[stores.isRead[0] ? 1 : 0]);
  }
  if (stores.isWhole[0] && stores.isWhole[1])
  {
    const std::size_t later = stores.indexes[0].Generation() > stores.indexes[1].Generation() ? 0 : 1;
    ObjectStoreCore::StoreIndex& from = stores.indexes[1 - later];
    Assert::IsTrue(stores.indexes[later].HoldsTheSameBesideChunksAs(from), L"two whole stores do not hold the same");
    // Of the chunks, the later one has those that a change names, and none that the other lacks.
    static_cast<void>(from.MarkNamedChunks(1, std::nullopt, std::numeric_limits<std::size_t>::max()));
    for (const auto& [item, held] : from.Items())
    {
      Assert::IsTrue(item.first != Encoding::ItemKind::Chunk || held.wantedMark == 0 ||
                       stores.indexes[later].FindItem(item.first, item.second) != nullptr,
                     L"a chunk that a change names is not in the store that was written anew");
    }
    for (const auto& [item, held] : stores.indexes[later].Items())
    {
      Assert::IsTrue(from.FindItem(item.first, item.second) != nullptr, L"the store that was written anew holds an item of its own");
    }
    return std::move(stores.records[later]);
  }
  Assert::IsTrue(stores.isWhole[0] || stores.isWhole[1] || (stores.records[0].empty() && stores.records[1].empty()),
                 L"there are records and no whole store");
  return std::move(stores.records[stores.isWhole[1] ? 1 : 0]);
}

/// Appends these to a store of a machine on which nothing runs. The program that did it is left running, so the machine is to be
/// switched off after this.
inline void AppendByHand(SimulatedPlatform::Simulation& _simulation, SimulatedPlatform::MachineNumber _machine,
                         std::string_view _installation, std::string_view _name, const std::vector<Bytes>& _records)
{
  using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  _simulation.AddProgram("ByHand", {});
  Platform::Port& port = _simulation.PortOf(_simulation.Launch(_machine, "ByHand", {}));
  Assert::IsTrue(port.OpenInstallation(TextBytes(_installation)).has_value());
  const auto store = port.OpenStore(_name);
  Assert::IsTrue(store.has_value());
  while (!std::holds_alternative<Platform::StoreOpened>(port.Wait(Platform::WAIT_FOREVER)))
  {
  }
  for (const Bytes& record : _records)
  {
    Assert::IsTrue(port.Append(*store, record).has_value());
  }
  Assert::IsTrue(port.Flush(*store).has_value());
  Assert::IsTrue(std::holds_alternative<Platform::StoreDurable>(port.Wait(Platform::WAIT_FOREVER)));
}

} // namespace Neuron::ObjectStoreCoreTests
