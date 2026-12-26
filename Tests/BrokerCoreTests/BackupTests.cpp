// Tests/BrokerCoreTests/BackupTests.cpp
//
// A home device's backup as whole brokers (ADR-082, ADR-083): the center, and two machines without an identity that
// their person made storage nodes, one for the backup and one for the checkpoint. What the center's store holds is said
// by the test; the store's own listing has its tests in ObjectStoreCoreTests.
#include "pch.h"
#include "CppUnitTest.h"

#include "Tests/BrokerCoreTests/BackupScene.h"

#include <algorithm>
#include <format>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{

TEST_CLASS(BackupTests)
{
public:
  TEST_METHOD(ABackupIsOnItsNodeAndReadBackBeforeAManifestSaysSo)
  {
    Scene scene;
    scene.Start();
    Assert::IsTrue(scene.State().standing == BackupStanding::NoNode);
    Assert::IsTrue(scene.State().identity == scene.house.identity, L"the state does not say whose backup it is");
    Assert::IsTrue(scene.AskDesk(CENTER, Encoding::AskBackUpNow{}).outcome == Outcome::Rejected, L"a backup began with no node to go to");
    scene.NameBoth();
    const Encoding::BackupState state = scene.StateAfterTheRun();
    Assert::IsTrue(state.standing == BackupStanding::Done && state.trouble == BackupTrouble::None);
    Assert::AreEqual(std::uint64_t{1}, state.doneGeneration);
    Assert::IsTrue(state.doneAtNanoseconds >= WALL_START);
    Assert::AreEqual(std::uint32_t{0}, state.lockedRootKeyCount, L"a device without locks says that a root key can open its backup");
    Assert::AreEqual(std::size_t{2}, state.nodes.size());

    // The backup node has the record, the item, the key events, and a manifest that names what the store listed.
    const StoreOfANode& node = scene.backup.store;
    Assert::IsTrue(node.items.contains({scene.house.identity, Scene::ItemName()}));
    Assert::IsTrue(std::ranges::contains(scene.Kept(scene.backup, NodeItemKind::Record), scene.records[0]));
    Assert::IsTrue(node.logs.at(scene.house.identity) == scene.house.events, L"the node does not hold the household's key events");
    const auto manifests = scene.Manifests(scene.backup);
    Assert::AreEqual(std::size_t{1}, manifests.size());
    const Encoding::BackupManifest& manifest = manifests[0];
    const Hash256 center = scene.house.devices[CENTER].name;
    Assert::IsTrue(manifest.device == center && manifest.generation == 1 && !manifest.previous);
    Assert::AreEqual(std::size_t{1}, manifest.objects.size());
    Assert::IsTrue(manifest.objects[0].object == Scene::Object());
    Assert::AreEqual(std::size_t{1}, manifest.logFrontier.size());
    Assert::IsTrue(manifest.credentialLists == std::vector{Encoding::NameOfNodeItem(NodeItemKind::Record, scene.records[0])});

    // Its head is a link on the center's own chain, signed with its working key, and the center's store holds that link.
    const auto heads = scene.Heads(scene.backup);
    Assert::AreEqual(std::size_t{1}, heads.size());
    const Encoding::BackupHead& head = heads[0];
    const Household::Chain& chain = scene.machine.At(CENTER).store.chains.at(center);
    Assert::IsTrue(head.device == center && head.generation == 1);
    Assert::AreEqual(chain.end.number, head.entry.number);
    Assert::IsTrue(manifest.place.number == head.entry.number && manifest.place.previous == head.entry.previous);
    const Hash256 link = Encoding::LinkOf(center, manifest.place, Encoding::LinkKind::BackupManifest, head.entry.item);
    Assert::IsTrue(link == chain.end.hash);
    const auto signatures = Encoding::ReadSignatureRecord(head.signatures);
    Assert::IsTrue(signatures && signatures->subject == link);
    Assert::IsTrue(std::ranges::contains(scene.Kept(scene.backup, NodeItemKind::Record), head.entry.item,
                                         [](const Bytes& _record) { return Encoding::NameOfNodeItem(NodeItemKind::Record, _record); }));

    // The checkpoint node has the head and the events of the root keys, and nothing else: no item, no record, no device.
    Assert::IsTrue(scene.Heads(scene.checkpoint) == heads);
    Assert::AreEqual(std::size_t{1}, scene.checkpoint.store.items.size());
    const auto& told = scene.checkpoint.store.logs.at(scene.house.identity);
    Assert::IsTrue(!told.empty() && told.size() < scene.house.events.size());
    Assert::IsTrue(std::ranges::all_of(told, BrokerCore::IsForCheckpoint));

    // The next backup sends nothing again that is there, and its manifest follows the first.
    const std::size_t putCount = node.putCount;
    static_cast<void>(scene.Done<Encoding::BackupBegun>(CENTER, Encoding::AskBackUpNow{}));
    scene.Wait(5 * SECOND);
    Assert::AreEqual(std::uint64_t{2}, scene.StateAfterTheRun().doneGeneration);
    // The chain grew by the first manifest's link, so its last stretch is another record now.
    Assert::AreEqual(putCount + 3, node.putCount, L"more than the chain's last stretch, the new manifest and its head was sent");
    const auto both = scene.Manifests(scene.backup);
    Assert::AreEqual(std::size_t{2}, both.size());
    Assert::IsTrue(both[1].previous == heads[0].entry.item && both[1].place.number == chain.end.number);
    Assert::IsFalse(scene.machine.around.isBroken);
    for (const std::size_t place : {CENTER, BACKUP_NODE, CHECKPOINT_NODE})
    {
      Assert::IsFalse(scene.machine.At(place).exitStatus.has_value());
    }
  }

  TEST_METHOD(ANodeThatGivesBackOtherBytesGetsNoManifest)
  {
    Scene scene;
    scene.Start();
    scene.backup.store.spoiledKind = NodeItemKind::Component;
    scene.NameBoth();
    const Encoding::BackupState state = scene.StateAfterTheRun();
    Assert::IsTrue(state.standing == BackupStanding::Failed && state.trouble == BackupTrouble::Damaged);
    Assert::AreEqual(std::uint64_t{0}, state.doneGeneration);
    Assert::IsTrue(scene.Manifests(scene.backup).empty() && scene.Heads(scene.backup).empty(),
                   L"a manifest promises what was not read back");
    Assert::IsTrue(scene.checkpoint.store.items.empty());
    const Hash256 center = scene.house.devices[CENTER].name;
    Assert::AreEqual(scene.house.chains[CENTER].end.number, scene.machine.At(CENTER).store.chains.at(center).end.number);

    // A manifest that comes back changed gets no head, at either node. Its number on the chain is spent.
    scene.backup.store.spoiledKind = NodeItemKind::Record;
    static_cast<void>(scene.Done<Encoding::BackupBegun>(CENTER, Encoding::AskBackUpNow{}));
    scene.Wait(5 * SECOND);
    Assert::IsTrue(scene.StateAfterTheRun().trouble == BackupTrouble::Damaged);
    Assert::IsTrue(scene.Heads(scene.backup).empty() && scene.checkpoint.store.items.empty());

    // The node is well again: the backup is whole, under the next number.
    scene.backup.store.spoiledKind.reset();
    static_cast<void>(scene.Done<Encoding::BackupBegun>(CENTER, Encoding::AskBackUpNow{}));
    scene.Wait(5 * SECOND);
    const Encoding::BackupState well = scene.StateAfterTheRun();
    Assert::IsTrue(well.standing == BackupStanding::Done && well.trouble == BackupTrouble::None);
    const auto heads = scene.Heads(scene.backup);
    Assert::AreEqual(std::size_t{1}, heads.size());
    Assert::AreEqual(well.doneGeneration, heads[0].generation);
    Assert::IsTrue(scene.Heads(scene.checkpoint) == heads);
  }

  TEST_METHOD(ANodeThatDoesNotServeTheDeviceIsToldNothing)
  {
    Scene scene;
    scene.Start();
    // The person names a node whose runner never listed this device.
    static_cast<void>(scene.Done<Encoding::NodesChanged>(CENTER, Encoding::AskNameNode{scene.Named(BACKUP_NODE, NodeRole::Backup)}));
    const Encoding::BackupState state = scene.StateAfterTheRun();
    Assert::IsTrue(state.standing == BackupStanding::Failed && state.trouble == BackupTrouble::Unreachable);
    Assert::IsTrue(scene.backup.store.items.empty() && scene.backup.store.logs.empty());

    // A node that lets it keep a checkpoint and no more gets no backup either.
    scene.Serve(BACKUP_NODE, MachineRight::Checkpoint);
    static_cast<void>(scene.Done<Encoding::BackupBegun>(CENTER, Encoding::AskBackUpNow{}));
    scene.Wait(5 * SECOND);
    const Encoding::BackupState refused = scene.StateAfterTheRun();
    Assert::IsTrue(refused.standing == BackupStanding::Failed);
    Assert::IsTrue(scene.backup.store.items.empty());

    // Forgetting the node ends the tries, and a node that was not named can't be forgotten.
    const Hash256 name = scene.backup.key.Name();
    static_cast<void>(scene.Done<Encoding::NodesChanged>(CENTER, Encoding::AskForgetNode{name}));
    Assert::IsTrue(scene.State().standing == BackupStanding::NoNode);
    Assert::IsTrue(scene.AskDesk(CENTER, Encoding::AskForgetNode{name}).outcome == Outcome::Rejected);
  }

  TEST_METHOD(OnlyAHomeDeviceNamesANodeAndANodeNamesNone)
  {
    Scene scene;
    scene.Start();
    // A machine without an identity has nothing to back up.
    const Encoding::AskNameNode naming{scene.Named(CHECKPOINT_NODE, NodeRole::Backup)};
    Assert::IsTrue(scene.AskDesk(BACKUP_NODE, naming).outcome == Outcome::Rejected);
    Assert::IsTrue(scene.AskDesk(BACKUP_NODE, Encoding::AskBackupState{}).outcome == Outcome::Rejected);
    Assert::IsTrue(scene.AskDesk(BACKUP_NODE, Encoding::AskBackUpNow{}).outcome == Outcome::Rejected);
    Assert::IsFalse(scene.machine.At(BACKUP_NODE).store.brokerValues.contains(Encoding::KEPT_SERVED_MACHINES));
    // The center's own keys are no node's.
    Encoding::NamedNode self = scene.Named(BACKUP_NODE, NodeRole::Backup);
    self.keys = scene.house.devices[CENTER].deviceKey.Group();
    Assert::IsTrue(scene.AskDesk(CENTER, Encoding::AskNameNode{self}).outcome == Outcome::Rejected);
    Assert::IsFalse(scene.machine.At(CENTER).store.brokerValues.contains(Encoding::KEPT_BACKUP_BOOK));
  }

  TEST_METHOD(TheNamedNodesAndTheLastBackupOutliveAPowerCut)
  {
    Scene scene;
    scene.Start();
    scene.NameBoth();
    const Encoding::BackupState before = scene.StateAfterTheRun();
    Assert::IsTrue(before.standing == BackupStanding::Done);
    scene.Wait(SECOND); // the note that it is done is on its way to the store
    scene.machine.CutPower();
    scene.Start();
    const Encoding::BackupState after = scene.State();
    Assert::IsTrue(after.nodes == before.nodes && after.standing == BackupStanding::Done);
    Assert::AreEqual(std::uint64_t{1}, after.doneGeneration);
    Assert::AreEqual(before.doneAtNanoseconds, after.doneAtNanoseconds);
    // It backs up again by itself, a minute after the start, under the next number.
    scene.Wait(BrokerCore::BACKUP_FIRST_NANOSECONDS + 10 * SECOND);
    Assert::AreEqual(std::uint64_t{2}, scene.StateAfterTheRun().doneGeneration);
    Assert::AreEqual(std::size_t{2}, scene.Heads(scene.checkpoint).size());
  }

  TEST_METHOD(OnlyWhatABackupIsMadeOfLeavesAndOnlyForANodeThatWasNamed)
  {
    const TestKey backup(50);
    const TestKey checkpoint(51);
    const Encoding::BackupBook book{.nodes = {{.keys = backup.Group(), .address = AddressAt(1), .role = NodeRole::Backup},
                                              {.keys = checkpoint.Group(), .address = AddressAt(2), .role = NodeRole::Checkpoint}},
                                    .generation = 0,
                                    .lastManifest = std::nullopt,
                                    .doneGeneration = 0,
                                    .doneAtNanoseconds = 0};
    const Household house;
    const Bytes record = *Encoding::WriteBackupRecord(
      Encoding::BackedCredentialList{.credentials = {{.credential = TestKey(93).Name(), .record = TestKey(94).Name()}}});
    const auto written = Encoding::WriteBackupHead(
      {.device = house.devices[CENTER].name,
       .generation = 1,
       .entry = {.number = 1, .kind = Encoding::LinkKind::BackupManifest, .item = TestKey(91).Name(), .previous = {}},
       .signatures = house.devices[CENTER].workingKey.Sign(TestKey(92).Name())});
    Assert::IsTrue(written.has_value());
    const Bytes& head = *written;
    const auto put = [](NodeItemKind _kind, const Bytes& _bytes)
    {
      return Encoding::NodePut{.item = {.kind = _kind, .name = Encoding::NameOfNodeItem(_kind, _bytes)},
                               .itemBytes = static_cast<std::uint32_t>(_bytes.size()),
                               .offsetBytes = 0,
                               .bytes = _bytes};
    };
    using BrokerCore::MayLeaveForBackup;
    Assert::IsTrue(MayLeaveForBackup(book, backup.Name(), put(NodeItemKind::Record, record), record));
    Assert::IsTrue(MayLeaveForBackup(book, backup.Name(), put(NodeItemKind::Head, head), head));
    Assert::IsTrue(MayLeaveForBackup(book, checkpoint.Name(), put(NodeItemKind::Head, head), head));
    // To a machine nobody named, nothing; to the checkpoint, nothing but heads.
    Assert::IsFalse(MayLeaveForBackup(book, TestKey(52).Name(), put(NodeItemKind::Record, record), record));
    Assert::IsFalse(MayLeaveForBackup(book, checkpoint.Name(), put(NodeItemKind::Record, record), record));
    Assert::IsFalse(MayLeaveForBackup(book, checkpoint.Name(), Encoding::NodeGet{.item = put(NodeItemKind::Record, record).item}, {}));
    // Bytes that are not what their name and kind say: other bytes, a record that reads as none, a chunk that is none.
    Bytes other = record;
    other.back() ^= 1u;
    Assert::IsFalse(MayLeaveForBackup(book, backup.Name(), put(NodeItemKind::Record, record), other));
    Assert::IsFalse(MayLeaveForBackup(book, backup.Name(), put(NodeItemKind::Record, record), {}));
    const Bytes plain(100, 0x41);
    Assert::IsFalse(MayLeaveForBackup(book, backup.Name(), put(NodeItemKind::Record, plain), plain));
    Assert::IsFalse(MayLeaveForBackup(book, backup.Name(), put(NodeItemKind::Chunk, plain), plain));
    Assert::IsFalse(MayLeaveForBackup(book, backup.Name(), put(NodeItemKind::Change, plain), plain));
    Assert::IsFalse(MayLeaveForBackup(book, backup.Name(), put(NodeItemKind::Head, record), record));
    // Key events: all of them to the backup node, those of the root keys to the checkpoint.
    Assert::IsTrue(MayLeaveForBackup(book, backup.Name(), Encoding::NodeLogPut{.events = house.events}, {}));
    Assert::IsFalse(MayLeaveForBackup(book, checkpoint.Name(), Encoding::NodeLogPut{.events = house.events}, {}));
    Assert::IsTrue(MayLeaveForBackup(book, checkpoint.Name(), Encoding::NodeLogPut{.events = {house.events.front()}}, {}));
    // What a restore asks is not a device's to ask.
    Assert::IsFalse(MayLeaveForBackup(book, backup.Name(), Encoding::NodeList{.kind = NodeItemKind::Record, .after = std::nullopt}, {}));
    Assert::IsFalse(MayLeaveForBackup(book, backup.Name(), Encoding::NodeLogRead{.after = std::nullopt}, {}));
    Assert::IsFalse(MayLeaveForBackup(book, backup.Name(), Encoding::NodeShowPermit{.permit = {1}, .signatures = {1}}, {}));
  }

  TEST_METHOD(AMachineIsMadeADeviceOneWayAtATime)
  {
    // A join and a recovery would each keep a log and this machine's keys, so one refuses to begin while the other
    // is under way (the review's remark on P46's step 4).
    const auto askToJoin = [](Scene& _scene)
    {
      const auto answer =
        _scene.machine.Ask(NEWCOMER, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest(
                                       {.desk = Encoding::OwnerDesk::Pairing,
                                        .body = *Encoding::WritePairingRequest(Encoding::AskJoin{.address = AddressAt(0), .number = 1})})});
      Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(answer.outcome));
      return *Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer);
    };
    {
      Scene scene(true);
      scene.Start();
      scene.NameBoth();
      Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
      scene.BeginRecovery(scene.house.rootKeys[0], scene.house.identity);
      Assert::IsTrue(askToJoin(scene).outcome == Outcome::Busy, L"a join began while a recovery was under way");
    }
    {
      Scene scene(true);
      scene.Start();
      scene.NameBoth();
      Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
      Assert::IsTrue(askToJoin(scene).outcome == Outcome::Done);
      const OwnerAnswer begun = scene.AskDeskOnce(NEWCOMER, scene.BeginRequest(scene.house.identity));
      Assert::IsTrue(begun.outcome == Outcome::Busy, L"a recovery began while a join was under way");
      // How a recovery stands is said all the same.
      Assert::IsTrue(scene.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{}).stage == Encoding::RecoveryStage::None);
    }
  }

  TEST_METHOD(AMachineBecomesADeviceAgainFromARootKeyAndTheNodes)
  {
    Scene scene(true);
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    Assert::IsTrue(scene.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{}).stage == Encoding::RecoveryStage::None);

    // Every device is lost. The person has a root key, and knows the nodes.
    scene.BeginRecovery(scene.house.rootKeys[0], scene.house.identity);
    const Encoding::RecoveryState read = scene.RecoveryAfterReading();
    Assert::IsTrue(read.stage == Encoding::RecoveryStage::AwaitingSignature, L"the nodes' log was not read and judged");
    const auto event = Encoding::ReadKeyEvent(read.addDevice);
    const auto* added = event ? std::get_if<Encoding::AddDevice>(&event->body) : nullptr;
    Assert::IsTrue(added != nullptr && added->role == Encoding::DeviceRole::Home && added->signingKeys == scene.newcomer.key.Group());
    StoreStandIn& store = scene.machine.At(NEWCOMER).store;
    Assert::IsTrue(store.events.empty() && !store.brokerValues.contains(Encoding::KEPT_DEVICE_KEYS),
                   L"it kept something before the root key signed");

    const Hash256 device = Crypto::HashOf(Crypto::HashKind::KeyEvent, read.addDevice);
    const Encoding::SignedRecord signedEvent{.record = read.addDevice, .signatures = scene.house.rootKeys[0].Sign(device)};
    Assert::IsTrue(scene.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecover{signedEvent}).stage ==
                   Encoding::RecoveryStage::Adopting);
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.At(NEWCOMER).exitStatus.has_value(); }),
                   L"the machine did not become a device");
    Assert::AreEqual(BrokerCore::EXIT_RENEWED, Held(scene.machine.At(NEWCOMER).exitStatus));
    Assert::IsFalse(store.isBroken);
    Assert::IsFalse(store.brokerValues.contains(Encoding::KEPT_MACHINE_KEYS));
    const auto keys = Encoding::ReadDeviceKeys(store.brokerValues.at(Encoding::KEPT_DEVICE_KEYS));
    Assert::IsTrue(keys && keys->identity == scene.house.identity && keys->device == device);
    Assert::IsTrue(std::ranges::contains(store.events, signedEvent));
    // Everything a root key signed is there: the suspensions come with their signers' chains.
    for (const Encoding::SignedRecord& held : scene.house.events)
    {
      const auto readEvent = Encoding::ReadKeyEvent(held.record);
      Assert::IsTrue(std::holds_alternative<Encoding::SuspendDevice>(readEvent->body) || std::ranges::contains(store.events, held));
    }
    // And where the backup is, with the permissions, and that this device only reads until the backup is judged.
    const auto note = Encoding::ReadRecoveryNote(store.brokerValues.at(Encoding::KEPT_RECOVERY_NOTE));
    Assert::IsTrue(note && note->backup.node == scene.Named(BACKUP_NODE, NodeRole::Backup) && note->checkpoint.has_value());
    Assert::IsTrue(note->isReadOnly && note->verdict == Encoding::BackupVerdict::NotYet);

    // It starts again as a device that only reads. The test is its store, and takes the center's backup back as a
    // store takes anything from a device: it asks the broker to carry its messages to the center, which is lost.
    const Hash256 center = scene.house.devices[CENTER].name;
    store.readForBackup = [](const Encoding::BackupQuestion& _question) -> Encoding::BackupAnswer
    {
      Assert::IsTrue(std::holds_alternative<Encoding::AskBackupHeld>(_question));
      return Encoding::BackupHeld{.missingCount = 0};
    };
    const std::size_t readyCount = scene.SaidCount("is ready");
    scene.machine.At(NEWCOMER).isRestartAsked = true;
    Assert::IsTrue(scene.machine.RunUntil([&scene, readyCount] { return scene.SaidCount("is ready") == readyCount + 1; }),
                   L"the new device did not start");
    Encoding::RecoveryState state = scene.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{});
    Assert::IsTrue(state.stage == Encoding::RecoveryStage::Restoring && state.isReadOnly);
    Assert::AreEqual(std::size_t{3}, state.toRemove.size());
    // Nothing of its own leaves it, and it writes nothing.
    const auto written = scene.machine.Ask(NEWCOMER, Encoding::CommitVersion{.object = scene.house.counter,
                                                                             .follows = {scene.house.counter},
                                                                             .delegation = {},
                                                                             .intent = {},
                                                                             .objectType = 2,
                                                                             .contentVersion = 1,
                                                                             .chunks = {},
                                                                             .served = {},
                                                                             .kept = {}});
    Assert::IsTrue(written.outcome == Outcome::Rejected &&
                   written.detail == static_cast<std::uint32_t>(Encoding::ServiceDetail::ViewNotFresh));

    const auto carry = [&scene, &center](const Sync::SyncRequest& _request)
    {
      Encoding::StoreToBrokerAnswer answer{.outcome = Outcome::Busy, .detail = 0, .results = {}};
      for (int attempt = 0; attempt < 100 && answer.outcome == Outcome::Busy; ++attempt)
      {
        scene.Wait(SECOND / 5);
        answer = scene.machine.AskAsStore(NEWCOMER, Encoding::CarrySync{center, {}, *Sync::WriteSyncRequest(_request)});
      }
      Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(answer.outcome), L"the backup did not answer");
      return *Sync::ReadSyncAnswer(ResultOf<Encoding::SyncCarried>(answer).message);
    };
    // The lost laptop made no backup: it is as far away as it is.
    Assert::IsTrue(
      scene.machine
        .AskAsStore(NEWCOMER, Encoding::CarrySync{scene.house.devices[LAPTOP].name, {}, *Sync::WriteSyncRequest(Sync::CompareChains{})})
        .outcome != Outcome::Done);

    // The key events, suspensions too.
    const auto listed =
      std::get<Sync::RecordsListed>(carry(Sync::ListRecords{.list = Sync::RecordList::KeyEvents, .start = 0, .before = {}}));
    Assert::IsTrue(listed.isLast);
    Assert::AreEqual(scene.house.events.size(), listed.names.size());
    const auto fetched =
      std::get<Sync::RecordsFetched>(carry(Sync::FetchRecords{.list = Sync::RecordList::KeyEvents, .names = {listed.names[0]}}));
    Assert::AreEqual(std::size_t{1}, fetched.records.size());

    // The center's chain, which its working key signed: the broker takes it once it has the certificate.
    const auto took = scene.machine.AskAsStore(
      NEWCOMER, Encoding::TakeCredentials{*Encoding::WriteCredentials({.items = {scene.house.devices[CENTER].certificate}})});
    Assert::IsTrue(took.outcome == Outcome::Done);
    auto compared = std::get<Sync::ChainsCompared>(carry(Sync::CompareChains{}));
    Assert::AreEqual(std::size_t{1}, compared.stretches.size());
    Assert::IsFalse(compared.isLast, L"the manifest's own link is still to come");
    const auto take = [&scene, &center](const Sync::Stretch& _stretch)
    {
      Encoding::TakeChain taken{.device = center, .stretch = {.start = _stretch.start, .items = {}}, .signatures = {_stretch.signatures}};
      for (const Sync::StretchItem& item : _stretch.items)
      {
        taken.stretch.items.push_back({.kind = item.kind, .name = item.name});
      }
      const auto answer = scene.machine.AskAsStore(NEWCOMER, taken);
      Assert::IsTrue(answer.outcome == Outcome::Done);
      return ResultOf<Encoding::ChainTaken>(answer).signedUpTo;
    };
    const Sync::Stretch first = compared.stretches[0];
    const Encoding::ItemLink firstEnd = *Encoding::FollowChain(center, first.start,
                                                               [&first]
                                                               {
                                                                 std::vector<Encoding::LinkedItem> names;
                                                                 names.reserve(first.items.size());
                                                                 for (const Sync::StretchItem& item : first.items)
                                                                 {
                                                                   names.push_back({.kind = item.kind, .name = item.name});
                                                                 }
                                                                 return names;
                                                               }());
    Assert::AreEqual(firstEnd.number, take(first));
    state = scene.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{});
    Assert::IsTrue(state.verdict == Encoding::BackupVerdict::NotYet && state.devices.size() == 1 && !state.devices[0].isProven);

    // Then the manifest's own link, under the head's signature. With it the backup is the center's.
    Sync::CompareChains stated;
    stated.chains.push_back({.device = center,
                             .from = {},
                             .line = {{.number = firstEnd.number, .link = firstEnd.hash, .items = {}}},
                             .tips = {},
                             .withoutContent = {}});
    compared = std::get<Sync::ChainsCompared>(carry(stated));
    Assert::AreEqual(std::size_t{1}, compared.stretches.size());
    Assert::IsTrue(compared.isLast && compared.stretches[0].start == firstEnd);
    Assert::AreEqual(firstEnd.number + 1, take(compared.stretches[0]));

    // The store holds all of it, and the checkpoint knows of no later backup: verified, and the device may write.
    Assert::IsTrue(
      scene.machine.RunUntil(
        [&scene]
        { return scene.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{}).verdict != Encoding::BackupVerdict::NotYet; },
        2 * Machine::MINUTE),
      L"the backup was not judged");
    state = scene.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{});
    Assert::IsTrue(state.verdict == Encoding::BackupVerdict::Verified && !state.isReadOnly && state.stage == Encoding::RecoveryStage::Done);
    const auto judged = Encoding::ReadRecoveryNote(store.brokerValues.at(Encoding::KEPT_RECOVERY_NOTE));
    Assert::IsTrue(judged && judged->verdict == Encoding::BackupVerdict::Verified && !judged->isReadOnly);
    Assert::IsFalse(scene.machine.around.isBroken);
  }

  TEST_METHOD(NoMachineComesBackWithoutTheRootKeyOrFromAnotherLog)
  {
    Scene scene(true);
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    StoreStandIn& store = scene.machine.At(NEWCOMER).store;

    // A machine that keeps other machines' backups stays what it is.
    Assert::IsTrue(scene
                     .AskDesk(BACKUP_NODE, Encoding::AskBeginRecovery{.identity = Encoding::IdentityNumberOf(scene.house.identity),
                                                                      .backup = scene.Sought(CHECKPOINT_NODE),
                                                                      .checkpoint = std::nullopt})
                     .outcome == Outcome::Rejected);

    // Permissions that somebody else signed: the nodes say nothing, and nothing was read.
    scene.BeginRecovery(TestKey(77), scene.house.identity);
    Encoding::RecoveryState state = scene.RecoveryAfterReading();
    Assert::IsTrue(state.stage == Encoding::RecoveryStage::Failed && state.trouble == BackupTrouble::Unreachable);

    // The right permissions, and an event that somebody else signed.
    scene.BeginRecovery(scene.house.rootKeys[0], scene.house.identity);
    state = scene.RecoveryAfterReading();
    Assert::IsTrue(state.stage == Encoding::RecoveryStage::AwaitingSignature);
    const Hash256 device = Crypto::HashOf(Crypto::HashKind::KeyEvent, state.addDevice);
    Assert::IsTrue(
      scene.AskDesk(NEWCOMER, Encoding::AskRecover{{.record = state.addDevice, .signatures = TestKey(77).Sign(device)}}).outcome ==
      Outcome::Rejected);
    // And another event than the one this machine wrote, signed by the root key.
    scene.BeginRecovery(scene.house.rootKeys[0], scene.house.identity);
    state = scene.RecoveryAfterReading();
    Assert::IsTrue(state.stage == Encoding::RecoveryStage::AwaitingSignature);
    const Encoding::SignedRecord other = scene.house.RootEvent(Encoding::AddDevice{.role = Encoding::DeviceRole::Home,
                                                                                   .nodePlace = std::nullopt,
                                                                                   .isInteractive = true,
                                                                                   .signingKeys = TestKey(77).Group(),
                                                                                   .unwrappingKeys = TestKey(78).Group()});
    Assert::IsTrue(scene.AskDesk(NEWCOMER, Encoding::AskRecover{other}).outcome == Outcome::Rejected);
    scene.Wait(5 * SECOND);
    Assert::IsTrue(store.events.empty() && !store.brokerValues.contains(Encoding::KEPT_DEVICE_KEYS));
    Assert::IsFalse(scene.machine.At(NEWCOMER).exitStatus.has_value());
  }

  TEST_METHOD(AnOlderCopyIsStaleAndStaysReadOnlyUntilThePersonGoesOn)
  {
    Scene scene(true);
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    static_cast<void>(scene.Done<Encoding::BackupBegun>(CENTER, Encoding::AskBackUpNow{}));
    scene.Wait(5 * SECOND);
    Assert::AreEqual(std::uint64_t{2}, scene.StateAfterTheRun().doneGeneration);
    // The backup node gives the first backup out as the last one. The checkpoint node holds the head of the second.
    scene.Lose(scene.backup, NodeItemKind::Head, 2);

    scene.ComeBack();
    scene.TakeBack();
    Encoding::RecoveryState state = scene.Verdict();
    Assert::IsTrue(state.verdict == Encoding::BackupVerdict::Stale && state.isReadOnly);
    Assert::IsTrue(state.devices.size() == 1 && state.devices[0].generation == 1 && state.devices[0].isProven);
    // It stays so over a power cut, and until the person says to go on from what there is.
    StoreStandIn& store = scene.machine.At(NEWCOMER).store;
    auto note = Encoding::ReadRecoveryNote(store.brokerValues.at(Encoding::KEPT_RECOVERY_NOTE));
    Assert::IsTrue(note && note->verdict == Encoding::BackupVerdict::Stale && note->isReadOnly);
    state = scene.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskContinueFromBackup{});
    Assert::IsTrue(state.verdict == Encoding::BackupVerdict::Stale && !state.isReadOnly);
    note = Encoding::ReadRecoveryNote(store.brokerValues.at(Encoding::KEPT_RECOVERY_NOTE));
    Assert::IsTrue(note && note->verdict == Encoding::BackupVerdict::Stale && !note->isReadOnly);
    Assert::IsTrue(scene.AskDesk(NEWCOMER, Encoding::AskContinueFromBackup{}).outcome == Outcome::Rejected,
                   L"there is nothing to go on from twice");
  }

  TEST_METHOD(AMissingOrChangedManifestIsIncomplete)
  {
    for (const bool isChanged : {false, true})
    {
      Scene scene(true);
      scene.Start();
      scene.NameBoth();
      Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
      if (isChanged)
      {
        scene.backup.store.spoiledKind = NodeItemKind::Record; // the node gives other bytes for every record
      }
      else
      {
        scene.Lose(scene.backup, NodeItemKind::Record);
      }
      scene.ComeBack();
      scene.TakeBack();
      const Encoding::RecoveryState state = scene.Verdict();
      Assert::IsTrue(state.verdict == Encoding::BackupVerdict::Incomplete && state.isReadOnly);
    }
  }

  TEST_METHOD(ACheckpointThatSaysNothingLeavesItUnknown)
  {
    Scene scene(true);
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    // The checkpoint node is busy for good.
    scene.machine.At(CHECKPOINT_NODE).store.serveNode = [](const Encoding::ServeNode&)
    { return Encoding::BrokerToStoreAnswer{.outcome = Outcome::Busy, .detail = 0, .results = {}}; };
    scene.ComeBack();
    scene.TakeBack();
    const Encoding::RecoveryState state = scene.Verdict();
    Assert::IsTrue(state.verdict == Encoding::BackupVerdict::Unknown && state.isReadOnly);
    Assert::IsTrue(state.devices.size() == 1 && state.devices[0].isProven, L"the backup itself is whole and the center's");
  }

  TEST_METHOD(ARemovedDevicesHighNumberDoesNotMakeTheBackupLookOld)
  {
    // The stolen laptop signs a head far up its chain and puts it on the checkpoint node. If the laptop is still a
    // device, that is a later backup which is not here. If a root key removed it, it is nothing.
    for (const bool isRemoved : {false, true})
    {
      Scene scene(true, isRemoved);
      scene.Start();
      scene.NameBoth();
      Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
      const Household::Device& laptop = scene.house.devices[LAPTOP];
      const Encoding::ChainPlace place{.number = scene.house.chains[LAPTOP].end.number + 40, .previous = TestKey(95).Name()};
      const Hash256 item = TestKey(96).Name();
      const Bytes head = *Encoding::WriteBackupHead(
        {.device = laptop.name,
         .generation = 7,
         .entry = {.number = place.number, .kind = Encoding::LinkKind::BackupManifest, .item = item, .previous = place.previous},
         .signatures = laptop.workingKey.Sign(Encoding::LinkOf(laptop.name, place, Encoding::LinkKind::BackupManifest, item))});
      const NodeItemName name{.kind = NodeItemKind::Head, .name = Encoding::NameOfNodeItem(NodeItemKind::Head, head)};
      scene.checkpoint.store.items[{scene.house.identity, name}].bytes = head;

      scene.ComeBack();
      scene.TakeBack();
      const Encoding::RecoveryState state = scene.Verdict();
      Assert::IsTrue(state.verdict == (isRemoved ? Encoding::BackupVerdict::Verified : Encoding::BackupVerdict::Stale));
      Assert::AreEqual(isRemoved ? std::size_t{2} : std::size_t{3}, state.toRemove.size());
    }
  }

  // ── What the attack review adds ──

  TEST_METHOD(ReviewAFloodedLogDoesNotPushOutWhatTheCheckpointKnows)
  {
    // A root key was replaced, and both nodes were told. The backup node leaves that out and fills its log up to the bound
    // with bytes that are no events. The checkpoint node is honest and holds the replacement.
    Scene scene(true);
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    const Encoding::SignedRecord replacement =
      scene.house.RootEvent(Encoding::ReplaceRootKey{.removedKey = scene.house.rootKeys[1].Name(), .addedKey = TestKey(6).Group()});
    scene.checkpoint.store.logs[scene.house.identity].push_back(replacement);
    std::vector<Encoding::SignedRecord>& log = scene.backup.store.logs[scene.house.identity];
    for (std::uint32_t index = 0; log.size() < REVIEW_LOG_EVENTS; ++index)
    {
      log.push_back({.record = {1, static_cast<std::uint8_t>(index), static_cast<std::uint8_t>(index >> 8u)}, .signatures = {1}});
    }
    scene.BeginRecovery(scene.house.rootKeys[0], scene.house.identity);
    const Encoding::RecoveryState read = scene.RecoveryAfterReading();
    if (read.stage != Encoding::RecoveryStage::AwaitingSignature)
    {
      return; // it noticed, which is as good
    }
    const Hash256 device = Crypto::HashOf(Crypto::HashKind::KeyEvent, read.addDevice);
    static_cast<void>(scene.Done<Encoding::RecoveryState>(
      NEWCOMER, Encoding::AskRecover{{.record = read.addDevice, .signatures = scene.house.rootKeys[0].Sign(device)}}));
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.At(NEWCOMER).exitStatus.has_value(); }));
    Assert::IsTrue(std::ranges::contains(scene.machine.At(NEWCOMER).store.events, replacement),
                   L"a root key that was replaced is one again, though the checkpoint node said that it was replaced");
  }

  TEST_METHOD(ReviewTheNewestOfManyHeadsIsFound)
  {
    // Every hour a head, and no node drops one: 1,024 of them are there after 43 days.
    Scene scene(true);
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    std::vector<std::pair<Hash256, std::uint64_t>> names; // of the heads, by generation
    const auto readNames = [&]
    {
      names.clear();
      for (const Encoding::BackupHead& head : scene.Heads(scene.backup))
      {
        names.emplace_back(Encoding::NameOfNodeItem(NodeItemKind::Head, *Encoding::WriteBackupHead(head)), head.generation);
      }
    };
    readNames();
    // Until the newest has a name above an earlier one's, which it has as good as always when there are many.
    while (names.size() < 2 || std::ranges::none_of(names, [&](const auto& _name) { return _name.first < names.back().first; }))
    {
      const std::uint64_t before = names.back().second;
      static_cast<void>(scene.Done<Encoding::BackupBegun>(CENTER, Encoding::AskBackUpNow{}));
      scene.Wait(5 * SECOND);
      Assert::AreEqual(before + 1, scene.StateAfterTheRun().doneGeneration);
      readNames();
    }
    const std::uint64_t newest = names.back().second;
    std::ranges::sort(names);
    const Hash256 upTo = std::ranges::find(names, newest, [](const auto& _name) { return _name.second; })->first;
    const Hash256 from = names.front().first;
    // The heads of other hours between them. What they say does not matter: each is the first one again, with other bytes.
    const Encoding::BackupHead first = scene.Heads(scene.backup).front();
    std::size_t count = 0;
    for (std::uint32_t index = 0; count < 1100; ++index)
    {
      Encoding::BackupHead other = first;
      other.signatures = {1, static_cast<std::uint8_t>(index), static_cast<std::uint8_t>(index >> 8u),
                          static_cast<std::uint8_t>(index >> 16u)};
      const Bytes bytes = *Encoding::WriteBackupHead(other);
      const NodeItemName name{.kind = NodeItemKind::Head, .name = Encoding::NameOfNodeItem(NodeItemKind::Head, bytes)};
      if (from < name.name && name.name < upTo)
      {
        scene.backup.store.items[{scene.house.identity, name}].bytes = bytes;
        scene.checkpoint.store.items[{scene.house.identity, name}].bytes = bytes;
        ++count;
      }
    }
    scene.ComeBack();
    scene.TakeBack();
    const Encoding::RecoveryState state = scene.Verdict();
    Assert::IsTrue(state.verdict != Encoding::BackupVerdict::Verified || scene.lastTaken == scene.Heads(scene.backup).back().entry.number,
                   L"an older backup is called verified, and both nodes are honest and hold a newer one");
  }

  TEST_METHOD(ReviewAHeadTheCheckpointHasLostIsNotPassedOver)
  {
    // The second backup's head is gone from the backup node. The checkpoint node still lists it, and its bytes are bad.
    Scene scene(true);
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    static_cast<void>(scene.Done<Encoding::BackupBegun>(CENTER, Encoding::AskBackUpNow{}));
    scene.Wait(5 * SECOND);
    Assert::AreEqual(std::uint64_t{2}, scene.StateAfterTheRun().doneGeneration);
    scene.Lose(scene.backup, NodeItemKind::Head, 2);
    for (auto& [key, item] : scene.checkpoint.store.items)
    {
      if (key.second.kind == NodeItemKind::Head && Encoding::ReadBackupHead(item.bytes)->generation == 2)
      {
        item.bytes.back() ^= 1u;
      }
    }
    scene.ComeBack();
    scene.TakeBack();
    Assert::IsTrue(scene.Verdict().verdict != Encoding::BackupVerdict::Verified,
                   L"the checkpoint named a head that can't be read, and the older backup is called verified");
  }

  TEST_METHOD(ReviewAHeadOfADeviceThatWasLeftOutIsNotPassedOver)
  {
    // The laptop was replaced by another one long after the center was gone, and only that one made backups since. The backup
    // node leaves out the event that added it and all it stored. The checkpoint node is honest and holds its head; it is not
    // sent the events that add devices.
    Scene scene(true);
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    const Encoding::SignedRecord added = scene.house.RootEvent(Encoding::AddDevice{.role = Encoding::DeviceRole::Home,
                                                                                   .nodePlace = std::nullopt,
                                                                                   .isInteractive = true,
                                                                                   .signingKeys = TestKey(77).Group(),
                                                                                   .unwrappingKeys = TestKey(78).Group()});
    const Hash256 device = Crypto::HashOf(Crypto::HashKind::KeyEvent, added.record);
    const Encoding::ChainPlace place{.number = 40, .previous = TestKey(95).Name()};
    const Hash256 item = TestKey(96).Name();
    const Bytes head = *Encoding::WriteBackupHead(
      {.device = device,
       .generation = 30,
       .entry = {.number = place.number, .kind = Encoding::LinkKind::BackupManifest, .item = item, .previous = place.previous},
       .signatures = TestKey(79).Sign(Encoding::LinkOf(device, place, Encoding::LinkKind::BackupManifest, item))});
    scene.checkpoint.store
      .items[{scene.house.identity, {.kind = NodeItemKind::Head, .name = Encoding::NameOfNodeItem(NodeItemKind::Head, head)}}]
      .bytes = head;
    scene.ComeBack();
    scene.TakeBack();
    Assert::IsTrue(scene.Verdict().verdict != Encoding::BackupVerdict::Verified,
                   L"the checkpoint holds the head of a device that the backup node left out, and the old backup is called verified");
  }

  /// The laptop suspended the edge, and the center knows it from the laptop: what it holds of it, it backs up.
  [[nodiscard]] static Encoding::SignedRecord SuspendTheEdge(Scene& _scene)
  {
    Encoding::SignedRecord suspension = _scene.house.Suspension(LAPTOP, EDGE, _scene.house.chains[EDGE].end);
    _scene.machine.At(CENTER).store.events.push_back(suspension);
    return suspension;
  }
  /// The one record of suspensions that the center's backup names.
  [[nodiscard]] static NodeItemName SuspensionListOf(const Scene& _scene)
  {
    const auto manifests = _scene.Manifests(_scene.backup);
    Assert::AreEqual(std::size_t{1}, manifests.size());
    Assert::AreEqual(std::size_t{1}, manifests[0].suspensionLists.size(), L"the manifest does not name the suspensions");
    return {.kind = NodeItemKind::Record, .name = manifests[0].suspensionLists[0]};
  }

  TEST_METHOD(ASuspensionComesBackWithTheBackup)
  {
    // A node keeps no suspension in its log, and a chain holds its name alone. The backup carries it.
    Scene scene(true);
    const Encoding::SignedRecord suspension = SuspendTheEdge(scene);
    const Hash256 name = Crypto::HashOf(Crypto::HashKind::KeyEvent, suspension.record);
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    Assert::IsFalse(std::ranges::contains(scene.backup.store.logs.at(scene.house.identity), suspension));
    static_cast<void>(SuspensionListOf(scene));

    scene.ComeBack();
    scene.TakeBack();
    const auto carry = [&scene](const Sync::SyncRequest& _request)
    {
      const auto answer =
        scene.machine.AskAsStore(NEWCOMER, Encoding::CarrySync{scene.house.devices[CENTER].name, {}, *Sync::WriteSyncRequest(_request)});
      Assert::IsTrue(answer.outcome == Outcome::Done, L"the backup did not answer");
      return *Sync::ReadSyncAnswer(ResultOf<Encoding::SyncCarried>(answer).message);
    };
    const auto listed =
      std::get<Sync::RecordsListed>(carry(Sync::ListRecords{.list = Sync::RecordList::KeyEvents, .start = 0, .before = {}}));
    Assert::AreEqual(std::ptrdiff_t{1}, std::ranges::count(listed.names, name), L"the suspension is not among the key events");
    // With one of the node's log in one question, each once.
    const auto fetched =
      std::get<Sync::RecordsFetched>(carry(Sync::FetchRecords{.list = Sync::RecordList::KeyEvents, .names = {listed.names.front(), name}}));
    Assert::AreEqual(std::size_t{2}, fetched.records.size());
    Assert::IsTrue(fetched.records[1].record == suspension.record && fetched.records[1].signatures == suspension.signatures);
    const auto took = scene.machine.AskAsStore(NEWCOMER, Encoding::TakeKeyEvents{{suspension}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(took).verdicts.at(0) == Encoding::RecordVerdict::Taken);
    Assert::IsTrue(scene.Verdict().verdict == Encoding::BackupVerdict::Verified);
  }

  TEST_METHOD(ABackupWhoseSuspensionsAreGoneIsIncomplete)
  {
    // Nobody may be told that everything is back while it is not known who was suspended.
    Scene scene(true);
    static_cast<void>(SuspendTheEdge(scene));
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    Assert::AreEqual(std::size_t{1}, scene.backup.store.items.erase({scene.house.identity, SuspensionListOf(scene)}));
    scene.ComeBack();
    scene.TakeBack();
    const Encoding::RecoveryState state = scene.Verdict();
    Assert::IsTrue(state.verdict == Encoding::BackupVerdict::Incomplete && state.isReadOnly);
  }

  TEST_METHOD(ABackupThatAKeyEventCameInTheMiddleOfIsGivenUp)
  {
    // The key events go to the node first. The store lists last which it holds, and by then there may be one more.
    Scene scene;
    StoreStandIn& store = scene.machine.At(CENTER).store;
    store.readForBackup = [listed = store.readForBackup](const Encoding::BackupQuestion& _question) -> Encoding::BackupAnswer
    {
      Encoding::BackupAnswer answer = listed(_question);
      auto* part = std::get_if<Encoding::BackupPart>(&answer);
      if (part != nullptr && part->isLast)
      {
        part->logFrontier = {TestKey(94).Name()};
      }
      return answer;
    };
    scene.Start();
    scene.NameBoth();
    const Encoding::BackupState state = scene.StateAfterTheRun();
    Assert::IsTrue(state.standing == BackupStanding::Failed && state.trouble == BackupTrouble::Changing);
    Assert::IsTrue(scene.Manifests(scene.backup).empty(), L"a manifest names a key event that no node was sent");
  }

  TEST_METHOD(ReviewAThiefsSuspensionDoesNotHideTheOwnersBackup)
  {
    // The laptop is stolen and nobody has noticed. It suspends the center below its backup, and makes a backup of its own.
    // Then every device is lost.
    Scene scene(true);
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    const Household::Device& laptop = scene.house.devices[LAPTOP];
    const Encoding::ItemLink cut = scene.house.chains[CENTER].end; // the last before the manifest
    const Encoding::SignedRecord suspension = scene.house.Suspension(LAPTOP, CENTER, cut);
    const Hash256 suspensionName = Crypto::HashOf(Crypto::HashKind::KeyEvent, suspension.record);
    scene.backup.store.logs[scene.house.identity].push_back(suspension);

    std::vector<Encoding::LinkedItem> items = scene.house.chains[LAPTOP].items;
    items.push_back({.kind = Encoding::LinkKind::KeyEvent, .name = suspensionName});
    const Encoding::ItemLink end = *Encoding::FollowChain(laptop.name, {}, items);
    Encoding::BackedChain stretch{.device = laptop.name, .start = {}, .items = {}, .signatures = suspension.signatures};
    for (const Encoding::LinkedItem& item : items)
    {
      stretch.items.push_back({.name = item.name, .kind = item.kind, .isHeld = false});
    }
    const auto keep = [&scene](NodeAt& _node, NodeItemKind _kind, const Bytes& _bytes)
    {
      const NodeItemName name{.kind = _kind, .name = Encoding::NameOfNodeItem(_kind, _bytes)};
      _node.store.items[{scene.house.identity, name}].bytes = _bytes;
      return name.name;
    };
    const Hash256 stretchName = keep(scene.backup, NodeItemKind::Record, *Encoding::WriteBackupRecord(stretch));
    const Encoding::ChainPlace place{.number = end.number + 1, .previous = end.hash};
    const Hash256 manifest = keep(
      scene.backup, NodeItemKind::Record,
      *Encoding::WriteBackupRecord(Encoding::BackupManifest{.device = laptop.name,
                                                            .generation = 1,
                                                            .previous = {},
                                                            .place = place,
                                                            .takenAtNanoseconds = 1,
                                                            .logFrontier = {suspensionName},
                                                            .credentialLists = {},
                                                            .chains = {{.device = laptop.name, .end = end, .stretches = {stretchName}}},
                                                            .objects = {},
                                                            .lockRecords = {},
                                                            .suspensionLists = {}}));
    const Bytes signedLink = laptop.workingKey.Sign(Encoding::LinkOf(laptop.name, place, Encoding::LinkKind::BackupManifest, manifest));
    const Bytes head = *Encoding::WriteBackupHead(
      {.device = laptop.name,
       .generation = 1,
       .entry = {.number = place.number, .kind = Encoding::LinkKind::BackupManifest, .item = manifest, .previous = place.previous},
       .signatures = signedLink});
    static_cast<void>(keep(scene.backup, NodeItemKind::Head, head));
    static_cast<void>(keep(scene.checkpoint, NodeItemKind::Head, head));

    scene.ComeBack();
    // The new device's store takes the log and the laptop's chain, as it would in its rounds of sync.
    Assert::IsTrue(scene.machine
                     .AskAsStore(NEWCOMER, Encoding::TakeCredentials{*Encoding::WriteCredentials(
                                             Household::Together({scene.house.devices[CENTER].certificate, laptop.certificate}))})
                     .outcome == Outcome::Done);
    const auto took = scene.machine.AskAsStore(NEWCOMER, Encoding::TakeKeyEvents{{suspension}});
    Assert::IsTrue(took.outcome == Outcome::Done);
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(took).verdicts.at(0) == Encoding::RecordVerdict::Taken);
    Assert::IsTrue(scene.machine
                     .AskAsStore(NEWCOMER, Encoding::TakeChain{.device = laptop.name,
                                                               .stretch = {.start = {}, .items = items},
                                                               .signatures = {suspension.signatures}})
                     .outcome == Outcome::Done);
    Assert::IsTrue(
      scene.machine
        .AskAsStore(NEWCOMER, Encoding::TakeChain{.device = laptop.name,
                                                  .stretch = {.start = end,
                                                              .items = {{.kind = Encoding::LinkKind::BackupManifest, .name = manifest}}},
                                                  .signatures = {signedLink}})
        .outcome == Outcome::Done);
    const Encoding::RecoveryState state = scene.Verdict();
    Assert::IsTrue(state.verdict != Encoding::BackupVerdict::Verified,
                   L"the center's backup is on both nodes and was passed over, and the thief's is called verified");
  }

  TEST_METHOD(ADeviceThatOnlyReadsAsksForNoTurnToTellLocks)
  {
    // A device that came back and only reads tells nobody the locks. It must not ask for a turn to do so either: it did,
    // for a time that had passed, and so had turn after turn for as long as it only read.
    Scene scene(true);
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    // The checkpoint node answers nothing, so the backup is not proven and the device that comes back only reads.
    scene.machine.At(CHECKPOINT_NODE).store.serveNode = [](const Encoding::ServeNode&)
    { return Encoding::BrokerToStoreAnswer{.outcome = Outcome::Busy, .detail = 0, .results = {}}; };
    scene.ComeBack();
    scene.TakeBack();
    Assert::IsTrue(scene.Verdict().isReadOnly);
    const std::uint64_t steps = scene.machine.StepsWhileWaiting(60 * SECOND);
    Assert::IsTrue(steps < STEPS_A_MINUTE_MAX, L"a broker that only reads has turns without end");
  }

  TEST_METHOD(ReviewADeviceThatOnlyReadsAsksForNoTurnToBackUp)
  {
    // It may be told by now where its backup is to go. The backup begins only once it no longer just reads.
    Scene scene(true);
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    scene.machine.At(CHECKPOINT_NODE).store.serveNode = [](const Encoding::ServeNode&)
    { return Encoding::BrokerToStoreAnswer{.outcome = Outcome::Busy, .detail = 0, .results = {}}; };
    scene.ComeBack();
    scene.TakeBack();
    static_cast<void>(scene.Done<Encoding::NodesChanged>(NEWCOMER, Encoding::AskNameNode{scene.Named(BACKUP_NODE, NodeRole::Backup)}));
    Assert::IsTrue(scene.Verdict().isReadOnly);
    const std::uint64_t steps = scene.machine.StepsWhileWaiting(60 * SECOND);
    Assert::IsTrue(steps < STEPS_A_MINUTE_MAX, std::format(L"a broker that only reads has turns without end: {}", steps).c_str());
  }

  TEST_METHOD(ReviewForgedHeadsDoNotPushOutTheOwnersHead)
  {
    CheckForgedHeads(64);
  }

  TEST_METHOD(ReviewWithoutForgedHeadsTheOwnersBackupIsWaitedFor)
  {
    CheckForgedHeads(0);
  }

  // ── What the review of the suspensions adds ──

  TEST_METHOD(ReviewALiftWhileReadingBringsTheOwnersBackupBack)
  {
    // The stolen laptop suspended the center below all its backups, and the center's own backup carries that. The person
    // comes back, sees it and lifts it, as ADR-083 says. From then on the center's backup has to answer again.
    Scene scene(true);
    const Encoding::SignedRecord suspension = scene.house.Suspension(LAPTOP, CENTER, scene.house.chains[CENTER].end);
    scene.machine.At(CENTER).store.events.push_back(suspension);
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    static_cast<void>(SuspensionListOf(scene));
    scene.ComeBack();
    Assert::IsTrue(scene.machine
                     .AskAsStore(NEWCOMER, Encoding::TakeCredentials{*Encoding::WriteCredentials(Household::Together(
                                             {scene.house.devices[CENTER].certificate, scene.house.devices[LAPTOP].certificate}))})
                     .outcome == Outcome::Done);
    scene.Wait(30 * SECOND);
    const auto list = [&scene]
    {
      return scene.machine
        .AskAsStore(NEWCOMER, Encoding::CarrySync{scene.house.devices[CENTER].name,
                                                  {},
                                                  *Sync::WriteSyncRequest(
                                                    Sync::ListRecords{.list = Sync::RecordList::KeyEvents, .start = 0, .before = {}})})
        .outcome;
    };
    Assert::IsTrue(list() == Outcome::Done, L"the center's backup does not answer before the suspension is known");
    const auto take = [&scene](const Encoding::SignedRecord& _event)
    {
      const auto took = scene.machine.AskAsStore(NEWCOMER, Encoding::TakeKeyEvents{{_event}});
      Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(took).verdicts.at(0) == Encoding::RecordVerdict::Taken);
    };
    take(suspension);
    Encoding::RecoveryState state = scene.Verdict();
    Assert::IsTrue(state.verdict == Encoding::BackupVerdict::Unknown && state.isReadOnly && state.suspended.size() == 1);
    scene.house.Show(suspension);
    take(scene.house.RootEvent(
      Encoding::LiftSuspension{.device = scene.house.devices[CENTER].name, .accepted = Encoding::AcceptEverything{}, .reaches = {}}));
    scene.Wait(60 * SECOND);
    state = scene.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{});
    Assert::IsTrue(state.suspended.empty() && state.isReadOnly, L"the lift did not count");
    Assert::IsTrue(list() == Outcome::Done, L"the suspension is lifted and the center's backup is still passed over");
  }

  TEST_METHOD(ReviewASuspensionThatOnlyTheOwnersBackupNamesIsNotMissingFromAVerifiedOne)
  {
    // The center suspended the stolen laptop and backed that up. The backup node helps the thief: it holds back the center's
    // head. The laptop's own backup has the center's whole chain, and says of the suspension that it was not held. The
    // checkpoint node is honest and holds the center's head.
    Scene scene(true);
    const Household::Device& center = scene.house.devices[CENTER];
    const Household::Device& laptop = scene.house.devices[LAPTOP];
    const Encoding::SignedRecord suspension = scene.house.Suspension(CENTER, LAPTOP, scene.house.chains[LAPTOP].end);
    const Hash256 suspensionName = Crypto::HashOf(Crypto::HashKind::KeyEvent, suspension.record);
    scene.house.Extend(CENTER, suspensionName, Encoding::LinkKind::KeyEvent);
    StoreStandIn& store = scene.machine.At(CENTER).store;
    store.chains.at(center.name) = scene.house.chains[CENTER];
    store.events.push_back(suspension);
    store.readForBackup = [listed = store.readForBackup,
                           suspensionName](const Encoding::BackupQuestion& _question) -> Encoding::BackupAnswer
    {
      Encoding::BackupAnswer answer = listed(_question);
      auto* part = std::get_if<Encoding::BackupPart>(&answer);
      if (part != nullptr && part->isLast)
      {
        part->logFrontier.push_back(suspensionName);
        std::ranges::sort(part->logFrontier);
      }
      return answer;
    };
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    static_cast<void>(SuspensionListOf(scene));
    const Encoding::BackupHead owners = scene.Heads(scene.backup).back();
    scene.Lose(scene.backup, NodeItemKind::Head, owners.generation);

    const auto keep = [&scene](NodeAt& _node, NodeItemKind _kind, const Bytes& _bytes)
    {
      const NodeItemName name{.kind = _kind, .name = Encoding::NameOfNodeItem(_kind, _bytes)};
      _node.store.items[{scene.house.identity, name}].bytes = _bytes;
      return name.name;
    };
    const auto stretchOf = [](const Hash256& _device, const std::vector<Encoding::LinkedItem>& _items, const Bytes& _signatures)
    {
      Encoding::BackedChain stretch{.device = _device, .start = {}, .items = {}, .signatures = _signatures};
      for (const Encoding::LinkedItem& item : _items)
      {
        stretch.items.push_back({.name = item.name, .kind = item.kind, .isHeld = false});
      }
      return *Encoding::WriteBackupRecord(stretch);
    };
    std::vector<Encoding::LinkedItem> centerItems = scene.house.chains[CENTER].items;
    centerItems.push_back({.kind = Encoding::LinkKind::BackupManifest, .name = owners.entry.item});
    const Encoding::ItemLink centerEnd = *Encoding::FollowChain(center.name, {}, centerItems);
    Assert::AreEqual(owners.entry.number, centerEnd.number);
    const std::vector<Encoding::LinkedItem> laptopItems{{.kind = Encoding::LinkKind::Call, .name = TestKey(92).Name()}};
    const Encoding::ItemLink laptopEnd = *Encoding::FollowChain(laptop.name, {}, laptopItems);
    const Bytes laptopSigned = laptop.workingKey.Sign(laptopEnd.hash);
    std::vector<Encoding::BackedChainEnd> chains{
      {.device = laptop.name,
       .end = laptopEnd,
       .stretches = {keep(scene.backup, NodeItemKind::Record, stretchOf(laptop.name, laptopItems, laptopSigned))}},
      {.device = center.name,
       .end = centerEnd,
       .stretches = {keep(scene.backup, NodeItemKind::Record, stretchOf(center.name, centerItems, owners.signatures))}}};
    std::ranges::sort(chains, {}, &Encoding::BackedChainEnd::device);
    const Encoding::ChainPlace place{.number = laptopEnd.number + 1, .previous = laptopEnd.hash};
    const Hash256 manifest = keep(scene.backup, NodeItemKind::Record,
                                  *Encoding::WriteBackupRecord(Encoding::BackupManifest{
                                    .device = laptop.name,
                                    .generation = 1,
                                    .previous = {},
                                    .place = place,
                                    .takenAtNanoseconds = 1,
                                    .logFrontier = {Crypto::HashOf(Crypto::HashKind::KeyEvent, scene.house.events.back().record)},
                                    .credentialLists = {},
                                    .chains = chains,
                                    .objects = {},
                                    .lockRecords = {},
                                    .suspensionLists = {}}));
    const Bytes headSigned = laptop.workingKey.Sign(Encoding::LinkOf(laptop.name, place, Encoding::LinkKind::BackupManifest, manifest));
    const Bytes head = *Encoding::WriteBackupHead(
      {.device = laptop.name,
       .generation = 1,
       .entry = {.number = place.number, .kind = Encoding::LinkKind::BackupManifest, .item = manifest, .previous = place.previous},
       .signatures = headSigned});
    static_cast<void>(keep(scene.backup, NodeItemKind::Head, head));

    scene.ComeBack();
    // Its store holds everything but the suspension, which nothing hands over.
    scene.machine.At(NEWCOMER).store.readForBackup = [suspensionName](const Encoding::BackupQuestion& _question) -> Encoding::BackupAnswer
    {
      const auto* asked = std::get_if<Encoding::AskBackupHeld>(&_question);
      return Encoding::BackupHeld{.missingCount = asked != nullptr && std::ranges::contains(asked->records, suspensionName) ? 1u : 0u};
    };
    Assert::IsTrue(scene.machine
                     .AskAsStore(NEWCOMER, Encoding::TakeCredentials{*Encoding::WriteCredentials(
                                             Household::Together({center.certificate, laptop.certificate}))})
                     .outcome == Outcome::Done);
    const auto take = [&scene](const Hash256& _device, const Encoding::ItemLink& _start, const std::vector<Encoding::LinkedItem>& _items,
                               const Bytes& _signed)
    {
      const Encoding::ItemLink end = *Encoding::FollowChain(_device, _start, _items);
      const auto taken = scene.machine.AskAsStore(
        NEWCOMER, Encoding::TakeChain{.device = _device, .stretch = {.start = _start, .items = _items}, .signatures = {_signed}});
      Assert::IsTrue(taken.outcome == Outcome::Done && ResultOf<Encoding::ChainTaken>(taken).signedUpTo == end.number);
    };
    take(center.name, {}, centerItems, owners.signatures);
    take(laptop.name, {}, laptopItems, laptopSigned);
    take(laptop.name, laptopEnd, {{.kind = Encoding::LinkKind::BackupManifest, .name = manifest}}, headSigned);
    scene.Wait(300 * SECOND);
    const auto state = scene.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{});
    Assert::IsTrue(state.verdict != Encoding::BackupVerdict::Verified,
                   L"the owner suspended the stolen laptop, that is missing, and the laptop's backup is called verified");
  }

  TEST_METHOD(ReviewBulkySuspensionsAreReadUpToABoundForAHeadNobodySigned)
  {
    // The stolen laptop may store at the node. It puts a head there under the center's name, which nobody signed, whose
    // manifest names as many bulky records as it may. A manifest is read before it is proven.
    Scene scene(true);
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    const Encoding::BackupHead owners = scene.Heads(scene.backup).back();
    const auto keep = [&scene](NodeItemKind _kind, const Bytes& _bytes)
    {
      const NodeItemName name{.kind = _kind, .name = Encoding::NameOfNodeItem(_kind, _bytes)};
      scene.backup.store.items[{scene.house.identity, name}].bytes = _bytes;
      return name.name;
    };
    const Encoding::SignedRecord suspension = SuspendTheEdge(scene);
    Encoding::BackupManifest forged = scene.Manifests(scene.backup).back();
    std::size_t recordBytes = 0;
    for (std::size_t list = 0; list != Encoding::BACKUP_SUSPENSION_LISTS_MAX; ++list)
    {
      const Bytes signatures(1'900'000, static_cast<std::uint8_t>(list + 1));
      const Bytes record =
        *Encoding::WriteBackupRecord(Encoding::BackedSuspensions{.events = {{.record = suspension.record, .signatures = signatures}}});
      recordBytes = record.size();
      forged.suspensionLists.push_back(keep(NodeItemKind::Record, record));
    }
    std::ranges::sort(forged.suspensionLists);
    forged.generation += 1;
    forged.previous = owners.entry.item;
    forged.place.number += 1;
    Encoding::BackupHead head = owners;
    head.generation = forged.generation;
    head.entry.number = forged.place.number;
    head.entry.item = keep(NodeItemKind::Record, *Encoding::WriteBackupRecord(forged));
    static_cast<void>(keep(NodeItemKind::Head, *Encoding::WriteBackupHead(head)));
    // The same record in two places is no manifest at all.
    Encoding::BackupManifest twice = forged;
    twice.suspensionLists.assign(2, forged.suspensionLists.front());
    Assert::IsFalse(Encoding::WriteBackupRecord(twice).has_value());

    StoreStandIn& node = scene.machine.At(BACKUP_NODE).store;
    std::size_t readCount = 0;
    node.serveNode = [&readCount, names = forged.suspensionLists, serve = node.serveNode](const Encoding::ServeNode& _asked)
    {
      const auto call = Encoding::ReadNodeStoreCall(_asked.call);
      const auto* get = call ? std::get_if<Encoding::NodeStoreGet>(&*call) : nullptr;
      readCount += get != nullptr && get->get.offsetBytes == 0 && std::ranges::contains(names, get->get.item.name) ? 1 : 0;
      return serve(_asked);
    };
    scene.ComeBack();
    scene.Wait(120 * SECOND);
    const std::size_t readMax = (Encoding::BACKUP_SUSPENSION_BYTES_MAX / recordBytes) + 1;
    Assert::IsTrue(readCount != 0 && readCount <= readMax, std::format(L"{} records were read for one unsigned head", readCount).c_str());
  }

  TEST_METHOD(MoreSuspensionsThanOneRecordHoldsAllComeBack)
  {
    Scene scene(true);
    std::vector<Encoding::SignedRecord>& events = scene.machine.At(CENTER).store.events;
    std::vector<Hash256> suspensions;
    for (const std::size_t signer : {LAPTOP, CENTER})
    {
      for (std::size_t count = 0; count != 40; ++count)
      {
        events.push_back(scene.house.Suspension(signer, EDGE, scene.house.chains[EDGE].end));
        suspensions.push_back(Crypto::HashOf(Crypto::HashKind::KeyEvent, events.back().record));
        scene.house.Extend(signer, suspensions.back(), Encoding::LinkKind::KeyEvent);
      }
    }
    const Hash256 center = scene.house.devices[CENTER].name;
    scene.machine.At(CENTER).store.chains.at(center) = scene.house.chains[CENTER];
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    Assert::AreEqual(std::size_t{2}, scene.Manifests(scene.backup).at(0).suspensionLists.size());
    scene.ComeBack();
    // Not all is held until all of them came, so the backup goes on answering.
    scene.machine.At(NEWCOMER).store.readForBackup = [](const Encoding::BackupQuestion&) -> Encoding::BackupAnswer
    { return Encoding::BackupHeld{.missingCount = 1}; };
    scene.TakeBack();
    // Asked for as a store asks: all of them, and again for what one answer had no room for.
    std::set<Hash256> left(suspensions.begin(), suspensions.end());
    for (int round = 0; round != 8 && !left.empty(); ++round)
    {
      Sync::FetchRecords fetch{.list = Sync::RecordList::KeyEvents, .names = {left.begin(), left.end()}};
      fetch.names.resize(std::min(fetch.names.size(), Sync::FETCHED_RECORDS_MAX));
      const auto answer =
        scene.machine.AskAsStore(NEWCOMER, Encoding::CarrySync{scene.house.devices[CENTER].name, {}, *Sync::WriteSyncRequest(fetch)});
      Assert::IsTrue(answer.outcome == Outcome::Done, L"the backup did not answer");
      const auto fetched = std::get<Sync::RecordsFetched>(*Sync::ReadSyncAnswer(ResultOf<Encoding::SyncCarried>(answer).message));
      for (const Sync::FetchedRecord& record : fetched.records)
      {
        Assert::AreEqual(std::size_t{1}, left.erase(Crypto::HashOf(Crypto::HashKind::KeyEvent, record.record)));
      }
    }
    Assert::IsTrue(left.empty(), std::format(L"{} suspensions did not come back", left.size()).c_str());
  }

  /// The center's backup as the program before this one wrote it: the manifest without its last list, which is empty.
  static void MakeOld(Scene& _scene)
  {
    const Household::Device& center = _scene.house.devices[CENTER];
    Encoding::BackupHead head = _scene.Heads(_scene.backup).back();
    Bytes manifest = *Encoding::WriteBackupRecord(_scene.Manifests(_scene.backup).back());
    manifest.resize(manifest.size() - 4);
    Assert::IsFalse(Encoding::ReadBackupRecord(manifest).has_value());
    for (NodeAt* node : {&_scene.backup, &_scene.checkpoint})
    {
      _scene.Lose(*node, NodeItemKind::Head, head.generation);
    }
    _scene.Lose(_scene.backup, NodeItemKind::Record);
    head.entry.item = Encoding::NameOfNodeItem(NodeItemKind::Record, manifest);
    head.signatures = center.workingKey.Sign(Encoding::LinkOf(center.name, {.number = head.entry.number, .previous = head.entry.previous},
                                                              Encoding::LinkKind::BackupManifest, head.entry.item));
    const Bytes headBytes = *Encoding::WriteBackupHead(head);
    const NodeItemName headName{.kind = NodeItemKind::Head, .name = Encoding::NameOfNodeItem(NodeItemKind::Head, headBytes)};
    _scene.backup.store.items[{_scene.house.identity, {.kind = NodeItemKind::Record, .name = head.entry.item}}].bytes = manifest;
    _scene.backup.store.items[{_scene.house.identity, headName}].bytes = headBytes;
    _scene.checkpoint.store.items[{_scene.house.identity, headName}].bytes = headBytes;
  }

  TEST_METHOD(ReviewABackupFromBeforeThisIsNeverVerified)
  {
    Scene scene(true);
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    MakeOld(scene);
    scene.ComeBack();
    scene.TakeBack();
    const Encoding::RecoveryState state = scene.Verdict();
    Assert::IsTrue(state.verdict == Encoding::BackupVerdict::Incomplete && state.isReadOnly);
  }

  TEST_METHOD(ReviewASuspensionThatARemovalEndedDoesNotKeepEveryRecoveryFromAVerdict)
  {
    Assert::IsTrue(VerdictWithoutTheRemovedLaptopsSuspension(false) == Encoding::BackupVerdict::Verified,
                   L"what a removal ended is waited for");
  }

  TEST_METHOD(ASuspensionThatTheRemovalKeepsIsStillMissedWhenItIsNotHeld)
  {
    Assert::IsTrue(VerdictWithoutTheRemovedLaptopsSuspension(true) != Encoding::BackupVerdict::Verified,
                   L"a suspension that is in force is missing from a verified backup");
  }

