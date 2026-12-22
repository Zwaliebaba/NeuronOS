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
#include <format>
#include <numeric>
#include <optional>
#include <random>
#include <span>
#include <string_view>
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

/// A store's file: the header, then each record.
std::vector<std::uint8_t> FileOf(const std::vector<Record>& _records)
{
  std::vector<std::uint8_t> file(Platform::STORE_HEADER.begin(), Platform::STORE_HEADER.end());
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

/// Opens a store as the port does, or nothing if a call failed.
std::optional<Opened> OpenLog(Platform::StoreLog& _log)
{
  if (!_log.Begin())
    return std::nullopt;
  Opened opened;
  for (;;)
  {
    Record record;
    const auto read = _log.ReadRecord(record);
    if (!read)
      return std::nullopt;
    if (!read->has_value())
      break;
    Assert::AreEqual(record.size(), **read);
    opened.records.push_back(std::move(record));
  }
  const auto cut = _log.FinishReading();
  if (!cut)
    return std::nullopt;
  opened.cutBytes = *cut;
  return opened;
}

/// Opens a store that must open.
Opened OpenWhole(Platform::StoreLog& _log)
{
  auto opened = OpenLog(_log);
  Assert::IsTrue(opened.has_value());
  return std::move(opened).value_or(Opened{});
}

bool IsFault(const auto& _result, Platform::PortFault _fault)
{
  return !_result.has_value() && _result.error() == _fault;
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
    for (std::size_t sizeBytes = 0; sizeBytes <= file.size(); ++sizeBytes)
    {
      std::size_t whole = 0;
      std::size_t endBytes = Platform::STORE_HEADER_BYTES;
      while (whole < records.size() && endBytes + Platform::STORE_RECORD_HEADER_BYTES + records[whole].size() <= sizeBytes)
        endBytes += Platform::STORE_RECORD_HEADER_BYTES + records[whole++].size();

      SimulatedDisk disk(1);
      disk.Bytes().assign(file.begin(), file.begin() + static_cast<std::ptrdiff_t>(sizeBytes));
      disk.MakeDurable();
      Platform::StoreLog log(disk);
      const Opened opened = OpenWhole(log);
      Assert::IsTrue(std::ranges::equal(opened.records, std::span(records).first(whole)));
      Assert::AreEqual<std::uint64_t>(sizeBytes <= Platform::STORE_HEADER_BYTES ? 0 : sizeBytes - endBytes, opened.cutBytes);
      Assert::AreEqual(endBytes, disk.Bytes().size());
    }
  }

  TEST_METHOD(ADamagedByteEndsTheStoreAtItsRecord)
  {
    const std::vector<Record> records{{1, 2, 3}, {4, 5, 6, 7}, {8}};
    const std::vector<std::uint8_t> file = FileOf(records);
    const std::size_t secondStarts = FileOf({records[0]}).size();
    const std::size_t thirdStarts = FileOf({records[0], records[1]}).size();
    for (std::size_t index = secondStarts; index < thirdStarts; ++index)
    {
      SimulatedDisk disk(1);
      disk.Bytes() = file;
      disk.Bytes()[index] ^= 0x10u;
      disk.MakeDurable();
      Platform::StoreLog log(disk);
      const Opened opened = OpenWhole(log);
      Assert::AreEqual<std::size_t>(1u, opened.records.size());
      Assert::AreEqual<std::uint64_t>(file.size() - secondStarts, opened.cutBytes);
    }
  }

  TEST_METHOD(ZerosAfterTheLastRecordAreNoRecord)
  {
    // What a file is long enough for and was never written reads as zeros.
    SimulatedDisk disk(1);
    disk.Bytes() = FileOf({{1}});
    disk.Bytes().resize(disk.Bytes().size() + 4096);
    disk.MakeDurable();
    Platform::StoreLog log(disk);
    const Opened opened = OpenWhole(log);
    Assert::AreEqual<std::size_t>(1u, opened.records.size());
    Assert::AreEqual<std::uint64_t>(4096u, opened.cutBytes);
  }

  TEST_METHOD(AFileOfAnotherKindOrVersionIsLeftAsItIs)
  {
    std::vector<std::uint8_t> laterVersion = FileOf({{1, 2, 3}});
    laterVersion[8] = 2;
    const std::vector<std::uint8_t> laterVersionEmpty(laterVersion.begin(), laterVersion.begin() + Platform::STORE_HEADER_BYTES);
    const auto text = Bytes("a file somebody else put here");
    const std::vector<std::uint8_t> zeros(Platform::STORE_HEADER_BYTES + 1);
    for (const std::vector<std::uint8_t>& file :
         {laterVersion, laterVersionEmpty, std::vector<std::uint8_t>(text.begin(), text.end()), std::vector<std::uint8_t>{'N', 'O'}, zeros})
    {
      SimulatedDisk disk(1);
      disk.Bytes() = file;
      disk.MakeDurable();
      Platform::StoreLog log(disk);
      Assert::IsTrue(IsFault(log.Begin(), Platform::PortFault::Failed));
      Assert::IsTrue(file == disk.Bytes());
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
    Assert::IsTrue(OpenLog(log).has_value());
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
        Assert::IsTrue(OpenLog(log).has_value());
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
    // while records are written, while they are flushed. Whatever the disk kept, what is read back is the records in the
    // order they were appended, up to somewhere at or past the last one reported durable.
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
        if (const auto opened = OpenLog(log))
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
            }
            Assert::AreEqual<std::uint64_t>(durable, log.DurableCount());
          }
        }
        disk.Crash();
      }
    }
    // The crashes did what they are for: records were lost, and torn ends were cut.
    Assert::IsTrue(lostCount > 100 && cutCount > 100);
  }
};

} // namespace Neuron::PlatformTests
