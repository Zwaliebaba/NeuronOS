// Tests/SystemTests/RecoveryTests.cpp
//
// Coming back from the loss of every device (ADR-083), with whole installations: the demonstrator's two devices, two
// storage nodes and a machine that is no device yet. Every object store, gate and broker runs as its own main runs it.
//
// Nothing in an installation asks a broker for the person yet, and the fixture's boxes (ADR-076) are read once, at a
// start, by a broker that has an identity. So at the machines where the person is asked more than once, a stand-in for
// the screen runs in the runtime's place: the launcher starts it as the runtime, and it hands the broker what this test
// asks. The center runs its real runtime until the demonstrator has done its work, and the stand-in after that.
#include "pch.h"
#include "Tests/SystemTests/Homes.h"

#include "BrokerCore/MachineSigner.h"
#include "Crypto/SigningKey.h"
#include "Encoding/BackupDesk.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/Keys.h"
#include "Encoding/LauncherRecords.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/RecoveryKeyLocks.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Encoding/StoreRecord.h"
#include "Ipc/ChannelLink.h"
#include "Tools/FixtureCore/FixtureKeys.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <deque>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SystemTests
{
namespace
{

/// The household: the demonstrator has run, the center has named both nodes and backed up to them.
struct Household
{
  Homes homes{1};

  [[nodiscard]] Encoding::NamedNode Named(At _node, Encoding::NodeRole _role) const
  {
    return {.keys = homes.MachineKeysOf(_node), .address = AddressOf(_node), .role = _role};
  }

  void BackUp()
  {
    for (const At node : {At::BackupNode, At::CheckpointNode})
    {
      homes.Launch(node);
      homes.RequireSaid(node, "no device of anyone's yet", 60 * SECOND);
    }
    homes.Launch(At::Center);
    homes.Launch(At::Edge);
    homes.RequireSaid(At::Edge, "program 1 ended with status 0", 200 * SECOND);
    homes.Stop(At::Center);

    // The people who run the nodes let the center use them, and the person at the center names them.
    const Encoding::KeyGroup center = homes.DeviceKeysOf(At::Center);
    for (const At node : {At::BackupNode, At::CheckpointNode})
    {
      static_cast<void>(homes.Done<Encoding::ServingChanged>(
        node,
        Encoding::AskServeMachine{{.keys = center,
                                   .holding = Fixture().names.identity,
                                   .right = node == At::BackupNode ? Encoding::MachineRight::Store : Encoding::MachineRight::Checkpoint,
                                   .roomBytes = std::uint64_t{64} << 20u,
                                   .untilNanoseconds = 0}}));
    }
    homes.PutScreen(At::Center);
    homes.Launch(At::Center);
    static_cast<void>(
      homes.Done<Encoding::NodesChanged>(At::Center, Encoding::AskNameNode{Named(At::CheckpointNode, Encoding::NodeRole::Checkpoint)}));
    static_cast<void>(
      homes.Done<Encoding::NodesChanged>(At::Center, Encoding::AskNameNode{Named(At::BackupNode, Encoding::NodeRole::Backup)}));
    static_cast<void>(homes.Ask(At::Center, Encoding::AskBackUpNow{}));
    Encoding::BackupState state = homes.Done<Encoding::BackupState>(At::Center, Encoding::AskBackupState{});
    for (int attempt = 0; attempt < 600 && state.doneGeneration == 0 && state.trouble == Encoding::BackupTrouble::None; ++attempt)
    {
      homes.Wait(SECOND / 2);
      state = homes.Done<Encoding::BackupState>(At::Center, Encoding::AskBackupState{});
    }
    if (state.doneGeneration == 0)
    {
      homes.Fail(std::format("the center did not back up: trouble {}", static_cast<unsigned>(state.trouble)));
    }
  }

  /// The newcomer reads the nodes with the root key's word and becomes a device. What it says of the backup, once it
  /// has judged it.
  [[nodiscard]] Encoding::RecoveryState ComeBack()
  {
    homes.Launch(At::Newcomer);
    homes.RequireSaid(At::Newcomer, "no device of anyone's yet", 60 * SECOND);
    const auto rootKey = FixtureCore::RootKeyName(FIXTURE_SEED, FixtureCore::FixtureRootKey::One);
    const auto begun = homes.Done<Encoding::RecoveryBegun>(
      At::Newcomer, Encoding::AskBeginRecovery{.identity = Fixture().names.identity,
                                               .rootKey = *rootKey,
                                               .backup = Named(At::BackupNode, Encoding::NodeRole::Backup),
                                               .checkpoint = Named(At::CheckpointNode, Encoding::NodeRole::Checkpoint)});
    Encoding::AskReadBackup read;
    for (const Bytes& permit : begun.permits)
    {
      read.permits.push_back({.permit = permit, .signatures = RootSignature(Encoding::NameOfBackupPermit(permit))});
    }
    Encoding::RecoveryState state = homes.Done<Encoding::RecoveryState>(At::Newcomer, read);
    for (int attempt = 0; attempt < 600 && state.stage == Encoding::RecoveryStage::Reading; ++attempt)
    {
      homes.Wait(SECOND / 2);
      state = homes.Done<Encoding::RecoveryState>(At::Newcomer, Encoding::AskRecoveryState{});
    }
    if (state.stage != Encoding::RecoveryStage::AwaitingSignature)
    {
      homes.Fail(std::format("the nodes' log was not read and judged: stage {}, trouble {}", static_cast<unsigned>(state.stage),
                             static_cast<unsigned>(state.trouble)));
    }
    const Hash256 device = Crypto::HashOf(Crypto::HashKind::KeyEvent, state.addDevice);
    static_cast<void>(homes.Ask(At::Newcomer, Encoding::AskRecover{{.record = state.addDevice, .signatures = RootSignature(device)}}));
    homes.RequireSaid(At::Newcomer, "Every service is started again", 120 * SECOND);

    state = homes.Done<Encoding::RecoveryState>(At::Newcomer, Encoding::AskRecoveryState{});
    for (int attempt = 0; attempt < 600 && state.verdict == Encoding::BackupVerdict::NotYet; ++attempt)
    {
      homes.Wait(SECOND);
      state = homes.Done<Encoding::RecoveryState>(At::Newcomer, Encoding::AskRecoveryState{});
    }
    if (state.verdict == Encoding::BackupVerdict::NotYet)
    {
      homes.Fail("the backup was not judged");
    }
    return state;
  }
};

} // namespace

TEST_CLASS(RecoveryTests)
{
public:
  TEST_METHOD(EverythingComesBackFromOneRootKeyAndTheNodes)
  {
    Household household;
    household.BackUp();
    Homes& homes = household.homes;
    const std::set<Hash256> held = homes.ChangesAt(At::Center);
    Assert::IsTrue(held.size() >= 2, L"the center held nothing to lose");

    // Both devices are lost, and with them every key but the root key.
    homes.Lose(At::Center);
    homes.Lose(At::Edge);

    const Encoding::RecoveryState state = household.ComeBack();
    if (state.verdict != Encoding::BackupVerdict::Verified || state.isReadOnly)
    {
      homes.Fail(std::format("the backup was not found whole: verdict {}", static_cast<unsigned>(state.verdict)));
    }
    // Every change the center held is at the new device, which no device ever spoke to.
    const std::set<Hash256> back = homes.ChangesAt(At::Newcomer);
    std::size_t missingCount = 0;
    for (const Hash256& change : held)
    {
      missingCount += back.contains(change) ? 0 : 1;
    }
    if (missingCount != 0)
    {
      homes.Fail(std::format("{} of {} changes did not come back", missingCount, held.size()));
    }
    Assert::IsTrue(homes.KeptAt(At::Newcomer, Encoding::KEPT_DEVICE_KEYS).has_value(), L"the machine has no device keys");

    // The app's content was encrypted for the two devices that are lost, and for the recovery key. Its private half
    // came back locked: the new device opens nothing with it until the person gives the secret of a root key.
    Assert::IsTrue(homes.KeptAt(At::Newcomer, Encoding::KEPT_RECOVERY_KEY_LOCKS).has_value(), L"the locked recovery key did not come back");
    const Encoding::FindEpoch find{.object = Fixture().names.app, .epoch = Fixture().names.appEpoch};
    if (homes.AskAsRuntime(At::Newcomer, find).outcome == PCode::Outcome::Done)
    {
      homes.Fail("the new device opened what was encrypted for the lost devices without the recovery key");
    }
    const auto rootKey = FixtureCore::RootKeyName(FIXTURE_SEED, FixtureCore::FixtureRootKey::One);
    const auto secretOf = [](std::string_view _purpose)
    {
      const Hash256 secret = FixtureCore::FixtureSecret(FIXTURE_SEED, _purpose);
      return Bytes(secret.begin(), secret.end());
    };
    Encoding::AskUnlockRecoveryKey unlock{
      .rootKey = *rootKey, .kind = Encoding::LockSecretKind::StandIn, .secret = secretOf(FixtureCore::LOCK_SECRET_OF_ROOT_KEY_TWO)};
    if (homes.Ask(At::Newcomer, unlock).outcome == PCode::Outcome::Done)
    {
      homes.Fail("the secret of the other root key opened the lock");
    }
    unlock.secret = secretOf(FixtureCore::LOCK_SECRET_OF_ROOT_KEY_ONE);
    if (!homes.Done<Encoding::RecoveryKeyState>(At::Newcomer, unlock).isOpen)
    {
      homes.Fail("the recovery key did not open");
    }
    const Encoding::RuntimeToBrokerAnswer found = homes.AskAsRuntime(At::Newcomer, find);
    const auto* epoch =
      found.outcome == PCode::Outcome::Done && found.results ? std::get_if<Encoding::EpochFound>(&*found.results) : nullptr;
    if (epoch == nullptr)
    {
      homes.Fail(std::format("the recovery key did not open the app's epoch: outcome {}, detail {}", static_cast<unsigned>(found.outcome),
                             found.detail));
    }
    const Hash256 appKey = FixtureCore::FixtureSecret(FIXTURE_SEED, "app epoch key");
    Assert::IsTrue(std::ranges::equal(epoch->key, appKey), L"the epoch opened with another key");

    // The device wrapped the key for itself. Shut again, the recovery key is not needed for this epoch any more.
    static_cast<void>(homes.Done<Encoding::RecoveryKeyState>(At::Newcomer, Encoding::AskForgetRecoveryKey{}));
    homes.Stop(At::Newcomer);
    homes.Launch(At::Newcomer);
    Assert::IsFalse(homes.Done<Encoding::RecoveryKeyState>(At::Newcomer, Encoding::AskRecoveryKeyState{}).isOpen);
    if (homes.AskAsRuntime(At::Newcomer, find).outcome != PCode::Outcome::Done)
    {
      homes.Fail("the epoch did not open with the device's own key after a start");
    }
  }

  TEST_METHOD(WithoutTheCheckpointNodeTheBackupStaysUnknownAndReadOnly)
  {
    Household household;
    household.BackUp();
    Homes& homes = household.homes;
    homes.Lose(At::Center);
    homes.Lose(At::Edge);
    homes.Lose(At::CheckpointNode);

    const Encoding::RecoveryState state = household.ComeBack();
    Assert::IsTrue(state.verdict == Encoding::BackupVerdict::Unknown, L"a backup no checkpoint speaks for was not left unknown");
    Assert::IsTrue(state.isReadOnly, L"the device does not only read");
  }
};

} // namespace Neuron::SystemTests
