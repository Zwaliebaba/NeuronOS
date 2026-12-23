// Tests/ObjectStoreCoreTests/ItemReadingTests.cpp
#include "pch.h"
#include "ObjectStoreCore/ItemReading.h"
#include "Tests/ObjectStoreCoreTests/StoreFixtures.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ObjectStoreCoreTests
{
namespace
{

using ObjectStoreCore::HeldItem;
using ObjectStoreCore::ItemReading;
using ObjectStoreCore::StoreFault;

constexpr auto KIND = Encoding::ItemKind::Component;
constexpr auto PIECE = static_cast<std::uint32_t>(Encoding::ITEM_PIECE_BYTES_MAX);

/// An item of two whole pieces and one of three bytes, stored from record 5 on.
struct ThreePieces
{
  ThreePieces()
    : bytes((std::size_t{2} * PIECE) + 3)
  {
    for (std::size_t place = 0; place != bytes.size(); ++place)
    {
      bytes[place] = static_cast<std::uint8_t>(place ^ (place >> 8u) ^ (place >> 16u));
    }
    const auto written = Encoding::WriteItem(KIND, bytes);
    Assert::IsTrue(written.has_value() && written->size() == 3);
    records = *written;
    item = {.firstRecord = 5, .itemBytes = static_cast<std::uint32_t>(bytes.size())};
  }

  Bytes bytes;
  std::vector<Bytes> records;
  HeldItem item;
};

} // namespace

TEST_CLASS(ItemReadingTests)
{
public:
  TEST_METHOD(APartIsReadFromTheRecordsItIsIn)
  {
    const ThreePieces stored;
    struct Case
    {
      std::uint32_t offsetBytes;
      std::uint32_t sizeBytes;
      std::uint64_t firstRecord;
      std::size_t recordCount;
    };
    const std::array cases{Case{0, 1, 5, 1},         Case{0, PIECE, 5, 1},           Case{0, PIECE + 1, 5, 2},
                           Case{PIECE - 1, 2, 5, 2}, Case{PIECE, 1, 6, 1},           Case{(2 * PIECE) - 1, 1, 6, 1},
                           Case{2 * PIECE, 3, 7, 1}, Case{(2 * PIECE) + 2, 1, 7, 1}, Case{1, (2 * PIECE) + 1, 5, 3}};
    for (const Case& one : cases)
    {
      ItemReading reading;
      Assert::IsTrue(reading.FindPart(KIND, Name(1), stored.item, one.offsetBytes, one.sizeBytes) == nullptr);
      std::size_t recordCount = 0;
      while (const auto record = reading.NextRecord())
      {
        Assert::IsTrue(reading.IsLacking());
        Assert::AreEqual(one.firstRecord + recordCount, *record);
        reading.NoteAsked();
        Assert::IsTrue(reading.Take(*record, stored.records[static_cast<std::size_t>(*record - 5)]).has_value());
        ++recordCount;
      }
      Assert::AreEqual(one.recordCount, recordCount);
      Assert::IsFalse(reading.IsLacking());
      const Bytes* part = reading.FindPart(KIND, Name(1), stored.item, one.offsetBytes, one.sizeBytes);
      Assert::IsTrue(part != nullptr && std::ranges::equal(*part, std::span(stored.bytes).subspan(one.offsetBytes, one.sizeBytes)));
    }
  }

  TEST_METHOD(ARecordThatTwoPartsAreInIsReadOnce)
  {
    const ThreePieces stored;
    ItemReading reading;
    static_cast<void>(reading.FindPart(KIND, Name(1), stored.item, 10, 5));
    static_cast<void>(reading.FindPart(KIND, Name(1), stored.item, 100, 5));
    static_cast<void>(reading.FindPart(KIND, Name(1), stored.item, 10, 5)); // the same again
    Assert::IsTrue(reading.NextRecord() == std::optional<std::uint64_t>(5));
    reading.NoteAsked();
    Assert::IsFalse(reading.NextRecord().has_value());
    Assert::IsTrue(reading.IsLacking(), L"what was asked for has not come yet");
    // One that nobody waits for, and the same one twice, change nothing.
    Assert::IsTrue(reading.Take(9, stored.records[1]).has_value());
    Assert::IsTrue(reading.Take(5, stored.records[0]).has_value() && reading.Take(5, stored.records[0]).has_value());
    Assert::IsFalse(reading.IsLacking());
    const Bytes* second = reading.FindPart(KIND, Name(1), stored.item, 100, 5);
    Assert::IsTrue(second != nullptr && std::ranges::equal(*second, std::span(stored.bytes).subspan(100, 5)));
  }

  TEST_METHOD(ARecordThatIsNotTheItemsIsNotTaken)
  {
    const ThreePieces stored;
    const Bytes other = TextBytes("another item");
    const Bytes commit = Written(Encoding::WriteStoreRecord(KeyEventAlone(Inception())));
    for (const Bytes& record : {stored.records[1], stored.records[2], Written(Encoding::WriteItem(KIND, other)->front()),
                                Written(Encoding::WriteItem(Encoding::ItemKind::Manifest, stored.bytes)->front()), commit, Bytes{1, 2}})
    {
      ItemReading reading;
      static_cast<void>(reading.FindPart(KIND, Name(1), stored.item, 0, 1));
      const auto taken = reading.Take(5, record);
      Assert::IsTrue(!taken.has_value() && taken.error() == StoreFault::Unreadable);
    }
  }
};

} // namespace Neuron::ObjectStoreCoreTests
