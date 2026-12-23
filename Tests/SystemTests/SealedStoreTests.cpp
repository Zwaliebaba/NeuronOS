// Tests/SystemTests/SealedStoreTests.cpp
//
// What the two object stores hold once the demonstrator has run: nothing of an app, of an object's content or of the
// runtime's own records that can be read without a key (Design/Objects.md, "Encryption and keys"; ADR-072, ADR-073).
// The files are read as whoever takes the disk would read them.
#include "pch.h"
#include "Tests/SystemTests/SimulatedPair.h"

#include "Encoding/Chunk.h"
#include "Encoding/StartedPrograms.h"
#include "RuntimeServiceCore/ContentSeal.h"
#include "RuntimeServiceCore/RuntimeRecords.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SystemTests
{
namespace
{

constexpr std::string_view CALLER_IS_DONE = "program 1 ended with status 0";
/// Long enough that it is found nowhere by chance, and short enough to lie whole in any piece of an item.
constexpr std::size_t SOUGHT_BYTES = 48;

[[nodiscard]] bool Holds(std::span<const std::uint8_t> _bytes, std::span<const std::uint8_t> _sought) noexcept
{
  return !std::ranges::search(_bytes, _sought).empty();
}

} // namespace

TEST_CLASS(SealedStoreTests)
{
public:
  TEST_METHOD(NeitherStoreHoldsAnAppContentOrARecordOfTheRuntimeInTheClear)
  {
    SimulatedPair pair(1);
    pair.LaunchBoth();
    pair.RequireSaid(Side::Edge, CALLER_IS_DONE, 200 * SECOND);
    Assert::IsTrue(pair.IsReconciled(), L"the demonstrator ran, with every key where it is needed");

    const DemonstratorComponents& components = Demonstrator();
    std::vector<std::span<const std::uint8_t>> sought;
    for (const std::vector<std::uint8_t>* file : {&components.tally, &components.ledger, &components.caller})
    {
      Assert::IsTrue(file->size() >= 4 * SOUGHT_BYTES, L"a component is long enough to look for");
      // From three places of each: its head, which every component shares most of, is not one of them.
      for (const std::size_t quarter : {1, 2, 3})
      {
        sought.push_back(std::span{*file}.subspan(quarter * file->size() / 4, SOUGHT_BYTES));
      }
    }

    std::size_t sealedCount = 0;
    for (const Side side : BOTH_SIDES)
    {
      std::size_t chunkCount = 0;
      for (const std::vector<std::uint8_t>& bytes : pair.StoreRecordsOf(side))
      {
        for (const std::span<const std::uint8_t> part : sought)
        {
          Assert::IsFalse(Holds(bytes, part), L"a record of the store holds a part of a component as it was compiled");
        }
        const auto record = Encoding::ReadStoreRecord(bytes);
        Assert::IsTrue(record.has_value(), L"every record is one the store reads");
        if (const auto* piece = std::get_if<Encoding::ItemPiece>(&*record))
        {
          Assert::IsTrue(piece->kind != Encoding::ItemKind::Component, L"a component lies in the store outside any chunk");
          if (piece->kind == Encoding::ItemKind::Chunk && piece->offsetBytes == 0 && piece->itemBytes == piece->bytes.size())
          {
            Assert::IsTrue(Encoding::ReadChunk(piece->bytes).has_value(), L"a chunk is not one of ADR-049");
            ++chunkCount;
          }
          continue;
        }
        for (const Encoding::StoreEntry& entry : std::get<Encoding::StoreCommit>(*record).entries)
        {
          if (const auto* kept = std::get_if<Encoding::KeptValueEntry>(&entry);
              kept != nullptr && kept->service == Encoding::KeepingService::Runtime && kept->value &&
              kept->name != Encoding::STARTED_PROGRAMS_NAME)
          {
            Assert::IsFalse(RuntimeServiceCore::ReadRuntimeRecord(*kept->value).has_value(), L"a record of the runtime's lies open");
            Assert::IsTrue(!kept->value->empty() && kept->value->front() == RuntimeServiceCore::KEPT_FORM, L"a record is not sealed");
            ++sealedCount;
          }
          else if (const auto* served = std::get_if<Encoding::ServedIntentEntry>(&entry))
          {
            Assert::IsFalse(RuntimeServiceCore::ReadStoredAnswer(served->served.reply).has_value(), L"an answer lies open");
            Assert::IsTrue(!served->served.reply.empty() && served->served.reply.front() == RuntimeServiceCore::KEPT_FORM,
                           L"an answer is not sealed");
            ++sealedCount;
          }
        }
      }
      Assert::IsTrue(chunkCount >= 4, L"the app's chunks and the object's are in the store");
    }
    Assert::IsTrue(sealedCount != 0, L"the run left records of the runtime and answers behind, and they were looked at");
  }
};

} // namespace Neuron::SystemTests
