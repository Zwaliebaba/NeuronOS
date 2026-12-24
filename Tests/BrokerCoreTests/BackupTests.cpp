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
#include "Encoding/PairingRequest.h"
#include "Encoding/EpochKey.h"
#include "Encoding/EpochRecord.h"
#include "BrokerCore/Recovering.h"
#include "Encoding/RecoveryKeyLocks.h"
#include "Encoding/RecoveryNote.h"
#include "Encoding/ServedMachines.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/Machine.h"
#include "Tests/BrokerCoreTests/NodeStoreStandIn.h"
#include "Sync/SyncMessage.h"

#include <algorithm>
#include <format>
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
constexpr std::size_t REVIEW_LOG_EVENTS = 4096; // PAIRING_LOG_EVENTS_MAX
// What the simulation does in a minute while a device only reads: 300,052 steps, nearly all of them the test's own
// look for something to ask, five thousand times a second. With the fault this guards against it was 1,487,368.
constexpr std::uint64_t STEPS_A_MINUTE_MAX = 600'000;
constexpr std::size_t NEWCOMER = 3; // where there is one: a machine without an identity that comes back from the backup

struct NodeAt
{
  TestKey key;
  StoreOfANode store;
};

struct Scene
{
  explicit Scene(bool _hasNewcomer = false, bool _isLaptopRemoved = false)
    : brokerCount(_hasNewcomer ? 4 : 3),
      isPrepared(Prepare(_isLaptopRemoved)),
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
        return Encoding::BackupItemPiece{.itemBytes = isThere ? static_cast<std::uint32_t>(Item().size()) : 0,
                                         .bytes = isThere ? Item() : Bytes{}};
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
      // Its own chain as it stands, in one stretch that ends at the last link it signed.
      const Hash256 center = house.devices[CENTER].name;
      const Household::Chain& chain = machine.At(CENTER).store.chains.at(center);
      Encoding::BackedChain stretch{.device = center, .start = {}, .items = {}, .signatures = chain.signatures};
      for (const Encoding::LinkedItem& item : chain.items)
      {
        stretch.items.push_back({.name = item.name, .kind = item.kind, .isHeld = false});
      }
      part.records = {*Encoding::WriteBackupRecord(stretch)};
      part.chains = {{.device = center, .end = chain.end, .stretches = {Encoding::NameOfNodeItem(NodeItemKind::Record, part.records[0])}}};
      part.items = {{.kind = NodeItemKind::Component, .name = ItemName().name}};
      part.objects = {{.object = Object(), .heads = {Encoding::NameOfNodeItem(NodeItemKind::Record, records.at(0))}}};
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

