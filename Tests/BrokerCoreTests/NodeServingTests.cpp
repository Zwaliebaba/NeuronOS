// Tests/BrokerCoreTests/NodeServingTests.cpp
//
// Who a storage node serves, and with what (ADR-082): the machines on its list, each in its holding and with what it sent
// itself; a removed device with nothing; and a machine on no list only with a root key's permission, which is judged
// against the key events the node took. The store's part is played by a stand-in that keeps everything in memory; the
// real one has its own tests (Tests/ObjectStoreCoreTests/NodeKeeperTests.cpp).
#include "pch.h"
#include "BrokerCore/BackupPermits.h"
#include "BrokerCore/NodeServing.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/NodeCalls.h"
#include "Encoding/RecoveryNumbers.h"
#include "Encoding/ServedMachines.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/NodeStoreStandIn.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using BrokerCore::NodeServing;
using Encoding::MachineRight;
using Encoding::NodeItemKind;
using Encoding::NodeItemName;
using Encoding::NodeStatus;
using Encoding::RecordVerdict;
using Encoding::SignedRecord;

inline constexpr std::uint64_t ROOM_BYTES = std::uint64_t{1} << 20u;
inline constexpr std::uint8_t FALLBACK = 3; // the key the household commits to (Tests/BrokerCoreTests/Household.h)

/// A storage node for one household, with the center and the laptop on its list, and a machine that is on no list.
struct World
{
  World()
  {
    Restart();
  }

  /// The node's broker starts again, over the store as it is.
  void Restart()
  {
    serving = std::make_unique<NodeServing>(nodeKey.Name());
    serving->SetList(list);
    Pump();
  }

  [[nodiscard]] static Encoding::ServedMachine Entry(const TestKey& _key, const Hash256& _holding, MachineRight _right,
                                                     std::uint64_t _until = 0)
  {
    return {.keys = _key.Group(),
            .holding = _holding,
            .right = _right,
            .roomBytes = _right == MachineRight::Read ? 0 : ROOM_BYTES,
            .untilNanoseconds = _until};
  }

  void Pump()
  {
    for (int round = 0; round < 1000; ++round)
    {
      auto calls = serving->TakeStoreCalls();
      if (calls.empty())
      {
        break;
      }
      for (NodeServing::StoreCall& call : calls)
      {
        serving->OnStoreAnswer(call.call, store.Serve(call.request));
      }
    }
    for (NodeServing::Answer& answer : serving->TakeAnswers())
    {
      answers.insert_or_assign(answer.token, std::move(answer.answer));
    }
  }

  /// What the machine is answered, or nothing if its connection is ended.
  [[nodiscard]] std::optional<Encoding::NodeAnswer> Ask(const TestKey& _machine, Encoding::NodeRequest _request)
  {
    const std::uint64_t token = ++tokens;
    serving->Ask(token, _machine.Name(), std::move(_request), now);
    Pump();
    Assert::IsTrue(answers.contains(token), L"the node did not answer");
    return answers.at(token);
  }
  template <class Kind> [[nodiscard]] Kind Answered(const TestKey& _machine, Encoding::NodeRequest _request)
  {
    const auto answer = Ask(_machine, std::move(_request));
    Assert::IsTrue(answer.has_value(), L"the connection was ended");
    Assert::IsTrue(std::holds_alternative<Kind>(Held(answer)), L"the answer is of another request");
    return std::get<Kind>(Held(answer));
  }
  [[nodiscard]] bool IsEnded(const TestKey& _machine, Encoding::NodeRequest _request)
  {
    return !Ask(_machine, std::move(_request)).has_value();
  }

  [[nodiscard]] NodeStatus Put(const TestKey& _machine, NodeItemKind _kind, const Bytes& _item)
  {
    return Answered<Encoding::NodePutAnswer>(_machine, Encoding::NodePut{.item = Named(_kind, _item),
                                                                         .itemBytes = static_cast<std::uint32_t>(_item.size()),
                                                                         .offsetBytes = 0,
                                                                         .bytes = _item})
      .status;
  }
  [[nodiscard]] static NodeItemName Named(NodeItemKind _kind, const Bytes& _item)
  {
    return {.kind = _kind, .name = Encoding::NameOfNodeItem(_kind, _item)};
  }
  [[nodiscard]] Encoding::NodeGetAnswer Get(const TestKey& _machine, NodeItemKind _kind, const Bytes& _item)
  {
    return Answered<Encoding::NodeGetAnswer>(_machine, Encoding::NodeGet{.item = Named(_kind, _item), .offsetBytes = 0});
  }

  /// Has the center send key events, and says what each was answered.
  [[nodiscard]] std::vector<RecordVerdict> SendLog(std::vector<SignedRecord> _events)
  {
    const auto answer = Answered<Encoding::NodeLogPutAnswer>(Center(), Encoding::NodeLogPut{.events = std::move(_events)});
    Assert::IsTrue(answer.status == NodeStatus::Done);
    return answer.verdicts;
  }
  void SendWholeLog()
  {
    for (const RecordVerdict verdict : SendLog(house.events))
    {
      Assert::IsTrue(verdict == RecordVerdict::Taken);
    }
  }

