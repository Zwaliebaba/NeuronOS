// Tests/SystemTests/LargeContentTests.cpp
//
// Content far larger than a component's memory, written and changed in parts by an app that ncc compiled (ADR-126), between
// two home devices. What a small change costs is read off the other one's store, and what a power cut leaves is said by the
// app, which looks at all of its content before every change (Design/BuildPlan.md, P47).
#include "pch.h"
#include "Tests/SystemTests/SimulatedPair.h"

#include "Encoding/Manifest.h"
#include "Encoding/StoreRecord.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SystemTests
{
namespace
{

/// It stands in the ledger's place. The first post writes the content, and each one after it changes ten bytes in the
/// middle and ten at the beginning to the number of the post. Both have to be of one number whenever it looks.
constexpr std::string_view ARCHIVE_SOURCE = R"(
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "Ledger/Ledger.h"
#include "Nc/NcContent.h"

constexpr uint32_t MARK_BYTES = 10;
static uint8_t s_made[PART_BYTES];
static uint8_t s_read[PART_BYTES];

/// Part `_part` as it was first written: what is in one is in no other.
static void Make(uint32_t _part)
{
  uint64_t state = 1;
  for (uint32_t index = 0; index < PART_BYTES; index += 8)
  {
    if (_part == 0)
    {
      state = state * 6364136223846793005u + 1442695040888963407u;
      memcpy(s_made + index, &state, 8);
    }
    else if (index % 64 == 0)
    {
      s_made[index] = (uint8_t)(s_made[index] + _part);
      s_made[index + 1] = (uint8_t)(s_made[index + 1] ^ _part);
    }
  }
}

static NcResult Mark(NcContent* _content, uint8_t _number)
{
  uint8_t mark[MARK_BYTES];
  memset(mark, _number, sizeof mark);
  const NcResult result = NcContentReplace(_content, (uint64_t)PART_COUNT / 2 * PART_BYTES + 100, MARK_BYTES, mark, MARK_BYTES);
  return result.outcome == NcOutcomeDone ? NcContentReplace(_content, 0, MARK_BYTES, mark, MARK_BYTES) : result;
}

/// Looks at every part of the content. The number both marks have, or -1 where it is not as it was written.
static NcResult Look(NcContent* _content, int64_t* _outNumber)
{
  int64_t number = 0;
  NcResult result = {NcOutcomeDone, 0};
  for (uint32_t part = 0; part < PART_COUNT && result.outcome == NcOutcomeDone; ++part)
  {
    uint32_t byteCount = 0;
    Make(part);
    result = NcContentRead(_content, (uint64_t)part * PART_BYTES, s_read, PART_BYTES, &byteCount);
    const bool isMarked = part == 0 || part == PART_COUNT / 2;
    const uint32_t place = part == 0 ? 0 : 100;
    if (isMarked && byteCount == PART_BYTES)
    {
      number = part == 0 || number == s_read[place] ? s_read[place] : -1;
      for (uint32_t index = 0; index < MARK_BYTES; ++index)
      {
        number = s_read[place + index] == s_read[place] ? number : -1;
      }
      memcpy(s_read + place, s_made + place, MARK_BYTES);
    }
    // Four bytes of every 64, those that differ from part to part among them. All of them would take minutes in Debug.
    bool isSame = byteCount == PART_BYTES;
    for (uint32_t index = 0; index < PART_BYTES && isSame; index += 64)
    {
      isSame = memcmp(s_read + index, s_made + index, 4) == 0;
    }
    if (!isSame)
    {
      number = -1;
      break;
    }
  }
  *_outNumber = number;
  return result;
}

NcResult LedgerPost(Ledger* _ledger, uint64_t _waitNanoseconds, int64_t _amount, int64_t* _outTotal)
{
  (void)_ledger;
  (void)_waitNanoseconds;
  (void)_amount;
  NcContent* const content = NC_IMPORT(NcContent);
  uint64_t size = 0;
  int64_t number = 0;
  NcResult result = NcContentSize(content, &size);
  if (result.outcome == NcOutcomeDone && size == 0)
  {
    for (uint32_t part = 0; part < PART_COUNT && result.outcome == NcOutcomeDone; ++part)
    {
      Make(part);
      result = NcContentReplace(content, (uint64_t)part * PART_BYTES, 0, s_made, PART_BYTES);
    }
  }
  else if (result.outcome == NcOutcomeDone)
  {
    result = Look(content, &number);
    printf("archive: %llu bytes of %lld\n", (unsigned long long)size, (long long)number);
    fflush(stdout);
  }
  *_outTotal = number + 1;
  return result.outcome == NcOutcomeDone ? Mark(content, (uint8_t)(number + 1)) : result;
}

NcResult LedgerRead(Ledger* _ledger, uint64_t _waitNanoseconds, int64_t* _outTotal)
{
  (void)_ledger;
  (void)_waitNanoseconds;
  return Look(NC_IMPORT(NcContent), _outTotal);
}
)";

/// Two home devices, each with a caller that has the tally post to the archive once.
[[nodiscard]] FixtureCore::FixtureState HomesWithAnArchive(std::uint32_t _partBytes, std::uint32_t _partCount)
{
  const std::string text =
    std::format("#define PART_BYTES {}u\n#define PART_COUNT {}u\n", _partBytes, _partCount) + std::string(ARCHIVE_SOURCE);
  const std::array source{WrittenSource{.name = "Apps/Archive/Archive.c", .text = text}};
  const std::vector<std::uint8_t> archive = CompileApp("Archive", source);
  const DemonstratorComponents& components = Demonstrator();
  FixtureCore::FixtureInput input;
  input.seed = 1;
  input.issuedAtSeconds = 1'800'000'000;
  input.mergeComponent = components.tally;
  input.centralComponent = archive;
  input.callerComponent = components.caller;
  input.isEdgeHome = true;
  const auto built = FixtureCore::BuildFixture(input);
  Assert::IsTrue(built.has_value(), L"the fixture must build");
  return built ? *built : FixtureCore::FixtureState{};
}

/// Two machines on one network. Over the simulation's usual link the datagrams overtake each other so much that the 4 MiB
/// of a sync answer do not arrive within the 30 seconds that a store waits for one (ADR-127, "What this leaves open").
[[nodiscard]] SimulatedPlatform::SimulationSettings NearEachOther()
{
  SimulatedPlatform::SimulationSettings settings;
  settings.link.delay = {200'000, 400'000};
  return settings;
}

/// Runs until both devices hold this many versions of the archive. It looks now and then only: every look reads all that
/// the stores hold.
void AwaitVersions(SimulatedPair& _pair, const Crypto::Hash256& _object, std::size_t _count, std::uint64_t _secondsMax)
{
  for (std::uint64_t second = 0; second != _secondsMax; ++second)
  {
    _pair.Simulation().RunFor(SECOND);
    if (std::ranges::all_of(BOTH_SIDES, [&](Side _side) { return _pair.WritesOf(_side, _object).size() >= _count; }))
    {
      return;
    }
  }
  _pair.Fail("both devices must hold every version");
}

/// What one store holds of the archive.
struct Held
{
  std::map<std::uint64_t, std::vector<Crypto::Hash256>> versions; // the chunks of each, by its number on the center's chain
  std::map<Crypto::Hash256, std::uint32_t> chunks;                // how often each was stored
};

[[nodiscard]] Held HeldBy(const SimulatedPair& _pair, Side _side, const Crypto::Hash256& _object)
{
  Held held;
  std::vector<std::uint8_t> item; // whose pieces follow one another
  for (const std::vector<std::uint8_t>& bytes : _pair.StoreRecordsOf(_side))
  {
    const auto record = Encoding::ReadStoreRecord(bytes);
    const auto* piece = record ? std::get_if<Encoding::ItemPiece>(&*record) : nullptr;
    if (piece == nullptr)
    {
      continue;
    }
    Assert::IsTrue(piece->offsetBytes == 0 || piece->offsetBytes == item.size(), L"the pieces of an item are in order");
    item.resize(piece->offsetBytes);
    item.insert(item.end(), piece->bytes.begin(), piece->bytes.end());
    if (item.size() != piece->itemBytes)
    {
      continue;
    }
    if (piece->kind == Encoding::ItemKind::Chunk)
    {
      ++held.chunks[Encoding::NameOfItem(piece->kind, item)];
    }
    const auto manifest = Encoding::ReadManifest(piece->kind == Encoding::ItemKind::Manifest ? item : std::vector<std::uint8_t>{});
    if (manifest && manifest->object == _object)
    {
      for (const Encoding::ManifestChunk& chunk : manifest->chunks)
      {
        held.versions[manifest->number].push_back(chunk.address);
      }
    }
  }
  return held;
}

} // namespace

