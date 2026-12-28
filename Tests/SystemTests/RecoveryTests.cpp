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
#include "Encoding/KeyEvent.h"
#include "Encoding/Keys.h"
#include "Encoding/LauncherRecords.h"
#include "Encoding/Manifest.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/RecoveryKeyLocks.h"
#include "Encoding/RecoveryNote.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Encoding/StoreRecord.h"
#include "Ipc/ChannelLink.h"
#include "Tools/FixtureCore/FixtureKeys.h"
#include "Tools/FixtureCore/OwnerBox.h"
#include "Tools/FixtureCore/StandInProgram.h"
#include "Tools/FixtureCore/StandInScript.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <deque>
#include <format>
#include <functional>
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
  explicit Household(const FixtureCore::FixtureState& _fixture = Fixture(), const StoreRules& _stores = {})
    : homes(1, _fixture, _stores)
  {
  }

  Homes homes;
  bool isNewcomerStarted = false;

  [[nodiscard]] Encoding::NamedNode Named(At _node, Encoding::NodeRole _role) const
  {
    return {.keys = homes.MachineKeysOf(_node), .address = AddressOf(_node), .role = _role};
  }

  /// With `_betweenRuns`: what happens to the center while it is stopped, after the demonstrator and before the backup.
  void BackUp(const std::function<void(Homes&)>& _betweenRuns = {})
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
    if (_betweenRuns)
    {
      _betweenRuns(homes);
    }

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

  /// The center backs up once more, and the nodes hold what it holds now.
  void BackUpAgain()
  {
    const std::uint64_t before = homes.Done<Encoding::BackupState>(At::Center, Encoding::AskBackupState{}).doneGeneration;
    static_cast<void>(homes.Ask(At::Center, Encoding::AskBackUpNow{}));
    Encoding::BackupState state = homes.Done<Encoding::BackupState>(At::Center, Encoding::AskBackupState{});
    for (int attempt = 0; attempt < 600 && state.doneGeneration == before; ++attempt)
    {
      homes.Wait(SECOND / 2);
      if (state.standing != Encoding::BackupStanding::Running)
      {
        static_cast<void>(homes.Ask(At::Center, Encoding::AskBackUpNow{})); // a failed one is tried again, as a person would
      }
      state = homes.Done<Encoding::BackupState>(At::Center, Encoding::AskBackupState{});
    }
    if (state.doneGeneration == before)
    {
      homes.Fail(std::format("the center did not back up again: standing {}, trouble {}", static_cast<unsigned>(state.standing),
                             static_cast<unsigned>(state.trouble)));
    }
  }

  /// What the person wrote down: the number of the identity, and each node's address and number (ADR-131).
  [[nodiscard]] Encoding::AskBeginRecovery WrittenDown(bool _hasCheckpoint) const
  {
    const auto sought = [this](At _place)
    {
      const Encoding::NamedNode named = Named(_place, Encoding::NodeRole::Backup);
      return Encoding::SoughtNode{.address = named.address,
                                  .number = Encoding::NodeNumberOf(Encoding::NameOf(named.keys).value_or(Hash256{}))};
    };
    return {.identity = Encoding::IdentityNumberOf(Fixture().names.identity),
            .backup = sought(At::BackupNode),
            .checkpoint = _hasCheckpoint ? std::optional(sought(At::CheckpointNode)) : std::nullopt};
  }
  /// The empty machine is switched on, once.
  void StartNewcomer()
  {
    if (!isNewcomerStarted)
    {
      isNewcomerStarted = true;
      homes.Launch(At::Newcomer);
      homes.RequireSaid(At::Newcomer, "no device of anyone's yet", 60 * SECOND);
    }
  }
  /// Begins, and says how the search for the nodes ended.
  [[nodiscard]] Encoding::RecoveryState Find(const Encoding::AskBeginRecovery& _request)
  {
    StartNewcomer();
    static_cast<void>(homes.Done<Encoding::RecoveryBegun>(At::Newcomer, _request));
    Encoding::RecoveryState state = homes.Done<Encoding::RecoveryState>(At::Newcomer, Encoding::AskRecoveryState{});
    for (int attempt = 0; attempt < 240 && state.stage == Encoding::RecoveryStage::FindingNodes; ++attempt)
    {
      homes.Wait(SECOND / 2);
      state = homes.Done<Encoding::RecoveryState>(At::Newcomer, Encoding::AskRecoveryState{});
    }
    return state;
  }

  /// The newcomer finds the nodes by what was written down, reads them with the root key's word and becomes a device.
  /// What it says of the backup, once it has judged it.
  /// The root key that signs is the fixture's first, or the one a test names after a switch.
  [[nodiscard]] Encoding::RecoveryState ComeBack(bool _hasCheckpoint = true,
                                                 const std::function<Bytes(const Hash256&)>& _sign = RootSignature)
  {
    StartNewcomer();
    const Encoding::AskBeginRecovery request = WrittenDown(_hasCheckpoint);
    const Encoding::RecoveryState found = Find(request);
    if (found.stage != Encoding::RecoveryStage::AwaitingPermits)
    {
      homes.Fail(std::format("the nodes were not found by their numbers: stage {}, trouble {}", static_cast<unsigned>(found.stage),
                             static_cast<unsigned>(found.trouble)));
    }
    const auto begun = homes.Done<Encoding::RecoveryBegun>(At::Newcomer, request);
    Encoding::AskReadBackup read;
    for (const Bytes& permit : begun.permits)
    {
      read.permits.push_back({.permit = permit, .signatures = _sign(Encoding::NameOfBackupPermit(permit))});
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
    static_cast<void>(homes.Ask(At::Newcomer, Encoding::AskRecover{{.record = state.addDevice, .signatures = _sign(device)}}));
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

/// The demonstrator, whose ledger is an object of which each version is the whole value, as an app's own object is.
[[nodiscard]] const FixtureCore::FixtureState& FixtureWithAWholeLedger()
{
  static const FixtureCore::FixtureState STATE = []
  {
    const DemonstratorComponents& components = Demonstrator();
    FixtureCore::FixtureInput input;
    input.seed = FIXTURE_SEED;
    input.issuedAtSeconds = 1'800'000'000;
    input.mergeComponent = components.tally;
    input.centralComponent = components.ledger;
    input.callerComponent = components.caller;
    input.isCentralWhole = true;
    const auto built = FixtureCore::BuildFixture(input);
    Assert::IsTrue(built.has_value(), L"the fixture must build");
    return built ? *built : FixtureCore::FixtureState{};
  }();
  return STATE;
}

/// The versions of an object that a machine holds, in the order of the numbers they were signed under, each with the
/// chunks it names.
[[nodiscard]] std::vector<std::pair<Hash256, std::vector<Hash256>>> VersionsAt(const Homes& _homes, At _at, const Hash256& _object)
{
  std::map<Hash256, std::vector<Hash256>> chunksOf; // by manifest. One of these is a single piece.
  std::map<std::uint64_t, std::pair<Hash256, Hash256>> written;
  for (const Bytes& bytes : _homes.StoreRecordsOf(_at))
  {
    const auto record = Encoding::ReadStoreRecord(bytes);
    const auto* piece = record ? std::get_if<Encoding::ItemPiece>(&*record) : nullptr;
    const auto manifest = piece != nullptr && piece->kind == Encoding::ItemKind::Manifest ? Encoding::ReadManifest(piece->bytes)
                                                                                          : std::unexpected(Encoding::EncodingFault{});
    if (manifest)
    {
      std::vector<Hash256>& chunks = chunksOf[Encoding::NameOfItem(Encoding::ItemKind::Manifest, piece->bytes)];
      chunks.clear();
      for (const Encoding::ManifestChunk& chunk : manifest->chunks)
      {
        chunks.push_back(chunk.address);
      }
    }
  }
  for (const Encoding::StoreEntry& entry : _homes.EntriesAt(_at))
  {
    const auto* held = std::get_if<Encoding::ChangeEntry>(&entry);
    const auto change = held != nullptr ? Encoding::ReadChange(held->change) : std::unexpected(Encoding::EncodingFault{});
    const auto* write = change ? std::get_if<Encoding::WriteObject>(&change->body) : nullptr;
    if (write != nullptr && write->object == _object)
    {
      written[change->place.number] = {Crypto::HashOf(Crypto::HashKind::Change, held->change), write->manifest};
    }
  }
  std::vector<std::pair<Hash256, std::vector<Hash256>>> versions;
  versions.reserve(written.size());
  for (const auto& [number, version] : written)
  {
    versions.emplace_back(version.first, chunksOf[version.second]);
  }
  return versions;
}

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

    // P48 (ADR-129). The lost devices are removed, and the new device is the center's heir. The center's chain holds
    // the manifest of its backup, which no store keeps an item for, and the heir's start is above it all the same.
    const FixtureCore::FixtureNames& names = Fixture().names;
    const auto rootKey = FixtureCore::RootKeyName(FIXTURE_SEED, FixtureCore::FixtureRootKey::One);
    const auto remove = [&homes, &rootKey](const Hash256& _device, bool _isInherited)
    {
      const auto prepared = homes.DoneAtIdentityDesk<Encoding::EventPrepared>(
        At::Newcomer, Encoding::AskPrepare{.rootKey = *rootKey,
                                           .wish = Encoding::RemoveWish{.device = _device, .isInherited = _isInherited, .keeps = {}}});
      const auto submitted = homes.DoneAtIdentityDesk<Encoding::EventSubmitted>(
        At::Newcomer, Encoding::AskSubmit{{.record = prepared.event,
                                           .signatures = RootSignature(Crypto::HashOf(Crypto::HashKind::KeyEvent, prepared.event))}});
      if (submitted.verdict != Encoding::RecordVerdict::Taken || !submitted.counts)
      {
        homes.Fail("the removal of a lost device was not taken");
      }
      return std::get<Encoding::RemoveDevice>(Encoding::ReadKeyEvent(prepared.event)->body);
    };
    const Encoding::RemoveDevice removed = remove(names.centerDevice, true);
    std::uint64_t manifestNumber = 0;
    std::uint64_t lastWriteNumber = 0;
    Hash256 head = names.centralObject;
    for (const Encoding::StoreEntry& entry : homes.EntriesAt(At::Newcomer))
    {
      if (const auto* link = std::get_if<Encoding::ChainLinkEntry>(&entry))
      {
        const bool isManifest = link->device == names.centerDevice && link->link.kind == Encoding::LinkKind::BackupManifest;
        manifestNumber = isManifest ? std::max(manifestNumber, link->link.number) : manifestNumber;
      }
      else if (const auto* stored = std::get_if<Encoding::ChangeEntry>(&entry))
      {
        const auto change = Encoding::ReadChange(stored->change);
        const auto* write = change ? std::get_if<Encoding::WriteObject>(&change->body) : nullptr;
        if (write != nullptr && write->object == names.centralObject && change->place.number > lastWriteNumber)
        {
          lastWriteNumber = change->place.number;
          head = Crypto::HashOf(Crypto::HashKind::Change, stored->change);
        }
      }
    }
    if (!removed.heir || manifestNumber == 0 || removed.heir->start.number < manifestNumber || removed.heir->start != removed.cut)
    {
      homes.Fail(std::format("the heir starts at {} of the lost device's chain, whose backup is at {} and whose cut is at {}",
                             removed.heir ? removed.heir->start.number : 0, manifestNumber, removed.cut.number));
    }
    Logger::WriteMessage(std::format("the heir starts at link {} of the lost center's chain; its backup's manifest is link {} and its last "
                                     "write to the object it decided is link {}\n",
                                     removed.heir->start.number, manifestNumber, lastWriteNumber)
                           .c_str());
    static_cast<void>(remove(names.edgeDevice, false));

    // And it writes on in the object that the lost center decided, after the last of the center's writes.
    const auto written = homes.AskAsRuntime(At::Newcomer, Encoding::CommitVersion{.object = names.centralObject,
                                                                                  .follows = {head},
                                                                                  .delegation = {},
                                                                                  .intent = {},
                                                                                  .objectType = FixtureCore::OBJECT_TYPE_CENTRAL,
                                                                                  .contentVersion = 1,
                                                                                  .chunks = {},
                                                                                  .served = {},
                                                                                  .kept = {}});
    if (written.outcome != PCode::Outcome::Done)
    {
      homes.Fail(std::format("the heir's write after change {} of the center was refused: outcome {}, detail {}", lastWriteNumber,
                             static_cast<unsigned>(written.outcome), written.detail));
    }

    // The app's content was encrypted for the two devices that are lost, and for the recovery key. Its private half
    // came back locked: the new device opens nothing with it until the person gives the secret of a root key.
    // The locks came with the center's backup, named by its manifest, and are kept with the verdict (ADR-137). None
    // is the new device's own before it opened.
    const auto noteBytes = homes.KeptAt(At::Newcomer, Encoding::KEPT_RECOVERY_NOTE);
    const auto note = noteBytes ? Encoding::ReadRecoveryNote(*noteBytes) : std::unexpected(Encoding::EncodingFault::Truncated);
    Assert::IsTrue(note && !note->locks.empty(), L"the locked recovery key did not come back with a backup");
    Assert::IsFalse(homes.KeptAt(At::Newcomer, Encoding::KEPT_RECOVERY_KEY_LOCKS).has_value(),
                    L"a lock that never opened is the device's own");
    const Encoding::FindEpoch find{.object = Fixture().names.app, .epoch = Fixture().names.appEpoch};
    if (homes.AskAsRuntime(At::Newcomer, find).outcome == PCode::Outcome::Done)
    {
      homes.Fail("the new device opened what was encrypted for the lost devices without the recovery key");
    }
    const auto secretOf = [](std::string_view _purpose)
    {
      const Hash256 secret = FixtureCore::FixtureSecret(FIXTURE_SEED, _purpose);
      return Bytes(secret.begin(), secret.end());
    };
    // The device counted at its start what it has no key of (ADR-137): the app's epoch is among it, and is named.
    // Asked until it says so: what the restore brought after the device's start is counted at the next look.
    const auto counted = [&homes](std::string_view _what, const auto& _isSo)
    {
      Encoding::RecoveryKeyState shown = homes.Done<Encoding::RecoveryKeyState>(At::Newcomer, Encoding::AskRecoveryKeyState{});
      for (int attempt = 0; attempt < 600 && !(shown.areEpochsCounted && !shown.isLookingAtEpochs && _isSo(shown)); ++attempt)
      {
        homes.Wait(SECOND / 2);
        shown = homes.Done<Encoding::RecoveryKeyState>(At::Newcomer, Encoding::AskRecoveryKeyState{});
      }
      if (!(shown.areEpochsCounted && !shown.isLookingAtEpochs && _isSo(shown)))
      {
        homes.Fail(std::format("{}: {} epochs are counted as left", _what, shown.epochsLeftCount));
      }
    };
    counted("the app's epoch is not named among what the device has no key of", [](const Encoding::RecoveryKeyState& _shown)
            { return std::ranges::contains(_shown.epochsLeft, Fixture().names.appEpoch, &Encoding::EpochLeft::epoch); });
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
    Assert::IsTrue(homes.KeptAt(At::Newcomer, Encoding::KEPT_RECOVERY_KEY_LOCKS).has_value(), L"the lock that opened was not kept");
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

    // And every other epoch that was wrapped for the lost devices alone, which nobody asked for: none is left.
    counted("the open recovery key did not wrap every epoch for the device",
            [](const Encoding::RecoveryKeyState& _shown) { return _shown.epochsLeftCount == 0; });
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

  // The two-machine test (Design/Demonstrator.md): the same, with the program its package puts in the runtime's place.
  TEST_METHOD(OldVersionsThatWentBeforeTheBackupAreCountedAndTheBackupIsVerified)
  {
    // The center let the ledger's old versions go, as it will after 90 days (ADR-130), and then made its backup. Every
    // store here lets old versions go; none is 90 days old, so the test writes the record that says it.
    Household household(FixtureWithAWholeLedger(), {.history = {.isDroppingOn = true}, .days = {}});
    const Hash256 ledger = FixtureWithAWholeLedger().names.centralObject;
    const LedgerVersions had = BackUpWithoutOldVersions(household);
    const std::set<Hash256>& gone = had.gone;
    Homes& homes = household.homes;
    homes.Lose(At::Center);
    homes.Lose(At::Edge);

    const Encoding::RecoveryState state = household.ComeBack();
    if (state.verdict != Encoding::BackupVerdict::Verified || state.isReadOnly || state.withoutContentCount != gone.size())
    {
      homes.Fail(std::format("the backup came back with verdict {} and {} old versions without content, and {} were let go",
                             static_cast<unsigned>(state.verdict), state.withoutContentCount, gone.size()));
    }
    // The new device has the whole history of the ledger, and noted of which versions it has no content.
    Assert::IsTrue(VersionsAt(homes, At::Newcomer, ledger) == had.versions);
    std::set<Hash256> noted;
    for (const Encoding::StoreEntry& entry : homes.EntriesAt(At::Newcomer))
    {
      if (const auto* notes = std::get_if<Encoding::VersionNotesEntry>(&entry))
      {
        for (const Encoding::VersionNote& note : notes->notes)
        {
          Assert::IsTrue(note.kind != Encoding::VersionNoteKind::GivenUp, L"the new device let something go by itself");
          if (note.kind == Encoding::VersionNoteKind::WithoutContent)
          {
            noted.insert(note.version);
          }
        }
      }
    }
    Assert::IsTrue(noted == gone);
  }

  TEST_METHOD(OldVersionsThatTheCenterDidNotLetGoAreMissedAlsoWhereOldVersionsGo)
  {
    // The nodes lack the same chunks, and the center noted nothing of them: they were lost. So its backup says that it
    // held these versions, and no node's word makes them old ones that went.
    Household household(FixtureWithAWholeLedger(), {.history = {.isDroppingOn = true}, .days = {}});
    static_cast<void>(BackUpWithoutOldVersions(household, false));
    household.homes.Lose(At::Center);
    household.homes.Lose(At::Edge);
    const Encoding::RecoveryState state = household.ComeBack();
    if (state.verdict != Encoding::BackupVerdict::Incomplete || !state.isReadOnly || state.withoutContentCount != 0)
    {
      household.homes.Fail(std::format("the backup came back with verdict {} and {} old versions without content",
                                       static_cast<unsigned>(state.verdict), state.withoutContentCount));
    }
  }

  TEST_METHOD(WhileNothingIsDroppedABackupWithoutOldVersionsIsIncomplete)
  {
    // The same backup, where no device lets old versions go: then somebody took them out of it, and the person is told
    // that a part is gone.
    Household household(FixtureWithAWholeLedger());
    static_cast<void>(BackUpWithoutOldVersions(household));
    household.homes.Lose(At::Center);
    household.homes.Lose(At::Edge);
    const Encoding::RecoveryState state = household.ComeBack();
    if (state.verdict != Encoding::BackupVerdict::Incomplete || !state.isReadOnly || state.withoutContentCount != 0)
    {
      household.homes.Fail(std::format("the backup came back with verdict {} and {} old versions without content",
                                       static_cast<unsigned>(state.verdict), state.withoutContentCount));
    }
  }

  TEST_METHOD(TheTwoMachinePackagesStandInBacksUpAndRecovers)
  {
    Homes homes{1};
    homes.Launch(At::Center);
    homes.Launch(At::Edge);
    homes.RequireSaid(At::Edge, "program 1 ended with status 0", 200 * SECOND);
    homes.Stop(At::Edge);
    homes.Stop(At::Center);
    // One more write of the edge's, as the test's part "write" makes it.
    Assert::IsTrue(homes.JoinedStepAt(At::Edge, FixtureCore::JoinedStep::StartCaller), L"the edge could not start the caller again");
    homes.Launch(At::Center);
    homes.Launch(At::Edge);
    homes.RequireSaid(At::Center, "ledger: posted 1, total 2", 200 * SECOND);
    homes.Wait(30 * SECOND);
    homes.Stop(At::Edge);
    homes.Stop(At::Center);
    LoseEverythingAndRecover(homes, "ledger: posted 1, total 3");
  }

  TEST_METHOD(WhatTheCenterHoldsAfterADeviceWasSuspendedLiftedAndRemovedComesBack)
  {
    // The two-machine test in its whole order: what the removed edge did is in the center's backup, some of it held.
    using Step = FixtureCore::IdentityStep;
    Homes homes{1};
    homes.Launch(At::Center);
    homes.Launch(At::Edge);
    homes.RequireSaid(At::Edge, "program 1 ended with status 0", 200 * SECOND);
    const auto take = [&homes](Step _step)
    {
      homes.Stop(At::Center);
      Assert::IsTrue(homes.IdentityStepAt(At::Center, _step), L"the step could not be left");
      homes.Launch(At::Center);
      homes.Wait(10 * SECOND);
      homes.Stop(At::Center);
      Assert::IsTrue(homes.IdentityStepAt(At::Center, Step::Check), L"the broker did not do what the tool left");
      homes.Launch(At::Center);
    };
    const auto write = [&homes]
    {
      homes.Stop(At::Edge);
      Assert::IsTrue(homes.JoinedStepAt(At::Edge, FixtureCore::JoinedStep::StartCaller), L"the caller could not be started");
      homes.Launch(At::Edge);
      homes.Wait(30 * SECOND);
    };
    take(Step::Suspend);
    write();
    take(Step::PrepareLift);
    take(Step::Submit);
    homes.RequireSaid(At::Center, "ledger: posted 1, total 2", 200 * SECOND);
    homes.Wait(30 * SECOND);
    take(Step::PrepareRemove);
    take(Step::Submit);
    write();
    homes.Stop(At::Edge);
    homes.Stop(At::Center);
    LoseEverythingAndRecover(homes, "ledger: posted 1, total 3");
  }

  TEST_METHOD(TheFirstMachineOfTheTwoMachineTestComesBackWithKeysNobodyKnew)
  {
    // The part "first": a machine that made its device keys itself. Only the root keys and the recovery key are the
    // fixture's.
    const DemonstratorComponents& components = Demonstrator();
    const auto fixture = FixtureCore::BuildFixture({.seed = FIXTURE_SEED,
                                                    .issuedAtSeconds = 1'800'000'000,
                                                    .mergeComponent = components.tally,
                                                    .centralComponent = components.ledger,
                                                    .callerComponent = components.caller,
                                                    .helperComponents = {},
                                                    .isBothWays = true,
                                                    .centerOnlySeed = 4711});
    Assert::IsTrue(fixture.has_value());
    Homes homes{1, *fixture};
    homes.Launch(At::Center);
    homes.RequireSaid(At::Center, "ledger: posted 1, total 1", 200 * SECOND);
    homes.Wait(30 * SECOND);
    homes.Stop(At::Center);
    LoseEverythingAndRecover(homes, "ledger: posted 1, total 2");
  }

  TEST_METHOD(WithoutTheCheckpointNodeTheBackupStaysUnknownAndReadOnly)
  {
    Household household;
    household.BackUp();
    Homes& homes = household.homes;
    homes.Lose(At::Center);
    homes.Lose(At::Edge);
    homes.Lose(At::CheckpointNode);

    // The paper names both nodes, and one of them is gone: the search says so, and nothing is read.
    const Encoding::RecoveryState sought = household.Find(household.WrittenDown(true));
    Assert::IsTrue(sought.stage == Encoding::RecoveryStage::Failed && sought.trouble == Encoding::BackupTrouble::Unreachable,
                   L"a checkpoint node that is gone was not said to be unreachable");
    Assert::IsTrue(sought.troubleAt == Encoding::NodeRole::Checkpoint, L"the search does not say which node is gone");
    // So the person comes back from the backup node alone.
    const Encoding::RecoveryState state = household.ComeBack(false);
    Assert::IsTrue(state.verdict == Encoding::BackupVerdict::Unknown, L"a backup no checkpoint speaks for was not left unknown");
    Assert::IsTrue(state.isReadOnly, L"the device does not only read");
  }

  TEST_METHOD(AfterASwitchThatLeftASuspendedForgeryOutEverythingComesBack)
  {
    // Sync and restore each with the real other one (ADR-083, "What the review of main after bringing devices back
    // changed"): the suspension counts although its device is no device any more, and it reaches the new machine's
    // log only together with the addition under it.
    Assert::IsTrue(VerdictAfterASwitch() == Encoding::BackupVerdict::Verified);
  }

private:
  /// Somebody with the first root key adds a device. The center suspends it and backs up. Then the person switches
  /// to new root keys and leaves that device out, the center backs up again, and every device is lost.
  [[nodiscard]] static Encoding::BackupVerdict VerdictAfterASwitch()
  {
    using RootKey = FixtureCore::FixtureRootKey;
    Household household;
    household.BackUp();
    Homes& homes = household.homes;
    const auto nameOf = [](const Bytes& _event) { return Crypto::HashOf(Crypto::HashKind::KeyEvent, _event); };
    const Hash256 rootKey = FixtureCore::RootKeyName(FIXTURE_SEED, RootKey::One).value_or(Hash256{});

    // The forged device: the edge's addition with keys that nobody holds.
    Encoding::AddDevice strangers;
    for (const Bytes& bytes : homes.KeyEventsAt(At::Center))
    {
      const auto event = Encoding::ReadKeyEvent(bytes);
      if (event && nameOf(bytes) == Fixture().names.edgeDevice && std::holds_alternative<Encoding::AddDevice>(event->body))
      {
        strangers = std::get<Encoding::AddDevice>(event->body);
      }
    }
    Assert::IsFalse(strangers.signingKeys.keys.empty(), L"the center does not hold the edge's addition");
    for (Encoding::PublicKey& key : strangers.signingKeys.keys)
    {
      key.bytes.front() ^= 1u;
    }
    const auto prepared =
      homes.DoneAtIdentityDesk<Encoding::EventPrepared>(At::Center, Encoding::AskPrepare{.rootKey = rootKey, .wish = strangers});
    const auto forged = FixtureCore::SignWithRootKey(FIXTURE_SEED, RootKey::One, prepared.event);
    Assert::IsTrue(forged.has_value());
    const Hash256 forgedDevice = nameOf(forged->record);
    Assert::IsTrue(homes.DoneAtIdentityDesk<Encoding::EventSubmitted>(At::Center, Encoding::AskSubmit{*forged}).counts,
                   L"the forged device does not count");
    const Hash256 suspension = homes.DoneAtIdentityDesk<Encoding::DeviceSuspended>(At::Center, Encoding::AskSuspend{forgedDevice}).event;
    if (!homes.RunUntil([&] { return homes.KeyEventsAt(At::Edge).contains(forged->record); }, 120 * SECOND))
    {
      homes.Fail("the forged device did not reach the edge");
    }
    household.BackUpAgain();

    // The switch. The edge hears of it, and the nodes get it with the next backup.
    const auto wish = FixtureCore::SwitchWishFor(FIXTURE_SEED, {forgedDevice});
    Assert::IsTrue(wish.has_value());
    const auto change =
      homes.DoneAtIdentityDesk<Encoding::SwitchPrepared>(At::Center, Encoding::AskPrepare{.rootKey = rootKey, .wish = *wish});
    Assert::IsTrue(change.devicesLost == std::vector{forgedDevice}, L"the switch does not leave the forged device out");
    const auto signedSwitch = FixtureCore::SignSwitch(FIXTURE_SEED, RootKey::One, change.event);
    Assert::IsTrue(signedSwitch.has_value());
    const auto submitted = homes.DoneAtIdentityDesk<Encoding::EventSubmitted>(At::Center, *signedSwitch);
    Assert::IsTrue(submitted.verdict == Encoding::RecordVerdict::Taken && submitted.counts, L"the switch was not taken");
    if (!homes.RunUntil([&] { return homes.KeyEventsAt(At::Edge).contains(change.event); }, 120 * SECOND))
    {
      homes.Fail("the switch did not reach the edge");
    }
    household.BackUpAgain();
    const std::set<Hash256> held = homes.ChangesAt(At::Center);
    homes.Lose(At::Center);
    homes.Lose(At::Edge);

    // The new root keys sign for the machine that comes back.
    const Encoding::RecoveryState state = household.ComeBack(
      true, [](const Hash256& _name) { return FixtureCore::SignNameWithRootKey(FIXTURE_SEED, RootKey::Three, _name).value_or(Bytes{}); });
    const std::set<Hash256> back = homes.ChangesAt(At::Newcomer);
    const std::size_t missingCount =
      static_cast<std::size_t>(std::ranges::count_if(held, [&back](const Hash256& _change) { return !back.contains(_change); }));
    Logger::WriteMessage(std::format("after the switch: verdict {}, read only {}, {} of {} changes missing\n",
                                     static_cast<unsigned>(state.verdict), state.isReadOnly, missingCount, held.size())
                           .c_str());
    if (state.verdict == Encoding::BackupVerdict::Verified)
    {
      Assert::IsFalse(state.isReadOnly, L"the device only reads");
      Assert::AreEqual(std::size_t{0}, missingCount, L"a change did not come back");
      const auto known = homes.DoneAtIdentityDesk<Encoding::DevicesKnown>(At::Newcomer, Encoding::AskDevices{});
      Assert::IsFalse(std::ranges::contains(known.devices, forgedDevice, &Encoding::KnownDevice::device), L"the forged device is back");
      Assert::IsTrue(known.rootKeys == change.rootKeys, L"the root keys are not those of the switch");
      // The suspension is held, so a device that a later switch brought back would come back suspended.
      const std::set<Bytes> events = homes.KeyEventsAt(At::Newcomer);
      Assert::IsTrue(std::ranges::any_of(events, [&](const Bytes& _event) { return nameOf(_event) == suspension; }),
                     L"the suspension did not come back");
      Assert::IsTrue(events.contains(forged->record), L"the addition under the suspension did not come back");
    }
    return state.verdict;
  }

  struct LedgerVersions
  {
    std::vector<std::pair<Hash256, std::vector<Hash256>>> versions; // in their order, each with its chunks
    std::set<Hash256> gone;                                         // all but the last: the backup has no content of them
  };

  /// Backs up a center whose ledger has at least three versions, and whose store has no content of any but the last. It
  /// says that it let them go, or says nothing.
  [[nodiscard]] static LedgerVersions BackUpWithoutOldVersions(Household& _household, bool _isNoted = true)
  {
    const Hash256 ledger = FixtureWithAWholeLedger().names.centralObject;
    LedgerVersions had;
    _household.BackUp(
      [&had, &ledger, _isNoted](Homes& _homes)
      {
        for (const std::string_view posted : {"ledger: posted 1, total 2", "ledger: posted 1, total 3"})
        {
          _homes.Stop(At::Edge);
          Assert::IsTrue(_homes.JoinedStepAt(At::Edge, FixtureCore::JoinedStep::StartCaller), L"the caller could not be started");
          _homes.Launch(At::Center);
          _homes.Launch(At::Edge);
          _homes.RequireSaid(At::Center, posted, 200 * SECOND);
          _homes.Wait(30 * SECOND);
          _homes.Stop(At::Center);
        }
        had.versions = VersionsAt(_homes, At::Center, ledger);
        Assert::IsTrue(had.versions.size() >= 3, L"the ledger has too few versions");
        Encoding::VersionNotesEntry given;
        std::set<Hash256> chunks;
        for (std::size_t place = 0; place + 1 != had.versions.size(); ++place)
        {
          had.gone.insert(had.versions[place].first);
          chunks.insert(had.versions[place].second.begin(), had.versions[place].second.end());
        }
        for (const Hash256& chunk : had.versions.back().second)
        {
          Assert::IsFalse(chunks.contains(chunk), L"the value shares a chunk with an old version");
        }
        for (const Hash256& version : had.gone)
        {
          given.notes.push_back({.version = version, .kind = Encoding::VersionNoteKind::GivenUp, .day = 0, .device = {}});
        }
        given.chunks.assign(chunks.begin(), chunks.end());
        _homes.AppendAt(At::Center, *Encoding::WriteStoreRecord(Encoding::StoreCommit{.entries = {given}}));
        if (!_isNoted)
        {
          // What is noted last stands: a version like any other, and its chunks are not there.
          given.chunks.clear();
          for (Encoding::VersionNote& note : given.notes)
          {
            note.kind = Encoding::VersionNoteKind::ContentIsHere;
          }
          _homes.AppendAt(At::Center, *Encoding::WriteStoreRecord(Encoding::StoreCommit{.entries = {given}}));
        }
      });
    return had;
  }

  /// The parts nodes, backup and recover of the two-machine test. Center and edge are stopped. At the end the real
  /// runtime goes on at the new device, and its ledger says how much of the lost one's came back.
  static void LoseEverythingAndRecover(Homes& _homes, std::string_view _posted)
  {
    for (const At node : {At::BackupNode, At::CheckpointNode})
    {
      _homes.PutStandIn(node, node == At::BackupNode ? FixtureCore::StandInRole::BackupNode : FixtureCore::StandInRole::CheckpointNode);
      _homes.Launch(node);
      _homes.RequireSaid(node, "this node serves the device now", 60 * SECOND);
    }
    const std::vector<Hash256> held = _homes.ChangeNamesOfStopped(At::Center);
    Assert::IsTrue(held.size() >= 2, L"the center held nothing to lose");

    _homes.PutStandIn(At::Center, FixtureCore::StandInRole::Center);
    _homes.Launch(At::Center);
    _homes.RequireSaid(At::Center, "the backup is whole on the nodes", 300 * SECOND);
    _homes.Lose(At::Center);
    _homes.Lose(At::Edge);

    _homes.PutStandIn(At::Newcomer, FixtureCore::StandInRole::Recover);
    _homes.Launch(At::Newcomer);
    _homes.RequireSaid(At::Newcomer, "recovered. The backup is verified, and this device may write", 600 * SECOND);
    // It goes on as the person would: what was encrypted for the lost devices alone opens, and they are removed.
    _homes.RequireSaid(At::Newcomer, "Unlocking the recovery key", 120 * SECOND);
    _homes.RequireSaid(At::Newcomer, "every content key opens here now", 120 * SECOND);
    _homes.RequireSaid(At::Newcomer, "no lost device is left to remove", 120 * SECOND);
    _homes.Stop(At::Newcomer);
    const std::vector<Hash256> back = _homes.ChangeNamesOfStopped(At::Newcomer);
    Assert::IsTrue(std::ranges::includes(back, held), L"a change the center held did not come back");

    // The heir hosts the lost center's objects itself, and the real runtime posts on in the ledger the center decided.
    Assert::IsTrue(_homes.JoinedStepAt(At::Newcomer, FixtureCore::JoinedStep::TakeOver), L"the heir could not take the objects over");
    Assert::IsTrue(_homes.JoinedStepAt(At::Newcomer, FixtureCore::JoinedStep::StartCaller), L"the heir could not start the caller");
    _homes.RemoveScreen(At::Newcomer);
    _homes.Launch(At::Newcomer);
    _homes.RequireSaid(At::Newcomer, _posted, 200 * SECOND);
  }
};

} // namespace Neuron::SystemTests
