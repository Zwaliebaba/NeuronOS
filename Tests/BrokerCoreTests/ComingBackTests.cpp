// Tests/BrokerCoreTests/ComingBackTests.cpp
//
// How a machine without an identity finds the storage nodes by what its person wrote down (ADR-131): the number of the
// identity, and each node's address and number. It takes only a node whose keys give the number, shows that it knows
// the identity number without sending it, and holds the name it is told against that number. A wrong number, somebody
// else at the address, and a node that names another identity each end with nothing read and no permission written.
// What follows the permissions is in BackupTests.cpp.
#include "pch.h"
#include "Encoding/PeerMessages.h"
#include "Encoding/RecoveryNumbers.h"
#include "Encoding/ServiceAnswer.h"
#include "Tests/BrokerCoreTests/BackupScene.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <variant>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

/// A backup that is whole on both nodes, and a machine that is to come back from it.
struct Lost : Scene
{
  /// With a stand-in: another machine that the test plays, which stands nowhere yet.
  explicit Lost(bool _hasStandIn = false)
    : Scene(true)
  {
    if (_hasStandIn)
    {
      Stranger& standIn = machine.around.stranger.emplace();
      standIn.machineKey = falseKey;
      standIn.alsoPeers = {{.kind = Session::PeerKind::Machine, .name = newcomer.key.Name()}};
    }
    Start();
    NameBoth();
    Assert::IsTrue(StateAfterTheRun().standing == BackupStanding::Done);
  }

  /// Asks to begin, and says how the search for the nodes ended.
  [[nodiscard]] Encoding::RecoveryState Find(const Encoding::AskBeginRecovery& _request)
  {
    Assert::IsTrue(Done<Encoding::RecoveryBegun>(NEWCOMER, _request).permits.empty());
    return RecoveryAfterFinding();
  }
  /// What the false node was asked, as requests to a storage node.
  [[nodiscard]] std::size_t AskedOfTheStandIn() const
  {
    return Held(machine.around.stranger).arrived.size();
  }

  TestKey falseKey{88};
};

} // namespace

