// Tests/SystemTests/SealedStoreTests.cpp
//
// What the two object stores hold once the demonstrator has run: nothing of an app, of an object's content or of the
// runtime's own records that can be read without a key (Design/Objects.md, "Encryption and keys"; ADR-072, ADR-073).
// The files are read as whoever takes the disk would read them.
#include "pch.h"
#include "Tests/SystemTests/SimulatedPair.h"

#include "Encoding/Chunk.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/DeviceLock.h"
#include "Encoding/StartedPrograms.h"
#include "RuntimeServiceCore/ContentSeal.h"
#include "RuntimeServiceCore/RuntimeRecords.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <variant>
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

/// What whoever takes the disk learns from one thing a store keeps (ADR-144, "What the store still shows").
enum class Shown : std::uint8_t
{
  Nothing, // sealed whole
  Readable // names, sizes, times, who signed: no content and no secret
};

struct KeptThing
{
  std::string_view name;
  Shown shown;
};

// Every thing a store may keep, by the name this test gives it. A store that keeps anything else fails the test: whoever
// adds a kind of item, an entry or a kept value says here what a locked device's disk gives away with it, and says the
// same in ADR-144.
constexpr KeptThing KEPT_THINGS[] = {
  {"item chunk", Shown::Nothing},
  {"item manifest", Shown::Readable},
  {"item epoch record", Shown::Readable}, // the names of its readers, and a wrap for each
  {"item key grant", Shown::Readable},
  {"entry change", Shown::Readable}, // its content is sealed (ADR-073); who wrote it, when and after what is not
  {"entry key event", Shown::Readable},
  {"entry credential", Shown::Readable},
  {"entry signature", Shown::Readable},
  {"entry chain link", Shown::Readable},
  {"entry served intent", Shown::Readable}, // the reply is sealed; the caller and the intent's name are not
  {"entry drop key events", Shown::Readable},
  {"entry cache store", Shown::Readable},
  {"entry drop chunks", Shown::Readable},
  {"entry copy begun", Shown::Readable},
  {"entry copy whole", Shown::Readable},
  {"entry chain signatures kept", Shown::Readable},
  {"entry forget intents", Shown::Readable},
  {"entry day count", Shown::Readable}, // how many days the store counted, and the last times of its clock (ADR-130)
  // Which version became the head on which counted day, which device's word a version stood by, and the names of
  // the chunks of a version that was given up (ADR-130). No content.
  {"entry version notes", Shown::Readable},
  // As a lock record: which machine and device, and the kind and salt of each lock. A lock of kind 2 also shows which
  // root key opens it, and that key's credential for unlocking by its ID and public key.
  {"broker 1 device keys", Shown::Readable},
  {"broker 2 time floor", Shown::Readable},
  {"broker 3 owner inbox", Shown::Readable},
  {"broker 4 owner outbox", Shown::Readable},
  {"broker 5 machine keys", Shown::Readable}, // as a lock record
  {"broker 6 known machines", Shown::Readable},
  {"broker 7 served machines", Shown::Readable},
  {"broker 8 backup book", Shown::Readable},
  {"broker 9 withheld devices", Shown::Readable},
  {"broker 10 recovery note", Shown::Readable},
  {"broker 11 recovery key locks", Shown::Readable}, // each lock's root key and salt; the key itself is sealed
  {"broker 12 told locks", Shown::Readable},
  {"broker 13 device addresses", Shown::Readable},
  {"runtime started programs", Shown::Readable},
  {"runtime record", Shown::Nothing},
};

constexpr std::string_view BROKER_VALUES[] = {
  "",
  "broker 1 device keys",
  "broker 2 time floor",
  "broker 3 owner inbox",
  "broker 4 owner outbox",
  "broker 5 machine keys",
  "broker 6 known machines",
  "broker 7 served machines",
  "broker 8 backup book",
  "broker 9 withheld devices",
  "broker 10 recovery note",
  "broker 11 recovery key locks",
  "broker 12 told locks",
  "broker 13 device addresses",
};

constexpr std::string_view ENTRIES[] = {
  "entry change",
  "entry key event",
  "entry credential",
  "entry signature",
  "entry chain link",
  "entry served intent",
  "",
  "entry drop key events",
  "entry cache store",
  "entry drop chunks",
  "entry copy begun",
  "entry copy whole",
  "entry chain signatures kept",
  "entry forget intents",
  "entry day count",
  "entry version notes",
};
static_assert(std::size(ENTRIES) == std::variant_size_v<Encoding::StoreEntry>,
              "a new entry of the store: say in KEPT_THINGS and in ADR-144 what it shows of a locked device");

[[nodiscard]] std::string NameOfItemKind(Encoding::ItemKind _kind)
{
  switch (_kind)
  {
  case Encoding::ItemKind::Chunk:
    return "item chunk";
  case Encoding::ItemKind::Manifest:
    return "item manifest";
  case Encoding::ItemKind::Component:
    return "item component";
  case Encoding::ItemKind::EpochRecord:
    return "item epoch record";
  case Encoding::ItemKind::KeyGrant:
    return "item key grant";
  }
  return "item of an unknown kind";
}

