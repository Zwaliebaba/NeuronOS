// Tests/FixtureCoreTests/FixtureStateTests.cpp
//
// What the fixture says of itself, checked by others: the key-event log by the rules, every signature by
// Crypto::VerifySignature, and every record by the object store's own index and judge.
#include "pch.h"
#include "Tests/FixtureCoreTests/FixtureWorld.h"
#include "Crypto/HashBasedSigningKey.h"
#include "Crypto/HashKind.h"
#include "Crypto/KeyWrap.h"
#include "Crypto/Signature.h"
#include "Crypto/SigningKey.h"
#include "Crypto/XWing.h"
#include "Encoding/Approval.h"
#include "Encoding/Change.h"
#include "Encoding/Chunk.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/DeviceLock.h"
#include "Encoding/EpochKey.h"
#include "Encoding/EpochRecord.h"
#include "Encoding/HostingDecision.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/Keys.h"
#include "Encoding/Manifest.h"
#include "Encoding/RecoveryKeyLocks.h"
#include "Encoding/SigningChain.h"
#include "Encoding/StartedPrograms.h"
#include "Encoding/Token.h"
#include "Encoding/WorkingKeyCertificate.h"
#include "ObjectStoreCore/CommitJudge.h"
#include "ObjectStoreCore/ItemReading.h"
#include "ObjectStoreCore/StoreIndex.h"
#include "Rules/KeyEventLists.h"
#include "Rules/KeyEventLog.h"
#include "RuntimeServiceCore/ContentSeal.h"
#include "Tools/FixtureCore/FixtureKeys.h"
#include "Tools/FixtureCore/OwnerBox.h"

