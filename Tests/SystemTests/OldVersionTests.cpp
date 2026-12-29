// Tests/SystemTests/OldVersionTests.cpp
//
// Old versions going after a time, on two whole installations (ADR-130): an app writes the versions, and the brokers that
// judge them, carry what the stores ask each other and check what leaves are the real ones. The period is two days here,
// and a day is two minutes of the stores' own count. The last test is the run with short
// days that a person starts on two machines (Design/Demonstrator.md), with the store rule, the runtime and the fixture of it.
#include "pch.h"
#include "Tests/SystemTests/SimulatedPair.h"
#include "Tools/ShortDayStore/ShortDays.h"

#include "Encoding/StoreRecord.h"
#include "WorkspaceCore/Entries.h"
#include "WorkspaceCore/Machines.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <set>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SystemTests
{
namespace
{

/// It stands in the ledger's place: each post is a version of its own, with bytes that no other version has. All are
/// of one length, so they share the chunk that says how they are laid out, and it is stored again with each of them.
constexpr std::string_view JOURNAL_SOURCE = R"(
#include <stdint.h>
#include <string.h>
#include "Ledger/Ledger.h"
#include "Nc/NcContent.h"

constexpr uint32_t VERSION_BYTES_MAX = 4000;
static uint8_t s_bytes[VERSION_BYTES_MAX];

NcResult LedgerRead(Ledger* _ledger, uint64_t _waitNanoseconds, int64_t* _outTotal)
{
  (void)_ledger;
  (void)_waitNanoseconds;
  uint32_t byteCount = 0;
  const NcResult result = NcContentRead(NC_IMPORT(NcContent), 0, s_bytes, VERSION_BYTES_MAX, &byteCount);
  *_outTotal = byteCount == 0 ? 0 : s_bytes[0];
  return result;
}

NcResult LedgerPost(Ledger* _ledger, uint64_t _waitNanoseconds, int64_t _amount, int64_t* _outTotal)
{
  (void)_amount;
  uint64_t size = 0;
  NcResult result = NcContentSize(NC_IMPORT(NcContent), &size);
  if (result.outcome == NcOutcomeDone)
  {
    result = LedgerRead(_ledger, _waitNanoseconds, _outTotal);
  }
  if (result.outcome != NcOutcomeDone)
  {
    return result;
  }
  *_outTotal += 1;
  const uint32_t byteCount = 3000;
  memset(s_bytes, (int)*_outTotal, byteCount);
  return NcContentReplace(NC_IMPORT(NcContent), 0, size, s_bytes, byteCount);
}
)";

/// Both devices run it: it has the tally post four times, and once more when 13 minutes have passed.
constexpr std::string_view WRITER_SOURCE = R"(
#include <stdint.h>
#include "Nc/NcWatch.h"
#include "Tally/Tally.h"

static bool Post(int64_t _amount)
{
  int64_t value = 0;
  uint32_t isOwed = 0;
  return TallyRecord(NC_IMPORT(Tally), 5'000'000'000, _amount, &value, &isOwed).outcome == NcOutcomeDone;
}

int main(void)
{
  for (int64_t count = 1; count <= 4; ++count)
  {
    if (!Post(count))
    {
      return 1;
    }
  }
  // No state has this number yet, so each wait lasts its five seconds.
  for (uint32_t count = 0; count < 156; ++count)
  {
    NcObjectState state;
    (void)NcWatchNext(NC_IMPORT(NcWatch), 5'000'000'000, UINT64_MAX, &state);
  }
  return Post(5) ? 0 : 1;
}
)";

constexpr std::uint64_t DAY = 120 * SECOND;
constexpr StoreRules SHORT{.history = {.isDroppingOn = true, .periodDays = 2},
                           .days = {.awayDaysMax = 7, .keepEveryNanoseconds = 30 * SECOND, .dayNanoseconds = DAY}};

/// Two home devices. The center decides the journal, and signs every version of it.
[[nodiscard]] const FixtureCore::FixtureState& HomesWithAJournal()
{
  static const FixtureCore::FixtureState STATE = []
  {
    const std::array journalSource{WrittenSource{.name = "Apps/Journal/Journal.c", .text = JOURNAL_SOURCE}};
    const std::array writerSource{WrittenSource{.name = "Apps/Writer/Writer.c", .text = WRITER_SOURCE}};
    const std::vector<std::uint8_t> journal = CompileApp("Journal", journalSource);
    const std::vector<std::uint8_t> writer = CompileApp("Writer", writerSource);
    FixtureCore::FixtureInput input;
    input.seed = 1;
    input.issuedAtSeconds = 1'800'000'000;
    input.mergeComponent = Demonstrator().tally;
    input.centralComponent = journal;
    input.callerComponent = writer;
    input.isEdgeHome = true;
    input.isCentralWhole = true;
    const auto built = FixtureCore::BuildFixture(input);
    Assert::IsTrue(built.has_value(), L"the fixture must build");
    return built ? *built : FixtureCore::FixtureState{};
  }();
  return STATE;
}

/// What `Fixture --both-home --both-ways` writes, which the run with short days starts from.
[[nodiscard]] const FixtureCore::FixtureState& HomesOfTheShortDays()
{
  static const FixtureCore::FixtureState STATE = []
  {
    FixtureCore::FixtureInput input;
    input.seed = 1;
    input.issuedAtSeconds = 1'800'000'000;
    input.mergeComponent = Demonstrator().tally;
    input.centralComponent = Demonstrator().ledger;
    input.callerComponent = Demonstrator().caller;
    input.isBothWays = true;
    input.isEdgeHome = true;
    input.isCentralWhole = true;
    const auto built = FixtureCore::BuildFixture(input);
    Assert::IsTrue(built.has_value(), L"the fixture must build");
    return built ? *built : FixtureCore::FixtureState{};
  }();
  return STATE;
}

/// Longer than one of the short days, so that the store keeps its count and notes on which day each write was made: without
/// that a version stays for good (ADR-130). The script waits as long.
constexpr std::uint64_t BETWEEN_WRITES = 11 * SECOND;

/// Each installation is stopped, told to write once more, and started again, as the script does it.
void WriteOnceMoreOnBoth(SimulatedPair& _pair)
{
  for (const Side side : BOTH_SIDES)
  {
    Assert::IsTrue(_pair.Stop(side) == LauncherCore::EXIT_STOPPED);
    _pair.StartCallerAgain(side);
    _pair.Launch(side);
  }
  _pair.Simulation().RunFor(BETWEEN_WRITES);
}

/// The versions of the journal in the order they were signed.
[[nodiscard]] std::vector<Crypto::Hash256> VersionsAt(const SimulatedPair& _pair, Side _side)
{
  std::vector<std::pair<std::uint64_t, Crypto::Hash256>> found;
  for (const auto& bytes : _pair.StoreRecordsOf(_side))
  {
    const auto record = Encoding::ReadStoreRecord(bytes);
    const auto* commit = record ? std::get_if<Encoding::StoreCommit>(&*record) : nullptr;
    for (const Encoding::StoreEntry& entry : commit != nullptr ? commit->entries : std::vector<Encoding::StoreEntry>{})
    {
      const auto* held = std::get_if<Encoding::ChangeEntry>(&entry);
      const auto change = held != nullptr ? Encoding::ReadChange(held->change) : std::unexpected(Encoding::EncodingFault{});
      const auto* write = change ? std::get_if<Encoding::WriteObject>(&change->body) : nullptr;
      if (write != nullptr && write->object == HomesWithAJournal().names.centralObject)
      {
        found.emplace_back(change->place.number, Crypto::HashOf(Crypto::HashKind::Change, held->change));
      }
    }
  }
  std::ranges::sort(found);
  std::vector<Crypto::Hash256> versions;
  versions.reserve(found.size());
  for (const auto& [number, name] : found)
  {
    versions.push_back(name);
  }
  return versions;
}

/// The versions about which a store has a note of this kind.
[[nodiscard]] std::set<Crypto::Hash256> NotedAt(const SimulatedPair& _pair, Side _side, Encoding::VersionNoteKind _kind)
{
  std::set<Crypto::Hash256> versions;
  for (const auto& bytes : _pair.StoreRecordsOf(_side))
  {
    const auto record = Encoding::ReadStoreRecord(bytes);
    const auto* commit = record ? std::get_if<Encoding::StoreCommit>(&*record) : nullptr;
    for (const Encoding::StoreEntry& entry : commit != nullptr ? commit->entries : std::vector<Encoding::StoreEntry>{})
    {
      if (const auto* noted = std::get_if<Encoding::VersionNotesEntry>(&entry))
      {
        for (const Encoding::VersionNote& note : noted->notes)
        {
          if (note.kind == _kind)
          {
            versions.insert(note.version);
          }
        }
      }
    }
  }
  return versions;
}

/// The chunks that a store let go with versions.
[[nodiscard]] std::size_t ChunksGoneAt(const SimulatedPair& _pair, Side _side)
{
  std::size_t count = 0;
  for (const auto& bytes : _pair.StoreRecordsOf(_side))
  {
    const auto record = Encoding::ReadStoreRecord(bytes);
    const auto* commit = record ? std::get_if<Encoding::StoreCommit>(&*record) : nullptr;
    for (const Encoding::StoreEntry& entry : commit != nullptr ? commit->entries : std::vector<Encoding::StoreEntry>{})
    {
      const auto* noted = std::get_if<Encoding::VersionNotesEntry>(&entry);
      count += noted == nullptr ? 0 : noted->chunks.size();
    }
  }
  return count;
}

/// Runs until both devices hold this many versions, and gives them.
[[nodiscard]] std::vector<Crypto::Hash256> AwaitVersions(SimulatedPair& _pair, std::size_t _count, std::size_t _secondsMax = 100)
{
  for (std::size_t second = 0; second != _secondsMax; ++second)
  {
    _pair.Simulation().RunFor(SECOND);
    if (std::ranges::all_of(BOTH_SIDES, [&](Side _side) { return VersionsAt(_pair, _side).size() == _count; }))
    {
      return VersionsAt(_pair, Side::Center);
    }
  }
  _pair.Fail("both devices must hold every version");
  return {};
}

/// Starts both, and has the household make its workspace, as its first task would. Before there is one no runtime says
/// what its store is to keep at hand, and until that is said a store reads nothing back and lets nothing go. The runtime
/// carries it out with what it hears next, so it is asked while the writers still write.
void Begin(SimulatedPair& _pair)
{
  _pair.LaunchBoth();
  const auto isRead = [&_pair]
  {
    RuntimeServiceCore::RuntimeProgram* runtime = _pair.RuntimeAt(Side::Center);
    return runtime != nullptr && runtime->Workspace().Shown().isLoaded;
  };
  Assert::IsTrue(_pair.Simulation().RunUntil(isRead, 60 * SECOND), L"the runtime must have read that there is no workspace");
  WorkspaceCore::Edit edit;
  Assert::IsTrue(WorkspaceCore::SetCost(edit, HomesWithAJournal().names.centerDevice, 0));
  _pair.RuntimeAt(Side::Center)->Workspace().DescribeMachines(std::move(edit), _pair.NowAt(Side::Center));
}

/// Whether both have the workspace.
void RequireWorkspace(const SimulatedPair& _pair)
{
  for (const Side side : BOTH_SIDES)
  {
    Assert::AreEqual(std::size_t{1}, _pair.ObjectsOfType(side, WorkspaceCore::WORKSPACE_OBJECT_TYPE).size(), L"there is no workspace");
  }
}

} // namespace

TEST_CLASS(OldVersionTests)
{
public:
  TEST_METHOD(OldVersionsGoOnBothDevicesAndTheValueIsReadAndWrittenAfterwards)
  {
    SimulatedPair pair(1, {}, HomesWithAJournal(), nullptr, nullptr, SHORT);
    Begin(pair);
    const std::vector<Crypto::Hash256> versions = AwaitVersions(pair, 8);
    pair.Simulation().RunFor(6 * DAY);
    RequireWorkspace(pair);
    const std::set<Crypto::Hash256> replaced(versions.begin(), versions.end() - 1);
    for (const Side side : BOTH_SIDES)
    {
      if (NotedAt(pair, side, Encoding::VersionNoteKind::GivenUp) != replaced || ChunksGoneAt(pair, side) < replaced.size())
      {
        pair.Fail(
          std::format("{}: every version but the value must be gone, and nothing else", side == Side::Center ? "the center" : "the edge"));
      }
    }
    // The center decides, and lets go by the same word it gave the edge by way of both brokers.
    Assert::IsTrue(NotedAt(pair, Side::Edge, Encoding::VersionNoteKind::NotLongByWord) == replaced);
    Assert::IsTrue(NotedAt(pair, Side::Center, Encoding::VersionNoteKind::NotLongByWord) == replaced);
    // Each writer posts once more, and a post reads the value before it writes the next.
    static_cast<void>(AwaitVersions(pair, 10));
    // Both start again from what is left.
    for (const Side side : BOTH_SIDES)
    {
      pair.CutPower(side);
      pair.Launch(side);
    }
    pair.Simulation().RunFor(20 * SECOND);
    for (const Side side : BOTH_SIDES)
    {
      Assert::IsFalse(pair.ExitStatus(side).has_value(), L"an installation did not start again");
      Assert::AreEqual(std::size_t{1}, pair.RunningCount(side, "ObjectStore"));
    }
  }

  TEST_METHOD(ADeviceApartFromTheDecidingOneKeepsEveryVersionAndAVersionThatStoodLongStaysOnBoth)
  {
    SimulatedPair pair(2, {}, HomesWithAJournal(), nullptr, nullptr, SHORT);
    Begin(pair);
    static_cast<void>(AwaitVersions(pair, 8));
    pair.Simulation().RunFor(20 * SECOND); // the edge has the workspace too
    RequireWorkspace(pair);
    pair.CutLink();
    pair.Simulation().RunFor(6 * DAY);
    Assert::IsTrue(NotedAt(pair, Side::Edge, Encoding::VersionNoteKind::GivenUp).empty(), L"a version went without the deciding device");
    pair.RestoreLink();
    // The writers post once more, the edge's by way of what its runtime kept while it was apart: the eighth version was
    // the value for six days by then, and the ninth for a short time.
    const std::vector<Crypto::Hash256> versions = AwaitVersions(pair, 10, 400);
    pair.Simulation().RunFor(5 * DAY);
    std::set<Crypto::Hash256> brief(versions.begin(), versions.begin() + 7);
    brief.insert(versions[8]);
    for (const Side side : BOTH_SIDES)
    {
      if (NotedAt(pair, side, Encoding::VersionNoteKind::GivenUp) != brief)
      {
        pair.Fail(std::format("{}: the versions that stood briefly must be gone, and the one that stood long and the value must not",
                              side == Side::Center ? "the center" : "the edge"));
      }
    }
  }

  TEST_METHOD(TheRunWithShortDaysDropsWhatStoodBrieflyAndKeepsTheRest)
  {
    // The product's 90 days, on the days of the store that the run is packed with.
    constexpr StoreRules RUN{.history = {}, .days = ShortDayStore::SHORT_DAYS};
    constexpr std::uint64_t SETTLING = 600 * SECOND; // as Build/RunOldVersions.py waits
    SimulatedPair pair(3, {}, HomesOfTheShortDays(), nullptr, nullptr, RUN);
    pair.HaveWorkspaceMade();
    pair.LaunchBoth();
    pair.Simulation().RunFor(BETWEEN_WRITES);
    for (int round = 0; round != 3; ++round)
    {
      WriteOnceMoreOnBoth(pair);
    }
    pair.Simulation().RunFor(SETTLING);
    // Eight posts, of which the last is the value and has stood for longer than the 90 days by now.
    WriteOnceMoreOnBoth(pair);
    pair.Simulation().RunFor(SETTLING);
    WriteOnceMoreOnBoth(pair); // each reads the value before it writes the next
    for (const Side side : BOTH_SIDES)
    {
      Assert::IsTrue(pair.Stop(side) == LauncherCore::EXIT_STOPPED);
      const FixtureCore::VersionList list = pair.VersionListOf(side);
      std::string found;
      for (const FixtureCore::ListedVersion& version : list.versions)
      {
        found += version.isGivenUp ? 'g' : version.hasStoodLong ? 'L' : 'h';
      }
      // What came before the store's first look stays: nobody saw how long it stood. The eighth stood for the first wait and
      // the tenth for the second, which a store notes at its next look, and the two after it have only just come.
      if ((found != "hLgggggLghhh" && found != "hLgggggLgLhh") || list.droppedChunkCount < 6)
      {
        pair.Fail(
          std::format("{}: {} with {} chunks gone", side == Side::Center ? "the center" : "the edge", found, list.droppedChunkCount));
      }
    }
  }
};

} // namespace Neuron::SystemTests