  /// A permission for the stranger to read at this node for an hour from now, as these keys signed it.
  [[nodiscard]] Encoding::NodeShowPermit Permit(const std::vector<TestKey>& _signers,
                                                std::optional<TestKey> _fallbackKey = std::nullopt) const
  {
    Encoding::BackupPermit permit = Plain();
    if (_fallbackKey)
    {
      permit.fallbackKey = _fallbackKey->Group();
    }
    return Signed(permit, _signers);
  }
  [[nodiscard]] Encoding::BackupPermit Plain() const
  {
    return {.identity = house.identity,
            .node = nodeKey.Name(),
            .reader = stranger.Name(),
            .issuedAtNanoseconds = now,
            .expiresAtNanoseconds = now + HOUR,
            .fallbackKey = std::nullopt};
  }
  [[nodiscard]] static Encoding::NodeShowPermit Signed(const Encoding::BackupPermit& _permit, const std::vector<TestKey>& _signers)
  {
    Bytes bytes = *Encoding::WriteBackupPermit(_permit);
    Bytes signatures = SignedByAll(Encoding::NameOfBackupPermit(bytes), _signers);
    return {.permit = std::move(bytes), .signatures = std::move(signatures)};
  }
  [[nodiscard]] std::optional<NodeStatus> Show(const Encoding::NodeShowPermit& _permit)
  {
    const auto answer = Ask(stranger, _permit);
    return answer ? std::optional(std::get<Encoding::NodePermitAnswer>(*answer).status) : std::nullopt;
  }

  [[nodiscard]] const TestKey& Center() const
  {
    return house.devices[CENTER].deviceKey;
  }
  [[nodiscard]] const TestKey& Laptop() const
  {
    return house.devices[LAPTOP].deviceKey;
  }

  /// Two replacements of a root key that had not seen each other, which contest the identity.
  void Contest()
  {
    const SignedRecord one =
      house.RootEvent(Encoding::ReplaceRootKey{.removedKey = house.rootKeys[0].Name(), .addedKey = TestKey(6).Group()}, 1);
    const SignedRecord other =
      house.RootEvent(Encoding::ReplaceRootKey{.removedKey = house.rootKeys[1].Name(), .addedKey = TestKey(5).Group()}, 0);
    static_cast<void>(SendLog({one, other}));
    Assert::IsTrue(serving->LogOf(house.identity)->Judged().isContested);
  }

  Household house;
  TestKey nodeKey{70};
  TestKey stranger{71};
  TestKey checkpointKey{72};
  TestKey friendKey{73};
  std::uint64_t now = WALL_START;
  std::vector<Encoding::ServedMachine> list{Entry(house.devices[CENTER].deviceKey, house.identity, MachineRight::Store),
                                            Entry(house.devices[LAPTOP].deviceKey, house.identity, MachineRight::Store)};
  StoreOfANode store;
  std::unique_ptr<NodeServing> serving;
  std::map<std::uint64_t, std::optional<Encoding::NodeAnswer>> answers;
  std::uint64_t tokens = 0;
};

[[nodiscard]] Bytes Item()
{
  return {1, 2, 3, 4, 5};
}
/// The name of an identity that is not the household's.
[[nodiscard]] Hash256 OtherIdentity()
{
  Hash256 name{};
  name.fill(9);
  return name;
}
[[nodiscard]] Bytes OtherItem()
{
  return {9, 8, 7};
}

} // namespace