#include <algorithm>
#include <map>
#include <optional>
#include <utility>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::FixtureCoreTests
{

namespace
{

/// Every key group the fixture names, by its name.
using Groups = std::map<Crypto::Hash256, Encoding::KeyGroup>;

void AddGroup(Groups& _groups, const Encoding::KeyGroup& _group)
{
  const auto name = Encoding::NameOf(_group);
  Assert::IsTrue(name.has_value());
  if (name)
  {
    _groups[*name] = _group;
  }
}

/// The bytes of an item in these records, read as the store reads them, or none if the store has no such item.
std::optional<Bytes> ItemIn(const std::vector<Bytes>& _records, const ObjectStoreCore::StoreIndex& _index, Encoding::ItemKind _kind,
                            const Crypto::Hash256& _name)
{
  const ObjectStoreCore::HeldItem* item = _index.FindItem(_kind, _name);
  if (item == nullptr)
  {
    return std::nullopt;
  }
  ObjectStoreCore::ItemReading reading;
  const Bytes* bytes = reading.Find(_kind, _name, *item);
  while (const auto record = reading.NextRecord())
  {
    reading.NoteAsked();
    Assert::IsTrue(reading.Take(*record, _records.at(static_cast<std::size_t>(*record - 1))).has_value());
  }
  bytes = reading.Find(_kind, _name, *item);
  return bytes == nullptr ? std::nullopt : std::optional(*bytes);
}

/// The one group signature of the record that follows, checked over `_subject`. Gives the group that signed.
std::vector<Crypto::Hash256> RequireSignedBy(std::size_t _count, const Groups& _groups, const Encoding::StoreEntry& _entry,
                                             const Crypto::Hash256& _subject)
{
  const auto* signatures = std::get_if<Encoding::SignatureEntry>(&_entry);
  Assert::IsNotNull(signatures, L"a signature record follows what it signs");
  const auto record = Encoding::ReadSignatureRecord(signatures->signatures);
  Assert::IsTrue(record.has_value() && record->subject == _subject && record->groups.size() == _count);
  std::vector<Crypto::Hash256> signers;
  for (const Encoding::GroupSignature& group : record->groups)
  {
    const auto found = _groups.find(group.keyGroup);
    Assert::IsTrue(found != _groups.end() && found->second.keys.size() == 1 && group.signatures.size() == 1,
                   L"the signer is a group of the fixture's");
    const Encoding::PublicKey& key = found->second.keys.front();
    const Encoding::Signature& signature = group.signatures.front();
    Assert::IsTrue(
      Crypto::VerifySignature({.algorithm = static_cast<Crypto::SignatureAlgorithm>(key.algorithm), .bytes = key.bytes}, _subject,
                              {.algorithm = static_cast<Crypto::SignatureAlgorithm>(signature.algorithm), .bytes = signature.bytes}) ==
      Crypto::SignatureFault::None);
    signers.push_back(group.keyGroup);
  }
  return signers;
}

Crypto::Hash256 RequireSigned(const Groups& _groups, const Encoding::StoreEntry& _entry, const Crypto::Hash256& _subject)
{
  return RequireSignedBy(1, _groups, _entry, _subject).front();
}

Crypto::Hash256 NameOfGroup(const Encoding::KeyGroup& _group)
{
  const auto name = Encoding::NameOf(_group);
  Assert::IsTrue(name.has_value());
  return name ? *name : Crypto::Hash256{};
}

/// Whether the secret of a DeviceKeys record makes the key group.
bool Makes(const std::vector<Encoding::SigningSecret>& _secrets, const Encoding::KeyGroup& _group)
{
  if (_secrets.size() != 1 || _group.keys.size() != 1 || _secrets.front().byteCount != Crypto::HASH256_BYTES)
  {
    return false;
  }
  const Crypto::SigningKey key(_secrets.front().Bytes().first<Crypto::HASH256_BYTES>());
  return std::ranges::equal(key.PublicKey().bytes, _group.keys.front().bytes);
}

} // namespace

TEST_CLASS(FixtureStateTests)
{
public:
  TEST_METHOD(OneSeedGivesTheSameBytesAndAnotherGivesOthers)
  {
    const World world;
    const auto first = world.Build(1);
    const auto again = world.Build(1);
    const auto other = world.Build(2);
    Assert::IsTrue(first.centerRecords == again.centerRecords && first.edgeRecords == again.edgeRecords);
    Assert::IsFalse(first.names.identity == other.names.identity);
    Assert::IsFalse(first.names.mergeObject == other.names.mergeObject);
  }

  TEST_METHOD(TheLogPassesTheRules)
  {
    const World world;
    const auto state = world.Build();
    for (const auto* records : {&state.centerRecords, &state.edgeRecords})
    {
      std::vector<Rules::KeyEvent> events;
      std::vector<Encoding::KeyEvent> read;
      read.reserve(8);
      for (const Encoding::StoreEntry& entry : EntriesOf(*records))
      {
        const auto* logged = std::get_if<Encoding::KeyEventEntry>(&entry);
        if (logged == nullptr)
        {
          continue;
        }
        const auto readEvent = Encoding::ReadKeyEvent(logged->event);
        Assert::IsTrue(readEvent.has_value());
        read.push_back(*readEvent);
        Rules::KeyEvent event;
        event.id = Crypto::HashOf(Crypto::HashKind::KeyEvent, logged->event);
        event.restsOn = read.back().restsOn;
        event.hadSeen = read.back().hadSeen;
        if (const auto* inception = std::get_if<Encoding::Inception>(&read.back().body))
        {
          event.kind = Rules::KeyEventKind::Inception;
          Assert::AreEqual(std::size_t{2}, inception->rootKeys.size());
          event.rootKeys = {NameOfGroup(inception->rootKeys[0]), NameOfGroup(inception->rootKeys[1])};
          event.fallbackCommitment = inception->fallbackCommitment;
        }
        else
        {
          const auto* added = std::get_if<Encoding::AddDevice>(&read.back().body);
          Assert::IsNotNull(added, L"the log has an inception and two devices, and nothing else");
          event.kind = Rules::KeyEventKind::AddDevice;
          event.signer = events.front().rootKeys[0];
          event.role = added->role == Encoding::DeviceRole::Home ? Rules::DeviceRole::Home : Rules::DeviceRole::Node;
          event.isInteractive = added->isInteractive;
          event.isRented = added->nodePlace == Encoding::NodePlace::Rented;
        }
        // Each is written as a device that holds the events before it writes it.
        Rules::KeyEventLists lists = Rules::ListsFor(Rules::JudgeLog(events, state.names.identity), event);
        std::ranges::sort(lists.restsOn);
        std::ranges::sort(lists.hadSeen);
        Assert::IsTrue(lists.restsOn == read.back().restsOn && lists.hadSeen == read.back().hadSeen);
        events.push_back(event);
      }
      const Rules::JudgedLog log = Rules::JudgeLog(events, state.names.identity);
      Assert::IsTrue(log.fault == Rules::LogFault::None && log.hasInception && !log.isContested);
      Assert::AreEqual(std::size_t{3}, log.events.size());
      Assert::IsTrue(
        std::ranges::all_of(log.standings, [](Rules::EventStanding _standing) { return _standing == Rules::EventStanding::Counts; }));
      Assert::AreEqual(std::size_t{2}, Rules::MemberCount(log));
      const Rules::DeviceStanding center = Rules::StandingOf(log, state.names.centerDevice);
      const Rules::DeviceStanding edge = Rules::StandingOf(log, state.names.edgeDevice);
      Assert::IsTrue(center.isYours && center.role == Rules::DeviceRole::Home);
      Assert::IsTrue(edge.isYours && edge.role == Rules::DeviceRole::Node && !edge.isRented);
    }
  }

  TEST_METHOD(EverySignatureVerifiesAndEveryDeviceHasItsKeys)
  {
    const World world;
    const auto state = world.Build();
    const auto entries = EntriesOf(state.centerRecords);
    Groups groups;
    std::map<Crypto::Hash256, Encoding::KeyGroup> signing; // by device
    std::map<Crypto::Hash256, Encoding::KeyGroup> working; // by certificate
    std::map<Crypto::Hash256, Crypto::Hash256> certifies;  // certificate to device
    Encoding::ItemLink chainEnd;
    std::size_t signedCount = 0;
    std::size_t epochCount = 0;
    std::map<Crypto::Hash256, Encoding::KeyGroup> unwrapping; // by device
    for (std::size_t index = 0; index < entries.size(); ++index)
    {
      if (const auto* logged = std::get_if<Encoding::KeyEventEntry>(&entries[index]))
      {
        const auto event = Encoding::ReadKeyEvent(logged->event);
        Assert::IsTrue(event.has_value());
        const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::KeyEvent, logged->event);
        if (const auto* inception = std::get_if<Encoding::Inception>(&event->body))
        {
          Assert::IsTrue(std::ranges::find(inception->algorithms.signing, std::uint32_t{1}) != inception->algorithms.signing.end());
          for (const auto& root : inception->rootKeys)
          {
            AddGroup(groups, root);
          }
        }
        else if (const auto* added = std::get_if<Encoding::AddDevice>(&event->body))
        {
          AddGroup(groups, added->signingKeys);
          signing[name] = added->signingKeys;
          unwrapping[name] = added->unwrappingKeys;
        }
        (void)RequireSigned(groups, entries.at(index + 1), name);
        ++signedCount;
      }
      else if (const auto* approved = std::get_if<Encoding::CredentialEntry>(&entries[index]);
               approved != nullptr && approved->kind == Encoding::CredentialKind::Approval)
      {
        const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::Approval, approved->credential);
        const auto approval = Encoding::ReadApproval(approved->credential);
        Assert::IsTrue(approval.has_value() && name == state.names.approval && approval->task == state.names.task);
        const std::vector<Crypto::Hash256> signers = RequireSignedBy(2, groups, entries.at(index + 1), name);
        Assert::IsTrue(std::ranges::contains(signers, approval->approvedBy), L"a root key approves");
        Assert::IsTrue(std::ranges::contains(signers, NameOfGroup(working.at(state.names.centerCertificate))),
                       L"and the device that decides the task records it");
        ++signedCount;
      }
      else if (const auto* credential = std::get_if<Encoding::CredentialEntry>(&entries[index]))
      {
        const Crypto::HashKind kind = credential->kind == Encoding::CredentialKind::WorkingKeyCertificate
                                        ? Crypto::HashKind::WorkingKeyCertificate
                                      : credential->kind == Encoding::CredentialKind::Token ? Crypto::HashKind::Token
                                                                                            : Crypto::HashKind::HostingDecision;
        const Crypto::Hash256 name = Crypto::HashOf(kind, credential->credential);
        const Crypto::Hash256 signer = RequireSigned(groups, entries.at(index + 1), name);
        ++signedCount;
        if (credential->kind == Encoding::CredentialKind::WorkingKeyCertificate)
        {
          const auto certificate = Encoding::ReadWorkingKeyCertificate(credential->credential);
          Assert::IsTrue(certificate.has_value());
          Assert::IsTrue(signer == NameOfGroup(signing.at(certificate->device)), L"a device signs its own certificate");
          AddGroup(groups, certificate->workingKeys);
          working[name] = certificate->workingKeys;
          certifies[name] = certificate->device;
        }
        else
        {
          Assert::IsTrue(signer == NameOfGroup(working.at(state.names.centerCertificate)),
                         L"the central machine's working key signs decisions and tokens");
          if (credential->kind == Encoding::CredentialKind::Token)
          {
            const auto token = Encoding::ReadToken(credential->credential);
            Assert::IsTrue(token.has_value() && token->caveats.empty() && !token->authority);
          }
        }
      }
      else if (const auto* change = std::get_if<Encoding::ChangeEntry>(&entries[index]))
      {
        const auto read = Encoding::ReadChange(change->change);
        Assert::IsTrue(read.has_value());
        Assert::IsTrue(read->place.number == chainEnd.number + 1 && read->place.previous == chainEnd.hash,
                       L"the creations follow each other on one chain");
        const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::Change, change->change);
        chainEnd = {.number = read->place.number,
                    .hash = Encoding::LinkOf(read->signer.device, read->place, Encoding::LinkKind::Change, name)};
        Assert::IsTrue(RequireSigned(groups, entries.at(index + 1), chainEnd.hash) == NameOfGroup(working.at(read->signer.certificate)));
        ++signedCount;
      }
      else if (const auto* link = std::get_if<Encoding::ChainLinkEntry>(&entries[index]))
      {
        // The record of the app's epoch, which stands in its signer's chain as a change does (ADR-072).
        Assert::IsTrue(link->link.number == chainEnd.number + 1 && link->link.previous == chainEnd.hash,
                       L"the epoch's record follows the creations on the same chain");
        Assert::IsTrue(link->device == state.names.centerDevice, L"the publisher starts the app's epoch");
        chainEnd = {.number = link->link.number,
                    .hash = Encoding::LinkOf(link->device, {.number = link->link.number, .previous = link->link.previous}, link->link.kind,
                                             link->link.item)};
        Assert::IsTrue(RequireSigned(groups, entries.at(index + 1), chainEnd.hash) ==
                       NameOfGroup(working.at(state.names.centerCertificate)));
        ++signedCount;
        ++epochCount;
      }
    }
    // Three events, two certificates, five hosting decisions, two tokens, four creations, the app's epoch and its version.
    Assert::AreEqual(std::size_t{19}, signedCount);
    Assert::AreEqual(std::size_t{1}, epochCount);
    Assert::AreEqual(std::uint64_t{6}, chainEnd.number);

    for (const auto& [records, device, certificate] :
         {std::tuple{&state.centerRecords, state.names.centerDevice, state.names.centerCertificate},
          std::tuple{&state.edgeRecords, state.names.edgeDevice, state.names.edgeCertificate}})
    {
      std::size_t keptCount = 0;
      for (const Encoding::StoreEntry& entry : EntriesOf(*records))
      {
        const auto* kept = std::get_if<Encoding::KeptValueEntry>(&entry);
        if (kept != nullptr && kept->service == Encoding::KeepingService::Broker && kept->name == Encoding::KEPT_RECOVERY_KEY_LOCKS)
        {
          // The recovery key's private half, locked once for each root key under a stand-in secret, on the home device
          // alone (ADR-136). Each lock opens under the secret the seed gives, to the key the epoch is wrapped for.
          Assert::IsTrue(device == state.names.centerDevice, L"a machine that is no home device holds the locked recovery key");
          const auto locks = Encoding::ReadRecoveryKeyLocks(kept->value.value_or(Bytes{}));
          Assert::IsTrue(locks.has_value() && locks->identity == state.names.identity && locks->locks.size() == 2);
          for (const auto& [rootKey, purpose] : {std::pair{FixtureCore::FixtureRootKey::One, FixtureCore::LOCK_SECRET_OF_ROOT_KEY_ONE},
                                                 std::pair{FixtureCore::FixtureRootKey::Two, FixtureCore::LOCK_SECRET_OF_ROOT_KEY_TWO}})
          {
            const auto name = FixtureCore::RootKeyName(FixtureCore::FixtureSeed{1}, rootKey);
            const auto lock = std::ranges::find(locks->locks, name.value_or(Crypto::Hash256{}), &Encoding::RecoveryKeyLock::rootKey);
            Assert::IsTrue(lock != locks->locks.end() && lock->kind == Encoding::LockSecretKind::StandIn);
            Crypto::SecretBytes<Crypto::XWING_SEED_BYTES> seed;
            Assert::IsTrue(Encoding::UnlockRecoveryKey(locks->identity, locks->recoveryKey, *lock,
                                                       FixtureCore::FixtureSecret(FixtureCore::FixtureSeed{1}, purpose), seed));
            const Crypto::XWingPrivateKey opened(seed.View());
            const auto publicHalf = opened.PublicKey();
            const Encoding::KeyGroup group{
              .keys = {{.algorithm = Crypto::WRAP_ALGORITHM_XWING, .bytes = {publicHalf.begin(), publicHalf.end()}}}};
            Assert::IsTrue(Encoding::NameOf(group) == locks->recoveryKey, L"a lock opens to another key than the recovery key");
          }
        }
        else if (kept != nullptr && kept->service == Encoding::KeepingService::Broker)
        {
          Assert::IsTrue(kept->name == Encoding::KEPT_DEVICE_KEYS && kept->value.has_value());
          // Under a lock, and no secret in the clear (ADR-144). The lock is a stand-in's, which this opens as a broker does.
          Assert::IsTrue(Encoding::IsDeviceLockRecord(kept->value.value_or(Bytes{})), L"a device's keys lie open in the fixture");
          const auto keys = Encoding::ReadKeptDeviceKeys(kept->value.value_or(Bytes{}));
          Assert::IsTrue(keys.has_value() && keys->sealing == Encoding::KeySealing::Open);
          Assert::IsTrue(keys->identity == state.names.identity && keys->device == device && keys->certificate == certificate);
          Assert::IsTrue(Makes(keys->deviceKeys, signing.at(device)));
          Assert::IsTrue(Makes(keys->workingKeys, working.at(certificate)));
          // The key that object keys are wrapped for: the X-Wing key the log names for the device (ADR-039).
          Assert::IsTrue(keys->unwrappingKeys.size() == 1 && keys->unwrappingKeys[0].algorithm == Crypto::WRAP_ALGORITHM_XWING &&
                         keys->unwrappingKeys[0].Bytes().size() == Crypto::XWING_SEED_BYTES);
          const Crypto::XWingPrivateKey own(keys->unwrappingKeys[0].Bytes().first<Crypto::XWING_SEED_BYTES>());
          const Encoding::KeyGroup& named = unwrapping.at(device);
          Assert::IsTrue(named.keys.size() == 1 && named.keys[0].algorithm == Crypto::WRAP_ALGORITHM_XWING &&
                         std::ranges::equal(named.keys[0].bytes, own.PublicKey()));
          ++keptCount;
        }
      }
      Assert::AreEqual(std::size_t{1}, keptCount);
    }
  }

  TEST_METHOD(TheObjectStoreTakesEveryRecordAndJudgesEveryCommitAsFitting)
  {
    const World world;
    const auto state = world.Build();
    for (const bool isCenter : {true, false})
    {
      const auto& records = isCenter ? state.centerRecords : state.edgeRecords;
      // As the store reads its records at a start.
      ObjectStoreCore::StoreIndex replayed;
      for (const Bytes& record : records)
      {
        Assert::IsTrue(replayed.TakeRecord(record).has_value());
      }
      // And as it would judge them, were they handed to it: the central machine makes its own, the edge is brought them.
      ObjectStoreCore::StoreIndex judged;
      for (const Bytes& bytes : records)
      {
        const auto record = Encoding::ReadStoreRecord(bytes);
        Assert::IsTrue(record.has_value());
        if (const auto* commit = std::get_if<Encoding::StoreCommit>(&*record))
        {
          auto taken = ObjectStoreCore::JudgeCommit(
            judged, *commit, isCenter ? ObjectStoreCore::CommitOrigin::Own : ObjectStoreCore::CommitOrigin::Settled, {}, {}, 0, {});
          Assert::IsTrue(taken.has_value());
          if (taken)
          {
            judged.TakeCommit(std::move(*taken));
          }
        }
        else
        {
          Assert::IsTrue(judged.TakeRecord(bytes).has_value());
        }
      }
      for (const Crypto::Hash256& object : {state.names.task, state.names.app, state.names.mergeObject, state.names.centralObject})
      {
        Assert::IsNotNull(replayed.FindObject(object));
      }
      const ObjectStoreCore::HeldChain* chain = judged.FindChain(state.names.centerDevice);
      Assert::IsTrue(chain != nullptr && chain->end.number == 6);
    }
  }

  TEST_METHOD(TheAppIsSealedInAnEpochBothMachinesOpen)
  {
    const World world;
    const auto state = world.Build();
    for (const bool isCenter : {true, false})
    {
      const auto& records = isCenter ? state.centerRecords : state.edgeRecords;
      ObjectStoreCore::StoreIndex store;
      std::optional<Crypto::XWingPrivateKey> own;
      for (const Bytes& bytes : records)
      {
        Assert::IsTrue(store.TakeRecord(bytes).has_value());
        const auto record = Encoding::ReadStoreRecord(bytes);
        const auto* commit = record ? std::get_if<Encoding::StoreCommit>(&*record) : nullptr;
        for (const Encoding::StoreEntry& entry : commit != nullptr ? commit->entries : std::vector<Encoding::StoreEntry>{})
        {
          if (const auto* kept = std::get_if<Encoding::KeptValueEntry>(&entry);
              kept != nullptr && kept->service == Encoding::KeepingService::Broker && kept->name == Encoding::KEPT_DEVICE_KEYS)
          {
            const auto keys = Encoding::ReadKeptDeviceKeys(kept->value.value_or(Bytes{}));
            Assert::IsTrue(keys.has_value() && keys->unwrappingKeys.size() == 1);
            own.emplace(keys->unwrappingKeys[0].Bytes().first<Crypto::XWING_SEED_BYTES>());
          }
        }
      }
      Assert::IsTrue(own.has_value(), L"the device has its unwrapping key");
      const ObjectStoreCore::HeldObject* app = store.FindObject(state.names.app);
      Assert::IsNotNull(app);
      // The app's one version: every chunk is sealed, in one epoch, whose key this machine's wrap gives.
      std::size_t chunkCount = 0;
      for (const Bytes& bytes : records)
      {
        const auto record = Encoding::ReadStoreRecord(bytes);
        const auto* piece = record ? std::get_if<Encoding::ItemPiece>(&*record) : nullptr;
        if (piece == nullptr || piece->kind != Encoding::ItemKind::Manifest || piece->offsetBytes != 0 ||
            piece->itemBytes != piece->bytes.size())
        {
          continue;
        }
        const auto manifest = Encoding::ReadManifest(piece->bytes);
        Assert::IsTrue(manifest.has_value() && manifest->object == state.names.app && !manifest->chunks.empty());
        for (const Encoding::ManifestChunk& named : manifest->chunks)
        {
          const auto epochBytes = ItemIn(records, store, Encoding::ItemKind::EpochRecord, named.epoch);
          Assert::IsTrue(epochBytes.has_value(), L"the epoch's record is in the store");
          const auto epoch = Encoding::ReadEpochRecord(*epochBytes);
          Assert::IsTrue(epoch.has_value() && epoch->head.object == state.names.app && epoch->readers.size() == 2 &&
                         epoch->head.hostingDecisions.size() == 2);
          const auto context = Encoding::WrapContextOf(epoch->head);
          Assert::IsTrue(context.has_value());
          std::optional<Encoding::EpochKey> key;
          for (const Encoding::WrappedKey& wrap : epoch->readers)
          {
            if (auto opened = Encoding::OpenEpochKey(*context, epoch->head.keyCommitment, *own, wrap))
            {
              key = std::move(opened);
            }
          }
          Assert::IsTrue(key.has_value(), L"one wrap opens for this machine");
          Assert::IsFalse(Encoding::OpenEpochKey(*context, epoch->head.keyCommitment, *own, epoch->recovery).has_value(),
                          L"the recovery key's wrap opens for a device");
          const auto chunk = ItemIn(records, store, Encoding::ItemKind::Chunk, named.address);
          Assert::IsTrue(chunk.has_value(), L"the chunk is in the store");
          Assert::IsTrue(Encoding::ReadChunk(*chunk).has_value(), L"a chunk is one of ADR-049");
          Assert::IsTrue(RuntimeServiceCore::OpenContent(*key, named.epoch, named.writer, *chunk).has_value(),
                         L"the chunk opens with the epoch's key for its writer");
          ++chunkCount;
        }
      }
      Assert::IsTrue(chunkCount >= 3, L"the publication and a build of each component");
    }
  }

  TEST_METHOD(TheEdgeAloneIsToldToStartTheCaller)
  {
    const World world;
    const auto state = world.Build();
    const auto startedOf = [](const std::vector<Bytes>& _records)
    {
      std::vector<Encoding::StartedPrograms> found;
      for (const Encoding::StoreEntry& entry : EntriesOf(_records))
      {
        const auto* kept = std::get_if<Encoding::KeptValueEntry>(&entry);
        if (kept != nullptr && kept->service == Encoding::KeepingService::Runtime)
        {
          Assert::IsTrue(kept->name == Encoding::STARTED_PROGRAMS_NAME);
          const auto programs = Encoding::ReadStartedPrograms(kept->value.value_or(Bytes{}));
          Assert::IsTrue(programs.has_value());
          found.push_back(programs.value_or(Encoding::StartedPrograms{}));
        }
      }
      return found;
    };
    Assert::IsTrue(startedOf(state.centerRecords).empty());
    const auto started = startedOf(state.edgeRecords);
    Assert::AreEqual(std::size_t{1}, started.size());
    Assert::AreEqual(std::size_t{1}, started.at(0).programs.size());
    const Encoding::StartedProgram& caller = started.at(0).programs.at(0);
    Assert::IsTrue(state.names.callerComponent == caller.component && caller.app == state.names.app);
    Assert::IsTrue(caller.holder.kind == Encoding::PrincipalKind::Device && caller.holder.name == state.names.edgeDevice);
    Assert::AreEqual(std::size_t{3}, caller.imports.size());
    const auto* watch = std::get_if<Encoding::WatchImport>(&caller.imports.at(0));
    const auto* object = std::get_if<Encoding::ActiveObjectImport>(&caller.imports.at(1));
    Assert::IsTrue(watch != nullptr && watch->object == state.names.mergeObject);
    Assert::IsTrue(object != nullptr && object->capability.object == state.names.mergeObject && object->capability.delegation &&
                   object->capability.delegation->token == state.names.callerToken);
    Assert::IsTrue(std::holds_alternative<Encoding::ConsoleImport>(caller.imports.at(2)));
  }

  TEST_METHOD(ACallerThatWantsSomethingElseIsRefused)
  {
    World world;
    world.caller = ComponentExporting("Start");
    (void)world.Build(); // imports nothing, so there is nothing to refuse
    const auto other = Assembler::Assemble(".version 1\n.interface Other fused import\n  .operation Do write\n.end\n");
    Assert::IsTrue(other.has_value());
    const auto state = FixtureCore::BuildFixture({.seed = 1,
                                                  .issuedAtSeconds = ISSUED_AT_SECONDS,
                                                  .mergeComponent = world.merge,
                                                  .centralComponent = world.central,
                                                  .callerComponent = other.value_or(Bytes{}),
                                                  .helperComponents = {}});
    Assert::IsTrue(!state && state.error() == FixtureCore::FixtureFault::ComponentRefused);
  }

  TEST_METHOD(WhatIsNoComponentIsRefused)
  {
    const World world;
    const Bytes junk{1, 2, 3};
    const auto state = FixtureCore::BuildFixture({.seed = 1,
                                                  .issuedAtSeconds = ISSUED_AT_SECONDS,
                                                  .mergeComponent = junk,
                                                  .centralComponent = world.central,
                                                  .callerComponent = {},
                                                  .helperComponents = {}});
    Assert::IsTrue(!state && state.error() == FixtureCore::FixtureFault::ComponentRefused);
  }

  TEST_METHOD(TheFallbackKeyIsTheOneItsSecretMakes)
  {
    // The public half is written out beside the secret half, so that making a fixture makes no hash-based key.
    const Crypto::HashBasedSigningKey key(FixtureCore::FIXTURE_FALLBACK_SECRET);
    const Crypto::PublicKeyView view = key.PublicKey();
    Assert::IsTrue(std::ranges::equal(view.bytes, FixtureCore::FIXTURE_FALLBACK_PUBLIC_KEY));
    const Encoding::KeyGroup group = FixtureCore::FallbackKeyGroup();
    Assert::AreEqual(std::size_t{1}, group.keys.size());
    Assert::AreEqual(static_cast<std::uint32_t>(key.Algorithm()), group.keys.front().algorithm);
    Assert::IsTrue(std::ranges::equal(group.keys.front().bytes, view.bytes));
  }
};

} // namespace Neuron::FixtureCoreTests
