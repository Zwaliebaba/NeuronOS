// Tests/BrokerCoreTests/BackupTests.cpp
//
// A home device's backup as whole brokers (ADR-082, ADR-083): the center, and two machines without an identity that
// their person made storage nodes, one for the backup and one for the checkpoint. What the center's store holds is said
// by the test; the store's own listing has its tests in ObjectStoreCoreTests.
#include "pch.h"
#include "BrokerCore/Backup.h"
#include "BrokerCore/BackupEgress.h"
#include "BrokerCore/Broker.h"
#include "CppUnitTest.h"
#include "Crypto/KeyWrap.h"
#include "Encoding/BackupBook.h"
#include "Encoding/BackupDesk.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/BackupReading.h"
#include "Encoding/BackupRecords.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/NodeCalls.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/RecoveryNote.h"
#include "Encoding/ServedMachines.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/Machine.h"
#include "Tests/BrokerCoreTests/NodeStoreStandIn.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using Encoding::BackupStanding;
using Encoding::BackupTrouble;
using Encoding::MachineRight;
using Encoding::NodeItemKind;
using Encoding::NodeItemName;
using Encoding::NodeRole;
using Encoding::OwnerAnswer;
using PCode::Outcome;

constexpr std::size_t BACKUP_NODE = 1; // the places of the machines that are nodes
constexpr std::size_t CHECKPOINT_NODE = 2;
constexpr std::size_t NEWCOMER = 3; // where there is one: a machine without an identity that comes back from the backup

struct NodeAt
{
  TestKey key;
  StoreOfANode store;
};

struct Scene
{
  explicit Scene(bool _hasNewcomer = false)
    : brokerCount(_hasNewcomer ? 4 : 3),
      machine(house, _hasNewcomer ? std::initializer_list<std::size_t>{CENTER, EDGE, LAPTOP, LAPTOP}
                                  : std::initializer_list<std::size_t>{CENTER, EDGE, LAPTOP})
  {
    MakeNode(BACKUP_NODE, backup);
    MakeNode(CHECKPOINT_NODE, checkpoint);
    if (_hasNewcomer)
    {
      MakeNode(NEWCOMER, newcomer); // which nobody asks to serve a machine, so it is no node
    }
    // What the center's store holds: one record, and one item of 3,000 bytes that is not a record.
    machine.At(CENTER).store.readForBackup = [this](const Encoding::BackupQuestion& _question) -> Encoding::BackupAnswer
    {
      if (const auto* item = std::get_if<Encoding::AskBackupItem>(&_question))
      {
        const bool isThere = item->kind == NodeItemKind::Component && item->name == ItemName().name && item->offsetBytes == 0;
        return Encoding::BackupItemPiece{.itemBytes = isThere ? static_cast<std::uint32_t>(ITEM.size()) : 0,
                                         .bytes = isThere ? ITEM : Bytes{}};
      }
      const Encoding::BackupCursor& from = std::get<Encoding::AskBackupPart>(_question).from;
      Encoding::BackupPart part;
      if (from.section == Encoding::BackupSection::Credentials)
      {
        // Two parts, so that a backup is more than one question.
        part.records = records;
        part.next.section = Encoding::BackupSection::Items;
        return part;
      }
      part.items = {{.kind = NodeItemKind::Component, .name = ItemName().name}};
      part.objects = {{.object = OBJECT, .heads = {Encoding::NameOfNodeItem(NodeItemKind::Record, records.at(0))}}};
      part.logFrontier = {Crypto::HashOf(Crypto::HashKind::KeyEvent, house.events.back().record)};
      part.next.section = Encoding::BackupSection::End;
      part.isLast = true;
      return part;
    };
  }

  /// The machine at that place has no identity, and keys of its own.
  void MakeNode(std::size_t _place, NodeAt& _node)
  {
    StoreStandIn& store = machine.At(_place).store;
    store.events.clear();
    store.credentials.clear();
    store.creations.clear();
    for (auto& [device, chain] : store.chains)
    {
      chain = {};
    }
    store.brokerValues.clear();
    const std::array<std::uint8_t, Crypto::XWING_SEED_BYTES> seed{9};
    store.brokerValues[Encoding::KEPT_MACHINE_KEYS] =
      *Encoding::WriteMachineKeys({.sealing = Encoding::KeySealing::Open,
                                   .signingKeys = {_node.key.Secret()},
                                   .unwrappingKeys = {Encoding::SigningSecret(Crypto::WRAP_ALGORITHM_XWING, seed)}});
    store.serveNode = [&_node](const Encoding::ServeNode& _asked)
    {
      const auto call = Encoding::ReadNodeStoreCall(_asked.call);
      Assert::IsTrue(call.has_value(), L"the node's broker sent its store what does not read");
      const auto answer = _node.store.Serve(*call);
      if (!answer)
      {
        return Encoding::BrokerToStoreAnswer{.outcome = Outcome::Busy, .detail = 0, .results = {}};
      }
      return Encoding::BrokerToStoreAnswer{
        .outcome = Outcome::Done, .detail = 0, .results = Encoding::NodeServed{.answer = *Encoding::WriteNodeStoreAnswer(*answer)}};
    };
  }

