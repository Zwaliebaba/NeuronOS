// Tests/BrokerCoreTests/NodeHostTests.cpp
//
// A storage node as a whole broker (ADR-082): a machine without an identity whose person named the machines it stores
// for, reached over sessions by a device on its list and by a machine on no list. Who is served what is decided in
// BrokerCore/NodeServing.h, with its own tests; these are about how anyone gets that far.
#include "pch.h"
#include "BrokerCore/Broker.h"
#include "BrokerCore/TakenMessages.h"
#include "CppUnitTest.h"
#include "Crypto/KeyWrap.h"
#include "Encoding/BackupDesk.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/NodeCalls.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/PeerMessages.h"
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

using Encoding::MachineRight;
using Encoding::NodeItemKind;
using Encoding::NodeStatus;
using Encoding::OwnerAnswer;
using PCode::Outcome;
using Session::PeerKind;

constexpr std::size_t NODE = 1; // the place of the machine that is the node

/// The center, a machine without an identity beside it, and the machine the test plays: the laptop, as the device it
/// is, or a machine with a key that nobody was told of.
struct Scene
{
  explicit Scene(std::optional<TestKey> _reader = std::nullopt)
    : machine(house, {CENTER, LAPTOP}, true)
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
                                   .signingKeys = {own.Secret()},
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
    Held(machine.around.stranger).machineKey = _reader;
    Held(machine.around.stranger).alsoPeers = {Node()};
  }

  [[nodiscard]] Session::PeerName Node() const
  {
    return {.kind = PeerKind::Machine, .name = own.Name()};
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
    const bool isStarted = machine.RunUntil([this, readyCount] { return SaidCount("is ready") == readyCount + 2; });
    if (!isStarted)
    {
      for (const SimulatedPlatform::ConsoleLine& line : machine.Simulation().ConsoleLines())
      {
        Logger::WriteMessage(line.text.c_str());
      }
    }
    Assert::IsTrue(isStarted, L"the brokers did not start");
  }

  // ── What the person who runs the node does, at its screen ──

  [[nodiscard]] OwnerAnswer AskDeskOnce(std::size_t _place, const Encoding::BackupRequest& _request)
  {
    const auto answer = machine.Ask(_place, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest(
                                              {.desk = Encoding::OwnerDesk::Backup, .body = *Encoding::WriteBackupRequest(_request)})});
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(answer.outcome));
    return *Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer);
  }
  /// The desk is busy until the node has read its list from the store, and while a new list is on its way there.
  [[nodiscard]] OwnerAnswer AskDesk(std::size_t _place, const Encoding::BackupRequest& _request)
  {
    OwnerAnswer answer = AskDeskOnce(_place, _request);
    for (int attempt = 0; attempt < 20 && answer.outcome == Outcome::Busy; ++attempt)
    {
      static_cast<void>(machine.RunUntil([] { return false; }, SECOND / 10));
      answer = AskDeskOnce(_place, _request);
    }
    return answer;
  }
  template <class Result> [[nodiscard]] Result Done(const Encoding::BackupRequest& _request)
  {
    const OwnerAnswer answer = AskDesk(NODE, _request);
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(answer.outcome));
    return std::get<Result>(*Encoding::ReadBackupResult(answer.body));
  }
  [[nodiscard]] Encoding::ServedMachine Entry(std::size_t _device, MachineRight _right = MachineRight::Store) const
  {
    return {.keys = house.devices[_device].deviceKey.Group(),
            .holding = house.identity,
            .right = _right,
            .roomBytes = std::uint64_t{1} << 20u,
            .untilNanoseconds = 0};
  }
  void Serve(std::size_t _device)
  {
    static_cast<void>(Done<Encoding::ServingChanged>(Encoding::AskServeMachine{Entry(_device)}));
  }

  // ── What the machine that the test plays asks ──

  /// What the node answered, or nothing if it ended the connection or there was none.
  [[nodiscard]] std::optional<Encoding::NodeAnswer> Ask(const Encoding::NodeRequest& _request)
  {
    const Session::RequestEnded ended = machine.AskAsStranger(
      NODE, *Encoding::WritePeerRequest(Encoding::PeerBackup{.request = *Encoding::WriteNodeRequest(_request)}), Node());
    if (ended.outcome != Session::RequestOutcome::Answered)
    {
      return std::nullopt;
    }
    const auto answer = Encoding::ReadPeerAnswer(ended.answer);
    Assert::IsTrue(answer && std::holds_alternative<Encoding::PeerBackupAnswer>(*answer), L"the node answered with another message");
    const auto told = Encoding::ReadNodeAnswer(std::get<Encoding::PeerBackupAnswer>(*answer).answer);
    Assert::IsTrue(told.has_value(), L"the node's answer does not read");
    return *told;
  }
  template <class Kind> [[nodiscard]] Kind Answered(const Encoding::NodeRequest& _request)
  {
    const auto answer = Ask(_request);
    Assert::IsTrue(answer.has_value(), L"the node did not answer");
    Assert::IsTrue(std::holds_alternative<Kind>(Held(answer)), L"the answer is of another request");
    return std::get<Kind>(Held(answer));
  }
  [[nodiscard]] static Encoding::NodeItemName Named(const Bytes& _item)
  {
    return {.kind = NodeItemKind::Record, .name = Encoding::NameOfNodeItem(NodeItemKind::Record, _item)};
  }
  [[nodiscard]] Encoding::NodePut Put(const Bytes& _item) const
  {
    return {.item = Named(_item), .itemBytes = static_cast<std::uint32_t>(_item.size()), .offsetBytes = 0, .bytes = _item};
  }
  /// A permission to read at this node, for the machine with that key, as those keys signed it.
  [[nodiscard]] Encoding::NodeShowPermit Permit(const TestKey& _reader, const std::vector<TestKey>& _signers,
                                                std::uint64_t _lifetimeNanoseconds = HOUR) const
  {
    Bytes bytes = *Encoding::WriteBackupPermit({.identity = house.identity,
                                                .node = own.Name(),
                                                .reader = _reader.Name(),
                                                .issuedAtNanoseconds = WALL_START,
                                                .expiresAtNanoseconds = WALL_START + _lifetimeNanoseconds,
                                                .fallbackKey = std::nullopt});
    Bytes signatures = SignedByAll(Encoding::NameOfBackupPermit(bytes), _signers);
    return {.permit = std::move(bytes), .signatures = std::move(signatures)};
  }

  Household house;
  TestKey own{50};
  StoreOfANode nodeStore;
  Machine machine;
};

