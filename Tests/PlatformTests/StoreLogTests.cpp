// Tests/PlatformTests/StoreLogTests.cpp
//
// A store's records and the order they are made durable in, on a simulated disk that loses what was never flushed
// (ADR-025, ADR-035). The port's own file, and a real process stopped while it writes, are in StoreTests.cpp.
#include "pch.h"

#include "Platform/Crc32c.h"
#include "Platform/Port.h"
#include "Platform/StoreLog.h"
#include "Tests/PlatformTests/SimulatedDisk.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <numeric>
#include <random>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::PlatformTests
{

namespace
{

using Record = std::vector<std::uint8_t>;

std::span<const std::uint8_t> Bytes(std::string_view _text)
{
  return {reinterpret_cast<const std::uint8_t*>(_text.data()), _text.size()};
}

Record Framed(std::span<const std::uint8_t> _bytes)
{
  Record framed(Platform::STORE_RECORD_HEADER_BYTES);
  framed.insert(framed.end(), _bytes.begin(), _bytes.end());
  Platform::FrameRecord(framed);
  return framed;
}

/// Where a record of a store of these begins, or where the last ends.
std::size_t OffsetOf(const std::vector<Record>& _records, std::size_t _index)
{
  std::size_t offset = Platform::STORE_RECORDS_OFFSET;
  for (std::size_t index = 0; index < _index; ++index)
    offset += Platform::STORE_RECORD_HEADER_BYTES + _records[index].size();
  return offset;
}

/// A store's file: its first pages, with a mark that so many of its records are durable, then each record.
std::vector<std::uint8_t> FileOf(const std::vector<Record>& _records, std::size_t _durableCount = 0)
{
  std::vector<std::uint8_t> file = Platform::EmptyStoreFile();
  const auto mark = Platform::DurableMark(OffsetOf(_records, _durableCount), _durableCount);
  std::ranges::copy(mark, file.begin() + static_cast<std::ptrdiff_t>(Platform::STORE_DURABLE_MARK_OFFSETS[1]));
  for (const Record& record : _records)
  {
    const Record framed = Framed(record);
    file.insert(file.end(), framed.begin(), framed.end());
  }
  return file;
}

struct Opened
{
  std::vector<Record> records;
  std::uint64_t cutBytes = 0;
};

/// Opens a store as the port does, or says what went wrong.
std::expected<Opened, Platform::PortFault> ReadAll(Platform::StoreLog& _log)
{
  if (const auto begun = _log.Begin(); !begun)
    return std::unexpected(begun.error());
  Opened opened;
  for (;;)
  {
    Record record;
    const auto read = _log.ReadRecord(record);
    if (!read)
      return std::unexpected(read.error());
    if (!read->has_value())
      break;
    Assert::AreEqual(record.size(), **read);
    opened.records.push_back(std::move(record));
  }
  const auto cut = _log.FinishReading();
  if (!cut)
    return std::unexpected(cut.error());
  opened.cutBytes = *cut;
  return opened;
}

/// Opens a store that must open.
Opened OpenWhole(Platform::StoreLog& _log)
{
  auto opened = ReadAll(_log);
  Assert::IsTrue(opened.has_value());
  return std::move(opened).value_or(Opened{});
}

bool IsFault(const auto& _result, Platform::PortFault _fault)
{
  return !_result.has_value() && _result.error() == _fault;
}

/// A file that is refused as damaged, and left as it is.
void ExpectRefused(const std::vector<std::uint8_t>& _file)
{
  SimulatedDisk disk(1);
  disk.Bytes() = _file;
  disk.MakeDurable();
  Platform::StoreLog log(disk);
  Assert::IsTrue(IsFault(ReadAll(log), Platform::PortFault::Damaged));
  Assert::IsTrue(_file == disk.Bytes());
}

} // namespace

TEST_CLASS(StoreLogTests)
{
public:
  TEST_METHOD(Crc32cGivesThePublishedAnswers)
  {
    // The check value of the CRC catalogs, and the examples of RFC 3720, appendix B.4.
    Assert::AreEqual<std::uint32_t>(0xE306'9283u, Platform::Crc32c(0, Bytes("123456789")));
    std::array<std::uint8_t, 32> bytes{};
    Assert::AreEqual<std::uint32_t>(0x8A91'36AAu, Platform::Crc32c(0, bytes));
    bytes.fill(0xFF);
    Assert::AreEqual<std::uint32_t>(0x62A8'AB43u, Platform::Crc32c(0, bytes));
    std::iota(bytes.begin(), bytes.end(), std::uint8_t{0});
    Assert::AreEqual<std::uint32_t>(0x46DD'794Eu, Platform::Crc32c(0, bytes));
    std::ranges::reverse(bytes);
    Assert::AreEqual<std::uint32_t>(0x113F'DB5Cu, Platform::Crc32c(0, bytes));
    Assert::AreEqual<std::uint32_t>(0u, Platform::Crc32c(0, {}));
    // In two parts it is the same as in one.
    Assert::AreEqual<std::uint32_t>(0xE306'9283u, Platform::Crc32c(Platform::Crc32c(0, Bytes("1234")), Bytes("56789")));
  }

  TEST_METHOD(ARecordIsFramedAsTheAdrSays)
  {
    const Record framed = Framed(Bytes("abc"));
    const std::array<std::uint8_t, 7> covered{3, 0, 0, 0, 'a', 'b', 'c'};
    const std::uint32_t crc = Platform::Crc32c(0, covered);
    const Record expected{3,
                          0,
                          0,
                          0,
                          static_cast<std::uint8_t>(crc),
                          static_cast<std::uint8_t>(crc >> 8u),
                          static_cast<std::uint8_t>(crc >> 16u),
                          static_cast<std::uint8_t>(crc >> 24u),
                          'a',
                          'b',
                          'c'};
    Assert::IsTrue(expected == framed);
  }

  TEST_METHOD(ANewStoreIsEmptyAndDurable)
  {
    SimulatedDisk disk(1);
    Platform::StoreLog log(disk);
    const Opened opened = OpenWhole(log);
    Assert::IsTrue(opened.records.empty());
    Assert::AreEqual<std::uint64_t>(0u, opened.cutBytes);
    disk.Crash();
    Assert::IsTrue(FileOf({}) == disk.Bytes());
  }

  TEST_METHOD(AStoreCutAnywhereKeepsEveryWholeRecordBeforeTheCut)
  {
    const std::vector<Record> records{{1, 2, 3}, {}, Record(40, 7), {9}};
    const std::vector<std::uint8_t> file = FileOf(records);
    for (std::size_t sizeBytes = OffsetOf(records, 0); sizeBytes <= file.size(); ++sizeBytes)
    {
      std::size_t whole = 0;
      while (whole < records.size() && OffsetOf(records, whole + 1) <= sizeBytes)
        ++whole;

      SimulatedDisk disk(1);
      disk.Bytes().assign(file.begin(), file.begin() + static_cast<std::ptrdiff_t>(sizeBytes));
      disk.MakeDurable();
      Platform::StoreLog log(disk);
      const Opened opened = OpenWhole(log);
      Assert::IsTrue(std::ranges::equal(opened.records, std::span(records).first(whole)));
      Assert::AreEqual<std::uint64_t>(sizeBytes - OffsetOf(records, whole), opened.cutBytes);
      Assert::AreEqual(OffsetOf(records, whole), disk.Bytes().size());
    }
  }

  TEST_METHOD(AStoreWhoseMakingWasCutShortIsMadeAgain)
  {
    const std::vector<std::uint8_t> empty = Platform::EmptyStoreFile();
    for (std::size_t sizeBytes = 0; sizeBytes <= empty.size(); sizeBytes += 7)
    {
      SimulatedDisk disk(1);
      disk.Bytes().assign(empty.begin(), empty.begin() + static_cast<std::ptrdiff_t>(sizeBytes));
      for (std::size_t index = 0; index < sizeBytes; index += 3)
        disk.Bytes()[index] = 0;
      disk.MakeDurable();
      Platform::StoreLog log(disk);
      Assert::IsTrue(OpenWhole(log).records.empty());
      Assert::IsTrue(empty == disk.Bytes());
    }
  }

  TEST_METHOD(DamageToADurableRecordIsRefusedAndChangesNothing)
  {
    // Every byte of the records that a mark calls durable, one at a time, and every length that leaves out part of them.
    const std::vector<Record> records{{1, 2, 3}, {}, {4, 5, 6, 7}, {8}};
    constexpr std::size_t DURABLE_COUNT = 3;
    const std::vector<std::uint8_t> file = FileOf(records, DURABLE_COUNT);
    for (std::size_t index = OffsetOf(records, 0); index < OffsetOf(records, DURABLE_COUNT); ++index)
    {
      std::vector<std::uint8_t> damaged = file;
      damaged[index] ^= 0x10u;
      ExpectRefused(damaged);
      ExpectRefused({file.begin(), file.begin() + static_cast<std::ptrdiff_t>(index)});
      SimulatedDisk disk(1);
      disk.Bytes() = file;
      disk.LosePage(index);
      Platform::StoreLog log(disk);
      Assert::IsTrue(IsFault(ReadAll(log), Platform::PortFault::Damaged));
    }
  }

  TEST_METHOD(ADamagedByteThatWasNotMarkedDurableEndsTheStoreAtItsRecord)
  {
    const std::vector<Record> records{{1, 2, 3}, {4, 5, 6, 7}, {8}};
    const std::vector<std::uint8_t> file = FileOf(records, 1);
    for (std::size_t index = OffsetOf(records, 1); index < OffsetOf(records, 2); ++index)
    {
      SimulatedDisk disk(1);
      disk.Bytes() = file;
      disk.Bytes()[index] ^= 0x10u;
      disk.MakeDurable();
      Platform::StoreLog log(disk);
      const Opened opened = OpenWhole(log);
      Assert::AreEqual<std::size_t>(1u, opened.records.size());
      Assert::AreEqual<std::uint64_t>(file.size() - OffsetOf(records, 1), opened.cutBytes);
    }
  }

  TEST_METHOD(APageTheDiskLostIsACrashsAfterTheMarkAndDamageBeforeIt)
  {
    // A write that lost its power can leave a sector that no longer reads. That must not keep a store shut.
    const std::vector<Record> records{Record(Platform::STORE_PAGE_BYTES, 1), Record(Platform::STORE_PAGE_BYTES, 2), {3}};
    for (std::size_t durableCount = 0; durableCount <= 2; ++durableCount)
    {
      SimulatedDisk disk(1);
      disk.Bytes() = FileOf(records, durableCount);
      disk.MakeDurable();
      disk.LosePage(OffsetOf(records, 2) - 1);
      Platform::StoreLog log(disk);
      const auto opened = ReadAll(log);
      Assert::AreEqual(durableCount < 2, opened.has_value());
      if (opened)
        Assert::IsTrue(opened->records == std::vector<Record>{records[0]});
      else
        Assert::IsTrue(opened.error() == Platform::PortFault::Damaged);
    }
    for (const std::size_t mark : Platform::STORE_DURABLE_MARK_OFFSETS)
    {
      SimulatedDisk disk(1);
      disk.Bytes() = FileOf(records, 2);
      disk.MakeDurable();
      disk.LosePage(mark);
      Platform::StoreLog log(disk);
      Assert::AreEqual<std::size_t>(3u, OpenWhole(log).records.size());
    }
  }

  TEST_METHOD(OneHarmedMarkIsACrashsAndTwoAreDamage)
  {
    const std::vector<Record> records{{1, 2, 3}, {4}};
    std::vector<std::uint8_t> file = FileOf(records, 2);
    file[Platform::STORE_DURABLE_MARK_OFFSETS[1] + 3] ^= 1u;
    SimulatedDisk disk(1);
    disk.Bytes() = file;
    disk.MakeDurable();
    Platform::StoreLog log(disk);
    Assert::IsTrue(records == OpenWhole(log).records);
    file[Platform::STORE_DURABLE_MARK_OFFSETS[0] + 16] ^= 1u;
    ExpectRefused(file);
  }

  TEST_METHOD(AMarkThatNamesNoEndOfARecordIsDamage)
  {
    const std::vector<Record> records{{1, 2, 3}, {4, 5}, {6}};
    for (std::size_t endBytes = OffsetOf(records, 0) + 1; endBytes <= OffsetOf(records, 3) + 1; ++endBytes)
    {
      for (std::uint64_t count = 0; count <= 4; ++count)
      {
        std::vector<std::uint8_t> file = FileOf(records);
        std::ranges::copy(Platform::DurableMark(endBytes, count),
                          file.begin() + static_cast<std::ptrdiff_t>(Platform::STORE_DURABLE_MARK_OFFSETS[0]));
        if (count < 1 || count > 3 || OffsetOf(records, static_cast<std::size_t>(count)) != endBytes)
          ExpectRefused(file);
      }
    }
  }

  TEST_METHOD(ZerosAfterTheLastRecordAreNoRecord)
  {
    // What a file is long enough for and was never written reads as zeros.
    SimulatedDisk disk(1);
    disk.Bytes() = FileOf({{1}}, 1);
    disk.Bytes().resize(disk.Bytes().size() + 4096);
    disk.MakeDurable();
    Platform::StoreLog log(disk);
    const Opened opened = OpenWhole(log);
    Assert::AreEqual<std::size_t>(1u, opened.records.size());
    Assert::AreEqual<std::uint64_t>(4096u, opened.cutBytes);
  }

  TEST_METHOD(AFileOfAnotherKindOrVersionIsLeftAsItIs)
  {
    std::vector<std::uint8_t> otherVersion = FileOf({{1, 2, 3}});
    otherVersion[8] = 1;
    const std::vector<std::uint8_t> otherVersionEmpty(otherVersion.begin(), otherVersion.begin() + Platform::STORE_HEADER_BYTES);
    const auto text = Bytes("a file somebody else put here");
    for (const std::vector<std::uint8_t>& file :
         {otherVersion, otherVersionEmpty, std::vector<std::uint8_t>(text.begin(), text.end()), std::vector<std::uint8_t>{'N', 'O'},
          std::vector<std::uint8_t>(Platform::STORE_RECORDS_OFFSET + 1)})
    {
      ExpectRefused(file);
      SimulatedDisk disk(1);
      disk.Bytes() = file;
      Assert::IsTrue(IsFault(Platform::RemoveStoreFile(disk), Platform::PortFault::Damaged));
      Assert::IsTrue(file == disk.Bytes());
    }
  }

  TEST_METHOD(AFlushIsMarkedOnce)
  {
    SimulatedDisk disk(1);
    Platform::StoreLog log(disk);
    OpenWhole(log);
    const std::vector<std::uint8_t> empty = disk.Bytes();
    Assert::IsTrue(log.MarkDurable().has_value());
    Assert::IsTrue(empty == disk.Bytes());
    Assert::IsTrue(log.Append(Framed(Bytes("one")), 1).has_value() && log.MarkDurable().has_value());
    Assert::IsTrue(std::ranges::equal(empty, std::span(disk.Bytes()).first(empty.size()))); // not durable: not marked
    Assert::IsTrue(log.Flush().has_value() && log.MarkDurable().has_value());
    const std::vector<std::uint8_t> marked = disk.Bytes();
    Assert::IsTrue(FileOf({{'o', 'n', 'e'}}, 1) == marked);
    Assert::IsTrue(log.MarkDurable().has_value());
    Assert::IsTrue(marked == disk.Bytes());
  }

  TEST_METHOD(ARecordIsReadBackByWhereItBegins)
  {
    const std::vector<Record> records{{1, 2, 3}, {}, Record(100, 7)};
    SimulatedDisk disk(1);
    Platform::StoreLog log(disk);
    std::vector<std::uint8_t> bytes{42};
    Assert::IsTrue(IsFault(log.ReadBack(Platform::STORE_RECORDS_OFFSET, bytes), Platform::PortFault::Closed));
    OpenWhole(log);
    for (std::size_t index = 0; index < records.size(); ++index)
    {
      Assert::AreEqual<std::uint64_t>(OffsetOf(records, index), log.EndBytes());
      Assert::IsTrue(log.Append(Framed(records[index]), 1).has_value());
    }
    for (std::size_t index = records.size(); index-- > 0;)
    {
      bytes = {42};
      Assert::IsTrue(log.ReadBack(OffsetOf(records, index), bytes).has_value());
      Assert::IsTrue(bytes.front() == 42 && std::ranges::equal(std::span(bytes).subspan(1), records[index]));
    }
    bytes.clear();
    for (const std::uint64_t offset : {std::uint64_t{0}, std::uint64_t{Platform::STORE_RECORDS_OFFSET - 1}, log.EndBytes(), UINT64_MAX})
      Assert::IsTrue(IsFault(log.ReadBack(offset, bytes), Platform::PortFault::Invalid));
    Assert::IsTrue(IsFault(log.ReadBack(OffsetOf(records, 2) + 1, bytes), Platform::PortFault::Damaged));

    // Damage is refused, by the record that has it alone, and the store goes on.
    for (std::size_t index = OffsetOf(records, 2); index < OffsetOf(records, 3); ++index)
    {
      disk.Bytes()[index] ^= 0x04u;
      Assert::IsTrue(IsFault(log.ReadBack(OffsetOf(records, 2), bytes), Platform::PortFault::Damaged));
      disk.Bytes()[index] ^= 0x04u;
    }
    Assert::IsTrue(bytes.empty());
    Assert::IsTrue(log.ReadBack(OffsetOf(records, 0), bytes).has_value() && bytes == records[0]);
    Assert::IsTrue(log.Append(Framed(Bytes("more")), 1).has_value() && log.Flush().has_value());
  }

  TEST_METHOD(ACrashWhileAStoreIsRemovedLeavesItWholeOrGone)
  {
    const std::vector<Record> records{{1, 2, 3}, Record(6000, 7), {9}};
    bool wasWhole = false;
    bool wasGone = false;
    for (std::uint32_t seed = 0; seed < 600; ++seed)
    {
      SimulatedDisk disk(seed);
      disk.Bytes() = FileOf(records, records.size());
      disk.MakeDurable();
      // Four calls remove it. Then it is made again, which can be stopped too, and removed once more.
      disk.FailAfter(seed % 6);
      const bool isRemoved = Platform::RemoveStoreFile(disk).has_value();
      Assert::AreEqual(seed % 6 >= 4, isRemoved);
      disk.Crash();
      disk.FailAfter(seed / 6 % 6);
      Platform::StoreLog first(disk);
      const bool isOpen = ReadAll(first).has_value();
      disk.Crash();
      Platform::StoreLog log(disk);
      const Opened opened = OpenWhole(log);
      const bool isWhole = opened.records == records;
      Assert::IsTrue(isWhole || opened.records.empty());
      Assert::IsFalse(isWhole && isRemoved);
      wasWhole = wasWhole || isWhole;
      wasGone = wasGone || (!isWhole && !isRemoved);
      // Whatever is there takes records again, and keeps them.
      static_cast<void>(isOpen);
      Assert::IsTrue(log.Append(Framed(Bytes("new")), 1).has_value() && log.Flush().has_value() && log.MarkDurable().has_value());
      disk.Crash();
      Platform::StoreLog again(disk);
      Assert::AreEqual(opened.records.size() + 1, OpenWhole(again).records.size());
    }
    Assert::IsTrue(wasWhole && wasGone);
  }

  TEST_METHOD(AStoreThatWasNeverMadeOrIsDamagedCanBeRemoved)
  {
    SimulatedDisk nothing(1);
    Assert::IsTrue(Platform::RemoveStoreFile(nothing).has_value());
    std::vector<std::uint8_t> damaged = FileOf({{1, 2, 3}, {4}}, 2);
    damaged[Platform::STORE_RECORDS_OFFSET] ^= 1u;
    const std::vector<std::uint8_t> shorter(damaged.begin(),
                                            damaged.begin() + static_cast<std::ptrdiff_t>(Platform::STORE_REMOVAL_MARK_OFFSET - 1));
    for (const std::vector<std::uint8_t>& file : {damaged, shorter})
    {
      ExpectRefused(file);
      SimulatedDisk disk(1);
      disk.Bytes() = file;
      disk.MakeDurable();
      Assert::IsTrue(Platform::RemoveStoreFile(disk).has_value());
      Platform::StoreLog log(disk);
      Assert::IsTrue(OpenWhole(log).records.empty());
      Assert::IsTrue(Platform::EmptyStoreFile() == disk.Bytes());
    }
  }

  TEST_METHOD(ALengthOverTheCeilingIsRefusedBeforeAnythingIsAllocated)
  {
    SimulatedDisk disk(1);
    disk.Bytes() = FileOf({});
    disk.Bytes().insert(disk.Bytes().end(), {0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0, 1, 2, 3});
    Platform::StoreLog log(disk);
    Assert::IsTrue(log.Begin().has_value());
    std::vector<std::uint8_t> bytes;
    const auto read = log.ReadRecord(bytes);
    Assert::IsTrue(read.has_value() && !read->has_value());
    Assert::AreEqual<std::size_t>(0u, bytes.capacity());
  }

  TEST_METHOD(AReadThatFailsCutsNothing)
  {
    const std::vector<std::uint8_t> file = FileOf({{1, 2, 3}, {4, 5, 6}});
    SimulatedDisk disk(1);
    disk.Bytes() = file;
    disk.MakeDurable();
    Platform::StoreLog log(disk);
    Assert::IsTrue(log.Begin().has_value());
    std::vector<std::uint8_t> bytes;
    Assert::IsTrue(log.ReadRecord(bytes).has_value());
    disk.FailReads(true);
    Assert::IsTrue(IsFault(log.ReadRecord(bytes), Platform::PortFault::Failed));
    Assert::IsTrue(IsFault(log.FinishReading(), Platform::PortFault::Closed));
    Assert::IsTrue(file == disk.Bytes());
  }

  TEST_METHOD(AFailedFlushIsNeverRepeated)
  {
    SimulatedDisk disk(1);
    Platform::StoreLog log(disk);
    Assert::IsTrue(ReadAll(log).has_value());
    Assert::IsTrue(log.Append(Framed(Bytes("one")), 1).has_value());
    disk.FailAfter(0);
    Assert::IsTrue(IsFault(log.Flush(), Platform::PortFault::Failed));
    const std::uint32_t flushes = disk.FlushCount();
    Assert::IsTrue(IsFault(log.Flush(), Platform::PortFault::Closed));
    Assert::IsTrue(IsFault(log.Append(Framed(Bytes("two")), 1), Platform::PortFault::Closed));
    Assert::AreEqual(flushes, disk.FlushCount());
    Assert::AreEqual<std::uint64_t>(0u, log.DurableCount());
  }

  TEST_METHOD(RecordsThatWereReadAreDurableOnceTheStoreIsOpen)
  {
    // A process that ended without flushing: its records can be read, and are not durable. The opened store says it
    // holds them, so opening it has to make them so.
    for (std::uint32_t seed = 0; seed < 50; ++seed)
    {
      SimulatedDisk disk(seed);
      {
        Platform::StoreLog log(disk);
        Assert::IsTrue(ReadAll(log).has_value());
        Assert::IsTrue(log.Append(Framed(Bytes("never flushed")), 1).has_value());
      }
      Platform::StoreLog again(disk);
      const Opened opened = OpenWhole(again);
      Assert::AreEqual<std::size_t>(1u, opened.records.size());
      disk.Crash();
      Platform::StoreLog after(disk);
      Assert::IsTrue(OpenWhole(after).records == opened.records);
    }
  }

  TEST_METHOD(ACrashAtAnyCallKeepsEveryDurableRecordAndNoneOutOfOrder)
  {
    // One store lives through many crashes, each at a call chosen beforehand: while it is made, while it is recovered,
    // while records are written, while they are flushed and marked. Some stop only the process, and the disk loses nothing
    // then. Whatever the disk kept, what is read back is the records in the order they were appended, up to somewhere at
    // or past the last one reported durable, and no crash is ever taken for damage.
    constexpr std::uint32_t SEED_COUNT = 400;
    constexpr int CRASH_COUNT = 25;
    std::uint64_t lostCount = 0;
    std::uint64_t cutCount = 0;
    for (std::uint32_t seed = 0; seed < SEED_COUNT; ++seed)
    {
      std::mt19937 random(seed);
      const auto below = [&random](std::uint32_t _bound) { return static_cast<std::uint32_t>(random() % _bound); };
      SimulatedDisk disk(seed + SEED_COUNT);
      std::vector<Record> appended; // what the store may hold, in order
      std::size_t durable = 0;      // how many of them it reported durable
      std::uint32_t next = 0;
      for (int crash = 0; crash < CRASH_COUNT; ++crash)
      {
        disk.FailAfter(below(12));
        Platform::StoreLog log(disk);
        const auto opened = ReadAll(log);
        Assert::IsTrue(opened.has_value() || opened.error() == Platform::PortFault::Failed,
                       std::format(L"seed {}: a crash was taken for damage", seed).c_str());
        if (opened)
        {
          Assert::IsTrue(opened->records.size() >= durable, std::format(L"seed {}: a durable record is gone", seed).c_str());
          Assert::IsTrue(opened->records.size() <= appended.size() &&
                           std::ranges::equal(opened->records, std::span(appended).first(opened->records.size())),
                         std::format(L"seed {}: a record that was not appended there", seed).c_str());
          lostCount += appended.size() - opened->records.size();
          cutCount += opened->cutBytes != 0 ? 1u : 0u;
          appended.resize(opened->records.size());
          durable = opened->records.size();
          Assert::AreEqual<std::uint64_t>(durable, log.DurableCount());

          for (bool working = true; working;)
          {
            // Few lengths, so that a new record often ends exactly where one that was cut off did.
            std::vector<std::uint8_t> batch;
            const std::uint32_t count = 1 + below(4);
            for (std::uint32_t index = 0; index < count; ++index)
            {
              Record record(std::size_t{8} * below(4), static_cast<std::uint8_t>(next));
              if (!record.empty())
                record.back() = static_cast<std::uint8_t>(next >> 8u);
              ++next;
              const Record framed = Framed(record);
              batch.insert(batch.end(), framed.begin(), framed.end());
              appended.push_back(std::move(record));
            }
            working = log.Append(batch, count).has_value();
            if (working && below(2) == 0)
            {
              working = log.Flush().has_value();
              if (working)
                durable = appended.size();
              // Whoever waited for the flush is told before the mark is written, so a crash can come between them.
              if (working && below(4) != 0)
                working = log.MarkDurable().has_value();
            }
            Assert::AreEqual<std::uint64_t>(durable, log.DurableCount());
          }
        }
        if (below(4) == 0)
          disk.FailAfter(std::numeric_limits<std::uint32_t>::max());
        else
          disk.Crash();
      }
    }
    // The crashes did what they are for: records were lost, and torn ends were cut.
    Assert::IsTrue(lostCount > 100 && cutCount > 100);
  }
};

} // namespace Neuron::PlatformTests