  [[nodiscard]] std::size_t SaidCount(std::string_view _words)
  {
    return static_cast<std::size_t>(std::ranges::count_if(
      machine.Simulation().ConsoleLines(), [_words](const SimulatedPlatform::ConsoleLine& _line) { return _line.text.contains(_words); }));
  }
  void Start()
  {
    const std::size_t readyCount = SaidCount("is ready");
    machine.Start();
    Assert::IsTrue(machine.RunUntil([this, readyCount] { return SaidCount("is ready") == readyCount + brokerCount; }),
                   L"the brokers did not start");
  }
  void Wait(std::uint64_t _nanoseconds)
  {
    static_cast<void>(machine.RunUntil([] { return false; }, _nanoseconds));
  }

  [[nodiscard]] OwnerAnswer AskDeskOnce(std::size_t _place, const Encoding::BackupRequest& _request)
  {
    const auto answer = machine.Ask(_place, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest(
                                              {.desk = Encoding::OwnerDesk::Backup, .body = *Encoding::WriteBackupRequest(_request)})});
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(answer.outcome));
    return *Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer);
  }
  /// A desk is busy until its broker has read its list from the store, and while a new list is on its way there.
  [[nodiscard]] OwnerAnswer AskDesk(std::size_t _place, const Encoding::BackupRequest& _request)
  {
    OwnerAnswer answer = AskDeskOnce(_place, _request);
    for (int attempt = 0; attempt < 50 && answer.outcome == Outcome::Busy; ++attempt)
    {
      Wait(SECOND / 10);
      answer = AskDeskOnce(_place, _request);
    }
    return answer;
  }
  template <class Result> [[nodiscard]] Result Done(std::size_t _place, const Encoding::BackupRequest& _request)
  {
    const OwnerAnswer answer = AskDesk(_place, _request);
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(answer.outcome));
    return std::get<Result>(*Encoding::ReadBackupResult(answer.body));
  }

  /// The person who runs a node lets the center use it.
  void Serve(std::size_t _place, MachineRight _right)
  {
    static_cast<void>(Done<Encoding::ServingChanged>(_place, Encoding::AskServeMachine{{.keys = house.devices[CENTER].deviceKey.Group(),
                                                                                        .holding = house.identity,
                                                                                        .right = _right,
                                                                                        .roomBytes = std::uint64_t{1} << 20u,
                                                                                        .untilNanoseconds = 0}}));
  }
  [[nodiscard]] Encoding::NamedNode Named(std::size_t _place, NodeRole _role) const
  {
    return {.keys = (_place == BACKUP_NODE ? backup : checkpoint).key.Group(), .address = AddressAt(_place), .role = _role};
  }
  /// Both nodes let the center in, and its person names them: the checkpoint first, so that the first backup has both.
  void NameBoth()
  {
    Serve(BACKUP_NODE, MachineRight::Store);
    Serve(CHECKPOINT_NODE, MachineRight::Checkpoint);
    static_cast<void>(Done<Encoding::NodesChanged>(CENTER, Encoding::AskNameNode{Named(CHECKPOINT_NODE, NodeRole::Checkpoint)}));
    static_cast<void>(Done<Encoding::NodesChanged>(CENTER, Encoding::AskNameNode{Named(BACKUP_NODE, NodeRole::Backup)}));
  }
  [[nodiscard]] Encoding::BackupState State()
  {
    return Done<Encoding::BackupState>(CENTER, Encoding::AskBackupState{});
  }
  /// Runs until the backup that is on its way has ended, well or not.
  [[nodiscard]] Encoding::BackupState StateAfterTheRun()
  {
    Encoding::BackupState state = State();
    for (int attempt = 0; attempt < 100 && (state.standing == BackupStanding::Running || state.standing == BackupStanding::Never);
         ++attempt)
    {
      Wait(SECOND / 10);
      state = State();
    }
    return state;
  }

  /// The first two steps of a recovery at the newcomer: the permissions, signed by `_key`, and the reading of the nodes.
  void BeginRecovery(const TestKey& _key, const Hash256& _identity)
  {
    const auto begun =
      Done<Encoding::RecoveryBegun>(NEWCOMER, Encoding::AskBeginRecovery{.identity = _identity,
                                                                         .rootKey = house.rootKeys[0].Name(),
                                                                         .backup = Named(BACKUP_NODE, NodeRole::Backup),
                                                                         .checkpoint = Named(CHECKPOINT_NODE, NodeRole::Checkpoint)});
    Assert::AreEqual(std::size_t{2}, begun.permits.size());
    Encoding::AskReadBackup read;
    for (const Bytes& permit : begun.permits)
    {
      read.permits.push_back({.permit = permit, .signatures = _key.Sign(Encoding::NameOfBackupPermit(permit))});
    }
    Assert::IsTrue(Done<Encoding::RecoveryState>(NEWCOMER, read).stage == Encoding::RecoveryStage::Reading);
  }
  [[nodiscard]] Encoding::RecoveryState RecoveryAfterReading()
  {
    Encoding::RecoveryState state = Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{});
    for (int attempt = 0; attempt < 600 && state.stage == Encoding::RecoveryStage::Reading; ++attempt)
    {
      Wait(SECOND / 10);
      state = Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{});
    }
    return state;
  }

  [[nodiscard]] static NodeItemName ItemName()
  {
    return {.kind = NodeItemKind::Component, .name = Encoding::NameOfNodeItem(NodeItemKind::Component, ITEM)};
  }
  /// What a node keeps of one kind, for the household.
  [[nodiscard]] std::vector<Bytes> Kept(const NodeAt& _node, NodeItemKind _kind) const
  {
    std::vector<Bytes> kept;
    for (const auto& [key, item] : _node.store.items)
    {
      if (key.first == house.identity && key.second.kind == _kind)
      {
        Assert::IsTrue(Encoding::NameOfNodeItem(_kind, item.bytes) == key.second.name);
        kept.push_back(item.bytes);
      }
    }
    return kept;
  }
  [[nodiscard]] std::vector<Encoding::BackupManifest> Manifests(const NodeAt& _node) const
  {
    std::vector<Encoding::BackupManifest> manifests;
    for (const Bytes& bytes : Kept(_node, NodeItemKind::Record))
    {
      const auto record = Encoding::ReadBackupRecord(bytes);
      Assert::IsTrue(record.has_value(), L"a node keeps a record that does not read");
      if (const auto* manifest = std::get_if<Encoding::BackupManifest>(&*record))
      {
        manifests.push_back(*manifest);
      }
    }
    std::ranges::sort(manifests, {}, &Encoding::BackupManifest::generation);
    return manifests;
  }
  [[nodiscard]] std::vector<Encoding::BackupHead> Heads(const NodeAt& _node) const
  {
    std::vector<Encoding::BackupHead> heads;
    for (const Bytes& bytes : Kept(_node, NodeItemKind::Head))
    {
      heads.push_back(*Encoding::ReadBackupHead(bytes));
    }
    std::ranges::sort(heads, {}, &Encoding::BackupHead::generation);
    return heads;
  }

  static inline const Bytes ITEM = Bytes(3000, 0x5A);
  static inline const Hash256 OBJECT = TestKey(90).Name();

  std::size_t brokerCount;
  Household house;
  /// A list of credentials, which the manifest has to name.
  std::vector<Bytes> records{*Encoding::WriteBackupRecord(
    Encoding::BackedCredentialList{.credentials = {{.credential = TestKey(93).Name(), .record = TestKey(94).Name()}}})};
  NodeAt backup{.key = TestKey(50), .store = {}};
  NodeAt checkpoint{.key = TestKey(51), .store = {}};
  NodeAt newcomer{.key = TestKey(52), .store = {}};
  Machine machine;
};

} // namespace