TEST_CLASS(NodeServingTests)
{
public:
  // ── The machines on the list ──

  TEST_METHOD(AWriterIsToldOfAndGivenOnlyWhatItSentItself)
  {
    World world;
    Assert::IsTrue(world.Put(world.Center(), NodeItemKind::Chunk, Item()) == NodeStatus::Done);
    const Encoding::NodeHave have{.items = {World::Named(NodeItemKind::Chunk, Item())}};
    Assert::IsTrue(world.Answered<Encoding::NodeHaveAnswer>(world.Center(), have).isThere == std::vector<bool>{true});
    Assert::IsTrue(world.Answered<Encoding::NodeHaveAnswer>(world.Laptop(), have).isThere == std::vector<bool>{false});
    Assert::IsTrue(world.Get(world.Center(), NodeItemKind::Chunk, Item()).bytes == Item());
    Assert::IsTrue(world.Get(world.Laptop(), NodeItemKind::Chunk, Item()).status == NodeStatus::NotThere);
    // Nor a list of names, nor the log: nothing passes from one writer to another through the node.
    Assert::IsTrue(
      world.Answered<Encoding::NodeListAnswer>(world.Laptop(), Encoding::NodeList{.kind = NodeItemKind::Chunk, .after = {}}).status ==
      NodeStatus::NotAllowed);
    Assert::IsTrue(world.Answered<Encoding::NodeLogReadAnswer>(world.Laptop(), Encoding::NodeLogRead{.after = {}}).status ==
                   NodeStatus::NotAllowed);
  }

  TEST_METHOD(AMachineOnNoListIsToldNothing)
  {
    World world;
    Assert::IsTrue(world.Put(world.Center(), NodeItemKind::Chunk, Item()) == NodeStatus::Done);
    Assert::IsTrue(world.IsEnded(world.stranger, Encoding::NodeHave{.items = {World::Named(NodeItemKind::Chunk, Item())}}));
    Assert::IsTrue(world.IsEnded(world.stranger, Encoding::NodeGet{.item = World::Named(NodeItemKind::Chunk, Item()), .offsetBytes = 0}));
    Assert::IsTrue(world.IsEnded(world.stranger, Encoding::NodeLogRead{.after = {}}));
    Assert::IsTrue(world.IsEnded(world.stranger, Encoding::NodeLogPut{.events = world.house.events}));
    Assert::IsTrue(world.store.logs[world.house.identity].empty());
  }

  // ── A machine that was given the number of an identity (ADR-131) ──

  TEST_METHOD(AMachineThatShowsItKnowsTheIdentityNumberIsToldTheNameAndTheRootKeys)
  {
    World world;
    world.SendWholeLog();
    const Encoding::IdentityNumber number = Encoding::IdentityNumberOf(world.house.identity);
    const auto named = world.Answered<Encoding::NodeProofAnswer>(
      world.stranger, Encoding::NodeShowProof{.proof = Encoding::RecoveryProofOf(number, world.nodeKey.Name(), world.stranger.Name())});
    Assert::IsTrue(named.identity == world.house.identity);
    Assert::AreEqual(std::size_t{2}, named.rootKeys.size());
    for (const TestKey& rootKey : world.house.rootKeys)
    {
      Assert::AreEqual(std::ptrdiff_t{1}, std::ranges::count(named.rootKeys, rootKey.Group()), L"a root key that stands is not named");
    }
    // After a start the log is read from the store before anything is said of it, and then the same is said.
    world.Restart();
    const auto again = world.Answered<Encoding::NodeProofAnswer>(
      world.stranger, Encoding::NodeShowProof{.proof = Encoding::RecoveryProofOf(number, world.nodeKey.Name(), world.stranger.Name())});
    Assert::IsTrue(again == named);
  }

  TEST_METHOD(AProofThatDoesNotFitIsAnsweredAsAnyStrangerIs)
  {
    World world;
    world.SendWholeLog();
    const Encoding::IdentityNumber number = Encoding::IdentityNumberOf(world.house.identity);
    const Hash256 node = world.nodeKey.Name();
    const Hash256 reader = world.stranger.Name();
    // The number of an identity the node does not store for.
    Assert::IsTrue(world.IsEnded(world.stranger, Encoding::NodeShowProof{.proof = Encoding::RecoveryProofOf(
                                                                           Encoding::IdentityNumberOf(OtherIdentity()), node, reader)}));
    // The right number in a proof that was made for another machine, and so was passed on: by a node, or by whoever saw it.
    Assert::IsTrue(
      world.IsEnded(world.stranger, Encoding::NodeShowProof{.proof = Encoding::RecoveryProofOf(number, node, world.friendKey.Name())}));
    Assert::IsTrue(world.IsEnded(world.friendKey, Encoding::NodeShowProof{.proof = Encoding::RecoveryProofOf(number, node, reader)}));
    // And one that was made for another node: the false node that got it can show it to nobody.
    Assert::IsTrue(world.IsEnded(world.stranger,
                                 Encoding::NodeShowProof{.proof = Encoding::RecoveryProofOf(number, world.checkpointKey.Name(), reader)}));
    // The name of the identity is not the number, and neither is a number with one bit turned.
    Encoding::IdentityNumber turned = number;
    turned.bytes.back() ^= 1U;
    Assert::IsTrue(world.IsEnded(world.stranger, Encoding::NodeShowProof{.proof = Encoding::RecoveryProofOf(turned, node, reader)}));
    Assert::IsTrue(world.IsEnded(world.stranger, Encoding::NodeShowProof{.proof = world.house.identity}));
  }

  TEST_METHOD(KnowingTheNumberLetsNobodyRead)
  {
    World world;
    world.SendWholeLog();
    Assert::IsTrue(world.Put(world.Center(), NodeItemKind::Chunk, Item()) == NodeStatus::Done);
    const Encoding::NodeShowProof proof{
      .proof = Encoding::RecoveryProofOf(Encoding::IdentityNumberOf(world.house.identity), world.nodeKey.Name(), world.stranger.Name())};
    static_cast<void>(world.Answered<Encoding::NodeProofAnswer>(world.stranger, proof));
    Assert::IsTrue(world.IsEnded(world.stranger, Encoding::NodeLogRead{.after = {}}));
    Assert::IsTrue(world.IsEnded(world.stranger, Encoding::NodeGet{.item = World::Named(NodeItemKind::Chunk, Item()), .offsetBytes = 0}));
    Assert::IsTrue(world.IsEnded(world.stranger, Encoding::NodeList{.kind = NodeItemKind::Chunk, .after = {}}));
    Assert::IsTrue(world.IsEnded(world.stranger, Encoding::NodeLogPut{.events = world.house.events}));
    // A machine on the list has no use for it and is not told by it what it could not ask otherwise.
    static_cast<void>(world.Ask(world.Center(), proof));
  }

  TEST_METHOD(ANodeWithTwoHoldingsNamesTheOneWhoseNumberIsShown)
  {
    World world;
    const Hash256 other = OtherIdentity();
    world.list.push_back(World::Entry(world.friendKey, other, MachineRight::Store));
    world.Restart();
    world.SendWholeLog();
    const auto proofOf = [&world](const Hash256& _identity)
    {
      return Encoding::NodeShowProof{
        .proof = Encoding::RecoveryProofOf(Encoding::IdentityNumberOf(_identity), world.nodeKey.Name(), world.stranger.Name())};
    };
    Assert::IsTrue(world.Answered<Encoding::NodeProofAnswer>(world.stranger, proofOf(world.house.identity)).identity ==
                   world.house.identity);
    // The other holding has no log yet: its name is said, and no root key.
    const auto named = world.Answered<Encoding::NodeProofAnswer>(world.stranger, proofOf(other));
    Assert::IsTrue(named.identity == other && named.rootKeys.empty());
  }

  TEST_METHOD(ACheckpointMachineKeepsHeadsAndNothingElse)
  {
    World world;
    world.list.push_back(World::Entry(world.checkpointKey, world.house.identity, MachineRight::Checkpoint));
    world.Restart();
    Assert::IsTrue(world.Put(world.checkpointKey, NodeItemKind::Chunk, Item()) == NodeStatus::NotAllowed);
    Assert::IsTrue(world.Put(world.checkpointKey, NodeItemKind::Head, Item()) == NodeStatus::Done);
    Assert::IsTrue(world.Get(world.checkpointKey, NodeItemKind::Head, Item()).bytes == Item());
    Assert::IsTrue(world.Get(world.checkpointKey, NodeItemKind::Chunk, Item()).status == NodeStatus::NotAllowed);
  }

  // ── The key events of a holding ──

  TEST_METHOD(KeyEventsAreTakenAsADeviceTakesThemAndAreThereAfterAStart)
  {
    World world;
    world.SendWholeLog();
    Assert::AreEqual(world.house.events.size(), world.store.logs[world.house.identity].size());
    // Sent again they are taken again, and kept once.
    world.SendWholeLog();
    Assert::AreEqual(world.house.events.size(), world.store.logs[world.house.identity].size());

    // Each with the rules' layer of it: the inception first, then the devices.
    Assert::IsTrue(world.store.layers == std::vector<std::uint8_t>{0, 2, 2, 2});

    world.Restart();
    const BrokerCore::KeyLog* log = world.serving->LogOf(world.house.identity);
    Assert::IsTrue(log != nullptr && log->Judged().hasInception);
    Assert::AreEqual(std::size_t{DEVICE_COUNT}, log->Members().size());
  }

  TEST_METHOD(AnEventNoRootKeySignedIsNotKept)
  {
    World world;
    world.SendWholeLog();
    const std::size_t before = world.store.logs[world.house.identity].size();
    const Encoding::KeyEvent removal = world.house.author->WithLists(
      {.restsOn = {},
       .hadSeen = {},
       .body = Encoding::RemoveDevice{.device = world.house.devices[CENTER].name, .cut = {}, .heir = {}, .keeps = {}}},
      world.house.rootKeys[0].Name());
    SignedRecord forged = world.house.RootSigned(removal, world.house.rootKeys[0]);
    forged.signatures = world.house.strangeKey.Sign(Crypto::HashOf(Crypto::HashKind::KeyEvent, forged.record));
    const auto verdicts = world.SendLog({forged});
    Assert::IsTrue(verdicts.at(0) != RecordVerdict::Taken);
    Assert::AreEqual(before, world.store.logs[world.house.identity].size());
    // And the center is still served.
    Assert::IsTrue(world.Put(world.Center(), NodeItemKind::Chunk, Item()) == NodeStatus::Done);
  }

  TEST_METHOD(ASuspensionIsLeftOut)
  {
    World world;
    world.SendWholeLog();
    const std::size_t before = world.store.logs[world.house.identity].size();
    const auto verdicts = world.SendLog({world.house.Suspension(CENTER, LAPTOP, {})});
    Assert::IsTrue(verdicts.at(0) == RecordVerdict::Spent);
    Assert::AreEqual(before, world.store.logs[world.house.identity].size());
    Assert::IsTrue(world.Put(world.Laptop(), NodeItemKind::Chunk, Item()) == NodeStatus::Done);
  }

  TEST_METHOD(EventsTheStoreDidNotKeepAreNotAnsweredAsKeptAndAreKeptWhenSentAgain)
  {
    World world;
    world.store.isFailing = true;
    const auto failed = world.Answered<Encoding::NodeLogPutAnswer>(world.Center(), Encoding::NodeLogPut{.events = world.house.events});
    Assert::IsTrue(failed.status == NodeStatus::Busy && failed.verdicts.empty());
    world.store.isFailing = false;
    world.SendWholeLog();
    Assert::AreEqual(world.house.events.size(), world.store.logs[world.house.identity].size());
  }

  TEST_METHOD(ARemovedDeviceIsServedNothingAlsoAfterAStart)
  {
    World world;
    world.SendWholeLog();
    Assert::IsTrue(world.Put(world.Laptop(), NodeItemKind::Chunk, Item()) == NodeStatus::Done);
    const Hash256 removal =
      world.house.AddRootEvent(Encoding::RemoveDevice{.device = world.house.devices[LAPTOP].name, .cut = {}, .heir = {}, .keeps = {}});
    static_cast<void>(removal);
    Assert::IsTrue(world.SendLog({world.house.events.back()}).at(0) == RecordVerdict::Taken);
    // It is still on the list, and is given not even what it sent itself.
    Assert::IsTrue(world.IsEnded(world.Laptop(), Encoding::NodeGet{.item = World::Named(NodeItemKind::Chunk, Item()), .offsetBytes = 0}));
    Assert::IsTrue(world.IsEnded(world.Laptop(), Encoding::NodeLogPut{.events = world.house.events}));
    world.Restart();
    Assert::IsTrue(world.IsEnded(world.Laptop(), Encoding::NodeHave{.items = {World::Named(NodeItemKind::Chunk, Item())}}));
    Assert::IsTrue(world.Put(world.Center(), NodeItemKind::Chunk, OtherItem()) == NodeStatus::Done);
  }

  // ── Reading with a root key's permission ──

  TEST_METHOD(ARootKeysPermissionLetsAMachineOnNoListReadAndDoNothingElse)
  {
    World world;
    world.SendWholeLog();
    Assert::IsTrue(world.Put(world.Center(), NodeItemKind::Chunk, Item()) == NodeStatus::Done);
    Assert::IsTrue(world.Put(world.Laptop(), NodeItemKind::Head, OtherItem()) == NodeStatus::Done);

    Assert::IsFalse(world.serving->IsReader(world.stranger.Name(), world.now));
    Assert::IsTrue(world.Show(world.Permit({world.house.rootKeys[1]})) == NodeStatus::Done);
    Assert::IsTrue(world.serving->IsReader(world.stranger.Name(), world.now));
    // Whoever sent it.
    Assert::IsTrue(world.Get(world.stranger, NodeItemKind::Chunk, Item()).bytes == Item());
    Assert::IsTrue(world.Get(world.stranger, NodeItemKind::Head, OtherItem()).bytes == OtherItem());
    const auto heads =
      world.Answered<Encoding::NodeListAnswer>(world.stranger, Encoding::NodeList{.kind = NodeItemKind::Head, .after = {}});
    Assert::IsTrue(heads.names == std::vector{World::Named(NodeItemKind::Head, OtherItem()).name});
    const auto log = world.Answered<Encoding::NodeLogReadAnswer>(world.stranger, Encoding::NodeLogRead{.after = {}});
    Assert::IsTrue(log.status == NodeStatus::Done && !log.events.empty() && log.events.at(0) == world.house.events.at(0));

    // It writes nothing, and trying ends the talk.
    Assert::IsTrue(world.IsEnded(
      world.stranger,
      Encoding::NodePut{.item = World::Named(NodeItemKind::Chunk, OtherItem()), .itemBytes = 3, .offsetBytes = 0, .bytes = OtherItem()}));
    Assert::IsFalse(world.store.items.contains({world.house.identity, World::Named(NodeItemKind::Chunk, OtherItem())}));
  }

  TEST_METHOD(APermissionThatNoRootKeyOfTheIdentitySignedIsToldNothing)
  {
    World world;
    world.SendWholeLog();
    // A key that is no root key, a device's key, and a root key's signature over another permission.
    Assert::IsFalse(world.Show(world.Permit({world.house.strangeKey})).has_value());
    Assert::IsFalse(world.Show(world.Permit({world.Center()})).has_value());
    Encoding::NodeShowPermit other = world.Permit({world.house.rootKeys[0]});
    Encoding::BackupPermit longer = world.Plain();
    longer.expiresAtNanoseconds += 1;
    other.permit = *Encoding::WriteBackupPermit(longer);
    Assert::IsFalse(world.Show(other).has_value());
    // For another node, for another machine, and for an identity the node has not. One for longer than three days is no
    // permission at all.
    Encoding::BackupPermit permit = world.Plain();
    permit.node = Filled(0x44);
    Assert::IsFalse(world.Show(World::Signed(permit, {world.house.rootKeys[0]})).has_value());
    permit = world.Plain();
    permit.reader = world.friendKey.Name();
    Assert::IsFalse(world.Show(World::Signed(permit, {world.house.rootKeys[0]})).has_value());
    permit = world.Plain();
    permit.expiresAtNanoseconds = permit.issuedAtNanoseconds + Encoding::BACKUP_PERMIT_NANOSECONDS_MAX + 1;
    Assert::IsFalse(Encoding::WriteBackupPermit(permit).has_value(), L"such a permission is not even written");
    permit = world.Plain();
    permit.identity = Filled(0x45);
    Assert::IsFalse(world.Show(World::Signed(permit, {world.house.rootKeys[0]})).has_value());
    Assert::IsFalse(world.serving->IsReader(world.stranger.Name(), world.now));
    Assert::IsTrue(world.IsEnded(world.stranger, Encoding::NodeLogRead{.after = {}}));
  }

  TEST_METHOD(ANodeThatHoldsNoKeyEventsLetsNobodyInByPermission)
  {
    World world;
    Assert::IsFalse(world.Show(world.Permit({world.house.rootKeys[0]})).has_value());
  }

  TEST_METHOD(APermissionWhoseTimeIsNotNowIsToldSoOnceARootKeySignedIt)
  {
    World world;
    world.SendWholeLog();
    const Encoding::NodeShowPermit permit = world.Permit({world.house.rootKeys[0]});
    const Encoding::NodeShowPermit strangers = world.Permit({world.house.strangeKey});
    world.now += 2 * HOUR;
    const auto late = world.Ask(world.stranger, permit);
    Assert::IsTrue(late.has_value());
    const auto& told = std::get<Encoding::NodePermitAnswer>(Held(late));
    Assert::IsTrue(told.status == NodeStatus::TimeWrong);
    Assert::AreEqual(world.now, told.nodeTimeNanoseconds);
    Assert::IsFalse(world.serving->IsReader(world.stranger.Name(), world.now));
    // A stranger learns not even that.
    Assert::IsFalse(world.Show(strangers).has_value());
    // One made by a clock that runs far ahead of the node's.
    world.now -= 4 * HOUR;
    Assert::IsTrue(world.Show(permit) == NodeStatus::TimeWrong);
  }

  TEST_METHOD(AReadingEndsWithItsPermission)
  {
    World world;
    world.SendWholeLog();
    Assert::IsTrue(world.Put(world.Center(), NodeItemKind::Chunk, Item()) == NodeStatus::Done);
    Assert::IsTrue(world.Show(world.Permit({world.house.rootKeys[0]})) == NodeStatus::Done);
    world.now += HOUR - SECOND;
    Assert::IsTrue(world.Get(world.stranger, NodeItemKind::Chunk, Item()).bytes == Item());
    world.now += SECOND;
    Assert::IsFalse(world.serving->IsReader(world.stranger.Name(), world.now));
    Assert::IsTrue(world.IsEnded(world.stranger, Encoding::NodeGet{.item = World::Named(NodeItemKind::Chunk, Item()), .offsetBytes = 0}));
  }

  TEST_METHOD(ARootKeyThatWasReplacedIsLetInNoMoreAndAReadingUnderItEnds)
  {
    World world;
    world.SendWholeLog();
    Assert::IsTrue(world.Put(world.Center(), NodeItemKind::Chunk, Item()) == NodeStatus::Done);
    const Encoding::NodeShowPermit old = world.Permit({world.house.rootKeys[1]});
    Assert::IsTrue(world.Show(old) == NodeStatus::Done);

    world.house.AddRootEvent(Encoding::ReplaceRootKey{.removedKey = world.house.rootKeys[1].Name(), .addedKey = TestKey(5).Group()});
    Assert::IsTrue(world.SendLog({world.house.events.back()}).at(0) == RecordVerdict::Taken);
    // The removal came an hour into the reading, and ends it.
    Assert::IsTrue(world.IsEnded(world.stranger, Encoding::NodeGet{.item = World::Named(NodeItemKind::Chunk, Item()), .offsetBytes = 0}));
    Assert::IsFalse(world.Show(old).has_value());
    // The key that replaced it is let in, and one that the other root key signed goes on.
    Assert::IsTrue(world.Show(world.Permit({TestKey(5)})) == NodeStatus::Done);
    Assert::IsTrue(world.Show(world.Permit({world.house.rootKeys[0]})) == NodeStatus::Done);
  }

  // ── While the identity is contested ──

  TEST_METHOD(WhileContestedARootKeyCountsOnlyTogetherWithTheFallbackKey)
  {
    World world;
    world.SendWholeLog();
    Assert::IsTrue(world.Put(world.Center(), NodeItemKind::Chunk, Item()) == NodeStatus::Done);
    Assert::IsTrue(world.Show(world.Permit({world.house.rootKeys[0]})) == NodeStatus::Done);
    world.Contest();

    // The reading that was under way ends, and the root key alone is told why.
    Assert::IsTrue(world.IsEnded(world.stranger, Encoding::NodeGet{.item = World::Named(NodeItemKind::Chunk, Item()), .offsetBytes = 0}));
    Assert::IsTrue(world.Show(world.Permit({world.house.rootKeys[0]})) == NodeStatus::Contested);
    Assert::IsTrue(world.Show(world.Permit({world.house.rootKeys[1]})) == NodeStatus::Contested);
    // The fallback key alone is nobody the log knows, and so is told nothing.
    Assert::IsFalse(world.Show(world.Permit({TestKey(FALLBACK)}, TestKey(FALLBACK))).has_value());
    // Another key in the fallback key's place, and the fallback key named but not signing.
    Assert::IsTrue(world.Show(world.Permit({world.house.rootKeys[0], TestKey(80)}, TestKey(80))) == NodeStatus::Contested);
    Assert::IsTrue(world.Show(world.Permit({world.house.rootKeys[0]}, TestKey(FALLBACK))) == NodeStatus::Contested);
    Assert::IsFalse(world.serving->IsReader(world.stranger.Name(), world.now));

    Assert::IsTrue(world.Show(world.Permit({world.house.rootKeys[0], TestKey(FALLBACK)}, TestKey(FALLBACK))) == NodeStatus::Done);
    Assert::IsTrue(world.Get(world.stranger, NodeItemKind::Chunk, Item()).bytes == Item());
  }

  TEST_METHOD(AFallbackKeyThatASwitchHasShownIsNeverTaken)
  {
    World world;
    world.SendWholeLog();
    // Two switches that had not seen each other: both are void, the commitment is the old one, and its key is out.
    const auto switchTo = [&world](std::uint8_t _first, std::uint8_t _second, std::size_t _rootKey)
    {
      std::vector<Encoding::KeyGroup> groups{TestKey(_first).Group(), TestKey(_second).Group()};
      std::ranges::sort(groups, {}, [](const Encoding::KeyGroup& _group) { return *Encoding::NameOf(_group); });
      const Encoding::KeyEvent event =
        world.house.author->WithLists({.restsOn = {},
                                       .hadSeen = {},
                                       .body = Encoding::SwitchRootKeys{.fallbackKey = TestKey(FALLBACK).Group(),
                                                                        .rootKeys = std::move(groups),
                                                                        .nextFallbackCommitment = TestKey(81).Name()}},
                                      world.house.rootKeys[_rootKey].Name());
      Bytes record = *Encoding::WriteKeyEvent(event);
      Bytes signatures =
        SignedByAll(Crypto::HashOf(Crypto::HashKind::KeyEvent, record), {world.house.rootKeys[_rootKey], TestKey(FALLBACK)});
      return SignedRecord{.record = std::move(record), .signatures = std::move(signatures)};
    };
    const std::vector<RecordVerdict> verdicts = world.SendLog({switchTo(82, 83, 0), switchTo(84, 85, 1)});
    Assert::IsTrue(verdicts.at(0) == RecordVerdict::Taken && verdicts.at(1) == RecordVerdict::Taken);
    const BrokerCore::KeyLog* log = world.serving->LogOf(world.house.identity);
    Assert::IsTrue(log->Judged().isContested);
    Assert::IsTrue(log->Judged().fallbackCommitment == TestKey(FALLBACK).Name(), L"the test rests on both switches being void");

    Assert::IsTrue(world.Show(world.Permit({world.house.rootKeys[0], TestKey(FALLBACK)}, TestKey(FALLBACK))) == NodeStatus::Contested);
    Assert::IsFalse(world.serving->IsReader(world.stranger.Name(), world.now));
  }

  // ── A reader the keeper named ──

  TEST_METHOD(AMachineTheKeeperNamedReadsUntilItsDateAndWritesNothing)
  {
    World world;
    world.list.push_back(World::Entry(world.friendKey, world.house.identity, MachineRight::Read, world.now + DAY));
    world.Restart();
    world.SendWholeLog();
    Assert::IsTrue(world.Put(world.Center(), NodeItemKind::Chunk, Item()) == NodeStatus::Done);
    world.Contest();

    Assert::IsTrue(world.Get(world.friendKey, NodeItemKind::Chunk, Item()).bytes == Item());
    Assert::IsTrue(world.Answered<Encoding::NodeLogReadAnswer>(world.friendKey, Encoding::NodeLogRead{.after = {}}).status ==
                   NodeStatus::Done);
    Assert::IsTrue(world.IsEnded(world.friendKey, Encoding::NodeLogPut{.events = world.house.events}));
    world.now += DAY;
    Assert::IsTrue(world.IsEnded(world.friendKey, Encoding::NodeGet{.item = World::Named(NodeItemKind::Chunk, Item()), .offsetBytes = 0}));
  }

  TEST_METHOD(AHoldingThatLeftTheListIsServedToNobody)
  {
    World world;
    world.SendWholeLog();
    Assert::IsTrue(world.Show(world.Permit({world.house.rootKeys[0]})) == NodeStatus::Done);
    world.list.clear();
    world.serving->SetList(world.list);
    Assert::IsTrue(world.IsEnded(world.Center(), Encoding::NodeHave{.items = {World::Named(NodeItemKind::Chunk, Item())}}));
    Assert::IsTrue(world.IsEnded(world.stranger, Encoding::NodeLogRead{.after = {}}));
    Assert::IsFalse(world.Show(world.Permit({world.house.rootKeys[0]})).has_value());
  }

  TEST_METHOD(ReviewWhatAnEventRestsOnIsKeptBeforeIt)
  {
    // A new root key's event is not kept, and the store is well again when the removal comes that this key signed.
    World world;
    world.SendWholeLog();
    const SignedRecord added =
      world.house.RootEvent(Encoding::ReplaceRootKey{.removedKey = world.house.rootKeys[1].Name(), .addedKey = TestKey(6).Group()}, 0);
    world.house.Show(added);
    world.store.isFailing = true;
    Assert::IsTrue(world.Answered<Encoding::NodeLogPutAnswer>(world.Center(), Encoding::NodeLogPut{.events = {added}}).status ==
                   NodeStatus::Busy);
    world.store.isFailing = false;
    const Encoding::KeyEvent event = world.house.author->WithLists(
      {.restsOn = {},
       .hadSeen = {},
       .body = Encoding::RemoveDevice{.device = world.house.devices[LAPTOP].name, .cut = {}, .heir = {}, .keeps = {}}},
      TestKey(6).Name());
    // The node read its log from the store again, so the removal alone waits for what it rests on, and says so. (The
    // reviewer's test asked for Taken here, which the other of the two fixes would give.)
    const SignedRecord removal = world.house.RootSigned(event, TestKey(6));
    Assert::IsTrue(world.SendLog({removal}).at(0) == RecordVerdict::NotYet);
    const auto both = world.SendLog({added, removal});
    Assert::IsTrue(both.at(0) == RecordVerdict::Taken && both.at(1) == RecordVerdict::Taken);
    const Encoding::NodeHave have{.items = {World::Named(NodeItemKind::Chunk, Item())}};
    Assert::IsTrue(world.IsEnded(world.Laptop(), have));
    world.Restart();
    Assert::IsTrue(world.IsEnded(world.Laptop(), have), L"a removal that was answered as taken is gone after a start");
  }

  TEST_METHOD(ReviewAReaderWhoseTimeIsOverHoldsNoPlace)
  {
    World world;
    world.SendWholeLog();
    for (std::uint8_t index = 0; index < BrokerCore::NODE_READERS_MAX; ++index)
    {
      const TestKey reader(static_cast<std::uint8_t>(100 + index));
      Encoding::BackupPermit permit = world.Plain();
      permit.reader = reader.Name();
      const auto answer = world.Answered<Encoding::NodePermitAnswer>(reader, World::Signed(permit, {world.house.rootKeys[0]}));
      Assert::IsTrue(answer.status == NodeStatus::Done);
    }
    world.now += 2 * HOUR;
    Assert::IsTrue(world.Show(world.Permit({world.house.rootKeys[0]})) == NodeStatus::Done, L"places of readers that are over are taken");
  }

  TEST_METHOD(ReviewAReaderIsJudgedAgainAlsoAfterTheLogWasReadAnew)
  {
    // The node hears of the key events one at a time, and a reader shows a permission of the second root key.
    World world;
    for (const SignedRecord& event : world.house.events)
    {
      Assert::IsTrue(world.SendLog({event}).at(0) == RecordVerdict::Taken);
    }
    const std::uint64_t revision = world.serving->LogOf(world.house.identity)->Revision();
    Assert::IsTrue(world.Show(world.Permit({world.house.rootKeys[1]})) == NodeStatus::Done);
    // The store refuses once, so the log is read again. Then that root key is replaced, and more happens.
    const SignedRecord replaced =
      world.house.RootEvent(Encoding::ReplaceRootKey{.removedKey = world.house.rootKeys[1].Name(), .addedKey = TestKey(6).Group()}, 0);
    world.house.Show(replaced);
    world.store.isFailing = true;
    static_cast<void>(world.Ask(world.Center(), Encoding::NodeLogPut{.events = {replaced}}));
    world.store.isFailing = false;
    world.serving->SetList(world.list);
    static_cast<void>(world.Ask(world.Center(), Encoding::NodeHave{.items = {World::Named(NodeItemKind::Chunk, Item())}}));
    Assert::IsTrue(world.SendLog({replaced}).at(0) == RecordVerdict::Taken);
    for (std::uint8_t key = 110; world.serving->LogOf(world.house.identity)->Revision() < revision; ++key)
    {
      const SignedRecord added = world.house.RootEvent(Encoding::AddDevice{.role = Encoding::DeviceRole::Home,
                                                                           .nodePlace = {},
                                                                           .isInteractive = false,
                                                                           .signingKeys = TestKey(key).Group(),
                                                                           .unwrappingKeys = Household::Wrapping(key)});
      world.house.Show(added);
      Assert::IsTrue(world.SendLog({added}).at(0) == RecordVerdict::Taken);
    }
    Assert::IsTrue(world.IsEnded(world.stranger, Encoding::NodeLogRead{.after = {}}), L"a root key that was replaced still lets in");
  }
};

} // namespace Neuron::BrokerCoreTests