TEST_CLASS(LargeContentTests)
{
public:
  TEST_METHOD(TenBytesChangedInSixtyFourMebibytesSendAFewChunks)
  {
    const FixtureCore::FixtureState fixture = HomesWithAnArchive(512 * 1024, 128);
    const Crypto::Hash256& object = fixture.names.centralObject;
    SimulatedPair pair(1, NearEachOther(), fixture);
    pair.LaunchBoth();
    AwaitVersions(pair, object, 2, 300);
    Assert::IsTrue(pair.HasSaid(Side::Center, "archive: 67108864 bytes of 1"), L"all of it was there before the change");

    const Held held = HeldBy(pair, Side::Edge, object);
    Assert::AreEqual(std::size_t{2}, held.versions.size());
    const std::vector<Crypto::Hash256>& before = held.versions.begin()->second;
    const std::vector<Crypto::Hash256>& after = held.versions.rbegin()->second;
    Assert::IsTrue(before.size() > 30, L"64 MiB are many pieces");
    std::size_t newCount = 0;
    for (const Crypto::Hash256& chunk : after)
    {
      newCount += std::ranges::contains(before, chunk) ? 0 : 1;
      const auto stored = held.chunks.find(chunk);
      Assert::IsTrue(stored != held.chunks.end() && stored->second == 1, L"each was sent once");
    }
    // Ten bytes at two places: at most two pieces for each, and the layout.
    Assert::IsTrue(newCount >= 1 && newCount <= 5, std::format(L"{} new chunks", newCount).c_str());
  }

  TEST_METHOD(APowerCutLeavesTheOldContentOrTheNew)
  {
    const FixtureCore::FixtureState fixture = HomesWithAnArchive(128 * 1024, 24);
    const Crypto::Hash256& object = fixture.names.centralObject;
    constexpr std::uint64_t STEP = 5 * MILLISECOND;
    // A run that nothing ends says when the content is written and when it is changed.
    std::uint64_t untilFirst = 0;
    std::uint64_t untilSecond = 0;
    {
      SimulatedPair quiet(1, NearEachOther(), fixture);
      quiet.LaunchBoth();
      for (std::uint64_t now = STEP; untilSecond == 0 && now < 60 * SECOND; now += STEP)
      {
        quiet.Simulation().RunFor(STEP);
        const std::size_t count = quiet.WritesOf(Side::Center, object).size();
        untilFirst = untilFirst == 0 && count != 0 ? now : untilFirst;
        untilSecond = count == 2 ? now : 0;
      }
      Assert::IsTrue(untilFirst != 0 && untilSecond > untilFirst, L"the archive is written and then changed");
    }

    // Around the time each of the two versions is there: while its chunks are stored, while it is committed, and after it.
    std::size_t oldCount = 0;
    std::size_t cutCount = 0;
    for (const std::uint64_t commit : {untilFirst, untilSecond})
    {
      for (const std::uint64_t before : {60, 40, 30, 20, 0})
      {
        SimulatedPair pair(1, NearEachOther(), fixture);
        pair.LaunchBoth();
        pair.Simulation().RunFor(commit + (20 * MILLISECOND) - (before * MILLISECOND));
        pair.CutPower(Side::Center);
        const std::size_t left = pair.WritesOf(Side::Center, object).size();
        oldCount += left < (commit == untilFirst ? 1u : 2u) ? 1 : 0;
        ++cutCount;
        pair.Launch(Side::Center);
        AwaitVersions(pair, object, 2, 300);
        // Whoever is asked again changes what is there: all that the last version has, and nothing of what was cut off.
        for (const std::string& line : pair.Lines(Side::Center, "archive: "))
        {
          if (!line.contains("archive: 3145728 bytes of ") || line.contains("bytes of -1") || line.contains("bytes of 0"))
          {
            pair.Fail("the archive found what no version had");
          }
        }
        const Held held = HeldBy(pair, Side::Edge, object);
        for (const auto& [number, chunks] : held.versions)
        {
          Assert::IsTrue(std::ranges::all_of(chunks, [&held](const Crypto::Hash256& _chunk) { return held.chunks.contains(_chunk); }),
                         L"every version is whole");
        }
      }
    }
    Assert::IsTrue(oldCount != 0 && oldCount != cutCount, L"some cuts came before the version, and some after it");
  }
};

} // namespace Neuron::SystemTests
