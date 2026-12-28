// Tests/BrokerCoreTests/BackupScene.h
//
// A home device whose backup goes to two machines without an identity that their person made storage nodes, one for the
// backup and one for the checkpoint, and where a test wants it a fourth machine that comes back from that backup
// (ADR-082, ADR-083). What the center's store holds is said by the test.
#pragma once

#include "CppUnitTest.h"
#include "BrokerCore/Backup.h"
#include "BrokerCore/BackupEgress.h"
#include "BrokerCore/Broker.h"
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
#include <map>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::BrokerCoreTests
{

using Microsoft::VisualStudio::CppUnitTestFramework::Assert;

using Encoding::BackupStanding;
using Encoding::BackupTrouble;
using Encoding::MachineRight;
using Encoding::NodeItemKind;
using Encoding::NodeItemName;
using Encoding::NodeRole;
using Encoding::OwnerAnswer;
using PCode::Outcome;

inline constexpr std::size_t BACKUP_NODE = 1; // the places of the machines that are nodes
inline constexpr std::size_t CHECKPOINT_NODE = 2;
inline constexpr std::size_t REVIEW_LOG_EVENTS = 4096; // PAIRING_LOG_EVENTS_MAX
// What the simulation does in a quiet minute while a device only reads (Machine::StepsWhileWaiting): about 3,500 steps.
// With either fault this guards against it was more than a million, the broker having turn after turn.
inline constexpr std::uint64_t STEPS_A_MINUTE_MAX = 30'000;
inline constexpr std::size_t NEWCOMER = 3; // where there is one: a machine without an identity that comes back from the backup

struct NodeAt
{
  TestKey key;
  StoreOfANode store;
};

struct Scene
{
  /// How the center's store says it holds items of its chain when it backs up. It holds no others.
  std::map<Hash256, Encoding::BackedAs> backedAs;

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
        stretch.items.push_back({.name = item.name,
                                 .kind = item.kind,
                                 .held = backedAs.contains(item.name) ? backedAs.at(item.name) : Encoding::BackedAs::NotHeld});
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
    machine.Wait(_nanoseconds);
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
                                                                                        .roomBytes = std::uint64_t{1} << 28u,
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

  /// A node as the person wrote it down: its address and the number of its keys.
  [[nodiscard]] Encoding::SoughtNode Sought(std::size_t _place) const
  {
    const Encoding::NamedNode named = Named(_place, NodeRole::Backup);
    return {.address = named.address, .number = Encoding::NodeNumberOf(Held(Encoding::NameOf(named.keys)))};
  }
  [[nodiscard]] Encoding::AskBeginRecovery BeginRequest(const Hash256& _identity) const
  {
    return {.identity = Encoding::IdentityNumberOf(_identity), .backup = Sought(BACKUP_NODE), .checkpoint = Sought(CHECKPOINT_NODE)};
  }
  /// How the search for the nodes ended, once it has.
  [[nodiscard]] Encoding::RecoveryState RecoveryAfterFinding()
  {
    Encoding::RecoveryState state = Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{});
    for (int attempt = 0; attempt < 600 && state.stage == Encoding::RecoveryStage::FindingNodes; ++attempt)
    {
      Wait(SECOND / 10);
      state = Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{});
    }
    return state;
  }

  /// The first two steps of a recovery at the newcomer: the nodes are found by what the person wrote down, the
  /// permissions are signed by `_key`, and the reading of the nodes begins.
  void BeginRecovery(const TestKey& _key, const Hash256& _identity)
  {
    const Encoding::AskBeginRecovery request = BeginRequest(_identity);
    Assert::IsTrue(Done<Encoding::RecoveryBegun>(NEWCOMER, request).permits.empty(), L"permissions before a node was found");
    Assert::IsTrue(RecoveryAfterFinding().stage == Encoding::RecoveryStage::AwaitingPermits, L"the nodes were not found");
    const auto begun = Done<Encoding::RecoveryBegun>(NEWCOMER, request);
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
    { return Encoding::BackupHeld{.missingCount = 0, .withoutContent = {}}; };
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
                                             Household::Together({house.devices[CENTER].certificate, house.devices[LAPTOP].certificate}))})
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
        stated.chains = {{.device = center,
                          .from = {},
                          .line = {{.number = end.number, .link = end.hash, .items = {}}},
                          .tips = {},
                          .withoutContent = {}}};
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

} // namespace Neuron::BrokerCoreTests