TEST_CLASS(BackupTests)
{
public:
  TEST_METHOD(ABackupIsOnItsNodeAndReadBackBeforeAManifestSaysSo)
  {
    Scene scene;
    scene.Start();
    Assert::IsTrue(scene.State().standing == BackupStanding::NoNode);
    Assert::IsTrue(scene.AskDesk(CENTER, Encoding::AskBackUpNow{}).outcome == Outcome::Rejected, L"a backup began with no node to go to");
    scene.NameBoth();
    const Encoding::BackupState state = scene.StateAfterTheRun();
    Assert::IsTrue(state.standing == BackupStanding::Done && state.trouble == BackupTrouble::None);
    Assert::AreEqual(std::uint64_t{1}, state.doneGeneration);
    Assert::IsTrue(state.doneAtNanoseconds >= WALL_START);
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
    Assert::IsTrue(manifest.objects[0].object == Scene::OBJECT);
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
    const Hash256 link = Encoding::LinkOf(center, manifest.place, head.entry.item);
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
    Assert::AreEqual(putCount + 2, node.putCount, L"more than the new manifest and its head was sent");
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
    const auto written = Encoding::WriteBackupHead({.device = house.devices[CENTER].name,
                                                    .generation = 1,
                                                    .entry = {.number = 1, .item = TestKey(91).Name(), .previous = {}},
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
                     .AskDesk(BACKUP_NODE, Encoding::AskBeginRecovery{.identity = scene.house.identity,
                                                                      .rootKey = scene.house.rootKeys[0].Name(),
                                                                      .backup = scene.Named(CHECKPOINT_NODE, NodeRole::Backup),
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
};

} // namespace Neuron::BrokerCoreTests
