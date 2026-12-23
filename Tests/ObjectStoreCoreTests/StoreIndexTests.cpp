// Tests/ObjectStoreCoreTests/StoreIndexTests.cpp
#include "pch.h"
#include "ObjectStoreCore/StoreIndex.h"
#include "Tests/ObjectStoreCoreTests/StoreFixtures.h"

#include <cstdint>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ObjectStoreCoreTests
{
namespace
{

using ObjectStoreCore::StoreFault;
using ObjectStoreCore::StoreIndex;

void RequireTaken(StoreIndex& _index, const Bytes& _record)
{
  Assert::IsTrue(_index.TakeRecord(_record).has_value());
}

void RequireFault(StoreFault _fault, StoreIndex& _index, const Bytes& _record)
{
  const auto taken = _index.TakeRecord(_record);
  Assert::IsFalse(taken.has_value(), L"the record was taken");
  Assert::AreEqual(static_cast<std::uint32_t>(_fault), static_cast<std::uint32_t>(taken.error()));
}

/// An item of three pieces, the last of one byte.
/// The index reads nothing of a component, so its tests of pieces use one: a chunk is never this large (ADR-049).
[[nodiscard]] Hash256 ComponentName(const Bytes& _item)
{
  return Encoding::NameOfItem(Encoding::ItemKind::Component, _item);
}

[[nodiscard]] Bytes LargeItem(std::uint8_t _byte)
{
  return Bytes((2 * Encoding::ITEM_PIECE_BYTES_MAX) + 1, _byte);
}

[[nodiscard]] std::vector<Bytes> Pieces(const Bytes& _item)
{
  const auto pieces = Encoding::WriteItem(Encoding::ItemKind::Component, _item);
  Assert::IsTrue(pieces.has_value() && !pieces->empty());
  return *pieces;
}

[[nodiscard]] Bytes KeptValueRecord(std::uint8_t _name, std::optional<Bytes> _value)
{
  return Written(Encoding::WriteStoreRecord(Encoding::StoreCommit{
    .entries = {Encoding::KeptValueEntry{.service = Encoding::KeepingService::Runtime, .name = Name(_name), .value = std::move(_value)}}}));
}

} // namespace

TEST_CLASS(StoreIndexTests)
{
public:
  TEST_METHOD(AnItemIsHereOnceItsLastPieceIs)
  {
    StoreIndex index;
    const Bytes item = LargeItem(0x5A);
    const auto pieces = Pieces(item);
    Assert::AreEqual(std::size_t{3}, pieces.size());
    RequireTaken(index, pieces[0]);
    RequireTaken(index, pieces[1]);
    Assert::IsNull(index.FindItem(Encoding::ItemKind::Component, ComponentName(item)));
    RequireTaken(index, pieces[2]);
    Assert::IsTrue(ItemIn(pieces, index, Encoding::ItemKind::Component, ComponentName(item)) == item);
    Assert::IsNull(index.FindItem(Encoding::ItemKind::Manifest, ComponentName(item)));
  }

  TEST_METHOD(AnItemThatACrashCutOffIsNotHere)
  {
    StoreIndex index;
    const Bytes cutOff = LargeItem(0x5A);
    const Bytes next = TextBytes("next");
    RequireTaken(index, Pieces(cutOff)[0]);
    RequireTaken(index, Pieces(next)[0]);
    Assert::IsNotNull(index.FindItem(Encoding::ItemKind::Component, ComponentName(next)));
    RequireTaken(index, Pieces(cutOff)[0]);
    RequireTaken(index, KeptValueRecord(0x01, Bytes{1}));
    // Its next piece can only have been written by the process that wrote the first, right after it.
    RequireFault(StoreFault::PieceOutOfPlace, index, Pieces(cutOff)[1]);
  }

  TEST_METHOD(APieceOfAnotherItemDoesNotFollow)
  {
    StoreIndex index;
    const auto pieces = Pieces(LargeItem(0x5A));
    RequireTaken(index, pieces[0]);
    RequireFault(StoreFault::PieceOutOfPlace, index, pieces[2]);
  }

  TEST_METHOD(ARecordOfAnotherVersionIsNotTaken)
  {
    StoreIndex index;
    Bytes record = KeptValueRecord(0x01, Bytes{1});
    record[0] = 0x7F;
    RequireFault(StoreFault::UnsupportedVersion, index, record);
    record = KeptValueRecord(0x01, Bytes{1});
    record.push_back(0);
    RequireFault(StoreFault::Unreadable, index, record);
  }

  TEST_METHOD(TheLastValueStands)
  {
    StoreIndex index;
    RequireTaken(index, KeptValueRecord(0x01, Bytes{1}));
    RequireTaken(index, KeptValueRecord(0x01, Bytes{2, 3}));
    Assert::IsTrue(*index.FindKeptValue(Encoding::KeepingService::Runtime, Name(0x01)) == Bytes{2, 3});
    Assert::IsNull(index.FindKeptValue(Encoding::KeepingService::Broker, Name(0x01)), L"a service saw another's value");
    RequireTaken(index, KeptValueRecord(0x01, {}));
    Assert::IsNull(index.FindKeptValue(Encoding::KeepingService::Runtime, Name(0x01)));
  }

  TEST_METHOD(ADropIsReadAgain)
  {
    const auto record = [](const Encoding::StoreCommit& _commit) { return Written(Encoding::WriteStoreRecord(_commit)); };
    const Bytes inception = Inception();
    const Bytes event = KeyEventAfter({KeyEventName(inception)}, 1'000);
    StoreIndex index;
    // Dropped, taken again and dropped again, as a run may leave them.
    RequireTaken(index, record(KeyEventAlone(inception)));
    for (int round = 0; round < 2; ++round)
    {
      RequireTaken(index, record(KeyEventAlone(event)));
      Assert::IsTrue(index.HoldsRecord(KeyEventName(event)));
      RequireTaken(index, record(DropOf({KeyEventName(event)})));
      Assert::IsFalse(index.HoldsRecord(KeyEventName(event)));
    }
    Assert::AreEqual(std::size_t{1}, index.KeyEvents().size());
  }

  TEST_METHOD(WhatIsDroppedMakesRoom)
  {
    const Bytes inception = Inception();
    StoreIndex index;
    RequireTaken(index, Written(Encoding::WriteStoreRecord(KeyEventAlone(inception))));
    Assert::IsFalse(index.HasRoomFor(ObjectStoreCore::HELD_BYTES_MAX));
    RequireTaken(index, Written(Encoding::WriteStoreRecord(DropOf({KeyEventName(inception)}))));
    Assert::IsTrue(index.HasRoomFor(ObjectStoreCore::HELD_BYTES_MAX));
  }

  TEST_METHOD(ItHoldsNoMoreThanItMay)
  {
    StoreIndex index;
    Assert::IsTrue(index.HasRoomFor(ObjectStoreCore::HELD_BYTES_MAX));
    RequireTaken(index, KeptValueRecord(0x01, Bytes(100, 1)));
    Assert::IsTrue(index.HasRoomFor(ObjectStoreCore::HELD_BYTES_MAX - 100));
    Assert::IsFalse(index.HasRoomFor(ObjectStoreCore::HELD_BYTES_MAX - 99));
    RequireTaken(index, KeptValueRecord(0x01, Bytes(1, 1)));
    Assert::IsTrue(index.HasRoomFor(ObjectStoreCore::HELD_BYTES_MAX - 1));
    RequireTaken(index, KeptValueRecord(0x01, {}));
    Assert::IsTrue(index.HasRoomFor(ObjectStoreCore::HELD_BYTES_MAX));
  }
};

} // namespace Neuron::ObjectStoreCoreTests