  /// Every device is lost: the newcomer comes back from the nodes, and starts as a device that only reads.
  void ComeBack()
  {
    BeginRecovery(house.rootKeys[0], house.identity);
    const Encoding::RecoveryState read = RecoveryAfterReading();
    Assert::IsTrue(read.stage == Encoding::RecoveryStage::AwaitingSignature, L"the nodes' log was not read and judged");
    const Hash256 device = Crypto::HashOf(Crypto::HashKind::KeyEvent, read.addDevice);
    static_cast<void>(Done<Encoding::RecoveryState>(
      NEWCOMER, Encoding::AskRecover{{.record = read.addDevice, .signatures = house.rootKeys[0].Sign(device)}}));
    Assert::IsTrue(machine.RunUntil([this] { return machine.At(NEWCOMER).exitStatus.has_value(); }),
                   L"the machine did not become a device");
    // The test is the new device's store from here on, and says that it holds whatever it is asked about.
    machine.At(NEWCOMER).store.readForBackup = [](const Encoding::BackupQuestion&) -> Encoding::BackupAnswer
    { return Encoding::BackupHeld{.missingCount = 0}; };
    const std::size_t readyCount = SaidCount("is ready");
    machine.At(NEWCOMER).isRestartAsked = true;
    Assert::IsTrue(machine.RunUntil([this, readyCount] { return SaidCount("is ready") == readyCount + 1; }),
                   L"the new device did not start");
  }
  /// The new device's store takes back what the center's backup gives of the center's chain, as a round of sync does.
  void TakeBack()
  {
    const Hash256 center = house.devices[CENTER].name;
    Assert::IsTrue(machine
                     .AskAsStore(NEWCOMER, Encoding::TakeCredentials{*Encoding::WriteCredentials(
                                             {.items = {house.devices[CENTER].certificate, house.devices[LAPTOP].certificate}})})
                     .outcome == Outcome::Done);
    Sync::CompareChains stated;
    for (int round = 0; round < 8; ++round)
    {
      Encoding::StoreToBrokerAnswer answer{.outcome = Outcome::Busy, .detail = 0, .results = {}};
      // Busy until the nodes' heads are read, which takes as long as a node that does not answer is waited for.
      for (int attempt = 0; attempt < 240 && answer.outcome == Outcome::Busy; ++attempt)
      {
        Wait(SECOND / 2);
        answer = machine.AskAsStore(NEWCOMER, Encoding::CarrySync{center, {}, *Sync::WriteSyncRequest(stated)});
      }
      if (answer.outcome != Outcome::Done)
      {
        return; // no backup of the center answers
      }
      const auto compared = std::get<Sync::ChainsCompared>(*Sync::ReadSyncAnswer(ResultOf<Encoding::SyncCarried>(answer).message));
      for (const Sync::Stretch& stretch : compared.stretches)
      {
        Encoding::TakeChain taken{
          .device = stretch.device, .stretch = {.start = stretch.start, .items = {}}, .signatures = {stretch.signatures}};
        for (const Sync::StretchItem& item : stretch.items)
        {
          taken.stretch.items.push_back({.kind = item.kind, .name = item.name});
        }
        const Encoding::ItemLink end = *Encoding::FollowChain(stretch.device, stretch.start, taken.stretch.items);
        const auto verdict = machine.AskAsStore(NEWCOMER, taken);
        Assert::IsTrue(verdict.outcome == Outcome::Done && ResultOf<Encoding::ChainTaken>(verdict).signedUpTo == end.number,
                       L"the broker did not take a stretch of the backup");
        lastTaken = end.number;
        stated.chains = {{.device = center, .from = {}, .line = {{.number = end.number, .link = end.hash, .items = {}}}, .tips = {}}};
      }
      if (compared.stretches.empty())
      {
        return;
      }
    }
  }
  /// How the backup was judged, once it was.
  [[nodiscard]] Encoding::RecoveryState Verdict()
  {
    Encoding::RecoveryState state = Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{});
    for (int attempt = 0; attempt < 300 && state.verdict == Encoding::BackupVerdict::NotYet; ++attempt)
    {
      Wait(SECOND);
      state = Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{});
    }
    Assert::IsTrue(state.verdict != Encoding::BackupVerdict::NotYet, L"the backup was not judged");
    return state;
  }
  /// Takes from a node what it keeps of one kind and, for a head, of one generation.
  void Lose(NodeAt& _node, NodeItemKind _kind, std::uint64_t _generation = 0)
  {
    std::erase_if(_node.store.items,
                  [&](const auto& _item)
                  {
                    if (_item.first.second.kind != _kind)
                    {
                      return false;
                    }
                    if (_kind == NodeItemKind::Head)
                    {
                      return Encoding::ReadBackupHead(_item.second.bytes)->generation == _generation;
                    }
                    const auto record = Encoding::ReadBackupRecord(_item.second.bytes);
                    return record && std::holds_alternative<Encoding::BackupManifest>(*record);
                  });
  }

  [[nodiscard]] static NodeItemName ItemName()
  {
    return {.kind = NodeItemKind::Component, .name = Encoding::NameOfNodeItem(NodeItemKind::Component, Item())};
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

  [[nodiscard]] static Bytes Item()
  {
    return Bytes(3000, 0x5A);
  }
  [[nodiscard]] static Hash256 Object()
  {
    return TestKey(90).Name();
  }

  /// Before any installation is made from the household.
  [[nodiscard]] bool Prepare(bool _isLaptopRemoved)
  {
    if (_isLaptopRemoved)
    {
      // The laptop was stolen and a root key removed it: what it signed above this cut does not count.
      static_cast<void>(house.AddRootEvent(
        Encoding::RemoveDevice{.device = house.devices[LAPTOP].name, .cut = house.chains[LAPTOP].end, .heir = {}, .keeps = {}}));
    }
    return true;
  }

  std::uint64_t lastTaken = 0; // how far the center's chain came back
  std::size_t brokerCount;
  Household house;
  bool isPrepared;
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
      const OwnerAnswer begun =
        scene.AskDeskOnce(NEWCOMER, Encoding::AskBeginRecovery{.identity = scene.house.identity,
                                                               .rootKey = scene.house.rootKeys[0].Name(),
                                                               .backup = scene.Named(BACKUP_NODE, NodeRole::Backup),
                                                               .checkpoint = scene.Named(CHECKPOINT_NODE, NodeRole::Checkpoint)});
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
    stated.chains.push_back(
      {.device = center, .from = {}, .line = {{.number = firstEnd.number, .link = firstEnd.hash, .items = {}}}, .tips = {}});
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

  TEST_METHOD(TheLockedRecoveryKeyGoesWithTheBackupAndComesBack)
  {
    Scene scene(true);
    // The center holds the recovery key's private half, locked under a stand-in for the first root key's secret.
    const Secret secret = SecretOf(0xE1);
    const Bytes locks = LocksOf(scene, {Locked(scene, 0, secret, 0x51)});
    scene.machine.At(CENTER).store.brokerValues[Encoding::KEPT_RECOVERY_KEY_LOCKS] = locks;
    // The backup node also holds a record that no manifest names, with a lock that would open under the second root
    // key's secret, and something under that kind that is no locks of this household.
    Encoding::RecoveryKeyLocks other = Held(Encoding::ReadRecoveryKeyLocks(locks));
    other.identity = Filled(0x7A);
    const Bytes unnamed = LocksOf(scene, {Locked(scene, 1, secret, 0x50)});
    for (const Bytes& bytes : {unnamed, Held(Encoding::WriteRecoveryKeyLocks(other))})
    {
      const NodeItemName name{.kind = NodeItemKind::RecoveryKeyLocks,
                              .name = Encoding::NameOfNodeItem(NodeItemKind::RecoveryKeyLocks, bytes)};
      scene.backup.store.items[{scene.house.identity, name}].bytes = bytes;
    }

    scene.Start();
    scene.NameBoth();
    const Encoding::BackupState done = scene.StateAfterTheRun();
    Assert::IsTrue(done.standing == BackupStanding::Done);
    Assert::AreEqual(std::uint32_t{1}, done.lockedRootKeyCount, L"the backup does not say how many root keys can open it");
    Assert::IsTrue(std::ranges::contains(scene.Kept(scene.backup, NodeItemKind::RecoveryKeyLocks), locks),
                   L"the backup node was not sent the locked recovery key");
    Assert::IsTrue(scene.Kept(scene.checkpoint, NodeItemKind::RecoveryKeyLocks).empty(), L"the checkpoint node was sent it");
    const std::vector<Encoding::BackupManifest> manifests = scene.Manifests(scene.backup);
    Assert::IsTrue(manifests.size() == 1 &&
                     manifests[0].lockRecords == std::vector{Encoding::NameOfNodeItem(NodeItemKind::RecoveryKeyLocks, locks)},
                   L"the manifest does not name the record of locks it was backed up with");

    // Every device is lost. The machine that comes back takes no lock before a backup is proven to be a device's.
    scene.ComeBack();
    StoreStandIn& store = scene.machine.At(NEWCOMER).store;
    Encoding::AskUnlockRecoveryKey unlock{
      .rootKey = scene.house.rootKeys[0].Name(), .kind = Encoding::LockSecretKind::StandIn, .secret = {secret.begin(), secret.end()}};
    Assert::IsTrue(scene.AskDesk(NEWCOMER, unlock).outcome == Outcome::Rejected, L"a lock was taken before any backup was proven");
    Assert::IsTrue(scene.Done<Encoding::RecoveryKeyState>(NEWCOMER, Encoding::AskRecoveryKeyState{}).locks.empty());
    scene.TakeBack();
    const Encoding::RecoveryState judged = scene.Verdict();
    Assert::IsTrue(judged.verdict == Encoding::BackupVerdict::Verified);
    Assert::AreEqual(std::uint32_t{1}, judged.lockRecordCount, L"the record the manifest names, and no other, comes back");
    Assert::IsFalse(judged.areLocksCut);
    const auto note = Encoding::ReadRecoveryNote(store.brokerValues.at(Encoding::KEPT_RECOVERY_NOTE));
    Assert::IsTrue(note && note->locks.size() == 1 && note->locks[0].device == scene.house.devices[CENTER].name &&
                     note->locks[0].number != 0 && note->locks[0].record == locks,
                   L"the locks are not kept with the verdict, under the device that backed them up");
    Assert::IsFalse(store.brokerValues.contains(Encoding::KEPT_RECOVERY_KEY_LOCKS), L"a lock that never opened is this device's own");

    // The secret of the root key opens it there, and only through the lock the center's manifest names.
    const std::vector<Encoding::ShownLock> shown = scene.Done<Encoding::RecoveryKeyState>(NEWCOMER, Encoding::AskRecoveryKeyState{}).locks;
    Assert::IsTrue(shown.size() == 1 && shown[0].ofDevice == std::optional(scene.house.devices[CENTER].name) &&
                   shown[0].salt == Filled(0x51));
    unlock.secret[0] ^= 1U;
    Assert::IsTrue(scene.AskDesk(NEWCOMER, unlock).outcome == Outcome::Rejected, L"another secret opened it");
    unlock.secret[0] ^= 1U;
    Encoding::AskUnlockRecoveryKey second = unlock;
    second.rootKey = scene.house.rootKeys[1].Name();
    Assert::IsTrue(scene.AskDesk(NEWCOMER, second).outcome == Outcome::Rejected, L"a record that no manifest names opened it");
    Assert::IsTrue(scene.Done<Encoding::RecoveryKeyState>(NEWCOMER, unlock).isOpen, L"the recovery key did not open after coming back");
    // The lock that opened is this device's own now, and its next backup carries it.
    Assert::IsTrue(store.brokerValues.contains(Encoding::KEPT_RECOVERY_KEY_LOCKS) &&
                     store.brokerValues.at(Encoding::KEPT_RECOVERY_KEY_LOCKS) == locks,
                   L"the lock that opened was not kept as this device's own");
    // A node, which has no identity, is asked none of this.
    Assert::IsTrue(scene.AskDesk(BACKUP_NODE, Encoding::AskRecoveryKeyState{}).outcome == Outcome::Rejected);

    // An epoch that was wrapped for the lost devices and the recovery key opens, and the device signs its own grant.
    const Encoding::FindEpoch find{.object = scene.house.counter, .epoch = EpochForTheLost(scene)};
    const auto found = scene.machine.Ask(NEWCOMER, find);
    Assert::IsTrue(found.outcome == Outcome::Done, std::format(L"the recovery key did not open the epoch: outcome {}, detail {}",
                                                               static_cast<unsigned>(found.outcome), found.detail)
                                                     .c_str());
    Assert::IsTrue(scene.machine.RunUntil([&store] { return !store.grants.empty(); }), L"no grant was signed by a device that may write");
    // And it locks for the other root key.
    const Encoding::AskLockRecoveryKey lock{
      .rootKey = scene.house.rootKeys[1].Name(), .kind = Encoding::LockSecretKind::StandIn, .salt = Filled(0x52), .secret = unlock.secret};
    Assert::AreEqual(std::size_t{2}, scene.Done<Encoding::RecoveryKeyState>(NEWCOMER, lock).locks.size());
  }

  TEST_METHOD(ADeviceThatOnlyReadsOpensTheRecoveryKeyAndKeepsNothingNew)
  {
    Scene scene(true);
    const Secret secret = SecretOf(0xE1);
    const Bytes locks = LocksOf(scene, {Locked(scene, 0, secret, 0x51)});
    scene.machine.At(CENTER).store.brokerValues[Encoding::KEPT_RECOVERY_KEY_LOCKS] = locks;
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    // The checkpoint node is busy for good: the backup is proven and whole, and how new it is can't be said.
    scene.machine.At(CHECKPOINT_NODE).store.serveNode = [](const Encoding::ServeNode&)
    { return Encoding::BrokerToStoreAnswer{.outcome = Outcome::Busy, .detail = 0, .results = {}}; };
    scene.ComeBack();
    scene.TakeBack();
    const Encoding::RecoveryState judged = scene.Verdict();
    Assert::IsTrue(judged.verdict == Encoding::BackupVerdict::Unknown && judged.isReadOnly);
    Assert::AreEqual(std::uint32_t{1}, judged.lockRecordCount, L"a proven backup's locks come back whatever the checkpoint says");
    Assert::IsTrue(judged.devices.size() == 1 && judged.devices[0].lockRecordCount == 1);

    StoreStandIn& store = scene.machine.At(NEWCOMER).store;
    const Encoding::AskUnlockRecoveryKey unlock{
      .rootKey = scene.house.rootKeys[0].Name(), .kind = Encoding::LockSecretKind::StandIn, .secret = {secret.begin(), secret.end()}};
    Assert::IsTrue(scene.Done<Encoding::RecoveryKeyState>(NEWCOMER, unlock).isOpen,
                   L"the recovery key did not open on a device that only reads");
    Assert::IsFalse(store.brokerValues.contains(Encoding::KEPT_RECOVERY_KEY_LOCKS), L"a device that only reads kept a lock as its own");
    const Encoding::AskLockRecoveryKey lock{
      .rootKey = scene.house.rootKeys[1].Name(), .kind = Encoding::LockSecretKind::StandIn, .salt = Filled(0x52), .secret = unlock.secret};
    Assert::IsTrue(scene.AskDesk(NEWCOMER, lock).outcome == Outcome::Rejected, L"a device that only reads made a lock");
    // While it only reads it opens an epoch of the lost devices and signs no grant; once the person says to go on, it
    // signs the one it could not sign before (finding 34).
    const Encoding::FindEpoch find{.object = scene.house.counter, .epoch = EpochForTheLost(scene)};
    Assert::IsTrue(scene.machine.Ask(NEWCOMER, find).outcome == Outcome::Done, L"the recovery key did not open the epoch");
    scene.Wait(SECOND);
    Assert::IsTrue(store.grants.empty(), L"a device that only reads signed a grant");
    Assert::IsFalse(scene.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskContinueFromBackup{}).isReadOnly);
    Assert::IsTrue(scene.Done<Encoding::RecoveryKeyState>(NEWCOMER, Encoding::AskRecoveryKeyState{}).isOpen);
    Assert::IsTrue(scene.machine.Ask(NEWCOMER, find).outcome == Outcome::Done);
    Assert::IsTrue(scene.machine.RunUntil([&store] { return !store.grants.empty(); }), L"no grant was signed once the device may write");
    // The locks stay with the note over that, and over a power cut.
    const auto note = Encoding::ReadRecoveryNote(store.brokerValues.at(Encoding::KEPT_RECOVERY_NOTE));
    Assert::IsTrue(note && !note->isReadOnly && note->locks.size() == 1);
  }

  TEST_METHOD(WhatIsLeftToWrapIsCountedAtEveryStartOfADeviceThatCameBack)
  {
    // ADR-137, part 2. The list of what the device has no key of is made from its store, so it outlives a start.
    Scene scene(true);
    const Secret secret = SecretOf(0xE1);
    scene.machine.At(CENTER).store.brokerValues[Encoding::KEPT_RECOVERY_KEY_LOCKS] = LocksOf(scene, {Locked(scene, 0, secret, 0x51)});
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    scene.ComeBack();
    scene.TakeBack();
    Assert::IsTrue(scene.Verdict().verdict == Encoding::BackupVerdict::Verified);
    const Hash256 epoch = EpochForTheLost(scene);
    StoreStandIn& store = scene.machine.At(NEWCOMER).store;
    Encoding::RecoveryKeyState state;
    // Asked every tenth of a second: a question inside what the machine waits for would keep its clock from moving.
    const auto isCounted = [&scene, &state](std::uint64_t _leftCount)
    {
      for (int attempt = 0; attempt < 600; ++attempt)
      {
        scene.Wait(SECOND / 10);
        state = scene.Done<Encoding::RecoveryKeyState>(NEWCOMER, Encoding::AskRecoveryKeyState{});
        if (state.areEpochsCounted && !state.isLookingAtEpochs && state.epochsLeftCount == _leftCount)
        {
          return true;
        }
      }
      return false;
    };
    const auto startAgain = [&scene]
    {
      scene.Wait(SECOND);
      scene.machine.CutPower();
      scene.Start();
      scene.TakeBack();
    };

    // Started again with the recovery key shut: the epoch is counted and named, and nothing is signed.
    startAgain();
    Assert::IsTrue(isCounted(1), L"a device that came back did not count what is left at its start");
    Assert::IsTrue(state.epochsLeft == std::vector{Encoding::EpochLeft{.object = scene.house.counter, .epoch = epoch}});
    Assert::IsTrue(store.grants.empty() && !state.isOpen);

    // The person opens the recovery key. Nobody asks for the epoch, and the device wraps its key for itself.
    const Encoding::AskUnlockRecoveryKey unlock{
      .rootKey = scene.house.rootKeys[0].Name(), .kind = Encoding::LockSecretKind::StandIn, .secret = {secret.begin(), secret.end()}};
    Assert::IsTrue(scene.Done<Encoding::RecoveryKeyState>(NEWCOMER, unlock).isOpen);
    Assert::IsTrue(scene.machine.RunUntil([&store] { return !store.grants.empty(); }), L"the epoch was not wrapped for the device");
    Assert::IsTrue(isCounted(0), L"what was wrapped is still counted as left");

    // And after another start nothing is left, with the recovery key shut.
    startAgain();
    Assert::IsTrue(isCounted(0));
    Assert::IsTrue(state.epochsLeft.empty() && !state.isOpen);
    Assert::IsFalse(store.isBroken);
  }

  TEST_METHOD(ABackupThatNamesNoLocksIsSaidToThePerson)
  {
    Scene scene(true);
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    Assert::IsTrue(scene.Manifests(scene.backup).at(0).lockRecords.empty());
    // Somebody who may write to the node puts a record there that would open. No manifest names it.
    const Secret secret = SecretOf(0xE1);
    const Bytes unnamed = LocksOf(scene, {Locked(scene, 0, secret, 0x51)});
    scene.backup.store
      .items[{scene.house.identity,
              {.kind = NodeItemKind::RecoveryKeyLocks, .name = Encoding::NameOfNodeItem(NodeItemKind::RecoveryKeyLocks, unnamed)}}]
      .bytes = unnamed;
    scene.ComeBack();
    scene.TakeBack();
    const Encoding::RecoveryState judged = scene.Verdict();
    Assert::IsTrue(judged.verdict == Encoding::BackupVerdict::Verified, L"a backup without locks is a whole backup");
    // A backup that is verified is read no more, so its devices are shown no more; what is kept says it.
    Assert::AreEqual(std::uint32_t{0}, judged.lockRecordCount, L"the person is not told that no lock came back");
    const Encoding::AskUnlockRecoveryKey unlock{
      .rootKey = scene.house.rootKeys[0].Name(), .kind = Encoding::LockSecretKind::StandIn, .secret = {secret.begin(), secret.end()}};
    Assert::IsTrue(scene.AskDesk(NEWCOMER, unlock).outcome == Outcome::Rejected,
                   L"a record that no manifest names opened the recovery key");
  }

  TEST_METHOD(LocksThatAManifestNamesAndTheNodeDoesNotGiveMakeItIncomplete)
  {
    for (const bool isChanged : {false, true})
    {
      Scene scene(true);
      const Secret secret = SecretOf(0xE1);
      const Bytes locks = LocksOf(scene, {Locked(scene, 0, secret, 0x51)});
      scene.machine.At(CENTER).store.brokerValues[Encoding::KEPT_RECOVERY_KEY_LOCKS] = locks;
      scene.Start();
      scene.NameBoth();
      Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
      // The node leaves the record out, or gives another under its name: one that would open under the same secret.
      const std::pair<Hash256, NodeItemName> key{
        scene.house.identity,
        {.kind = NodeItemKind::RecoveryKeyLocks, .name = Encoding::NameOfNodeItem(NodeItemKind::RecoveryKeyLocks, locks)}};
      Assert::IsTrue(scene.backup.store.items.contains(key));
      if (isChanged)
      {
        scene.backup.store.items[key].bytes = LocksOf(scene, {Locked(scene, 0, secret, 0x57)});
      }
      else
      {
        scene.backup.store.items.erase(key);
      }
      scene.ComeBack();
      scene.TakeBack();
      const Encoding::RecoveryState judged = scene.Verdict();
      Assert::IsTrue(judged.verdict == Encoding::BackupVerdict::Incomplete && judged.isReadOnly,
                     L"a backup whose locks were left out or exchanged was not called incomplete");
      Assert::AreEqual(std::uint32_t{0}, judged.lockRecordCount);
      const Encoding::AskUnlockRecoveryKey unlock{
        .rootKey = scene.house.rootKeys[0].Name(), .kind = Encoding::LockSecretKind::StandIn, .secret = {secret.begin(), secret.end()}};
      Assert::IsTrue(scene.AskDesk(NEWCOMER, unlock).outcome == Outcome::Rejected,
                     L"a record under another's name opened the recovery key");
    }
  }

  TEST_METHOD(OnlyTheLocksOfTheNewestProvenBackupComeBack)
  {
    Scene scene(true);
    const Secret before = SecretOf(0xE1);
    const Secret after = SecretOf(0xE2);
    scene.machine.At(CENTER).store.brokerValues[Encoding::KEPT_RECOVERY_KEY_LOCKS] = LocksOf(scene, {Locked(scene, 0, before, 0x51)});
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    // The person locks anew for that root key, as after its security key was reset, and the center backs up again.
    Encoding::AskUnlockRecoveryKey unlock{
      .rootKey = scene.house.rootKeys[0].Name(), .kind = Encoding::LockSecretKind::StandIn, .secret = {before.begin(), before.end()}};
    Assert::IsTrue(scene.Done<Encoding::RecoveryKeyState>(CENTER, unlock).isOpen);
    const Encoding::AskLockRecoveryKey lock{
      .rootKey = unlock.rootKey, .kind = Encoding::LockSecretKind::StandIn, .salt = Filled(0x52), .secret = {after.begin(), after.end()}};
    Assert::AreEqual(std::size_t{1}, scene.Done<Encoding::RecoveryKeyState>(CENTER, lock).locks.size());
    static_cast<void>(scene.Done<Encoding::BackupBegun>(CENTER, Encoding::AskBackUpNow{}));
    scene.Wait(5 * SECOND);
    Assert::AreEqual(std::uint64_t{2}, scene.StateAfterTheRun().doneGeneration);
    Assert::AreEqual(std::size_t{2}, scene.Kept(scene.backup, NodeItemKind::RecoveryKeyLocks).size(), L"a node only grows");

    scene.ComeBack();
    scene.TakeBack();
    const Encoding::RecoveryState judged = scene.Verdict();
    Assert::IsTrue(judged.verdict == Encoding::BackupVerdict::Verified && judged.lockRecordCount == 1);
    Assert::IsTrue(scene.AskDesk(NEWCOMER, unlock).outcome == Outcome::Rejected, L"the lock of an older backup opened the recovery key");
    unlock.secret = lock.secret;
    Assert::IsTrue(scene.Done<Encoding::RecoveryKeyState>(NEWCOMER, unlock).isOpen);
  }

  TEST_METHOD(ReviewALostRecordOfLocksDoesNotTakeTheWholeBackupWithIt)
  {
    // Two backups, and the locks did not change between them, so both manifests name the same record. The node loses that
    // one record and nothing else: what the lost device wrote is all there, and has to come back.
    Scene scene(true);
    const Secret secret = SecretOf(0xE1);
    scene.machine.At(CENTER).store.brokerValues[Encoding::KEPT_RECOVERY_KEY_LOCKS] = LocksOf(scene, {Locked(scene, 0, secret, 0x51)});
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    static_cast<void>(scene.Done<Encoding::BackupBegun>(CENTER, Encoding::AskBackUpNow{}));
    scene.Wait(5 * SECOND);
    Assert::AreEqual(std::uint64_t{2}, scene.StateAfterTheRun().doneGeneration);
    Assert::AreEqual(std::size_t{1}, scene.Kept(scene.backup, NodeItemKind::RecoveryKeyLocks).size());
    std::erase_if(scene.backup.store.items, [](const auto& _item) { return _item.first.second.kind == NodeItemKind::RecoveryKeyLocks; });
    scene.ComeBack();
    scene.TakeBack();
    const Encoding::RecoveryState judged = scene.Verdict();
    Assert::IsTrue(judged.verdict == Encoding::BackupVerdict::Incomplete && judged.isReadOnly);
    Assert::IsTrue(judged.devices.size() == 1 && judged.devices[0].isProven && judged.devices[0].generation == 2,
                   L"one lost record of locks, and no backup of the lost device is used at all");
  }

  TEST_METHOD(ReviewLocksComeAlsoWhenTheBackupIsProvenAfterItsVerdict)
  {
    CheckLateProof(true);
  }

  TEST_METHOD(ReviewWithoutTheThiefsHeadALateProofBringsTheLocks)
  {
    CheckLateProof(false);
  }

  TEST_METHOD(ReviewTheLocksOfANewerProvenBackupTakeThePlaceOfTheOlderOnes)
  {
    // The center locked anew for the first root key between two backups, because the secret before is in other hands. The
    // backup node keeps the newer head back until the device that comes back has its verdict, and that device is started again.
    Scene scene(true);
    const Secret before = SecretOf(0xE1);
    const Secret after = SecretOf(0xE2);
    scene.machine.At(CENTER).store.brokerValues[Encoding::KEPT_RECOVERY_KEY_LOCKS] = LocksOf(scene, {Locked(scene, 0, before, 0x51)});
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    Encoding::AskUnlockRecoveryKey unlock{
      .rootKey = scene.house.rootKeys[0].Name(), .kind = Encoding::LockSecretKind::StandIn, .secret = {before.begin(), before.end()}};
    Assert::IsTrue(scene.Done<Encoding::RecoveryKeyState>(CENTER, unlock).isOpen);
    static_cast<void>(scene.Done<Encoding::RecoveryKeyState>(CENTER, Encoding::AskLockRecoveryKey{.rootKey = unlock.rootKey,
                                                                                                  .kind = Encoding::LockSecretKind::StandIn,
                                                                                                  .salt = Filled(0x52),
                                                                                                  .secret = {after.begin(), after.end()}}));
    static_cast<void>(scene.Done<Encoding::BackupBegun>(CENTER, Encoding::AskBackUpNow{}));
    scene.Wait(5 * SECOND);
    Assert::AreEqual(std::uint64_t{2}, scene.StateAfterTheRun().doneGeneration);
    const auto whole = scene.backup.store.items;
    scene.Lose(scene.backup, NodeItemKind::Head, 2);
    scene.ComeBack();
    scene.TakeBack();
    const Encoding::RecoveryState early = scene.Verdict();
    Assert::IsTrue(early.verdict == Encoding::BackupVerdict::Stale && early.isReadOnly && early.lockRecordCount == 1);

    scene.backup.store.items = whole;
    scene.Wait(SECOND);
    scene.machine.CutPower();
    scene.Start();
    scene.TakeBack();
    scene.Wait(20 * SECOND);
    const Encoding::RecoveryState later = scene.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{});
    Assert::IsTrue(later.isReadOnly && later.devices.size() == 1 && later.devices[0].generation == 2 && later.devices[0].isProven,
                   L"the newer backup is not proven, so this test shows nothing");
    const bool isOldOpening = scene.AskDesk(NEWCOMER, unlock).outcome == Outcome::Done;
    unlock.secret = {after.begin(), after.end()};
    Assert::IsTrue(scene.AskDesk(NEWCOMER, unlock).outcome == Outcome::Done, L"the newer backup's lock did not come");
    Assert::IsFalse(isOldOpening, L"the older backup's lock still opens beside the newer one of the same device");
    Assert::AreEqual(std::uint32_t{1}, later.lockRecordCount, L"one device's records pile up over its backups, with no bound of its own");
  }

  TEST_METHOD(ReviewTwoBackupsOfOneGenerationDoNotStopThePersonFromGoingOn)
  {
    // A device in other hands signs two manifests with one generation number, at two places of its chain. The note already
    // holds the four records the first one named, as a verdict left them. The device is started again and proves the other.
    Scene scene(true);
    const Secret secret = SecretOf(0xE1);
    scene.machine.At(CENTER).store.brokerValues[Encoding::KEPT_RECOVERY_KEY_LOCKS] = LocksOf(scene, {Locked(scene, 0, secret, 0x51)});
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    scene.machine.At(CHECKPOINT_NODE).store.serveNode = [](const Encoding::ServeNode&)
    { return Encoding::BrokerToStoreAnswer{.outcome = Outcome::Busy, .detail = 0, .results = {}}; };
    scene.ComeBack();
    scene.TakeBack();
    Assert::IsTrue(scene.Verdict().verdict == Encoding::BackupVerdict::Unknown);
    scene.Wait(SECOND);
    scene.machine.CutPower();
    Bytes& kept = scene.machine.At(NEWCOMER).store.brokerValues.at(Encoding::KEPT_RECOVERY_NOTE);
    Encoding::RecoveryNote note = Held(Encoding::ReadRecoveryNote(kept));
    Assert::IsTrue(note.locks.size() == 1 && note.locks[0].number != 0);
    const std::uint64_t number = note.locks[0].number; // the field's name changed with the fix, as the reviewer said to adapt
    note.locks.clear();
    for (const std::uint8_t salt : {std::uint8_t{0x61}, std::uint8_t{0x62}, std::uint8_t{0x63}, std::uint8_t{0x64}})
    {
      note.locks.push_back(
        {.device = scene.house.devices[CENTER].name, .number = number, .record = LocksOf(scene, {Locked(scene, 0, secret, salt)})});
    }
    kept = Held(Encoding::WriteRecoveryNote(note));
    scene.Start();
    scene.TakeBack();
    scene.Wait(20 * SECOND);
    const Encoding::RecoveryState state = scene.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{});
    Assert::IsTrue(state.devices.size() == 1 && state.devices[0].isProven && state.isReadOnly);
    Assert::IsTrue(scene.AskDesk(NEWCOMER, Encoding::AskContinueFromBackup{}).outcome == Outcome::Done,
                   L"the note can't be written any more, and the person can never go on from this backup");
  }

  TEST_METHOD(ReviewLocksFromBeforeATheftTakeThePlaceOfThoseSignedAfterIt)
  {
    CheckRemovalAfterTheVerdict(false);
  }

  TEST_METHOD(ReviewLocksFromBeforeATheftComeAlsoAfterARestart)
  {
    CheckRemovalAfterTheVerdict(true);
  }

  TEST_METHOD(ReviewForgedLocksDoNotPushOutTheRealOne)
  {
    CheckForeignLocks(16, false);
  }

  TEST_METHOD(ReviewAForgedLockWithTheSaltOfTheRealOneDoesNotReplaceIt)
  {
    CheckForeignLocks(1, true);
  }

  TEST_METHOD(ReviewAFewForgedLocksDoNoHarm)
  {
    CheckForeignLocks(3, false);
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
                                                            .lockRecords = {}}));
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
                                             {.items = {scene.house.devices[CENTER].certificate, laptop.certificate}})})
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
    std::uint64_t steps = 0;
    static_cast<void>(scene.machine.RunUntil(
      [&steps]
      {
        ++steps;
        return false;
      },
      60 * SECOND));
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
    std::uint64_t steps = 0;
    static_cast<void>(scene.machine.RunUntil(
      [&steps]
      {
        ++steps;
        return false;
      },
      60 * SECOND));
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