[[nodiscard]] Bytes Item()
{
  return Bytes(3000, 0x5A);
}

} // namespace

TEST_CLASS(NodeHostTests)
{
public:
  TEST_METHOD(AMachineIsANodeOnceItsPersonNamesAMachineAndStaysOneAfterAPowerCut)
  {
    Scene scene;
    scene.Start();
    // Nobody is named yet: the laptop's device is a stranger to this machine, as before there were nodes.
    Assert::IsFalse(scene.machine.ReachAsStranger(NODE, scene.Node()));
    const auto empty = scene.Done<Encoding::ServedListed>(Encoding::AskServed{});
    Assert::IsTrue(empty.nodeKeys == scene.own.Group() && empty.served.machines.empty());

    scene.Serve(LAPTOP);
    Assert::IsTrue(scene.machine.At(NODE).store.brokerValues.contains(Encoding::KEPT_SERVED_MACHINES));
    Assert::IsTrue(scene.Answered<Encoding::NodePutAnswer>(scene.Put(Item())).status == NodeStatus::Done);
    const auto read = scene.Answered<Encoding::NodeGetAnswer>(Encoding::NodeGet{.item = Scene::Named(Item()), .offsetBytes = 0});
    Assert::IsTrue(read.status == NodeStatus::Done && read.bytes == Item());

    scene.machine.CutPower();
    scene.Start();
    const auto listed = scene.Done<Encoding::ServedListed>(Encoding::AskServed{});
    Assert::IsTrue(listed.served.machines == std::vector{scene.Entry(LAPTOP)});
    // The list says how much of its room the laptop has used, which is how one that never stored anything is noticed.
    Assert::IsTrue(listed.usedBytes == std::vector<std::uint64_t>{Item().size()});
    static_cast<void>(scene.Done<Encoding::ServingChanged>(Encoding::AskServeMachine{scene.Entry(EDGE)}));
    auto both = scene.Done<Encoding::ServedListed>(Encoding::AskServed{});
    Assert::AreEqual(std::size_t{2}, both.served.machines.size());
    for (std::size_t place = 0; place != both.served.machines.size(); ++place)
    {
      const bool isLaptop = both.served.machines[place] == scene.Entry(LAPTOP);
      Assert::AreEqual(isLaptop ? std::uint64_t{Item().size()} : std::uint64_t{0}, both.usedBytes[place]);
    }
    static_cast<void>(scene.Done<Encoding::ServingChanged>(Encoding::AskStopServing{scene.house.devices[EDGE].deviceKey.Name()}));
    const auto again = scene.Answered<Encoding::NodeGetAnswer>(Encoding::NodeGet{.item = Scene::Named(Item()), .offsetBytes = 0});
    Assert::IsTrue(again.status == NodeStatus::Done && again.bytes == Item());

    // The person takes the laptop off the list: it is a stranger again, and one with nothing to show.
    static_cast<void>(scene.Done<Encoding::ServingChanged>(Encoding::AskStopServing{scene.house.devices[LAPTOP].deviceKey.Name()}));
    Assert::IsFalse(scene.Ask(Encoding::NodeGet{.item = Scene::Named(Item()), .offsetBytes = 0}).has_value());
    Assert::IsFalse(scene.machine.ReachAsStranger(NODE, scene.Node()), L"a machine with no list let somebody in");
    Assert::IsFalse(scene.machine.around.isBroken);
    Assert::IsFalse(scene.machine.At(NODE).exitStatus.has_value());
  }

  TEST_METHOD(TheNodesDeskRefusesWhatItCannotServe)
  {
    Scene scene;
    scene.Start();
    // Its own keys are no other machine's, and a machine that is not on the list can't be taken off it.
    Encoding::ServedMachine self = scene.Entry(LAPTOP);
    self.keys = scene.own.Group();
    Assert::IsTrue(scene.AskDesk(NODE, Encoding::AskServeMachine{self}).outcome == Outcome::Rejected);
    Assert::IsTrue(scene.AskDesk(NODE, Encoding::AskStopServing{TestKey(70).Name()}).outcome == Outcome::Rejected);
    Assert::IsFalse(scene.machine.At(NODE).store.brokerValues.contains(Encoding::KEPT_SERVED_MACHINES));
    // Naming a machine again replaces what was said of it.
    scene.Serve(LAPTOP);
    static_cast<void>(scene.Done<Encoding::ServingChanged>(Encoding::AskServeMachine{scene.Entry(LAPTOP, MachineRight::Checkpoint)}));
    const auto listed = scene.Done<Encoding::ServedListed>(Encoding::AskServed{});
    Assert::IsTrue(listed.served.machines == std::vector{scene.Entry(LAPTOP, MachineRight::Checkpoint)});
    // A device of an identity has no such desk to run a node from. It answers, and serves nobody.
    Assert::IsTrue(scene.AskDesk(CENTER, Encoding::AskServed{}).outcome != Outcome::Done);
  }

  TEST_METHOD(AMachineOnNoListReadsOnlyAfterItShowedAPermission)
  {
    const TestKey reader(77);
    Scene scene(reader);
    // The node holds the household's key events, as the center sent them with its backup.
    scene.nodeStore.logs[scene.house.identity] = scene.house.events;
    scene.Start();
    // No node, no stranger.
    Assert::IsFalse(scene.machine.ReachAsStranger(NODE, scene.Node()));
    scene.Serve(CENTER);
    Assert::IsTrue(scene.machine.ReachAsStranger(NODE, scene.Node()), L"a stranger can't come as far as showing a permission");

    // Asking before showing one ends the connection without a word, and so does a permission nobody of the household signed.
    Assert::IsFalse(scene.Ask(Encoding::NodeLogRead{.after = std::nullopt}).has_value());
    Assert::IsFalse(scene.Ask(scene.Permit(reader, {scene.house.strangeKey})).has_value());
    // One that names another machine is of no use to this one.
    Assert::IsFalse(scene.Ask(scene.Permit(TestKey(78), {scene.house.rootKeys[0]})).has_value());

    Assert::IsTrue(scene.Answered<Encoding::NodePermitAnswer>(scene.Permit(reader, {scene.house.rootKeys[0]})).status == NodeStatus::Done);
    const auto log = scene.Answered<Encoding::NodeLogReadAnswer>(Encoding::NodeLogRead{.after = std::nullopt});
    Assert::IsTrue(log.status == NodeStatus::Done && !log.events.empty());
    Assert::IsTrue(scene.Answered<Encoding::NodeListAnswer>(Encoding::NodeList{.kind = NodeItemKind::Head, .after = std::nullopt}).status ==
                   NodeStatus::Done);
    // It reads, and stores nothing.
    Assert::IsFalse(scene.Ask(scene.Put(Item())).has_value());
    Assert::IsTrue(scene.nodeStore.items.empty());
    Assert::IsFalse(scene.machine.around.isBroken);
    Assert::IsFalse(scene.machine.At(NODE).exitStatus.has_value());
  }

  TEST_METHOD(ReviewAReaderWhosePermissionEndedHoldsNoPlace)
  {
    // As many machines as there are places showed a permission that was good for a minute. It is over, and a machine
    // whose permission is good now gets a place, whatever sessions the others still have.
    constexpr std::uint64_t MINUTE = 60 * SECOND;
    constexpr std::uint8_t FIRST_KEY = 80;
    Scene scene{TestKey(FIRST_KEY)};
    scene.nodeStore.logs[scene.house.identity] = scene.house.events;
    scene.Start();
    scene.Serve(CENTER);
    const auto speakAs = [&scene](const TestKey& _key)
    {
      Held(scene.machine.around.stranger).machineKey = _key;
      Held(scene.machine.around.stranger).isAnotherMachine = true;
    };
    for (std::uint8_t reader = 0; reader < Session::READER_CONNECTIONS_MAX; ++reader)
    {
      const TestKey key(static_cast<std::uint8_t>(FIRST_KEY + reader));
      speakAs(key);
      const auto taken = scene.Answered<Encoding::NodePermitAnswer>(scene.Permit(key, {scene.house.rootKeys[0]}, MINUTE));
      Assert::IsTrue(taken.status == NodeStatus::Done);
    }
    scene.machine.Wait(MINUTE);
    const TestKey owner(99);
    speakAs(owner);
    const auto shown = scene.Ask(scene.Permit(owner, {scene.house.rootKeys[0]}));
    Assert::IsTrue(shown.has_value(), L"machines whose permission ended keep out the one that has a good one");
    Assert::IsTrue(std::get<Encoding::NodePermitAnswer>(Held(shown)).status == NodeStatus::Done);
  }

  TEST_METHOD(ADeviceTakesNothingThatIsAskedOfANode)
  {
    // The center is a device of the household. The laptop asks it what one asks a node, and a machine it does not know
    // makes no session with it at all.
    Scene scene;
    scene.Start();
    const Bytes asked = *Encoding::WritePeerRequest(
      Encoding::PeerBackup{.request = *Encoding::WriteNodeRequest(Encoding::NodeLogRead{.after = std::nullopt})});
    Assert::IsTrue(scene.machine.AskAsStranger(CENTER, asked).outcome != Session::RequestOutcome::Answered);
    Scene other(TestKey(77));
    other.Start();
    Assert::IsFalse(other.machine.ReachAsStranger(CENTER));
  }

  TEST_METHOD(OnlyWhatIsAskedOfANodeIsTakenAtANode)
  {
    using BrokerCore::IsTaken;
    using BrokerCore::Standing;
    const std::vector<Encoding::PeerRequest> others{Encoding::PeerCall{}, Encoding::PeerSync{}, Encoding::PeerKeyAsk{},
                                                    Encoding::PairingCommit{}, Encoding::PairingOpen{}, Encoding::PairingFetch{},
                                                    Encoding::PeerKeyEvents{}, Encoding::PeerAddresses{}, Encoding::PeerLocks{},
                                                    // Without an introduction open, which is how IsTaken is asked here.
                                                    Encoding::IntroductionCommit{}, Encoding::IntroductionOpen{}, Encoding::OutsideDo{},
                                                    Encoding::OutsideFind{}, Encoding::PeerSuspension{}};
    Assert::AreEqual(std::variant_size_v<Encoding::PeerRequest>, others.size() + 1, L"a new message is on no list until it is put on one");
    const auto kinds = {PeerKind::Device, PeerKind::Machine,    PeerKind::Pairing, PeerKind::Reader,
                        PeerKind::Lifted, PeerKind::Introduced, PeerKind::Outside, PeerKind::Switched};
    for (const PeerKind kind : kinds)
    {
      for (const Encoding::PeerRequest& request : others)
      {
        Assert::IsFalse(IsTaken(Standing::Node, kind, request));
      }
      Assert::AreEqual(kind == PeerKind::Machine || kind == PeerKind::Reader, IsTaken(Standing::Node, kind, Encoding::PeerBackup{}));
      Assert::IsFalse(IsTaken(Standing::Device, kind, Encoding::PeerBackup{}));
      Assert::IsFalse(IsTaken(Standing::Joining, kind, Encoding::PeerBackup{}));
    }
  }
};

} // namespace Neuron::BrokerCoreTests
