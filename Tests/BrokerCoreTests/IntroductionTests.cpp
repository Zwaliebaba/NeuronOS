// Tests/BrokerCoreTests/IntroductionTests.cpp
//
// A storage node and a device are introduced by an address and short numbers (ADR-131), between whole brokers: the
// device, another device of the same identity, a machine without an identity that becomes the node, and whoever else is
// on the network.
#include "pch.h"
#include "BrokerCore/Broker.h"
#include "BrokerCore/Introducing.h"
#include "BrokerCore/Pairing.h"
#include "BrokerCore/SessionProofs.h"
#include "BrokerCore/TakenMessages.h"
#include "CppUnitTest.h"
#include "Crypto/KeyWrap.h"
#include "Encoding/BackupBook.h"
#include "Encoding/BackupDesk.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/KnownMachines.h"
#include "Encoding/NodeCalls.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/PairingRequest.h"
#include "Encoding/PeerMessages.h"
#include "Encoding/ServedMachines.h"
#include "Tests/BrokerCoreTests/Books.h"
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

using Encoding::IntroductionVerdict;
using Encoding::NodeAskStage;
using Encoding::NodeConfirmation;
using Encoding::NodeRole;
using Encoding::OwnerAnswer;
using Encoding::ServiceDetail;
using PCode::Outcome;
using Session::PeerKind;

constexpr std::size_t NODE = 2;      // the place of the machine without an identity
constexpr std::size_t ELSEWHERE = 3; // the place of the machine the test plays
constexpr std::uint64_t ROOM_BYTES = std::uint64_t{1} << 20u;

[[nodiscard]] BrokerCore::PairingNonce Nonce(std::uint8_t _fill)
{
  BrokerCore::PairingNonce nonce{};
  nonce.fill(_fill);
  return nonce;
}

/// The center and the edge, which are devices of the household, a machine with keys and an empty store in the laptop's
/// place, and the machine the test plays.
struct Scene
{
  Scene()
    : machine(house, {CENTER, EDGE, LAPTOP}, true)
  {
    StoreStandIn& store = machine.At(NODE).store;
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
                                   .signingKeys = {node.Secret()},
                                   .unwrappingKeys = {Encoding::SigningSecret(Crypto::WRAP_ALGORITHM_XWING, seed)}});
    store.serveNode = [this](const Encoding::ServeNode& _asked)
    {
      const auto call = Encoding::ReadNodeStoreCall(_asked.call);
      Assert::IsTrue(call.has_value(), L"the node's broker sent its store what does not read");
      const auto answer = nodeStore.Serve(*call);
      if (!answer)
      {
        return Encoding::BrokerToStoreAnswer{.outcome = Outcome::Busy, .detail = 0, .results = {}};
      }
      return Encoding::BrokerToStoreAnswer{
        .outcome = Outcome::Done, .detail = 0, .results = Encoding::NodeServed{.answer = *Encoding::WriteNodeStoreAnswer(*answer)}};
    };
    Held(machine.around.stranger).machineKey = attacker;
    Held(machine.around.stranger).alsoPeers = {NodePeer()};
  }

  [[nodiscard]] Session::PeerName NodePeer() const
  {
    return {.kind = PeerKind::Machine, .name = node.Name()};
  }
  [[nodiscard]] std::size_t SaidCount(std::string_view _words)
  {
    return static_cast<std::size_t>(std::ranges::count_if(
      machine.Simulation().ConsoleLines(), [_words](const SimulatedPlatform::ConsoleLine& _line) { return _line.text.contains(_words); }));
  }
  void Start()
  {
    machine.Start();
    Assert::IsTrue(machine.RunUntil([this] { return SaidCount("is ready") == 3; }), L"the brokers did not start");
  }
  void Wait(std::uint64_t _nanoseconds)
  {
    static_cast<void>(machine.RunUntil([] { return false; }, _nanoseconds));
  }

  [[nodiscard]] OwnerAnswer AskOnce(std::size_t _place, Encoding::OwnerDesk _desk, Bytes _body)
  {
    const auto answer = machine.Ask(_place, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest({.desk = _desk, .body = std::move(_body)})});
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(answer.outcome));
    return *Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer);
  }
  [[nodiscard]] OwnerAnswer AskDeskOnce(std::size_t _place, const Encoding::BackupRequest& _request)
  {
    return AskOnce(_place, Encoding::OwnerDesk::Backup, *Encoding::WriteBackupRequest(_request));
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
    Assert::AreEqual(std::uint32_t{0},
                     answer.outcome == Outcome::Done ? 0 : 1000 * static_cast<std::uint32_t>(answer.outcome) + answer.detail,
                     L"a desk refused: a thousand times the outcome, and the detail");
    return std::get<Result>(*Encoding::ReadBackupResult(answer.body));
  }

  // ── What the person does ──

  /// At the node. The number it shows.
  [[nodiscard]] std::uint32_t Open()
  {
    return Done<Encoding::IntroductionIsOpen>(NODE, Encoding::AskOpenIntroduction{}).number;
  }
  /// At the device: asks the machine at that place, and asks again until it shows a code or has ended.
  [[nodiscard]] Encoding::NodeAsked Introduce(std::size_t _at, std::uint32_t _number, NodeRole _use = NodeRole::Backup,
                                              std::size_t _device = CENTER)
  {
    const Encoding::AskIntroduceNode asking{.address = AddressAt(_at), .number = _number, .use = _use};
    Encoding::NodeAsked asked = Done<Encoding::NodeAsked>(_device, asking);
    for (int attempt = 0; attempt < 400 && asked.stage == NodeAskStage::Asking; ++attempt)
    {
      Wait(SECOND);
      asked = Done<Encoding::NodeAsked>(_device, asking);
    }
    return asked;
  }
  [[nodiscard]] std::uint32_t CodeFor(std::size_t _at, std::uint32_t _number, NodeRole _use = NodeRole::Backup)
  {
    const Encoding::NodeAsked asked = Introduce(_at, _number, _use);
    Assert::IsTrue(asked.stage == NodeAskStage::CodeShown, L"the device showed no code");
    return asked.code;
  }
  /// At the node. The device shows its code before what it opened has arrived, so a code typed at once may have to wait.
  [[nodiscard]] Encoding::IntroductionCodeTyped Type(std::uint32_t _code, std::optional<std::uint64_t> _room = std::nullopt)
  {
    const Encoding::AskTypeIntroductionCode typing{.code = _code, .roomBytes = _room};
    auto typed = Done<Encoding::IntroductionCodeTyped>(NODE, typing);
    for (int attempt = 0; attempt < 10 && typed.verdict == IntroductionVerdict::Waiting; ++attempt)
    {
      Wait(SECOND);
      typed = Done<Encoding::IntroductionCodeTyped>(NODE, typing);
    }
    return typed;
  }
  /// The code, then the room: the second number.
  [[nodiscard]] std::uint32_t Admit(std::uint32_t _code)
  {
    const auto shown = Type(_code);
    Assert::IsTrue(shown.verdict == IntroductionVerdict::Matches && shown.asked && !shown.confirmation);
    const auto kept = Type(_code, ROOM_BYTES);
    Assert::IsTrue(kept.verdict == IntroductionVerdict::Matches && kept.confirmation.has_value(), L"the node showed no second number");
    return Held(kept.confirmation);
  }
  [[nodiscard]] NodeConfirmation Confirm(std::uint32_t _confirmation, std::size_t _device = CENTER)
  {
    return Done<Encoding::NodeConfirmed>(_device, Encoding::AskConfirmNode{_confirmation}).verdict;
  }

  [[nodiscard]] std::vector<Encoding::ServedMachine> Served()
  {
    return Done<Encoding::ServedListed>(NODE, Encoding::AskServed{}).served.machines;
  }
  [[nodiscard]] std::vector<Encoding::NamedNode> Book(std::size_t _device = CENTER)
  {
    return Done<Encoding::BackupState>(_device, Encoding::AskBackupState{}).nodes;
  }
  [[nodiscard]] Session::RequestEnded AskNodeAsStranger(const Encoding::PeerRequest& _request)
  {
    return machine.AskAsStranger(NODE, *Encoding::WritePeerRequest(_request), NodePeer());
  }
  /// Opens an introduction and sends the node what a device of the household with those keys would send. The code that
  /// device would show. The stranger's keys were set before the start.
  [[nodiscard]] std::uint32_t OfferAs(const TestKey& _keys)
  {
    const std::uint32_t number = Open();
    BrokerCore::ExchangeAsker asker(BrokerCore::INTRODUCING_KINDS,
                                    Held(BrokerCore::IntroductionCommittedOf(_keys.Group(), house.identity, NodeRole::Backup)),
                                    Nonce(0x33));
    const auto answered = AskNodeAsStranger(Encoding::IntroductionCommit{number, asker.Commitment()});
    Assert::IsTrue(answered.outcome == Session::RequestOutcome::Answered);
    const auto challenge = std::get<Encoding::IntroductionChallenge>(*Encoding::ReadPeerAnswer(answered.answer));
    const Hash256 nodeName = node.Name();
    Assert::IsTrue(asker.TakeChallenge(Bytes(nodeName.begin(), nodeName.end()), challenge.nodeRandom));
    Assert::IsTrue(
      AskNodeAsStranger(Encoding::IntroductionOpen{
                          .signingKeys = _keys.Group(), .identity = house.identity, .use = NodeRole::Backup, .deviceRandom = Nonce(0x33)})
        .outcome == Session::RequestOutcome::Answered);
    return Held(asker.Code());
  }
  /// What the device at that place commits to.
  [[nodiscard]] Bytes CommittedOf(std::size_t _device, NodeRole _use) const
  {
    return Held(BrokerCore::IntroductionCommittedOf(house.devices[_device].deviceKey.Group(), house.identity, _use));
  }

  Household house;
  TestKey node{50};
  TestKey attacker{91};
  StoreOfANode nodeStore;
  Machine machine;
};

} // namespace

