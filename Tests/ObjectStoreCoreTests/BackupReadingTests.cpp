// Tests/ObjectStoreCoreTests/BackupReadingTests.cpp
//
// What a store lists for its device's backup (ObjectStoreCore/BackupReading.h, ADR-083): everything it holds is in one
// of the parts, whatever the parts' size, and what the parts say fits the index they were made from.
#include "pch.h"
#include "Encoding/BackupReading.h"
#include "Encoding/BackupRecords.h"
#include "ObjectStoreCore/BackupReading.h"
#include "ObjectStoreCore/ItemReading.h"
#include "Tests/ObjectStoreCoreTests/SyncWorld.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ObjectStoreCoreTests
{
namespace
{

/// Everything the parts said, put together.
struct Listed
{
  std::map<Hash256, std::vector<Hash256>> chains;    // by device: its items in order
  std::map<Hash256, std::vector<Hash256>> stretches; // by device: the names of its stretches' records
  std::map<Hash256, Hash256> credentials;            // by a credential's name: the record it is in
  std::vector<Encoding::BackedCredentialPlace> listedCredentials;
  std::vector<Encoding::BackedObject> objects;
  std::vector<Encoding::BackedChainEnd> ends;
  std::set<Encoding::BackupItemName> items;
  std::vector<Hash256> frontier;
  std::size_t partCount = 0;
};

[[nodiscard]] Listed ListAll(const ObjectStoreCore::StoreIndex& _index, std::size_t _partBytesMax)
{
  Listed listed;
  ObjectStoreCore::ItemReading reading;
  Encoding::BackupCursor from;
  for (;;)
  {
    const auto answer = ObjectStoreCore::AnswerForBackup(_index, Encoding::AskBackupPart{from}, reading, _partBytesMax);
    const auto& part = std::get<Encoding::BackupPart>(answer);
    // What the broker is sent reads as what the store meant.
    const auto bytes = Encoding::WriteBackupAnswer(answer);
    Assert::IsTrue(bytes.has_value(), L"a part does not write");
    Assert::IsTrue(Encoding::ReadBackupAnswer(*bytes) == Encoding::BackupAnswer{part});
    ++listed.partCount;
    Assert::IsTrue(listed.partCount < 10'000, L"the parts have no end");
    for (const Bytes& record : part.records)
    {
      const auto read = Encoding::ReadBackupRecord(record);
      Assert::IsTrue(read.has_value(), L"a record of a backup does not read");
      const Hash256 name = Encoding::NameOfNodeItem(Encoding::NodeItemKind::Record, record);
      if (const auto* chain = std::get_if<Encoding::BackedChain>(&*read))
      {
        std::vector<Hash256>& items = listed.chains[chain->device];
        Assert::AreEqual(static_cast<std::uint64_t>(items.size()), chain->start.number, L"a stretch does not follow the one before");
        std::vector<Encoding::LinkedItem> linked;
        for (const Encoding::BackedLink& link : chain->items)
        {
          items.push_back(link.name);
          linked.push_back({.kind = link.kind, .name = link.name});
          // What it says is behind a link is what the index has there.
          const bool isChange = _index.FindChange(link.name) != nullptr;
          Assert::IsTrue((link.kind == Encoding::LinkKind::Change && link.held != Encoding::BackedAs::NotHeld) == isChange);
        }
        // It ends at a link that the signatures in it are over, which holds only if each kind is the one in its link.
        const auto links = Encoding::FollowChain(chain->device, chain->start, linked);
        const auto signatures = Encoding::ReadSignatureRecord(chain->signatures);
        Assert::IsTrue(links && signatures && signatures->subject == links->hash, L"a stretch ends at a link nobody signed");
        listed.stretches[chain->device].push_back(name);
      }
      else if (const auto* credential = std::get_if<Encoding::BackedCredential>(&*read))
      {
        listed.credentials[Encoding::NameOf(credential->credential)] = name;
      }
      else if (const auto* list = std::get_if<Encoding::BackedCredentialList>(&*read))
      {
        listed.listedCredentials.insert(listed.listedCredentials.end(), list->credentials.begin(), list->credentials.end());
      }
    }
    listed.objects.insert(listed.objects.end(), part.objects.begin(), part.objects.end());
    listed.ends.insert(listed.ends.end(), part.chains.begin(), part.chains.end());
    listed.items.insert(part.items.begin(), part.items.end());
    if (part.isLast)
    {
      listed.frontier = part.logFrontier;
      return listed;
    }
    Assert::IsFalse(part.next == from, L"a part ends where it began");
    from = part.next;
  }
}

} // namespace

TEST_CLASS(BackupReadingTests)
{
public:
  TEST_METHOD(EverythingAStoreHoldsIsInOnePartOrAnother)
  {
    constexpr int WRITE_COUNT = 1200;
    SyncWorld world(1, 2);
    world.StartAll();
    // Enough changes for several stretches of a chain, and chunks large enough for several parts.
    std::vector<Hash256> objects;
    objects.reserve(3);
    for (int object = 0; object < 3; ++object)
    {
      objects.push_back(world.MustCreate(0));
    }
    for (int write = 0; write < WRITE_COUNT; ++write)
    {
      // Most by the first device, so that its chain is longer than one stretch.
      Assert::IsTrue(world.Write(write % 10 == 9 ? 1 : 0, objects[static_cast<std::size_t>(write) % objects.size()]));
      world.RunFor(SECOND / 20);
    }
    Assert::IsTrue(world.RunUntilSame(120 * SECOND), L"the two do not hold the same");
    const auto index = world.Index(0);
    // Whatever a part has room for: one record, a few, or everything.
    for (const std::size_t partBytesMax : {std::size_t{1}, std::size_t{700}, std::size_t{20'000}, ObjectStoreCore::ANSWER_PART_BYTES_MAX})
    {
      RequireEverything(*index, ListAll(*index, partBytesMax), partBytesMax);
    }
  }

  static void RequireEverything(const ObjectStoreCore::StoreIndex& _index, const Listed& _listed, std::size_t _partBytesMax)
  {
    const ObjectStoreCore::StoreIndex* index = &_index;
    Assert::IsTrue(_listed.partCount > 1 || _partBytesMax == ObjectStoreCore::ANSWER_PART_BYTES_MAX,
                   L"everything went in one part, so the parts' ends were not tried");

    std::size_t changeCount = 0;
    for (const auto& [name, object] : index->Objects())
    {
      changeCount += object.writes.size() + 1;
      // The change that made the object has the object's name. Without it no store takes the writes back in order.
      Assert::IsTrue(_listed.items.contains({.kind = Encoding::NodeItemKind::Change, .name = name}), L"an object's creation is in no part");
      for (const Hash256& write : object.writes)
      {
        Assert::IsTrue(_listed.items.contains({.kind = Encoding::NodeItemKind::Change, .name = write}), L"a change is in no part");
      }
      const auto told = std::ranges::find(_listed.objects, name, &Encoding::BackedObject::object);
      Assert::IsTrue(told != _listed.objects.end(), L"an object's heads are in no part");
      Assert::IsTrue(std::ranges::equal(told->heads, object.heads));
    }
    Assert::AreEqual(index->Objects().size(), _listed.objects.size());

    for (const auto& [device, chain] : index->Chains())
    {
      if (chain.line.empty())
      {
        continue;
      }
      const std::vector<Hash256>& items = _listed.chains.at(device);
      Assert::AreEqual(chain.line.size(), items.size());
      for (std::size_t place = 0; place != items.size(); ++place)
      {
        Assert::IsTrue(items[place] == chain.line[place].item);
      }
      const auto end = std::ranges::find(_listed.ends, device, &Encoding::BackedChainEnd::device);
      Assert::IsTrue(end != _listed.ends.end() && end->end == chain.end, L"a chain's end is not as the index has it");
      Assert::IsTrue(end->stretches == _listed.stretches.at(device), L"a chain's end does not name the records of its stretches");
    }
    Assert::IsTrue(
      std::ranges::any_of(_listed.chains, [](const auto& _chain) { return _chain.second.size() > Encoding::BACKUP_CHAIN_ITEMS; }),
      L"no chain was longer than one stretch");

    Assert::AreEqual(index->Items().size() + changeCount, _listed.items.size());
    for (const auto& [item, held] : index->Items())
    {
      Assert::IsTrue(
        _listed.items.contains({.kind = static_cast<Encoding::NodeItemKind>(static_cast<std::uint8_t>(item.first)), .name = item.second}));
    }
    // Every credential is in a record, and the lists say where, in the order the store holds them.
    Assert::AreEqual(_listed.credentials.size(), _listed.listedCredentials.size());
    std::size_t place = 0;
    for (const auto& held : index->CredentialsHeld())
    {
      if (_listed.credentials.contains(held.name))
      {
        Assert::IsTrue(_listed.listedCredentials.at(place).credential == held.name);
        Assert::IsTrue(_listed.listedCredentials.at(place).record == _listed.credentials.at(held.name));
        ++place;
      }
    }
    Assert::AreEqual(_listed.credentials.size(), place);
    Assert::IsFalse(_listed.frontier.empty());
    for (const Hash256& event : _listed.frontier)
    {
      Assert::IsTrue(index->HoldsRecord(event));
    }
  }

  TEST_METHOD(AStoreSaysWhetherItHoldsWhatABackupNames)
  {
    SyncWorld world(3, 2);
    world.StartAll();
    const Hash256 object = world.MustCreate(0);
    for (int write = 0; write < 5; ++write)
    {
      Assert::IsTrue(world.Write(0, object));
      world.RunFor(SECOND / 20);
    }
    Assert::IsTrue(world.RunUntilSame(60 * SECOND), L"the two do not hold the same");
    const auto index = world.Index(1);
    ObjectStoreCore::ItemReading reading;
    // Everything the store lists as a change it holds whole, and its key events it holds.
    Encoding::AskBackupHeld asked;
    for (const Encoding::BackupItemName& item : ListAll(*index, ObjectStoreCore::ANSWER_PART_BYTES_MAX).items)
    {
      if (item.kind == Encoding::NodeItemKind::Change)
      {
        asked.changes.push_back(item.name);
      }
    }
    Assert::IsTrue(asked.changes.size() >= 2);
    for (const auto& event : index->KeyEvents())
    {
      asked.records.push_back(event.name);
    }
    Assert::IsTrue(std::get<Encoding::BackupHeld>(ObjectStoreCore::AnswerForBackup(*index, asked, reading)).missingCount == 0);
    // A change and a record that are not here are counted, each once.
    asked.changes.push_back(Hash256{7});
    asked.records.push_back(Hash256{8});
    Assert::IsTrue(std::get<Encoding::BackupHeld>(ObjectStoreCore::AnswerForBackup(*index, asked, reading)).missingCount == 2);
    // A record is no change: a name is held as what it is asked as.
    Assert::IsTrue(std::get<Encoding::BackupHeld>(
                     ObjectStoreCore::AnswerForBackup(*index, Encoding::AskBackupHeld{.changes = asked.records, .records = {}}, reading))
                     .missingCount == asked.records.size());
  }
  TEST_METHOD(AnItemThatIsNotHereIsSaidNotToBe)
  {
    SyncWorld world(2, 1);
    world.StartAll();
    const auto index = world.Index(0);
    ObjectStoreCore::ItemReading reading;
    const auto answer = ObjectStoreCore::AnswerForBackup(
      *index, Encoding::AskBackupItem{.kind = Encoding::NodeItemKind::Chunk, .name = Hash256{7}, .offsetBytes = 0}, reading);
    Assert::IsTrue(std::get<Encoding::BackupItemPiece>(answer) == Encoding::BackupItemPiece{});
  }
};

} // namespace Neuron::ObjectStoreCoreTests