private:
  /// How a recovery ends whose store does not hold a suspension that the removed laptop signed.
  [[nodiscard]] static Encoding::BackupVerdict VerdictWithoutTheRemovedLaptopsSuspension(bool _isKept)
  {
    // The laptop suspended the edge and backed up. Later the laptop was removed, and the suspension was not kept. Its own
    // backup from below the cut is still on the node, and names a suspension that no log has a use for any more.
    Scene scene(true);
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    const Household::Device& laptop = scene.house.devices[LAPTOP];
    const Encoding::SignedRecord suspension = scene.house.Suspension(LAPTOP, EDGE, scene.house.chains[EDGE].end);
    const Hash256 suspensionName = Crypto::HashOf(Crypto::HashKind::KeyEvent, suspension.record);
    std::vector<Encoding::LinkedItem> items = scene.house.chains[LAPTOP].items;
    items.push_back({.kind = Encoding::LinkKind::KeyEvent, .name = suspensionName});
    const Encoding::ItemLink end = *Encoding::FollowChain(laptop.name, {}, items);
    Encoding::BackedChain stretch{.device = laptop.name, .start = {}, .items = {}, .signatures = suspension.signatures};
    for (const Encoding::LinkedItem& item : items)
    {
      stretch.items.push_back({.name = item.name, .kind = item.kind, .isHeld = item.name == suspensionName});
    }
    const auto keep = [&scene](NodeAt& _node, NodeItemKind _kind, const Bytes& _bytes)
    {
      const NodeItemName name{.kind = _kind, .name = Encoding::NameOfNodeItem(_kind, _bytes)};
      _node.store.items[{scene.house.identity, name}].bytes = _bytes;
      return name.name;
    };
    const Hash256 stretchName = keep(scene.backup, NodeItemKind::Record, *Encoding::WriteBackupRecord(stretch));
    const Hash256 listName =
      keep(scene.backup, NodeItemKind::Record, *Encoding::WriteBackupRecord(Encoding::BackedSuspensions{.events = {suspension}}));
    const Encoding::ChainPlace place{.number = end.number + 1, .previous = end.hash};
    const Hash256 manifest = keep(
      scene.backup, NodeItemKind::Record,
      *Encoding::WriteBackupRecord(Encoding::BackupManifest{.device = laptop.name,
                                                            .generation = 1,
                                                            .previous = {},
                                                            .place = place,
                                                            .takenAtNanoseconds = 1,
                                                            .logFrontier = {suspensionName},
                                                            .credentialLists = {},
                                                            .chains = {{.device = laptop.name, .end = end, .stretches = {stretchName}}},
                                                            .objects = {},
                                                            .lockRecords = {},
                                                            .suspensionLists = {listName}}));
    const Hash256 link = Encoding::LinkOf(laptop.name, place, Encoding::LinkKind::BackupManifest, manifest);
    const Bytes signedLink = laptop.workingKey.Sign(link);
    const Bytes head = *Encoding::WriteBackupHead(
      {.device = laptop.name,
       .generation = 1,
       .entry = {.number = place.number, .kind = Encoding::LinkKind::BackupManifest, .item = manifest, .previous = place.previous},
       .signatures = signedLink});
    static_cast<void>(keep(scene.backup, NodeItemKind::Head, head));
    static_cast<void>(keep(scene.checkpoint, NodeItemKind::Head, head));
    scene.backup.store.logs[scene.house.identity].push_back(
      scene.house.RootEvent(Encoding::RemoveDevice{.device = laptop.name,
                                                   .cut = {.number = place.number, .hash = link},
                                                   .heir = {},
                                                   .keeps = _isKept ? std::vector{suspensionName} : std::vector<Hash256>{}}));

    scene.ComeBack();
    scene.TakeBack();
    const auto took = scene.machine.AskAsStore(NEWCOMER, Encoding::TakeKeyEvents{{suspension}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(took).verdicts.at(0) ==
                   (_isKept ? Encoding::RecordVerdict::Taken : Encoding::RecordVerdict::Spent));
    // The store holds everything but that.
    scene.machine.At(NEWCOMER).store.readForBackup = [suspensionName](const Encoding::BackupQuestion& _question) -> Encoding::BackupAnswer
    {
      const auto* asked = std::get_if<Encoding::AskBackupHeld>(&_question);
      return Encoding::BackupHeld{.missingCount = asked != nullptr && std::ranges::contains(asked->records, suspensionName) ? 1u : 0u};
    };
    Assert::IsTrue(scene.machine
                     .AskAsStore(NEWCOMER, Encoding::TakeChain{.device = laptop.name,
                                                               .stretch = {.start = {}, .items = items},
                                                               .signatures = {suspension.signatures}})
                     .outcome == Outcome::Done);
    Assert::IsTrue(
      scene.machine
        .AskAsStore(NEWCOMER, Encoding::TakeChain{.device = laptop.name,
                                                  .stretch = {.start = end,
                                                              .items = {{.kind = Encoding::LinkKind::BackupManifest, .name = manifest}}},
                                                  .signatures = {signedLink}})
        .outcome == Outcome::Done);
    scene.Wait(600 * SECOND);
    const auto state = scene.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{});
    return state.verdict;
  }

  /// The laptop is stolen, and both nodes are honest and let it in. It backs up what it holds, the center's chain too, and
  /// says of no link that it is a change. Beside that it puts heads under the center's name, with a number of that chain
  /// above the center's own head: a node does not ask whose head it is given.
  static void CheckForgedHeads(std::uint64_t _forgedCount)
  {
    Scene scene(true);
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    const Household::Device& center = scene.house.devices[CENTER];
    const Household::Device& laptop = scene.house.devices[LAPTOP];
    const Encoding::BackupHead owners = scene.Heads(scene.backup).back();
    const auto keep = [&scene](NodeAt& _node, NodeItemKind _kind, const Bytes& _bytes)
    {
      const NodeItemName name{.kind = _kind, .name = Encoding::NameOfNodeItem(_kind, _bytes)};
      _node.store.items[{scene.house.identity, name}].bytes = _bytes;
      return name.name;
    };
    const auto stretchOf = [](const Hash256& _device, const std::vector<Encoding::LinkedItem>& _items, const Bytes& _signatures)
    {
      Encoding::BackedChain stretch{.device = _device, .start = {}, .items = {}, .signatures = _signatures};
      for (const Encoding::LinkedItem& item : _items)
      {
        stretch.items.push_back({.name = item.name, .kind = item.kind, .isHeld = false});
      }
      return *Encoding::WriteBackupRecord(stretch);
    };

    // The center went on after its backup, by one item, and the laptop has that from a sync.
    std::vector<Encoding::LinkedItem> centerItems = scene.house.chains[CENTER].items;
    centerItems.push_back({.kind = Encoding::LinkKind::BackupManifest, .name = owners.entry.item});
    centerItems.push_back({.kind = Encoding::LinkKind::Call, .name = TestKey(91).Name()});
    const Encoding::ItemLink centerEnd = *Encoding::FollowChain(center.name, {}, centerItems);
    Assert::AreEqual(owners.entry.number + 1, centerEnd.number);
    const Bytes centerSigned = center.workingKey.Sign(centerEnd.hash);
    const std::vector<Encoding::LinkedItem> laptopItems{{.kind = Encoding::LinkKind::Call, .name = TestKey(92).Name()}};
    const Encoding::ItemLink laptopEnd = *Encoding::FollowChain(laptop.name, {}, laptopItems);
    const Bytes laptopSigned = laptop.workingKey.Sign(laptopEnd.hash);

    std::vector<Encoding::BackedChainEnd> chains{
      {.device = laptop.name,
       .end = laptopEnd,
       .stretches = {keep(scene.backup, NodeItemKind::Record, stretchOf(laptop.name, laptopItems, laptopSigned))}},
      {.device = center.name,
       .end = centerEnd,
       .stretches = {keep(scene.backup, NodeItemKind::Record, stretchOf(center.name, centerItems, centerSigned))}}};
    std::ranges::sort(chains, {}, &Encoding::BackedChainEnd::device);
    const Encoding::ChainPlace place{.number = laptopEnd.number + 1, .previous = laptopEnd.hash};
    const Hash256 manifest = keep(scene.backup, NodeItemKind::Record,
                                  *Encoding::WriteBackupRecord(Encoding::BackupManifest{
                                    .device = laptop.name,
                                    .generation = 1,
                                    .previous = {},
                                    .place = place,
                                    .takenAtNanoseconds = 1,
                                    .logFrontier = {Crypto::HashOf(Crypto::HashKind::KeyEvent, scene.house.events.front().record)},
                                    .credentialLists = {},
                                    .chains = chains,
                                    .objects = {},
                                    .lockRecords = {},
                                    .suspensionLists = {}}));
    const Bytes headSigned = laptop.workingKey.Sign(Encoding::LinkOf(laptop.name, place, Encoding::LinkKind::BackupManifest, manifest));
    const Bytes head = *Encoding::WriteBackupHead(
      {.device = laptop.name,
       .generation = 1,
       .entry = {.number = place.number, .kind = Encoding::LinkKind::BackupManifest, .item = manifest, .previous = place.previous},
       .signatures = headSigned});
    static_cast<void>(keep(scene.backup, NodeItemKind::Head, head));
    static_cast<void>(keep(scene.checkpoint, NodeItemKind::Head, head));

    // One manifest with a chain that is made up, and as many heads for it as push out the center's own.
    std::vector<Encoding::LinkedItem> forgedItems = scene.house.chains[CENTER].items;
    forgedItems.push_back({.kind = Encoding::LinkKind::Call, .name = TestKey(93).Name()});
    const Encoding::ItemLink forgedEnd = *Encoding::FollowChain(center.name, {}, forgedItems);
    const Encoding::ChainPlace forgedPlace{.number = forgedEnd.number + 1, .previous = forgedEnd.hash};
    Assert::AreEqual(centerEnd.number, forgedPlace.number);
    const Hash256 forgedStretch = keep(scene.backup, NodeItemKind::Record, stretchOf(center.name, forgedItems, centerSigned));
    const Hash256 forged = keep(scene.backup, NodeItemKind::Record,
                                *Encoding::WriteBackupRecord(Encoding::BackupManifest{
                                  .device = center.name,
                                  .generation = 2,
                                  .previous = TestKey(95).Name(),
                                  .place = forgedPlace,
                                  .takenAtNanoseconds = 1,
                                  .logFrontier = {TestKey(94).Name()},
                                  .credentialLists = {},
                                  .chains = {{.device = center.name, .end = forgedEnd, .stretches = {forgedStretch}}},
                                  .objects = {},
                                  .lockRecords = {},
                                  .suspensionLists = {}}));
    for (std::uint64_t index = 0; index != _forgedCount; ++index)
    {
      const Bytes other = *Encoding::WriteBackupHead({.device = center.name,
                                                      .generation = 2,
                                                      .entry = {.number = forgedPlace.number,
                                                                .kind = Encoding::LinkKind::BackupManifest,
                                                                .item = forged,
                                                                .previous = forgedPlace.previous},
                                                      .signatures = {1, static_cast<std::uint8_t>(index)}});
      static_cast<void>(keep(scene.backup, NodeItemKind::Head, other));
      static_cast<void>(keep(scene.checkpoint, NodeItemKind::Head, other));
    }

    scene.ComeBack();
    // The new device's store does not hold what the center's own backup names, and says so when it is asked.
    const Hash256 lacked = Crypto::HashOf(Crypto::HashKind::KeyEvent, scene.house.events.back().record);
    std::size_t askedCount = 0;
    scene.machine.At(NEWCOMER).store.readForBackup = [&](const Encoding::BackupQuestion& _question) -> Encoding::BackupAnswer
    {
      const auto* asked = std::get_if<Encoding::AskBackupHeld>(&_question);
      const bool isLacked = asked != nullptr && std::ranges::contains(asked->records, lacked);
      askedCount += isLacked ? 1 : 0;
      return Encoding::BackupHeld{.missingCount = isLacked ? 1u : 0u};
    };
    Assert::IsTrue(scene.machine
                     .AskAsStore(NEWCOMER, Encoding::TakeCredentials{*Encoding::WriteCredentials(
                                             Household::Together({center.certificate, laptop.certificate}))})
                     .outcome == Outcome::Done);
    const auto take = [&scene](const Hash256& _device, const Encoding::ItemLink& _start, const std::vector<Encoding::LinkedItem>& _items,
                               const Bytes& _signed)
    {
      const Encoding::ItemLink end = *Encoding::FollowChain(_device, _start, _items);
      const auto taken = scene.machine.AskAsStore(
        NEWCOMER, Encoding::TakeChain{.device = _device, .stretch = {.start = _start, .items = _items}, .signatures = {_signed}});
      Assert::IsTrue(taken.outcome == Outcome::Done && ResultOf<Encoding::ChainTaken>(taken).signedUpTo == end.number);
    };
    take(center.name, {}, centerItems, centerSigned);
    take(laptop.name, {}, laptopItems, laptopSigned);
    take(laptop.name, laptopEnd, {{.kind = Encoding::LinkKind::BackupManifest, .name = manifest}}, headSigned);
    scene.Wait(300 * SECOND); // a head that does not hold is given up every two seconds
    const auto state = scene.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{});
    Assert::IsTrue(state.verdict != Encoding::BackupVerdict::Verified,
                   L"the center's backup is on both nodes and was never looked at, and the backup is called verified");
    Assert::IsTrue(_forgedCount != 0 || askedCount != 0, L"the center's own backup was not judged");
  }
};

} // namespace Neuron::BrokerCoreTests