TEST_CLASS(IntroductionTests)
{
public:
  TEST_METHOD(ADeviceAndANodeAreIntroducedByAnAddressAndShortNumbers)
  {
    Scene scene;
    scene.Start();
    Assert::IsTrue(scene.Served().empty() && scene.Book().empty());

    const std::uint32_t number = scene.Open();
    const std::uint32_t code = scene.CodeFor(NODE, number);
    // The code alone puts nobody on the list: the node shows what asked, and is told the room in a request of its own.
    const auto shown = scene.Type(code);
    Assert::IsTrue(shown.verdict == IntroductionVerdict::Matches && shown.asked.has_value() && !shown.confirmation);
    Assert::IsTrue(Held(shown.asked).keys == scene.house.devices[CENTER].deviceKey.Group());
    Assert::IsTrue(Held(shown.asked).identity == scene.house.identity && Held(shown.asked).use == NodeRole::Backup);
    Assert::IsTrue(Held(shown.asked).sameIdentity.empty() && Held(shown.asked).logSays == Encoding::HoldingWord::NoLog);
    Assert::IsTrue(scene.Served().empty());

    const auto kept = scene.Type(code, ROOM_BYTES);
    Assert::IsTrue(kept.confirmation.has_value());
    const auto served = scene.Served();
    Assert::AreEqual(std::size_t{1}, served.size());
    Assert::IsTrue(served[0] == Encoding::ServedMachine{.keys = scene.house.devices[CENTER].deviceKey.Group(),
                                                        .holding = scene.house.identity,
                                                        .right = Encoding::MachineRight::Store,
                                                        .roomBytes = ROOM_BYTES,
                                                        .untilNanoseconds = 0});
    // The node is in the device's book only once the second number was typed there.
    Assert::IsTrue(scene.Book().empty());
    Assert::IsTrue(scene.Confirm((Held(kept.confirmation) + 1) % BrokerCore::PAIRING_CODE_END) == NodeConfirmation::Wrong);
    Assert::IsTrue(scene.Book().empty());
    Assert::IsTrue(scene.Confirm(Held(kept.confirmation)) == NodeConfirmation::Added);
    const auto book = scene.Book();
    Assert::AreEqual(std::size_t{1}, book.size());
    Assert::IsTrue(book[0] == Encoding::NamedNode{.keys = scene.node.Group(), .address = AddressAt(NODE), .role = NodeRole::Backup});
    // And the device is served as one that was put on the list by its keys: its backup asks the node, and is answered.
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.nodeStore.logs.contains(scene.house.identity); }, 2 * Machine::MINUTE),
                   L"the device's backup did not reach the node");
    // Nothing is left of the asking.
    Assert::IsTrue(scene.Confirm(Held(kept.confirmation)) == NodeConfirmation::Ended);
  }

  TEST_METHOD(ACheckpointIsAskedForAndGivenAsThat)
  {
    Scene scene;
    scene.Start();
    const std::uint32_t code = scene.CodeFor(NODE, scene.Open(), NodeRole::Checkpoint);
    const std::uint32_t confirmation = scene.Admit(code);
    Assert::IsTrue(scene.Served().at(0).right == Encoding::MachineRight::Checkpoint);
    Assert::IsTrue(scene.Confirm(confirmation) == NodeConfirmation::Added);
    Assert::IsTrue(scene.Book().at(0).role == NodeRole::Checkpoint);
    // The same machine is not taken for the other use too: a backup and its checkpoint on one machine check nothing.
    const Encoding::NodeAsked again = scene.Introduce(NODE, scene.Open(), NodeRole::Backup);
    Assert::IsTrue(again.stage == NodeAskStage::Refused && again.detail == static_cast<std::uint32_t>(ServiceDetail::NodeHasOtherUse));
    Assert::AreEqual(std::size_t{1}, scene.Book().size());
  }

  TEST_METHOD(WithoutTheNumberAStrangerIsToldNothing)
  {
    Scene scene;
    scene.Start();
    const BrokerCore::PairingNonce nonce = Nonce(0x33);
    const Bytes committed = Held(BrokerCore::IntroductionCommittedOf(scene.attacker.Group(), Filled(0x66), NodeRole::Backup));
    const Hash256 commitment = BrokerCore::ExchangeCommitmentOf(BrokerCore::INTRODUCING_KINDS.commitment, committed, nonce);
    // No introduction is open, and the machine serves nobody: a stranger gets no session at all.
    Assert::IsFalse(scene.machine.ReachAsStranger(NODE, scene.NodePeer()));
    const std::uint32_t number = scene.Open();
    // One is open. A wrong number, a message of a join and what is asked of a node all end the same way, with nothing said.
    const std::uint32_t wrong = (number + 1) % Encoding::INTRODUCTION_NUMBER_END;
    Assert::IsTrue(scene.AskNodeAsStranger(Encoding::IntroductionCommit{wrong, commitment}).outcome != Session::RequestOutcome::Answered);
    Assert::IsTrue(scene.AskNodeAsStranger(Encoding::PairingCommit{number, commitment}).outcome != Session::RequestOutcome::Answered);
    Assert::IsTrue(scene
                       .AskNodeAsStranger(Encoding::IntroductionOpen{
                         .signingKeys = scene.attacker.Group(), .identity = Filled(0x66), .use = NodeRole::Backup, .deviceRandom = nonce})
                       .outcome != Session::RequestOutcome::Answered,
                   L"an opening was taken before any commitment");
    // With the number it is answered, and the node gives its keys and random bytes and nothing else.
    const auto answered = scene.AskNodeAsStranger(Encoding::IntroductionCommit{number, commitment});
    Assert::IsTrue(answered.outcome == Session::RequestOutcome::Answered);
    const auto challenge = std::get<Encoding::IntroductionChallenge>(*Encoding::ReadPeerAnswer(answered.answer));
    Assert::IsTrue(challenge.nodeKeys == scene.node.Group());
    // An opening of other keys than the session's ends the introduction: nobody is listed with keys it does not hold.
    Assert::IsTrue(scene
                     .AskNodeAsStranger(Encoding::IntroductionOpen{.signingKeys = scene.house.devices[CENTER].deviceKey.Group(),
                                                                   .identity = Filled(0x66),
                                                                   .use = NodeRole::Backup,
                                                                   .deviceRandom = nonce})
                     .outcome != Session::RequestOutcome::Answered);
    Assert::IsTrue(scene.Type(0).verdict == IntroductionVerdict::Ended);
    Assert::IsTrue(scene.Served().empty());
    // And with the introduction over, the machine takes strangers no more.
    Assert::IsFalse(scene.machine.ReachAsStranger(NODE, scene.NodePeer()));
  }

  TEST_METHOD(ThreeWrongCodesOrFiveMinutesEndIt)
  {
    Scene scene;
    scene.Start();
    std::uint32_t code = scene.CodeFor(NODE, scene.Open());
    for (std::uint32_t attempt = 1; attempt <= BrokerCore::PAIRING_ATTEMPTS_MAX; ++attempt)
    {
      const auto typed = scene.Type((code + attempt) % BrokerCore::PAIRING_CODE_END, ROOM_BYTES);
      Assert::IsTrue(typed.verdict ==
                     (attempt == BrokerCore::PAIRING_ATTEMPTS_MAX ? IntroductionVerdict::Ended : IntroductionVerdict::Mismatch));
    }
    Assert::IsTrue(scene.Type(code, ROOM_BYTES).verdict == IntroductionVerdict::Ended);
    Assert::IsTrue(scene.Served().empty());
    Assert::IsFalse(scene.machine.ReachAsStranger(NODE, scene.NodePeer()), L"strangers are still taken after the introduction ended");

    // Three wrong second numbers end it at the device, after a code that matched.
    code = scene.CodeFor(NODE, scene.Open());
    const std::uint32_t confirmation = scene.Admit(code);
    for (std::uint32_t attempt = 1; attempt <= BrokerCore::PAIRING_ATTEMPTS_MAX; ++attempt)
    {
      Assert::IsTrue(scene.Confirm((confirmation + attempt) % BrokerCore::PAIRING_CODE_END) ==
                     (attempt == BrokerCore::PAIRING_ATTEMPTS_MAX ? NodeConfirmation::Ended : NodeConfirmation::Wrong));
    }
    Assert::IsTrue(scene.Confirm(confirmation) == NodeConfirmation::Ended);
    Assert::IsTrue(scene.Book().empty());

    // And five minutes end it on both sides.
    code = scene.CodeFor(NODE, scene.Open());
    scene.Wait(BrokerCore::PAIRING_NANOSECONDS + SECOND);
    Assert::IsTrue(scene.Type(code).verdict == IntroductionVerdict::Ended);
    Assert::IsTrue(scene.Confirm(0) == NodeConfirmation::Ended);
  }

  TEST_METHOD(TheStoreHasTheListBeforeASecondNumberIsShown)
  {
    Scene scene;
    scene.Start();
    const std::uint32_t code = scene.CodeFor(NODE, scene.Open());
    Assert::IsTrue(scene.Type(code).verdict == IntroductionVerdict::Matches);
    // The node's store refuses the list: no second number, and nobody is served.
    scene.machine.At(NODE).store.refusedKeptValue = Encoding::KEPT_SERVED_MACHINES;
    const OwnerAnswer refused = scene.AskDeskOnce(NODE, Encoding::AskTypeIntroductionCode{.code = code, .roomBytes = ROOM_BYTES});
    Assert::IsTrue(refused.outcome != Outcome::Done, L"a second number was shown for a list the store does not hold");
    Assert::IsTrue(scene.Served().empty());
    // Typed again once the store takes it, it is kept and shown.
    const auto kept = scene.Type(code, ROOM_BYTES);
    Assert::IsTrue(kept.confirmation.has_value());
    Assert::AreEqual(std::size_t{1}, scene.Served().size());

    // At the device the same: the book is kept before it says added.
    scene.machine.At(CENTER).store.refusedKeptValue = Encoding::KEPT_BACKUP_BOOK;
    const OwnerAnswer notKept = scene.AskDeskOnce(CENTER, Encoding::AskConfirmNode{Held(kept.confirmation)});
    Assert::IsTrue(notKept.outcome != Outcome::Done);
    Assert::IsTrue(scene.Book().empty());
    Assert::IsTrue(scene.Confirm(Held(kept.confirmation)) == NodeConfirmation::Added);
    Assert::AreEqual(std::size_t{1}, scene.Book().size());
  }

  TEST_METHOD(ARightSecondNumberIsKeptWhileTheBookCannotBeWritten)
  {
    // Finding 15: the book is not kept when the number is typed, as when a backup runs. The number was right. The device
    // writes the book by itself when it can, however long that takes, and says so to who types the number again.
    Scene scene;
    scene.Start();
    const std::uint32_t confirmation = scene.Admit(scene.CodeFor(NODE, scene.Open()));
    scene.machine.At(CENTER).store.refusedKeptValue = Encoding::KEPT_BACKUP_BOOK;
    Assert::IsTrue(scene.AskDeskOnce(CENTER, Encoding::AskConfirmNode{confirmation}).outcome == Outcome::Busy);
    // Nothing else is asked for meanwhile, and another number is wrong without being counted.
    const Encoding::AskIntroduceNode other{.address = AddressAt(EDGE), .number = 1, .use = NodeRole::Checkpoint};
    Assert::IsTrue(scene.AskDeskOnce(CENTER, other).outcome == Outcome::Busy);
    for (std::uint32_t attempt = 1; attempt <= BrokerCore::PAIRING_ATTEMPTS_MAX + 1; ++attempt)
    {
      scene.machine.At(CENTER).store.refusedKeptValue = Encoding::KEPT_BACKUP_BOOK;
      const OwnerAnswer wrong =
        scene.AskDeskOnce(CENTER, Encoding::AskConfirmNode{(confirmation + attempt) % BrokerCore::PAIRING_CODE_END});
      Assert::IsTrue(wrong.outcome == Outcome::Done &&
                     std::get<Encoding::NodeConfirmed>(*Encoding::ReadBackupResult(wrong.body)).verdict == NodeConfirmation::Wrong);
    }
    // The exchange is over, so a pairing may be opened, however long the book waits.
    scene.machine.At(CENTER).store.refusedKeptValue = Encoding::KEPT_BACKUP_BOOK;
    Assert::IsTrue(
      scene.AskOnce(CENTER, Encoding::OwnerDesk::Pairing, *Encoding::WritePairingRequest(Encoding::AskOpenPairing{})).outcome ==
      Outcome::Done);
    scene.Wait(BrokerCore::PAIRING_NANOSECONDS + SECOND);
    const auto book = scene.Book();
    Assert::AreEqual(std::size_t{1}, book.size());
    Assert::IsTrue(book[0] == Encoding::NamedNode{.keys = scene.node.Group(), .address = AddressAt(NODE), .role = NodeRole::Backup});
    Assert::IsTrue(scene.Confirm((confirmation + 1) % BrokerCore::PAIRING_CODE_END) == NodeConfirmation::Ended);
    Assert::IsTrue(scene.Confirm(confirmation) == NodeConfirmation::Added);
    Assert::IsTrue(scene.Confirm(confirmation) == NodeConfirmation::Ended);
  }

  TEST_METHOD(ADeviceWhoseSecondNumberNeverArrivedBeginsAgain)
  {
    // Finding 2: the code matched and the device is on the node's list, where it is a machine and no stranger. Its
    // person never typed the second number. It is introduced again, and the entry is replaced.
    Scene scene;
    scene.Start();
    static_cast<void>(scene.Admit(scene.CodeFor(NODE, scene.Open())));
    Assert::AreEqual(std::size_t{1}, scene.Served().size());
    Assert::IsTrue(scene.Book().empty());

    const std::uint32_t number = scene.Open();
    const std::uint32_t code = scene.CodeFor(NODE, number);
    const auto shown = scene.Type(code);
    Assert::IsTrue(shown.verdict == IntroductionVerdict::Matches);
    const auto kept = scene.Type(code, 2 * ROOM_BYTES);
    Assert::IsTrue(kept.confirmation.has_value());
    const auto served = scene.Served();
    Assert::AreEqual(std::size_t{1}, served.size());
    Assert::AreEqual(2 * ROOM_BYTES, served[0].roomBytes);
    Assert::IsTrue(scene.Confirm(Held(kept.confirmation)) == NodeConfirmation::Added);
    Assert::AreEqual(std::size_t{1}, scene.Book().size());

    // A listed machine sends the messages of an introduction only while one is open, like anybody.
    scene.Wait(BrokerCore::PAIRING_NANOSECONDS + SECOND);
    const Encoding::NodeAsked late = scene.Introduce(NODE, number);
    Assert::IsTrue(late.stage == NodeAskStage::Ended);
  }

  TEST_METHOD(TheNodeSaysWhatItKnowsOfTheIdentityAndRefusesARemovedDevice)
  {
    // Finding 5: the name of the identity is the device's own word. The node shows whom it stores for of that identity
    // already and what the log it holds says, and keys that log names only as a removed device's get no place.
    for (const std::size_t comes : {EDGE, LAPTOP})
    {
      Scene scene;
      static_cast<void>(scene.house.AddRootEvent(
        Encoding::RemoveDevice{.device = scene.house.devices[LAPTOP].name, .cut = {}, .heir = std::nullopt, .keeps = {}}));
      scene.nodeStore.logs[scene.house.identity] = scene.house.events;
      // The test plays that device by its keys, which a removed one still has.
      Held(scene.machine.around.stranger).machineKey = scene.house.devices[comes].deviceKey;
      Held(scene.machine.around.stranger).isAnotherMachine = true;
      scene.Start();
      Assert::IsTrue(scene.Confirm(scene.Admit(scene.CodeFor(NODE, scene.Open()))) == NodeConfirmation::Added);
      scene.Wait(10 * SECOND); // the node reads the log of an identity it stores for

      const std::uint32_t code = scene.OfferAs(scene.house.devices[comes].deviceKey);
      if (comes == EDGE)
      {
        const auto shown = scene.Type(code);
        Assert::IsTrue(shown.verdict == IntroductionVerdict::Matches && shown.asked.has_value());
        Assert::IsTrue(Held(shown.asked).sameIdentity == std::vector{scene.house.devices[CENTER].deviceKey.Name()});
        Assert::IsTrue(Held(shown.asked).logSays == Encoding::HoldingWord::Names);
        continue;
      }
      const OwnerAnswer refused = scene.AskDesk(NODE, Encoding::AskTypeIntroductionCode{.code = code, .roomBytes = std::nullopt});
      Assert::IsTrue(refused.outcome == Outcome::Rejected && refused.detail == static_cast<std::uint32_t>(ServiceDetail::DeviceWasRemoved));
      Assert::IsTrue(scene.Type(code, ROOM_BYTES).verdict == IntroductionVerdict::Ended);
      Assert::AreEqual(std::size_t{1}, scene.Served().size());
    }
  }

  TEST_METHOD(AMachineInTheMiddleGetsNowhere)
  {
    // The device reaches the attacker where it meant to reach the node. The attacker has learnt the number from it, and
    // asks the node to store for keys of its own.
    Scene scene;
    scene.Start();
    const std::uint32_t number = scene.Open();
    const BrokerCore::PairingNonce nonce = Nonce(0x33);
    const Bytes forged = Held(BrokerCore::IntroductionCommittedOf(scene.attacker.Group(), scene.house.identity, NodeRole::Backup));
    const Hash256 commitment = BrokerCore::ExchangeCommitmentOf(BrokerCore::INTRODUCING_KINDS.commitment, forged, nonce);
    const auto committed = scene.AskNodeAsStranger(Encoding::IntroductionCommit{number, commitment});
    Assert::IsTrue(committed.outcome == Session::RequestOutcome::Answered);
    const auto challenge = std::get<Encoding::IntroductionChallenge>(*Encoding::ReadPeerAnswer(committed.answer));

    // To the device it passes on the node's random bytes, with keys of its own: the node's keys would not be the ones
    // its session with the device shows, and the device would go no further.
    Held(scene.machine.around.stranger).answer = [&](const Session::RequestArrived& _arrived) -> std::optional<Bytes>
    {
      const auto request = Encoding::ReadPeerRequest(_arrived.request);
      if (request && std::holds_alternative<Encoding::IntroductionCommit>(*request))
      {
        return *Encoding::WritePeerAnswer(
          Encoding::IntroductionChallenge{.nodeKeys = scene.attacker.Group(), .nodeRandom = challenge.nodeRandom});
      }
      return *Encoding::WritePeerAnswer(Encoding::IntroductionOpened{});
    };
    const std::uint32_t code = scene.CodeFor(ELSEWHERE, number);
    const auto opened = scene.AskNodeAsStranger(Encoding::IntroductionOpen{
      .signingKeys = scene.attacker.Group(), .identity = scene.house.identity, .use = NodeRole::Backup, .deviceRandom = nonce});
    Assert::IsTrue(opened.outcome == Session::RequestOutcome::Answered);

    // The code you read off the device is not the code of the keys the node was sent: nobody is put on the list.
    const auto typed = scene.Type(code, ROOM_BYTES);
    Assert::IsTrue(typed.verdict == IntroductionVerdict::Mismatch && !typed.asked && !typed.confirmation);
    Assert::IsTrue(scene.Served().empty());
    // And the device puts nobody in its book: you have no number to bring it, and a guess is wrong.
    for (std::uint32_t guess = 0; guess < BrokerCore::PAIRING_ATTEMPTS_MAX; ++guess)
    {
      Assert::IsTrue(scene.Confirm(guess) != NodeConfirmation::Added);
    }
    Assert::IsTrue(scene.Book().empty());
  }

  TEST_METHOD(AFalseNodeThatShowsTheRealNodesKeysIsLeft)
  {
    // The answer names other keys than the session was made with. Nothing of it goes into the book, and no code is shown.
    Scene scene;
    scene.Start();
    Held(scene.machine.around.stranger).answer = [&](const Session::RequestArrived&) -> std::optional<Bytes>
    { return *Encoding::WritePeerAnswer(Encoding::IntroductionChallenge{.nodeKeys = scene.node.Group(), .nodeRandom = Nonce(0x44)}); };
    const Encoding::NodeAsked asked = scene.Introduce(ELSEWHERE, 12'345'678);
    Assert::IsTrue(asked.stage == NodeAskStage::Ended && asked.code == 0);
    Assert::IsTrue(scene.Confirm(0) == NodeConfirmation::Ended);
    Assert::IsTrue(scene.Book().empty());
  }

  TEST_METHOD(OneOfYourOwnDevicesIsNoNodeAndItsSessionGoesOn)
  {
    // Finding 4: the address typed is that of another device of yours. It answers the dial of the introduction, and is
    // refused as a node; and the dial for it as a device is judged as ever, while the asking is under way.
    Scene scene;
    scene.Start();
    const Encoding::AskIntroduceNode asking{.address = AddressAt(EDGE), .number = 12'345'678, .use = NodeRole::Backup};
    Assert::IsTrue(scene.Done<Encoding::NodeAsked>(CENTER, asking).stage == NodeAskStage::Asking);
    const auto carried = scene.machine.AskAsStore(CENTER, Encoding::CarrySync{scene.house.devices[EDGE].name, {}, {5, 6}});
    Assert::IsTrue(carried.outcome == Outcome::Done, L"the device reached its other device no more while it asked for a node");
    const Encoding::NodeAsked asked = scene.Introduce(EDGE, 12'345'678);
    Assert::IsTrue(asked.stage == NodeAskStage::Refused && asked.detail == static_cast<std::uint32_t>(ServiceDetail::NodeKeysRefused));
    Assert::IsTrue(scene.Book().empty());
    // What it ended with was said once. The same again begins anew.
    Assert::IsTrue(scene.Done<Encoding::NodeAsked>(CENTER, asking).stage == NodeAskStage::Asking);
  }

  TEST_METHOD(AMachineThatIsNotYoursIsNoNode)
  {
    // The person wrote its keys down as an outside system's, and asks it to store for them all the same.
    Scene scene;
    scene.machine.At(CENTER).store.brokerValues[Encoding::KEPT_KNOWN_MACHINES] =
      *Encoding::WriteKnownMachines({.machines = {},
                                     .outside = {{.keys = scene.node.Group(),
                                                  .address = AddressAt(NODE),
                                                  .use = Encoding::OutsideUse::System,
                                                  .interfaceHash = {7},
                                                  .statedRegion = {'e', 'u'},
                                                  .honorsIntentKey = false,
                                                  .lookUp = Encoding::LookUpPromise::None}}});
    scene.Start();
    const Encoding::NodeAsked asked = scene.Introduce(NODE, scene.Open());
    Assert::IsTrue(asked.stage == NodeAskStage::Refused && asked.detail == static_cast<std::uint32_t>(ServiceDetail::NodeIsOutside));
    // Nor does naming it by its keys make it one.
    const OwnerAnswer named = scene.AskDesk(
      CENTER, Encoding::AskNameNode{.node = {.keys = scene.node.Group(), .address = AddressAt(NODE), .role = NodeRole::Backup}});
    Assert::IsTrue(named.outcome == Outcome::Rejected && named.detail == static_cast<std::uint32_t>(ServiceDetail::NodeIsOutside));
    Assert::IsTrue(scene.Book().empty());
  }

  TEST_METHOD(AMachineWithoutAnIdentityDoesOneThingAtATime)
  {
    // Finding 8, each pair both ways.
    Scene scene;
    scene.Start();
    const auto pairing = [&scene](const Encoding::PairingRequest& _request)
    { return scene.AskOnce(NODE, Encoding::OwnerDesk::Pairing, *Encoding::WritePairingRequest(_request)); };
    const Encoding::AskJoin join{.address = AddressAt(CENTER), .number = 12'345'678};
    const Encoding::AskBeginRecovery recovery{
      .identity = Encoding::IdentityNumberOf(scene.house.identity),
      .backup = {.address = AddressAt(ELSEWHERE), .number = Encoding::NodeNumberOf(scene.attacker.Name())},
      .checkpoint = std::nullopt};

    // An introduction is open: neither a join nor a recovery begins.
    static_cast<void>(scene.Open());
    Assert::IsTrue(pairing(join).outcome == Outcome::Busy);
    Assert::IsTrue(scene.AskDeskOnce(NODE, recovery).outcome == Outcome::Busy);
    scene.Wait(BrokerCore::PAIRING_NANOSECONDS + SECOND);

    // A join is under way: no introduction is opened.
    Assert::IsTrue(pairing(join).outcome == Outcome::Done);
    Assert::IsTrue(scene.AskDeskOnce(NODE, Encoding::AskOpenIntroduction{}).outcome == Outcome::Busy);
    Assert::IsTrue(scene.AskDeskOnce(NODE, Encoding::AskTypeIntroductionCode{.code = 1, .roomBytes = std::nullopt}).outcome ==
                   Outcome::Busy);
  }

  TEST_METHOD(ARecoveryUnderWayOpensNoIntroduction)
  {
    Scene scene;
    scene.Start();
    const Encoding::AskBeginRecovery recovery{
      .identity = Encoding::IdentityNumberOf(scene.house.identity),
      .backup = {.address = AddressAt(ELSEWHERE), .number = Encoding::NodeNumberOf(scene.attacker.Name())},
      .checkpoint = std::nullopt};
    Assert::IsTrue(scene.AskDesk(NODE, recovery).outcome == Outcome::Done);
    Assert::IsTrue(scene.AskDeskOnce(NODE, Encoding::AskOpenIntroduction{}).outcome == Outcome::Busy);
  }

  TEST_METHOD(AMachineThatServesAnybodyRefusesToJoin)
  {
    Scene scene;
    scene.Start();
    const std::uint32_t confirmation = scene.Admit(scene.CodeFor(NODE, scene.Open()));
    Assert::IsTrue(scene.Confirm(confirmation) == NodeConfirmation::Added);
    scene.Wait(BrokerCore::PAIRING_NANOSECONDS + SECOND);
    const OwnerAnswer join =
      scene.AskOnce(NODE, Encoding::OwnerDesk::Pairing,
                    *Encoding::WritePairingRequest(Encoding::AskJoin{.address = AddressAt(CENTER), .number = 12'345'678}));
    Assert::IsTrue(join.outcome == Outcome::Rejected && join.detail == static_cast<std::uint32_t>(ServiceDetail::ServesMachines));
    // Until its person has stopped serving every machine.
    static_cast<void>(scene.Done<Encoding::ServingChanged>(NODE, Encoding::AskStopServing{scene.house.devices[CENTER].deviceKey.Name()}));
    const OwnerAnswer again =
      scene.AskOnce(NODE, Encoding::OwnerDesk::Pairing,
                    *Encoding::WritePairingRequest(Encoding::AskJoin{.address = AddressAt(CENTER), .number = 12'345'678}));
    Assert::IsTrue(again.outcome == Outcome::Done);
  }

  TEST_METHOD(ADeviceOpensAPairingOrAsksANodeNeverBoth)
  {
    Scene scene;
    scene.Start();
    const auto pairing = [&scene](const Encoding::PairingRequest& _request)
    { return scene.AskOnce(CENTER, Encoding::OwnerDesk::Pairing, *Encoding::WritePairingRequest(_request)); };
    const Encoding::AskIntroduceNode asking{.address = AddressAt(NODE), .number = 12'345'678, .use = NodeRole::Backup};
    Assert::IsTrue(scene.AskDeskOnce(CENTER, asking).outcome == Outcome::Done);
    Assert::IsTrue(pairing(Encoding::AskOpenPairing{}).outcome == Outcome::Busy);
    scene.Wait(BrokerCore::PAIRING_NANOSECONDS + SECOND);
    Assert::IsTrue(scene.Done<Encoding::NodeAsked>(CENTER, asking).stage == NodeAskStage::Ended);

    Assert::IsTrue(pairing(Encoding::AskOpenPairing{}).outcome == Outcome::Done);
    Assert::IsTrue(scene.AskDeskOnce(CENTER, asking).outcome == Outcome::Busy);
    // And a node is asked of a home device alone: the machine without an identity has no book.
    Assert::IsTrue(scene.AskDesk(NODE, asking).outcome == Outcome::Rejected);
    Assert::IsTrue(scene.AskDesk(CENTER, Encoding::AskOpenIntroduction{}).outcome == Outcome::Rejected);
  }

  TEST_METHOD(TheMessagesOfAnIntroductionAreOnTheirOwnClosedLists)
  {
    using BrokerCore::IsTaken;
    using BrokerCore::Standing;
    const std::vector<Encoding::PeerRequest> ofAnIntroduction{Encoding::IntroductionCommit{}, Encoding::IntroductionOpen{}};
    const std::vector<Encoding::PeerRequest> others{Encoding::PeerCall{},      Encoding::PeerSync{},    Encoding::PeerKeyAsk{},
                                                    Encoding::PairingCommit{}, Encoding::PairingOpen{}, Encoding::PairingFetch{},
                                                    Encoding::PeerKeyEvents{}, Encoding::PeerBackup{},  Encoding::PeerAddresses{},
                                                    Encoding::PeerLocks{},     Encoding::OutsideDo{},   Encoding::OutsideFind{}};
    Assert::AreEqual(std::variant_size_v<Encoding::PeerRequest>, ofAnIntroduction.size() + others.size(),
                     L"a new message is on no list until it is put on one");
    const auto kinds = {PeerKind::Device, PeerKind::Machine,    PeerKind::Pairing, PeerKind::Reader,
                        PeerKind::Lifted, PeerKind::Introduced, PeerKind::Outside, PeerKind::Switched};
    for (const PeerKind kind : kinds)
    {
      const bool mayIntroduce = kind == PeerKind::Machine || kind == PeerKind::Reader;
      for (const Encoding::PeerRequest& request : ofAnIntroduction)
      {
        // A device takes them from nobody, open or not. A machine without an identity takes them from a stranger and
        // from a machine on its list, and only while its person has an introduction open.
        Assert::IsFalse(IsTaken(Standing::Device, kind, request, true));
        Assert::IsFalse(IsTaken(Standing::Node, kind, request, false));
        Assert::IsFalse(IsTaken(Standing::Joining, kind, request, false));
        Assert::AreEqual(mayIntroduce, IsTaken(Standing::Node, kind, request, true));
        Assert::AreEqual(mayIntroduce, IsTaken(Standing::Joining, kind, request, true));
      }
      for (const Encoding::PeerRequest& request : others)
      {
        // An open introduction opens nothing else, and nothing at all is taken from the introduced peer.
        Assert::AreEqual(IsTaken(Standing::Node, kind, request, false), IsTaken(Standing::Node, kind, request, true));
        Assert::IsFalse(IsTaken(Standing::Joining, kind, request, true));
        Assert::IsFalse(IsTaken(Standing::Device, PeerKind::Introduced, request, true));
        Assert::IsFalse(IsTaken(Standing::Node, PeerKind::Introduced, request, true));
      }
    }
  }

  TEST_METHOD(NothingSaidToJoinCanBeUsedToBeServed)
  {
    // The same bytes and random bytes under the two uses of the exchange give other commitments and other numbers.
    const Bytes committed(2 * Crypto::HASH256_BYTES, 0x11);
    const Bytes bound(Crypto::HASH256_BYTES, 0x22);
    const auto joining = BrokerCore::JOINING_KINDS;
    const auto introducing = BrokerCore::INTRODUCING_KINDS;
    const Hash256 one = BrokerCore::ExchangeCommitmentOf(joining.commitment, committed, Nonce(1));
    const Hash256 other = BrokerCore::ExchangeCommitmentOf(introducing.commitment, committed, Nonce(1));
    Assert::IsTrue(one != other);
    BrokerCore::ExchangeAsker asker(introducing, committed, Nonce(1));
    BrokerCore::ExchangeApprover approver(introducing, asker.Commitment(), bound, Nonce(2), 100);
    Assert::IsTrue(asker.TakeChallenge(bound, Nonce(2)));
    Assert::IsFalse(asker.TakeChallenge(bound, Nonce(3)), L"a second challenge was taken");
    Assert::IsTrue(approver.TypeCode(Held(asker.Code()), 1) == BrokerCore::PairingStep::Waiting);
    Assert::IsTrue(approver.TakeOpening(committed, Nonce(1)));
    Assert::IsTrue(approver.TypeCode(Held(asker.Code()), 1) == BrokerCore::PairingStep::Matches);
    Assert::IsTrue(asker.TypeConfirmation(Held(approver.Confirmation(1))) == BrokerCore::PairingStep::Matches);
    // An approver of the other use takes the opening for no commitment of this one.
    BrokerCore::ExchangeApprover joiningApprover(joining, asker.Commitment(), bound, Nonce(2), 100);
    Assert::IsFalse(joiningApprover.TakeOpening(committed, Nonce(1)));
    // The numbers differ between the kinds wherever the hashes do; here the four are all different values of a million.
    const std::uint32_t codeOfJoin = BrokerCore::ExchangeNumberOf(joining.code, one, bound, Nonce(2), Nonce(1));
    const std::uint32_t codeOfIntroduction = BrokerCore::ExchangeNumberOf(introducing.code, one, bound, Nonce(2), Nonce(1));
    Assert::IsTrue(codeOfJoin != codeOfIntroduction);
    // What a device commits to names its keys, its identity and its use: another use is another commitment.
    Household house;
    const auto backup = BrokerCore::IntroductionCommittedOf(house.devices[CENTER].deviceKey.Group(), house.identity, NodeRole::Backup);
    const auto checkpoint =
      BrokerCore::IntroductionCommittedOf(house.devices[CENTER].deviceKey.Group(), house.identity, NodeRole::Checkpoint);
    Assert::IsTrue(backup && checkpoint && *backup != *checkpoint);
    Assert::AreEqual(2 * Crypto::HASH256_BYTES + 1, Held(backup).size());
  }

  TEST_METHOD(ReviewAJoinUnderWayAndTheListOfWholeKeysExcludeEachOther)
  {
    // The other way onto the list, by whole keys, while the machine is becoming a device of somebody's.
    Scene scene;
    scene.Start();
    static_cast<void>(scene.Served());
    const OwnerAnswer join =
      scene.AskOnce(NODE, Encoding::OwnerDesk::Pairing,
                    *Encoding::WritePairingRequest(Encoding::AskJoin{.address = AddressAt(CENTER), .number = 12'345'678}));
    Assert::IsTrue(join.outcome == Outcome::Done);
    const Encoding::AskServeMachine serve{.machine = {.keys = scene.attacker.Group(),
                                                      .holding = Filled(0x66),
                                                      .right = Encoding::MachineRight::Store,
                                                      .roomBytes = ROOM_BYTES,
                                                      .untilNanoseconds = 0}};
    Assert::IsTrue(scene.AskDeskOnce(NODE, serve).outcome != Outcome::Done, L"a machine that joins took a machine on its list");
  }

  TEST_METHOD(ReviewAMachineWhoseListDoesNotReadDoesNotJoin)
  {
    // It may hold what others stored: that it can't say whom it serves is no leave to become a device.
    Scene scene;
    scene.machine.At(NODE).store.brokerValues[Encoding::KEPT_SERVED_MACHINES] = Bytes{1, 2, 3};
    scene.Start();
    const OwnerAnswer join =
      scene.AskOnce(NODE, Encoding::OwnerDesk::Pairing,
                    *Encoding::WritePairingRequest(Encoding::AskJoin{.address = AddressAt(CENTER), .number = 12'345'678}));
    Assert::IsTrue(join.outcome != Outcome::Done, L"a machine that can't say whom it serves joins");
    const Encoding::AskBeginRecovery recovery{
      .identity = Encoding::IdentityNumberOf(scene.house.identity),
      .backup = {.address = AddressAt(ELSEWHERE), .number = Encoding::NodeNumberOf(scene.attacker.Name())},
      .checkpoint = std::nullopt};
    Assert::IsTrue(scene.AskDeskOnce(NODE, recovery).outcome != Outcome::Done, L"and it comes back from a backup");
  }

  TEST_METHOD(ReviewADeviceThatMayNameNoNodeAsksNone)
  {
    // The edge is no home device: its desk refuses to name a node. So it is refused before a node lists it for nothing.
    Scene scene;
    scene.Start();
    const std::uint32_t number = scene.Open();
    const Encoding::AskIntroduceNode asking{.address = AddressAt(NODE), .number = number, .use = NodeRole::Backup};
    Assert::IsTrue(scene.AskDesk(EDGE, asking).outcome == Outcome::Rejected, L"a device that keeps no book asks a node to store for it");
  }

  TEST_METHOD(ReviewALogThatWasNotReadIsNotNoLog)
  {
    // The node serves the center of this identity, and its store can't give the log now. The removed laptop comes.
    Scene scene;
    const Household::Device& laptop = scene.house.devices[LAPTOP];
    static_cast<void>(
      scene.house.AddRootEvent(Encoding::RemoveDevice{.device = laptop.name, .cut = {}, .heir = std::nullopt, .keeps = {}}));
    scene.nodeStore.logs[scene.house.identity] = scene.house.events;
    StoreStandIn& store = scene.machine.At(NODE).store;
    Encoding::ServedMachines served;
    served.machines.push_back({.keys = scene.house.devices[CENTER].deviceKey.Group(),
                               .holding = scene.house.identity,
                               .right = Encoding::MachineRight::Store,
                               .roomBytes = ROOM_BYTES,
                               .untilNanoseconds = 0});
    store.brokerValues[Encoding::KEPT_SERVED_MACHINES] = *Encoding::WriteServedMachines(served);
    store.serveNode = [](const Encoding::ServeNode&)
    { return Encoding::BrokerToStoreAnswer{.outcome = Outcome::Busy, .detail = 0, .results = {}}; };
    Held(scene.machine.around.stranger).machineKey = laptop.deviceKey;
    Held(scene.machine.around.stranger).isAnotherMachine = true;
    scene.Start();
    const std::uint32_t code = scene.OfferAs(laptop.deviceKey);
    static_cast<void>(scene.AskDeskOnce(NODE, Encoding::AskTypeIntroductionCode{.code = code, .roomBytes = std::nullopt}));
    static_cast<void>(scene.AskDeskOnce(NODE, Encoding::AskTypeIntroductionCode{.code = code, .roomBytes = ROOM_BYTES}));
    Assert::AreEqual(std::size_t{1}, scene.Served().size(), L"a removed device is on the list, and the node said it holds no log");
    // The store says nothing here, so the list is shown without the used room, and is shown all the same.
    Assert::IsTrue(scene.Done<Encoding::ServedListed>(NODE, Encoding::AskServed{}).usedBytes.empty());
  }
};

} // namespace Neuron::BrokerCoreTests