private:
  /// Another machine that may write to the backup node puts locks there that open nothing: with a salt of their own, or with
  /// the real lock's. They are for the right identity, recovery key and root key, which every device of the household knows.
  static void CheckForeignLocks(std::size_t _count, bool _isOfTheSameSalt)
  {
    Scene scene(true);
    const Hash256 recoveryKey = *Encoding::NameOf(Household::Wrapping(Household::RECOVERY_KEY));
    std::array<std::uint8_t, Encoding::LOCK_SECRET_BYTES> secret{};
    secret.fill(0xE1);
    const Encoding::RecoveryKeyLock real =
      Held(Encoding::LockRecoveryKey(scene.house.identity, recoveryKey, scene.house.rootKeys[0].Name(), Encoding::LockSecretKind::StandIn,
                                     Filled(0x51), secret, Household::UnwrappingSeed(Household::RECOVERY_KEY)));
    const auto itemOf = [&](const Encoding::RecoveryKeyLock& _lock)
    { return *Encoding::WriteRecoveryKeyLocks({.identity = scene.house.identity, .recoveryKey = recoveryKey, .locks = {_lock}}); };
    const Bytes locks = itemOf(real);
    const Hash256 realName = Encoding::NameOfNodeItem(NodeItemKind::RecoveryKeyLocks, locks);
    scene.machine.At(CENTER).store.brokerValues[Encoding::KEPT_RECOVERY_KEY_LOCKS] = locks;
    // Whoever makes them picks those whose names come first, which takes a few tries for each.
    std::size_t made = 0;
    for (std::uint32_t index = 1; made != _count; ++index)
    {
      Encoding::RecoveryKeyLock forged = real;
      auto& where = _isOfTheSameSalt ? forged.sealed[0] : forged.salt[0];
      where = static_cast<std::uint8_t>(where + index);
      (_isOfTheSameSalt ? forged.sealed[1] : forged.salt[1]) = static_cast<std::uint8_t>(index >> 8u);
      const Bytes bytes = itemOf(forged);
      const NodeItemName name{.kind = NodeItemKind::RecoveryKeyLocks,
                              .name = Encoding::NameOfNodeItem(NodeItemKind::RecoveryKeyLocks, bytes)};
      if (name.name < realName)
      {
        scene.backup.store.items[{scene.house.identity, name}].bytes = bytes;
        ++made;
      }
    }
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    Assert::IsTrue(std::ranges::contains(scene.Kept(scene.backup, NodeItemKind::RecoveryKeyLocks), locks));
    scene.ComeBack();
    // Added to the review's test for ADR-137, and nothing else of it is changed: the locks come with the verdict, once
    // the center's manifest is proven to be a link of its chain, so the chain is taken back first.
    scene.TakeBack();
    Assert::IsTrue(scene.Verdict().verdict != Encoding::BackupVerdict::NotYet);
    const Encoding::AskUnlockRecoveryKey unlock{
      .rootKey = scene.house.rootKeys[0].Name(), .kind = Encoding::LockSecretKind::StandIn, .secret = {secret.begin(), secret.end()}};
    Assert::IsTrue(scene.AskDesk(NEWCOMER, unlock).outcome == Outcome::Done,
                   L"the real lock is on the node, the right secret was given, and the recovery key does not open");
  }

  using Secret = std::array<std::uint8_t, Encoding::LOCK_SECRET_BYTES>;
  [[nodiscard]] static Secret SecretOf(std::uint8_t _fill)
  {
    Secret secret{};
    secret.fill(_fill);
    return secret;
  }
  /// A lock of the household's recovery key for one of its root keys, under a stand-in secret.
  [[nodiscard]] static Encoding::RecoveryKeyLock Locked(const Scene& _scene, std::size_t _rootKey, const Secret& _secret,
                                                        std::uint8_t _salt)
  {
    return Held(Encoding::LockRecoveryKey(_scene.house.identity, Held(Encoding::NameOf(Household::Wrapping(Household::RECOVERY_KEY))),
                                          _scene.house.rootKeys[_rootKey].Name(), Encoding::LockSecretKind::StandIn, Filled(_salt), _secret,
                                          Household::UnwrappingSeed(Household::RECOVERY_KEY)));
  }
  [[nodiscard]] static Bytes LocksOf(const Scene& _scene, std::vector<Encoding::RecoveryKeyLock> _locks)
  {
    std::ranges::sort(_locks, Encoding::IsLockBefore);
    return Held(Encoding::WriteRecoveryKeyLocks({.identity = _scene.house.identity,
                                                 .recoveryKey = Held(Encoding::NameOf(Household::Wrapping(Household::RECOVERY_KEY))),
                                                 .locks = std::move(_locks)}));
  }
  /// The center's chain takes longer to come back than a backup that something is missing from is waited for. The laptop,
  /// in other hands, may put on the backup node a head whose manifest is not there.
  static void CheckLateProof(bool _hasThiefsHead)
  {
    Scene scene(true);
    const Secret secret = SecretOf(0xE1);
    scene.machine.At(CENTER).store.brokerValues[Encoding::KEPT_RECOVERY_KEY_LOCKS] = LocksOf(scene, {Locked(scene, 0, secret, 0x51)});
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    if (_hasThiefsHead)
    {
      const Hash256 laptop = scene.house.devices[LAPTOP].name;
      const Encoding::ChainPlace place{.number = 40, .previous = TestKey(95).Name()};
      const Hash256 item = TestKey(96).Name();
      const Bytes head = *Encoding::WriteBackupHead(
        {.device = laptop,
         .generation = 1,
         .entry = {.number = place.number, .kind = Encoding::LinkKind::BackupManifest, .item = item, .previous = place.previous},
         .signatures =
           scene.house.devices[LAPTOP].workingKey.Sign(Encoding::LinkOf(laptop, place, Encoding::LinkKind::BackupManifest, item))});
      scene.backup.store
        .items[{scene.house.identity, {.kind = NodeItemKind::Head, .name = Encoding::NameOfNodeItem(NodeItemKind::Head, head)}}]
        .bytes = head;
    }
    scene.ComeBack();
    scene.Wait(200 * SECOND);
    const Encoding::RecoveryState early = scene.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{});
    Assert::IsTrue(early.verdict == (_hasThiefsHead ? Encoding::BackupVerdict::Incomplete : Encoding::BackupVerdict::NotYet));
    // The device still reads, and its store takes the center's whole chain back. Then the person says to go on.
    scene.TakeBack();
    scene.Wait(20 * SECOND);
    static_cast<void>(scene.Verdict());
    if (scene.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{}).isReadOnly)
    {
      Assert::IsFalse(scene.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskContinueFromBackup{}).isReadOnly);
    }
    const Encoding::AskUnlockRecoveryKey unlock{
      .rootKey = scene.house.rootKeys[0].Name(), .kind = Encoding::LockSecretKind::StandIn, .secret = {secret.begin(), secret.end()}};
    Assert::IsTrue(scene.AskDesk(NEWCOMER, unlock).outcome == Outcome::Done, L"the center's backup came back whole, and its lock did not");
  }

  /// The center backed up, was stolen, and backed up once more in other hands, with a lock that opens nothing. The device
  /// that comes back has its verdict and the thief's locks before it hears of the removal, whose cut is the first backup.
  static void CheckRemovalAfterTheVerdict(bool _isStartedAgain)
  {
    Scene scene(true);
    const Secret secret = SecretOf(0xE1);
    const Secret ofTheThief = SecretOf(0xE2);
    scene.machine.At(CENTER).store.brokerValues[Encoding::KEPT_RECOVERY_KEY_LOCKS] = LocksOf(scene, {Locked(scene, 0, secret, 0x51)});
    scene.Start();
    scene.NameBoth();
    Assert::IsTrue(scene.StateAfterTheRun().standing == BackupStanding::Done);
    Encoding::AskUnlockRecoveryKey unlock{
      .rootKey = scene.house.rootKeys[0].Name(), .kind = Encoding::LockSecretKind::StandIn, .secret = {secret.begin(), secret.end()}};
    static_cast<void>(scene.Done<Encoding::RecoveryKeyState>(CENTER, unlock));
    static_cast<void>(
      scene.Done<Encoding::RecoveryKeyState>(CENTER, Encoding::AskLockRecoveryKey{.rootKey = unlock.rootKey,
                                                                                  .kind = Encoding::LockSecretKind::StandIn,
                                                                                  .salt = Filled(0x52),
                                                                                  .secret = {ofTheThief.begin(), ofTheThief.end()}}));
    static_cast<void>(scene.Done<Encoding::BackupBegun>(CENTER, Encoding::AskBackUpNow{}));
    scene.Wait(5 * SECOND);
    Assert::AreEqual(std::uint64_t{2}, scene.StateAfterTheRun().doneGeneration);
    std::optional<Encoding::ItemLink> cut;
    for (const Encoding::BackupManifest& manifest : scene.Manifests(scene.backup))
    {
      if (manifest.generation == 1)
      {
        const Bytes bytes = Held(Encoding::WriteBackupRecord(manifest));
        cut = {.number = manifest.place.number,
               .hash = Encoding::LinkOf(manifest.device, manifest.place, Encoding::LinkKind::BackupManifest,
                                        Encoding::NameOfNodeItem(NodeItemKind::Record, bytes))};
      }
    }
    Assert::IsTrue(cut.has_value());
    scene.machine.At(CHECKPOINT_NODE).store.serveNode = [](const Encoding::ServeNode&)
    { return Encoding::BrokerToStoreAnswer{.outcome = Outcome::Busy, .detail = 0, .results = {}}; };
    scene.ComeBack();
    scene.TakeBack();
    const Encoding::RecoveryState early = scene.Verdict();
    Assert::IsTrue(early.isReadOnly && early.lockRecordCount == 1 && early.devices.size() == 1 && early.devices[0].generation == 2);

    const Encoding::SignedRecord removal =
      scene.house.RootEvent(Encoding::RemoveDevice{.device = scene.house.devices[CENTER].name, .cut = Held(cut), .heir = {}, .keeps = {}});
    const auto took = scene.machine.AskAsStore(NEWCOMER, Encoding::TakeKeyEvents{{removal}});
    Assert::IsTrue(took.outcome == Outcome::Done &&
                   ResultOf<Encoding::KeyEventsTaken>(took).verdicts.at(0) == Encoding::RecordVerdict::Taken);
    scene.machine.At(NEWCOMER).store.events.push_back(removal);
    scene.Wait(20 * SECOND);
    if (_isStartedAgain)
    {
      scene.machine.CutPower();
      scene.Start();
      scene.TakeBack();
      scene.Wait(20 * SECOND);
    }
    const Encoding::RecoveryState later = scene.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{});
    Assert::IsTrue(later.devices.size() == 1 && later.devices[0].generation == 1 && later.devices[0].isProven,
                   std::format(L"the backup from before the theft is not used: {} devices, generation {}, proven {}", later.devices.size(),
                               later.devices.empty() ? 0 : later.devices[0].generation, !later.devices.empty() && later.devices[0].isProven)
                     .c_str());
    Assert::IsTrue(scene.AskDesk(NEWCOMER, unlock).outcome == Outcome::Done, L"the lock from before the theft did not come");
    unlock.secret = {ofTheThief.begin(), ofTheThief.end()};
    Assert::IsTrue(scene.AskDesk(NEWCOMER, unlock).outcome == Outcome::Rejected, L"the lock from after the theft is still there");
  }

  /// An epoch of the counter that the center began for the edge and the recovery key, in the new device's store: the
  /// new device has the key of none of its readers.
  [[nodiscard]] static Hash256 EpochForTheLost(Scene& _scene)
  {
    StoreStandIn& store = _scene.machine.At(NEWCOMER).store;
    Encoding::EpochKey key;
    std::ranges::fill(key.Fill(), std::uint8_t{0x4B});
    const Household::Chain& chain = _scene.house.chains[CENTER];
    Encoding::EpochRecord record{.head = {.object = _scene.house.counter,
                                          .signer = _scene.house.devices[CENTER].Signer(),
                                          .place = {.number = chain.end.number + 1, .previous = chain.end.hash},
                                          .position = _scene.house.position,
                                          .hostingDecisions = {},
                                          .keyCommitment = Crypto::CommitToEpochKey(key)},
                                 .recovery = {},
                                 .readers = {}};
    std::array<std::uint8_t, Crypto::XWING_RANDOM_BYTES> random{};
    random.fill(0x52);
    record.recovery =
      Held(Encoding::WrapEpochKey(Held(Encoding::WrapContextOf(record.head)), Household::Wrapping(Household::RECOVERY_KEY), key, random));
    random.fill(0x53);
    record.readers = {Held(Encoding::WrapEpochKey(Held(Encoding::WrapContextOf(record.head)),
                                                  Household::Wrapping(Household::UnwrappingNumber(EDGE)), key, random))};
    const Hash256 epoch = store.TakeEpoch(Held(Encoding::WriteEpochRecord(record)));
    store.creations = _scene.machine.At(CENTER).store.creations; // as the backup brought them back
    return epoch;
  }

private:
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
                                    .lockRecords = {}}));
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
                                  .lockRecords = {}}));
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
    Assert::IsTrue(
      scene.machine
        .AskAsStore(NEWCOMER, Encoding::TakeCredentials{*Encoding::WriteCredentials({.items = {center.certificate, laptop.certificate}})})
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
