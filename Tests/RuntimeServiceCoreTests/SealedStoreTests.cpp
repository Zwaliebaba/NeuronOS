// Tests/RuntimeServiceCoreTests/SealedStoreTests.cpp
//
// What the object store holds of an object's content and of the runtime's own records: nothing that it, or whoever
// reads its files, can read (ADR-072, ADR-073). And what the runtime does where a key is not here, or not yet, or no
// longer the one to write under.
#include "pch.h"

#include "RuntimeServiceCore/ContentSeal.h"
#include "RuntimeServiceCore/RuntimeRecords.h"
#include "Tests/RuntimeServiceCoreTests/Scenario.h"

#include <algorithm>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeServiceCoreTests
{

namespace
{

[[nodiscard]] Encoding::CallPurpose First(const Rig& _rig, const Crypto::Hash256& _intent = INTENT)
{
  return Encoding::FirstSend{.intent = _intent, .endsAtNanoseconds = _rig.WallNanoseconds() + 3600 * ONE_SECOND};
}

[[nodiscard]] CallerAnswer Ask(Rig& _rig, const Encoding::ServeCall& _call)
{
  const std::uint64_t call = _rig.Serve(_call, 10 * ONE_SECOND);
  _rig.Run(20 * ONE_SECOND);
  const CallerAnswer* answer = _rig.AnswerOf(call);
  Assert::IsTrue(answer != nullptr, L"every call is answered by its deadline");
  return *answer;
}

[[nodiscard]] bool Holds(std::span<const std::uint8_t> _bytes, std::span<const std::uint8_t> _sought) noexcept
{
  return !std::ranges::search(_bytes, _sought).empty();
}

/// What the vault is given to keep: long enough that it is found nowhere by chance.
constexpr std::array<std::uint8_t, 20> SECRET_BYTES{16,  0,   0,   0,   'n', 'o', 't', ' ', 'f', 'o',
                                                    'r', ' ', 't', 'h', 'e', ' ', 's', 't', 'o', 'r'};

[[nodiscard]] std::vector<std::uint8_t> Secret()
{
  return {SECRET_BYTES.begin(), SECRET_BYTES.end()};
}

} // namespace

TEST_CLASS(SealedStoreTests)
{
public:
  TEST_METHOD(TheStoreHoldsNoByteOfWhatAnObjectWrites)
  {
    World world;
    world.vaultApp = VaultApp;
    Rig rig(world);
    Assert::IsTrue(Ask(rig, CallFor(VAULT, VAULT_INTERFACE, RECORD, First(rig), Secret())).outcome == PCode::Outcome::Done, L"written");
    const std::span<const std::uint8_t> words = std::span{SECRET_BYTES}.subspan(4);
    std::size_t opened = 0;
    for (const auto& [name, chunk] : world.chunks)
    {
      Assert::IsFalse(Holds(chunk, words), L"a chunk holds what was written, as it was written");
      Assert::IsTrue(Encoding::ReadChunk(chunk).has_value(), L"a chunk is one of ADR-049");
      const auto content = OpenedContent(chunk);
      opened += content && Holds(*content, words) ? 1 : 0;
    }
    Assert::AreEqual(std::size_t{1}, opened, L"one chunk holds it, for whoever has the epoch's key and names the writer");
    Assert::IsTrue(world.served.contains(INTENT), L"the answer is on record");
    const std::vector<std::uint8_t>& reply = world.served[INTENT].reply;
    Assert::IsFalse(RuntimeServiceCore::ReadStoredAnswer(reply).has_value(), L"the answer is stored as it is");
    Assert::IsTrue(RuntimeServiceCore::KeepingSeal{KEEPING_KEY}.OpenReply(INTENT, reply).has_value(), L"under the keeping key");
    Assert::IsFalse(RuntimeServiceCore::KeepingSeal{KEEPING_KEY}.OpenReply(NameOf(10, 2), reply).has_value(),
                    L"and it opens for another intent");
  }

  TEST_METHOD(TheRuntimesOwnRecordsAreSealedUnderTheirNames)
  {
    World world;
    world.tallyApp = TallyApp;
    world.isLinkUp = false;
    Rig rig(world);
    const CallerAnswer answer = Ask(rig, CallFor(TALLY, TALLY_INTERFACE, RECORD, First(rig), Bytes64(5)));
    Assert::IsTrue(answer.outcome == PCode::Outcome::Done && answer.isWorkOwed, L"done, with work owed");
    std::size_t recordCount = 0;
    for (const auto& [name, bytes] : world.kept)
    {
      if (name == Encoding::STARTED_PROGRAMS_NAME)
      {
        continue; // the installation's own, which the fixture tool writes (ADR-073)
      }
      ++recordCount;
      Assert::IsFalse(RuntimeServiceCore::ReadRuntimeRecord(bytes).has_value(), L"a record is stored as it is");
      Assert::IsTrue(OpenedRecord(world.kept, name).has_value(), L"a record does not open under its name");
      auto moved = world.kept;
      moved[NameOf(9, 9)] = bytes;
      Assert::IsFalse(OpenedRecord(moved, NameOf(9, 9)).has_value(), L"a record opens under another name");
    }
    Assert::IsTrue(recordCount != 0, L"the kept intent is on record");
  }

  TEST_METHOD(AKeptRecordThatWasChangedOrMovedIsNotTaken)
  {
    for (const bool isMoved : {false, true})
    {
      World world;
      world.tallyApp = TallyApp;
      world.isLinkUp = false;
      Rig rig(world);
      (void)Ask(rig, CallFor(TALLY, TALLY_INTERFACE, RECORD, First(rig), Bytes64(5)));
      const Crypto::Hash256 keptName = RuntimeServiceCore::KeptIntentName(Encoding::DeriveIntent(INTENT, 0));
      Assert::IsTrue(world.kept.contains(keptName), L"the intent is kept");
      if (isMoved)
      {
        world.kept[NameOf(9, 9)] = world.kept[keptName];
        world.kept.erase(keptName);
      }
      else
      {
        world.kept[keptName].back() = static_cast<std::uint8_t>(world.kept[keptName].back() ^ 1U);
      }
      world.isLinkUp = true;
      rig.Crash();
      rig.Run(300 * ONE_SECOND);
      Assert::IsTrue(world.ledger.posts.empty(), L"a record the runtime did not seal under that name was sent on");
    }
  }

  TEST_METHOD(AnAnswerThisRuntimeDidNotSealIsNotHandedOn)
  {
    World world;
    world.tallyApp = TallyApp;
    Rig rig(world);
    const Encoding::ServeCall call = CallFor(TALLY, TALLY_INTERFACE, RECORD, First(rig), Bytes64(5));
    Assert::IsTrue(Ask(rig, call).outcome == PCode::Outcome::Done, L"done");
    world.served[INTENT].reply.back() =
      static_cast<std::uint8_t>(world.served[INTENT].reply.back() ^ 1U); // as another device's runtime would have written it
    Encoding::ServeCall again = call;
    again.purpose = Encoding::Retry{.intent = INTENT, .endsAtNanoseconds = rig.WallNanoseconds() + 3600 * ONE_SECOND, .boundTo = EDGE};
    const CallerAnswer second = Ask(rig, again);
    Assert::IsTrue(second.outcome == PCode::Outcome::NeedsChecking, L"the intent was carried out, and what was answered is not known");
    Assert::IsTrue(world.VersionCount(TALLY) == 1 && world.ledger.total == 5, L"and nothing is done a second time");
  }

  TEST_METHOD(ACallThatComesBeforeTheKeepingKeyWaitsForIt)
  {
    World world;
    world.tallyApp = TallyApp;
    world.isKeyGivenAtStart = false;
    Rig rig(world);
    const CallerAnswer answer = Ask(rig, CallFor(TALLY, TALLY_INTERFACE, RECORD, First(rig), Bytes64(5)));
    Assert::IsTrue(answer.outcome == PCode::Outcome::Done && world.CounterValue(TALLY) == 5, L"it is served once the key is here");
    Assert::IsTrue(OpenedRecord(world.kept, RuntimeServiceCore::ActivationRecordName(INTENT)).has_value() || world.served.contains(INTENT),
                   L"and what it kept is sealed under that key");
  }

  TEST_METHOD(AnEpochThatEndedBeforeTheCommitIsSealedAgainOnce)
  {
    {
      World world;
      world.vaultApp = VaultApp;
      world.epochEndedCount = 1;
      Rig rig(world);
      Assert::IsTrue(Ask(rig, CallFor(VAULT, VAULT_INTERFACE, RECORD, First(rig), Secret())).outcome == PCode::Outcome::Done,
                     L"the write is sealed again and committed");
      Assert::IsTrue(world.commitCount == 2 && world.VersionCount(VAULT) == 1, L"one version, at the second commit");
    }
    {
      World world;
      world.vaultApp = VaultApp;
      world.epochEndedCount = 2;
      Rig rig(world);
      const CallerAnswer answer = Ask(rig, CallFor(VAULT, VAULT_INTERFACE, RECORD, First(rig), Secret()));
      Assert::IsTrue(answer.outcome == PCode::Outcome::NotCommitted, L"twice in a row, and the caller is told that nothing was written");
      Assert::IsTrue(world.commitCount == 2 && world.VersionCount(VAULT) == 0, L"and the runtime does not go on asking");
    }
  }

  TEST_METHOD(ContentWhoseKeyThisDeviceIsNotGivenIsNotAvailable)
  {
    World world;
    world.vaultApp = VaultApp;
    Rig rig(world);
    Assert::IsTrue(Ask(rig, CallFor(VAULT, VAULT_INTERFACE, RECORD, First(rig), Secret())).outcome == PCode::Outcome::Done, L"written");
    // A runtime that starts has no key in hand, and asks its broker for the one the version names.
    rig.Crash();
    world.isReadKeyRefused = true;
    const CallerAnswer refused = Ask(rig, CallFor(VAULT, VAULT_INTERFACE, READ, Encoding::ReadPurpose{}, {}));
    Assert::IsTrue(refused.outcome == PCode::Outcome::NotAvailableOffline, L"the content is here and can't be read");
    Assert::IsTrue(world.readKeyAskCount != 0, L"the broker was asked for the key of that epoch");
    world.isReadKeyRefused = false;
    const CallerAnswer read = Ask(rig, CallFor(VAULT, VAULT_INTERFACE, READ, Encoding::ReadPurpose{}, {}));
    Assert::IsTrue(read.outcome == PCode::Outcome::Done && read.values == Secret(), L"with the key it is read");
    // The app's own content is in the same epoch here, so one key serves both.
    const std::uint64_t asked = world.readKeyAskCount;
    const CallerAnswer again = Ask(rig, CallFor(VAULT, VAULT_INTERFACE, READ, Encoding::ReadPurpose{}, {}));
    Assert::IsTrue(again.outcome == PCode::Outcome::Done && world.readKeyAskCount == asked, L"and the key is asked for once");
  }

  TEST_METHOD(AChunkSealedByAnotherWriterOrInAnotherEpochDoesNotOpen)
  {
    RuntimeServiceCore::EpochKey key;
    std::ranges::copy(EPOCH_KEY, key.Fill().begin());
    const std::vector<std::uint8_t> content{1, 2, 3};
    const auto chunk = RuntimeServiceCore::SealContent(key, EPOCH, EDGE, content);
    Assert::IsTrue(chunk.has_value(), L"sealed");
    if (!chunk)
    {
      return;
    }
    Assert::IsTrue(RuntimeServiceCore::OpenContent(key, EPOCH, EDGE, *chunk) == content, L"and opened");
    Assert::IsFalse(RuntimeServiceCore::OpenContent(key, EPOCH, CENTRAL, *chunk).has_value(), L"another writer's key opens it");
    Assert::IsFalse(RuntimeServiceCore::OpenContent(key, NameOf(4, 9), EDGE, *chunk).has_value(), L"another epoch's key opens it");
    RuntimeServiceCore::EpochKey other;
    std::ranges::copy(KEEPING_KEY, other.Fill().begin());
    Assert::IsFalse(RuntimeServiceCore::OpenContent(other, EPOCH, EDGE, *chunk).has_value(), L"another key opens it");
    // Content of no bytes is a chunk too, and the same content gives the same chunk: nothing is drawn while sealing, so a
    // store that was put back to an earlier state can't make the cipher repeat a value under other content (ADR-038).
    const auto empty = RuntimeServiceCore::SealContent(key, EPOCH, EDGE, {});
    Assert::IsTrue(empty.has_value() && RuntimeServiceCore::OpenContent(key, EPOCH, EDGE, *empty) == std::vector<std::uint8_t>{},
                   L"content of no bytes");
    Assert::IsTrue(RuntimeServiceCore::SealContent(key, EPOCH, EDGE, content) == chunk, L"the same content, the same chunk");
    Assert::IsFalse(RuntimeServiceCore::SealContent(key, EPOCH, EDGE, std::vector<std::uint8_t>{1, 2, 4}) == chunk, L"other content");
  }
};

} // namespace Neuron::RuntimeServiceCoreTests
