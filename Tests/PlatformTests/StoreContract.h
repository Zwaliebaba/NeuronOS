// Tests/PlatformTests/StoreContract.h
//
// What the contract says of reading a record back and of removing a store (ADR-112, ADR-113), written once and held
// against every port: StoreTests.cpp runs it on the port of the machine, and Tests/SimulatedPlatformTests on the simulated
// one. A World is where a port runs, and gives:
//   Port()                         the port of the process that has the installation open;
//   StartAgain()                   that process ends and another takes its place, so Port() is another port;
//   Damage(name, number, place)    harms a record of an open store on the disk. It is the record with that number from 0.
#pragma once

#include "CppUnitTest.h"

#include "Platform/Port.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace Neuron::PlatformTests::StoreContract
{

using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;

// Far longer than any of this takes: a store that has not answered by then will not.
inline constexpr std::uint64_t ANSWER_WAIT_NANOSECONDS = 30'000'000'000;
inline constexpr std::uint64_t QUIET_WAIT_NANOSECONDS = 100'000'000;

struct Kept
{
  Platform::RecordPlace place{};
  std::string bytes;

  bool operator==(const Kept&) const = default;
};

struct OpenStore
{
  Platform::StoreId id{};
  std::vector<Kept> records;
};

inline std::span<const std::uint8_t> BytesOf(std::string_view _text)
{
  return {reinterpret_cast<const std::uint8_t*>(_text.data()), _text.size()};
}

/// The next event, which is to be an E. What it carries is copied before it is gone.
template <typename E> E Expect(Platform::Port& _port)
{
  const Platform::Event event = _port.Wait(_port.MonotonicNanoseconds() + ANSWER_WAIT_NANOSECONDS);
  Assert::IsTrue(std::holds_alternative<E>(event), std::format(L"another event came: number {}", event.index()).c_str());
  return std::get<E>(event);
}

inline Kept ExpectRecord(Platform::Port& _port, Platform::StoreId _store)
{
  const auto read = Expect<Platform::RecordRead>(_port);
  Assert::IsTrue(read.store == _store);
  return {read.place, std::string(read.bytes.begin(), read.bytes.end())};
}

inline void ExpectQuiet(Platform::Port& _port)
{
  Assert::IsTrue(std::holds_alternative<Platform::TimedOut>(_port.Wait(_port.MonotonicNanoseconds() + QUIET_WAIT_NANOSECONDS)));
}

bool IsFault(const auto& _result, Platform::PortFault _fault)
{
  return !_result.has_value() && _result.error() == _fault;
}

inline OpenStore Open(Platform::Port& _port, std::string_view _name)
{
  const auto id = _port.OpenStore(_name);
  Assert::IsTrue(id.has_value());
  OpenStore store{.id = id.value_or(Platform::StoreId{}), .records = {}};
  for (;;)
  {
    const Platform::Event event = _port.Wait(_port.MonotonicNanoseconds() + ANSWER_WAIT_NANOSECONDS);
    if (const auto* read = std::get_if<Platform::RecordRead>(&event))
    {
      store.records.push_back({read->place, std::string(read->bytes.begin(), read->bytes.end())});
      continue;
    }
    const auto* opened = std::get_if<Platform::StoreOpened>(&event);
    Assert::IsTrue(opened != nullptr && opened->store == store.id && opened->recordCount == store.records.size(),
                   L"the store did not open");
    return store;
  }
}

inline void ExpectFailure(Platform::Port& _port, std::string_view _name, Platform::PortFault _fault)
{
  const auto id = _port.OpenStore(_name);
  Assert::IsTrue(id.has_value());
  for (;;)
  {
    // The records before the damage may come first. Nobody may act on them, because the store never opens.
    const Platform::Event event = _port.Wait(_port.MonotonicNanoseconds() + ANSWER_WAIT_NANOSECONDS);
    if (std::holds_alternative<Platform::RecordRead>(event))
      continue;
    const auto* failed = std::get_if<Platform::StoreFailed>(&event);
    Assert::IsTrue(failed != nullptr && failed->store == id && failed->fault == _fault, L"the store was not refused");
    return;
  }
}

inline void Append(Platform::Port& _port, OpenStore& _store, std::string_view _bytes)
{
  const auto place = _port.Append(_store.id, BytesOf(_bytes));
  Assert::IsTrue(place.has_value());
  _store.records.push_back({place.value_or(Platform::RecordPlace{}), std::string(_bytes)});
}

inline void MakeDurable(Platform::Port& _port, const OpenStore& _store)
{
  Assert::IsTrue(_port.Flush(_store.id).has_value());
  Assert::AreEqual<std::uint64_t>(_store.records.size(), Expect<Platform::StoreDurable>(_port).recordCount);
}

inline void Remove(Platform::Port& _port, std::string_view _name)
{
  const auto id = _port.RemoveStore(_name);
  Assert::IsTrue(id.has_value());
  Assert::IsTrue(Expect<Platform::StoreRemoved>(_port).store == id);
}

/// A record comes back by its place, in any order, durable or not, and also after the store was opened again.
template <typename World> void RecordsAreReadBackByTheirPlaces(World& _world)
{
  OpenStore store = Open(_world.Port(), "chunks");
  for (const std::string& bytes : {std::string("first"), std::string(), std::string("a\0b", 3),
                                   std::string(Platform::STORE_RECORD_BYTES_MAX, 'x'), std::string("last")})
    Append(_world.Port(), store, bytes);
  const auto readAll = [&]
  {
    Platform::Port& port = _world.Port();
    // Backwards, and one of them twice. The answers come in the order of the questions.
    for (std::size_t index = store.records.size(); index-- > 0;)
      Assert::IsTrue(port.ReadRecord(store.id, store.records[index].place).has_value());
    Assert::IsTrue(port.ReadRecord(store.id, store.records[2].place).has_value());
    for (std::size_t index = store.records.size(); index-- > 0;)
      Assert::IsTrue(ExpectRecord(port, store.id) == store.records[index]);
    Assert::IsTrue(ExpectRecord(port, store.id) == store.records[2]);
  };
  readAll();
  MakeDurable(_world.Port(), store);
  readAll();
  _world.Port().CloseStore(store.id);
  for (int round = 0; round < 2; ++round)
  {
    const OpenStore again = Open(_world.Port(), "chunks");
    Assert::IsTrue(store.records == again.records, L"a record has another place now");
    store.id = again.id;
    readAll();
    _world.StartAgain();
  }
}

template <typename World> void OnlyAPlaceInAnOpenStoreIsRead(World& _world)
{
  Platform::Port& port = _world.Port();
  const auto opening = port.OpenStore("chunks");
  Assert::IsTrue(opening.has_value());
  Assert::IsTrue(IsFault(port.ReadRecord(*opening, Platform::RecordPlace{1}), Platform::PortFault::Invalid));
  Assert::IsTrue(Expect<Platform::StoreOpened>(port).store == *opening);
  OpenStore store{.id = *opening, .records = {}};
  constexpr std::uint64_t LARGEST = std::numeric_limits<std::uint64_t>::max();
  for (const std::uint64_t place : {std::uint64_t{0}, LARGEST})
    Assert::IsTrue(IsFault(port.ReadRecord(store.id, Platform::RecordPlace{place}), Platform::PortFault::Invalid));
  Append(port, store, "only");
  for (const std::uint64_t place : {std::uint64_t{0}, LARGEST})
    Assert::IsTrue(IsFault(port.ReadRecord(store.id, Platform::RecordPlace{place}), Platform::PortFault::Invalid));

  // Nothing is given before the next Wait, so this many are on their way at once whatever the disk does.
  for (std::size_t count = 0; count < Platform::STORE_READ_COUNT_MAX; ++count)
    Assert::IsTrue(port.ReadRecord(store.id, store.records[0].place).has_value());
  Assert::IsTrue(IsFault(port.ReadRecord(store.id, store.records[0].place), Platform::PortFault::Full));
  Assert::IsTrue(ExpectRecord(port, store.id) == store.records[0]);
  Assert::IsTrue(port.ReadRecord(store.id, store.records[0].place).has_value());
  for (std::size_t count = 0; count < Platform::STORE_READ_COUNT_MAX; ++count)
    Assert::IsTrue(ExpectRecord(port, store.id) == store.records[0]);

  // What was asked of a store that is closed is not heard of again.
  Assert::IsTrue(port.ReadRecord(store.id, store.records[0].place).has_value());
  port.CloseStore(store.id);
  Assert::IsTrue(IsFault(port.ReadRecord(store.id, store.records[0].place), Platform::PortFault::Invalid));
  ExpectQuiet(port);
}

/// A damaged record is refused alone while its store is open. The store does not open again, however often it is tried,
/// until it is removed.
template <typename World> void ADamagedRecordIsRefusedAndSoIsItsStore(World& _world)
{
  {
    Platform::Port& port = _world.Port();
    OpenStore store = Open(port, "chunks");
    for (const std::string_view bytes : {"one", "two", "three"})
      Append(port, store, bytes);
    MakeDurable(port, store);
    Append(port, store, "four"); // so that the store has written since it said so
    MakeDurable(port, store);
    _world.Damage("chunks", 1, store.records[1].place);
    Assert::IsTrue(port.ReadRecord(store.id, store.records[1].place).has_value());
    const auto refused = Expect<Platform::RecordRefused>(port);
    Assert::IsTrue(refused.store == store.id && refused.place == store.records[1].place && refused.fault == Platform::PortFault::Damaged);
    Assert::IsTrue(port.ReadRecord(store.id, store.records[2].place).has_value());
    Assert::IsTrue(ExpectRecord(port, store.id) == store.records[2]);
    Append(port, store, "five");
    MakeDurable(port, store);
    port.CloseStore(store.id);
    ExpectFailure(port, "chunks", Platform::PortFault::Damaged);
  }
  _world.StartAgain();
  Platform::Port& port = _world.Port();
  ExpectFailure(port, "chunks", Platform::PortFault::Damaged);
  ExpectFailure(port, "chunks", Platform::PortFault::Damaged);
  Assert::IsTrue(Open(port, "other").records.empty());
  Remove(port, "chunks");
  Assert::IsTrue(Open(port, "chunks").records.empty());
}

template <typename World> void ARemovedStoreIsGoneAndItsNameIsFree(World& _world)
{
  {
    Platform::Port& port = _world.Port();
    OpenStore store = Open(port, "chunks");
    OpenStore other = Open(port, "Chunks");
    for (const std::string_view bytes : {"one", "two"})
      Append(port, store, bytes);
    MakeDurable(port, store);
    Append(port, other, "kept");
    MakeDurable(port, other);

    for (const std::string_view name : {std::string_view(""), std::string_view("a.b"), std::string_view("chunks")})
      Assert::IsTrue(IsFault(port.RemoveStore(name), Platform::PortFault::Invalid));
    port.CloseStore(store.id);
    const auto removing = port.RemoveStore("chunks");
    Assert::IsTrue(removing.has_value());
    // Until it is said to be gone its name is taken, and its number names no store that is open.
    Assert::IsTrue(IsFault(port.OpenStore("chunks"), Platform::PortFault::Invalid));
    Assert::IsTrue(IsFault(port.Append(*removing, BytesOf("x")), Platform::PortFault::Invalid));
    Assert::IsTrue(IsFault(port.Flush(*removing), Platform::PortFault::Invalid));
    Assert::IsTrue(Expect<Platform::StoreRemoved>(port).store == *removing);

    store = Open(port, "chunks");
    Assert::IsTrue(store.records.empty());
    Append(port, store, "new");
    MakeDurable(port, store);
  }
  _world.StartAgain();
  Platform::Port& port = _world.Port();
  const auto textOf = [](const OpenStore& _store) { return _store.records.empty() ? std::string() : _store.records.front().bytes; };
  const OpenStore again = Open(port, "chunks");
  Assert::IsTrue(again.records.size() == 1 && textOf(again) == "new");
  const OpenStore other = Open(port, "Chunks");
  Assert::IsTrue(other.records.size() == 1 && textOf(other) == "kept");

  // One that never was is removed as well, and so is one that was removed.
  Remove(port, "never");
  Remove(port, "never");
  port.CloseStore(other.id);
  Remove(port, "Chunks");
  _world.StartAgain();
  Remove(_world.Port(), "Chunks");
  Assert::IsTrue(Open(_world.Port(), "Chunks").records.empty());
}

/// Whoever stops a removal, or stops listening to it, finds the store whole or gone.
template <typename World> void ARemovalNobodyWaitsForLeavesTheStoreWholeOrGone(World& _world)
{
  const std::array<std::string_view, 3> records{"one", "two", "three"};
  for (int round = 0; round < 10; ++round)
  {
    Platform::Port& port = _world.Port();
    OpenStore store = Open(port, "chunks");
    if (store.records.empty())
    {
      for (const std::string_view bytes : records)
        Append(port, store, bytes);
      MakeDurable(port, store);
    }
    Assert::AreEqual(records.size(), store.records.size(), L"part of a removed store is left");
    for (std::size_t index = 0; index < records.size(); ++index)
      Assert::IsTrue(store.records[index].bytes == records[index]);
    port.CloseStore(store.id);
    const auto removing = port.RemoveStore("chunks");
    Assert::IsTrue(removing.has_value());
    if (round % 2 == 0)
    {
      _world.StartAgain();
      continue;
    }
    port.CloseStore(*removing);
    ExpectQuiet(port);
  }
}

} // namespace Neuron::PlatformTests::StoreContract