[[nodiscard]] std::string NameOfKeptValue(const Encoding::KeptValueEntry& _kept)
{
  if (_kept.service == Encoding::KeepingService::Runtime)
  {
    return _kept.name == Encoding::STARTED_PROGRAMS_NAME ? "runtime started programs" : "runtime record";
  }
  for (std::size_t number = 1; number < std::size(BROKER_VALUES); ++number)
  {
    if (_kept.name == Crypto::Hash256{static_cast<std::uint8_t>(number)})
    {
      return std::string(BROKER_VALUES[number]);
    }
  }
  return "a value of the broker's that this test does not know";
}

[[nodiscard]] const KeptThing* FindKeptThing(std::string_view _name) noexcept
{
  for (const KeptThing& thing : KEPT_THINGS)
  {
    if (thing.name == _name)
    {
      return &thing;
    }
  }
  return nullptr;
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

  // What the disk of a locked device still gives away (ADR-144). A store that keeps a thing this test does not know
  // fails it, so the list in that ADR can't fall behind unseen.
  TEST_METHOD(AStoreKeepsNothingThatTheListOfWhatItShowsDoesNotName)
  {
    SimulatedPair pair(1);
    pair.LaunchBoth();
    pair.RequireSaid(Side::Edge, CALLER_IS_DONE, 200 * SECOND);
    Assert::IsTrue(pair.IsReconciled(), L"the demonstrator ran");

    std::set<std::string> found;
    std::vector<Encoding::SigningSecret> secrets; // every secret key of the two machines
    for (const Side side : BOTH_SIDES)
    {
      for (const std::vector<std::uint8_t>& bytes : pair.StoreRecordsOf(side))
      {
        const auto record = Encoding::ReadStoreRecord(bytes);
        Assert::IsTrue(record.has_value(), L"every record is one the store reads");
        if (const auto* piece = std::get_if<Encoding::ItemPiece>(&*record))
        {
          found.insert(NameOfItemKind(piece->kind));
          continue;
        }
        for (const Encoding::StoreEntry& entry : std::get<Encoding::StoreCommit>(*record).entries)
        {
          const auto* kept = std::get_if<Encoding::KeptValueEntry>(&entry);
          found.insert(kept != nullptr ? NameOfKeptValue(*kept) : std::string(ENTRIES[entry.index()]));
          // A machine's keys are kept as a lock record and as nothing else (ADR-144). The lock of these is a
          // stand-in's, so the test can open it and learn which bytes must be nowhere.
          if (kept != nullptr && kept->service == Encoding::KeepingService::Broker && kept->value &&
              (kept->name == Encoding::KEPT_DEVICE_KEYS || kept->name == Encoding::KEPT_MACHINE_KEYS))
          {
            Assert::IsTrue(Encoding::IsDeviceLockRecord(*kept->value), L"a machine's keys lie open in its store");
            if (const auto device = Encoding::ReadKeptDeviceKeys(*kept->value))
            {
              for (const auto* keys : {&device->deviceKeys, &device->workingKeys, &device->unwrappingKeys})
              {
                secrets.insert(secrets.end(), keys->begin(), keys->end());
              }
            }
            else
            {
              const auto machine = Encoding::ReadKeptMachineKeys(*kept->value);
              Assert::IsTrue(machine.has_value(), L"a lock record holds no keys that the test's secret opens");
              if (!machine)
              {
                return;
              }
              secrets.insert(secrets.end(), machine->signingKeys.begin(), machine->signingKeys.end());
              secrets.insert(secrets.end(), machine->unwrappingKeys.begin(), machine->unwrappingKeys.end());
            }
          }
        }
      }
    }

    for (const std::string& name : found)
    {
      const std::wstring wide(name.begin(), name.end());
      Assert::IsTrue(FindKeptThing(name) != nullptr, (L"the store keeps a thing that no list says what it shows: " + wide).c_str());
    }
    // No secret key of either machine is anywhere in what its store wrote, whatever the record around it is: the store
    // is only ever added to, so a secret that was written open once would still be here.
    Assert::IsTrue(secrets.size() >= 6, L"both devices have a device key, a working key and an unwrapping key");
    for (const Side side : BOTH_SIDES)
    {
      for (const std::vector<std::uint8_t>& bytes : pair.StoreRecordsOf(side))
      {
        for (const Encoding::SigningSecret& secret : secrets)
        {
          Assert::IsFalse(Holds(bytes, secret.Bytes().first(16)), L"a secret key lies open in a store");
        }
      }
    }
    for (const std::string_view expected : {"item chunk", "item manifest", "item epoch record", "entry change", "entry key event",
                                            "entry chain link", "broker 2 time floor", "runtime record"})
    {
      Assert::IsTrue(found.contains(std::string(expected)), L"the run left less in the stores than this test looks at");
    }
  }
};

} // namespace Neuron::SystemTests
