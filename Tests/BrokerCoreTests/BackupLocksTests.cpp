// Tests/BrokerCoreTests/BackupLocksTests.cpp
//
// The locks of the recovery key in the backup, as whole brokers (ADR-136, ADR-137): they go to the node with it, come back
// from what a device's own manifest names, and open the recovery key on the machine that comes back.
#include "pch.h"
#include "CppUnitTest.h"

#include "Tests/BrokerCoreTests/BackupScene.h"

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

TEST_CLASS(BackupLocksTests)
{
public:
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
};

} // namespace Neuron::BrokerCoreTests