TEST_CLASS(ComingBackTests)
{
public:
  TEST_METHOD(TheNodesAreFoundByWhatWasWrittenDownAndNameTheRootKeys)
  {
    Lost lost;
    const Encoding::AskBeginRecovery request = lost.BeginRequest(lost.house.identity);
    Assert::IsTrue(lost.Find(request).stage == Encoding::RecoveryStage::AwaitingPermits);
    // The same request again has the permissions, and the same ones each time.
    const auto begun = lost.Done<Encoding::RecoveryBegun>(NEWCOMER, request);
    Assert::AreEqual(std::size_t{2}, begun.permits.size());
    Assert::IsTrue(lost.Done<Encoding::RecoveryBegun>(NEWCOMER, request) == begun);
    // Each is for the identity as the node named it, for the node whose keys gave the number, and for this machine.
    const auto permit = Encoding::ReadBackupPermit(begun.permits[0]);
    Assert::IsTrue(permit.has_value());
    Assert::IsTrue(Held(permit).identity == lost.house.identity && Held(permit).node == lost.backup.key.Name() &&
                   Held(permit).reader == lost.newcomer.key.Name());
    Assert::IsTrue(Held(Encoding::ReadBackupPermit(begun.permits[1])).node == lost.checkpoint.key.Name());
    // The root keys that stand, each once though both nodes named them: for whoever holds a signature to place.
    Assert::AreEqual(std::size_t{2}, begun.rootKeys.size());
    for (const TestKey& rootKey : lost.house.rootKeys)
    {
      Assert::AreEqual(std::ptrdiff_t{1}, std::ranges::count(begun.rootKeys, rootKey.Group()));
    }
  }

  TEST_METHOD(TheBackupNodeAloneIsEnough)
  {
    Lost lost;
    Encoding::AskBeginRecovery request = lost.BeginRequest(lost.house.identity);
    request.checkpoint.reset();
    Assert::IsTrue(lost.Find(request).stage == Encoding::RecoveryStage::AwaitingPermits);
    Assert::AreEqual(std::size_t{1}, lost.Done<Encoding::RecoveryBegun>(NEWCOMER, request).permits.size());
  }

  TEST_METHOD(ANumberThatIsNotOfTheNodesKeysFindsNoNode)
  {
    Lost lost;
    // The paper has the two nodes' numbers the wrong way round: at each address the other one answers.
    Encoding::AskBeginRecovery request = lost.BeginRequest(lost.house.identity);
    std::swap(request.backup.number, Held(request.checkpoint).number);
    const Encoding::RecoveryState state = lost.Find(request);
    Assert::IsTrue(state.stage == Encoding::RecoveryStage::Failed && state.trouble == BackupTrouble::NotYourNode);
    Assert::IsTrue(lost.Done<Encoding::RecoveryBegun>(NEWCOMER, lost.BeginRequest(lost.house.identity)).permits.empty());
    // The same request with the paper read right begins again and gets through.
    Assert::IsTrue(lost.RecoveryAfterFinding().stage == Encoding::RecoveryStage::AwaitingPermits);
  }

  TEST_METHOD(SomebodyElseAtTheNodesAddressIsSentNothing)
  {
    Lost lost(true);
    Held(lost.machine.around.stranger).standsAt = BACKUP_NODE;
    const Encoding::RecoveryState state = lost.Find(lost.BeginRequest(lost.house.identity));
    Assert::IsTrue(state.stage == Encoding::RecoveryStage::Failed && state.trouble == BackupTrouble::NotYourNode);
    Assert::AreEqual(std::size_t{0}, lost.AskedOfTheStandIn(), L"a machine that is not the node was sent something");
  }

  TEST_METHOD(AnIdentityNumberTheNodeDoesNotHoldEndsUnanswered)
  {
    Lost lost;
    Hash256 other{};
    other.fill(9);
    const Encoding::RecoveryState state = lost.Find(lost.BeginRequest(other));
    Assert::IsTrue(state.stage == Encoding::RecoveryStage::Failed && state.trouble == BackupTrouble::Refused);
  }

  TEST_METHOD(ANodeThatNamesAnotherIdentityLeadsNowhere)
  {
    // The node itself is false: the paper has the number of its keys, so it is taken for the node. It answers the
    // proof with the name of an identity of its own making, as it would to lead the person into that identity.
    Lost lost(true);
    Stranger& standIn = Held(lost.machine.around.stranger);
    Hash256 other{};
    other.fill(9);
    std::size_t proofCount = 0;
    standIn.answer = [&](const Session::RequestArrived& _arrived) -> std::optional<Bytes>
    {
      const auto request = Encoding::ReadPeerRequest(_arrived.request);
      const auto* backup = request ? std::get_if<Encoding::PeerBackup>(&*request) : nullptr;
      const auto asked =
        backup != nullptr ? Encoding::ReadNodeRequest(backup->request) : std::unexpected(Encoding::EncodingFault::Truncated);
      if (!asked || !std::holds_alternative<Encoding::NodeShowProof>(*asked))
      {
        return std::nullopt;
      }
      ++proofCount;
      return *Encoding::WritePeerAnswer(Encoding::PeerBackupAnswer{
        .answer = *Encoding::WriteNodeAnswer(Encoding::NodeProofAnswer{.identity = other, .rootKeys = {lost.falseKey.Group()}})});
    };
    standIn.standsAt = BACKUP_NODE;
    Encoding::AskBeginRecovery request = lost.BeginRequest(lost.house.identity);
    request.backup.number = Encoding::NodeNumberOf(lost.falseKey.Name());
    const Encoding::RecoveryState state = lost.Find(request);
    Assert::AreEqual(std::size_t{1}, proofCount, L"the false node was not asked, so this shows nothing");
    Assert::IsTrue(state.stage == Encoding::RecoveryStage::Failed && state.trouble == BackupTrouble::NotYourNode);
    Assert::AreEqual(std::size_t{1}, lost.AskedOfTheStandIn(), L"it was asked more after it named another identity");
    // And no permission was written for it, with the name it gave or with any.
    Assert::IsTrue(lost.AskDesk(NEWCOMER, Encoding::AskReadBackup{.permits = {{.permit = {1}, .signatures = {1}}}}).outcome ==
                   Outcome::Rejected);
  }

  TEST_METHOD(TwoNodesThatNameTwoIdentitiesLeadNowhere)
  {
    // The checkpoint is false and holds the number's identity under another name: it can't, since the number is of
    // the name. So it names another, and the two do not agree.
    Lost lost(true);
    Stranger& standIn = Held(lost.machine.around.stranger);
    standIn.answer = [&](const Session::RequestArrived&) -> std::optional<Bytes>
    {
      Hash256 other{};
      other.fill(9);
      return *Encoding::WritePeerAnswer(
        Encoding::PeerBackupAnswer{.answer = *Encoding::WriteNodeAnswer(Encoding::NodeProofAnswer{.identity = other, .rootKeys = {}})});
    };
    standIn.standsAt = CHECKPOINT_NODE;
    Encoding::AskBeginRecovery request = lost.BeginRequest(lost.house.identity);
    Held(request.checkpoint).number = Encoding::NodeNumberOf(lost.falseKey.Name());
    const Encoding::RecoveryState state = lost.Find(request);
    Assert::IsTrue(state.stage == Encoding::RecoveryStage::Failed && state.trouble == BackupTrouble::NotYourNode);
    Assert::IsTrue(state.troubleAt == NodeRole::Checkpoint, L"the state does not say that it was the checkpoint");
  }

  TEST_METHOD(ANodeThatDoesNotAnswerIsUnreachableAndTwoNodesAtOnePlaceAreRefused)
  {
    Lost lost;
    Encoding::AskBeginRecovery request = lost.BeginRequest(lost.house.identity);
    // One address for both, or one number for both: the checkpoint is somewhere else, or it says nothing.
    Encoding::AskBeginRecovery same = request;
    Held(same.checkpoint).address = same.backup.address;
    Assert::IsTrue(lost.AskDesk(NEWCOMER, same).outcome == Outcome::Rejected);
    same = request;
    Held(same.checkpoint).number = same.backup.number;
    Assert::IsTrue(lost.AskDesk(NEWCOMER, same).outcome == Outcome::Rejected);

    lost.machine.At(BACKUP_NODE).isUnplugged = true;
    const Encoding::RecoveryState state = lost.Find(request);
    Assert::IsTrue(state.stage == Encoding::RecoveryStage::Failed && state.trouble == BackupTrouble::Unreachable);
    Assert::IsTrue(state.troubleAt == NodeRole::Backup, L"the state does not say which node was not reached");
  }

  TEST_METHOD(ARecoveryThePersonStopsLeavesTheMachineFreeAndBeginsAgain)
  {
    Lost lost;
    const Encoding::AskBeginRecovery request = lost.BeginRequest(lost.house.identity);
    // Stopped while it waits for the root key: until then the machine does nothing else, and after it everything.
    Assert::IsTrue(lost.Find(request).stage == Encoding::RecoveryStage::AwaitingPermits);
    Assert::IsTrue(lost.AskDesk(NEWCOMER, Encoding::AskOpenIntroduction{}).outcome == Outcome::Busy);
    Assert::IsTrue(lost.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskStopRecovery{}) == Encoding::RecoveryState{});
    Assert::IsTrue(lost.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{}) == Encoding::RecoveryState{});
    // Stopping what is not there is no fault.
    Assert::IsTrue(lost.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskStopRecovery{}) == Encoding::RecoveryState{});

    // Stopped while a node that is not there is looked for: the answer that comes late finds no attempt.
    lost.machine.At(CHECKPOINT_NODE).isUnplugged = true;
    Assert::IsTrue(lost.Done<Encoding::RecoveryBegun>(NEWCOMER, request).permits.empty());
    lost.Wait(SECOND);
    Assert::IsTrue(lost.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{}).stage ==
                   Encoding::RecoveryStage::FindingNodes);
    Assert::IsTrue(lost.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskStopRecovery{}) == Encoding::RecoveryState{});
    lost.Wait(60 * SECOND);
    Assert::IsTrue(lost.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecoveryState{}) == Encoding::RecoveryState{},
                   L"a search that was stopped ended in something");
    lost.machine.At(CHECKPOINT_NODE).isUnplugged = false;

    // Stopped while the nodes are read, and begun anew: it comes all the way to the event the root key signs.
    lost.BeginRecovery(lost.house.rootKeys[0], lost.house.identity);
    Assert::IsTrue(lost.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskStopRecovery{}) == Encoding::RecoveryState{});
    lost.BeginRecovery(lost.house.rootKeys[0], lost.house.identity);
    Assert::IsTrue(lost.RecoveryAfterReading().stage == Encoding::RecoveryStage::AwaitingSignature);
    // And stopped there, with the event unsigned, the machine is free for what it did not do meanwhile.
    Assert::IsTrue(lost.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskStopRecovery{}) == Encoding::RecoveryState{});
    Assert::IsTrue(lost.AskDesk(NEWCOMER, Encoding::AskOpenIntroduction{}).outcome != Outcome::Busy,
                   L"a stopped recovery holds the machine");
    // A device has nothing of the kind to stop.
    Assert::IsTrue(lost.AskDesk(CENTER, Encoding::AskStopRecovery{}).outcome == Outcome::Rejected);
    Assert::IsFalse(lost.machine.around.isBroken);
  }

  TEST_METHOD(AMachineThatStoresForOthersSaysWhyItDoesNotComeBack)
  {
    Lost lost;
    const OwnerAnswer answer = lost.AskDesk(BACKUP_NODE, lost.BeginRequest(lost.house.identity));
    Assert::IsTrue(answer.outcome == Outcome::Rejected &&
                   answer.detail == static_cast<std::uint32_t>(Encoding::ServiceDetail::ServesMachines));
  }
};

} // namespace Neuron::BrokerCoreTests
