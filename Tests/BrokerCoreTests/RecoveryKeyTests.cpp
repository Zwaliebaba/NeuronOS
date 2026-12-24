// Tests/BrokerCoreTests/RecoveryKeyTests.cpp
//
// The recovery key's private half at a home device (ADR-136): it is opened by the secret of a root key, held for an
// hour and never across a start, locked again for another root key, and while it is open an epoch that was wrapped for
// no device this one has the key of is opened through the wrap every epoch has for the recovery key.
#include "pch.h"
#include "BrokerCore/RecoveryKey.h"
#include "Crypto/KeyWrap.h"
#include "Crypto/XWing.h"
#include "Encoding/BackupDesk.h"
#include "Encoding/EpochKey.h"
#include "Encoding/EpochRecord.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/RecoveryKeyLocks.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/Machine.h"

#include <algorithm>
#include <array>
#include <format>
#include <tuple>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using BrokerCore::DetailOf;
using Encoding::LockSecretKind;
using Encoding::OwnerAnswer;
using Encoding::ServiceDetail;
using PCode::Outcome;

using Secret = std::array<std::uint8_t, Encoding::LOCK_SECRET_BYTES>;

[[nodiscard]] Secret SecretOf(std::uint8_t _fill)
{
  Secret secret{};
  secret.fill(_fill);
  return secret;
}

constexpr std::uint8_t SECRET_ONE = 0xE1;
constexpr std::uint8_t SECRET_TWO = 0xE2;

struct Home
{
  /// The center alone, or the center with other devices beside it: the center is at place 0.
  explicit Home(std::initializer_list<std::size_t> _devices = {CENTER}, bool _isEdgeAtHome = false)
    : house(_isEdgeAtHome),
      machine(house, _devices)
  {
    recoveryKey = *Encoding::NameOf(Household::Wrapping(Household::RECOVERY_KEY));
    Keep({Locked(0, SECRET_ONE, 0x51)});
  }

  /// A lock as the device that made the recovery key makes one, under a stand-in secret.
  [[nodiscard]] Encoding::RecoveryKeyLock Locked(std::size_t _rootKey, std::uint8_t _secret, std::uint8_t _salt,
                                                 std::uint8_t _seed = Household::RECOVERY_KEY) const
  {
    return Held(Encoding::LockRecoveryKey(house.identity, recoveryKey, house.rootKeys[_rootKey].Name(), LockSecretKind::StandIn,
                                          Filled(_salt), SecretOf(_secret), Household::UnwrappingSeed(_seed)));
  }
  /// What the device's store keeps as its locks, before the broker starts.
  void Keep(std::vector<Encoding::RecoveryKeyLock> _locks, const Hash256* _identity = nullptr)
  {
    std::ranges::sort(_locks, {}, [](const Encoding::RecoveryKeyLock& _lock) { return std::tuple{_lock.rootKey, _lock.salt}; });
    Store().brokerValues[Encoding::KEPT_RECOVERY_KEY_LOCKS] = *Encoding::WriteRecoveryKeyLocks(
      {.identity = _identity != nullptr ? *_identity : house.identity, .recoveryKey = recoveryKey, .locks = std::move(_locks)});
  }
  [[nodiscard]] Encoding::RecoveryKeyLocks Kept() const
  {
    return *Encoding::ReadRecoveryKeyLocks(Store().brokerValues.at(Encoding::KEPT_RECOVERY_KEY_LOCKS));
  }

  void Start()
  {
    machine.Start();
    Assert::IsTrue(machine.RunUntil([this] { return machine.HasSaid("is ready"); }), L"the broker did not start");
  }
  [[nodiscard]] StoreStandIn& Store(std::size_t _place = 0) const
  {
    return machine.At(_place).store;
  }

  [[nodiscard]] OwnerAnswer AskDesk(const Encoding::BackupRequest& _request, std::size_t _place = 0)
  {
    OwnerAnswer answer{.outcome = Outcome::Busy, .detail = 0, .body = {}};
    for (int attempt = 0; attempt < 50 && answer.outcome == Outcome::Busy; ++attempt)
    {
      if (attempt > 0)
      {
        static_cast<void>(machine.RunUntil([] { return false; }, SECOND / 10));
      }
      const auto carried = machine.Ask(_place, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest(
                                                 {.desk = Encoding::OwnerDesk::Backup, .body = *Encoding::WriteBackupRequest(_request)})});
      Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(carried.outcome));
      answer = *Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(carried).answer);
    }
    return answer;
  }
  [[nodiscard]] Encoding::RecoveryKeyState State(const Encoding::BackupRequest& _request = Encoding::AskRecoveryKeyState{},
                                                 std::size_t _place = 0)
  {
    const OwnerAnswer answer = AskDesk(_request, _place);
    Assert::IsTrue(
      answer.outcome == Outcome::Done,
      std::format(L"the desk refused: outcome {}, detail {}", static_cast<std::uint32_t>(answer.outcome), answer.detail).c_str());
    return std::get<Encoding::RecoveryKeyState>(*Encoding::ReadBackupResult(answer.body));
  }
  void Refused(const Encoding::BackupRequest& _request, std::uint32_t _detail, const wchar_t* _why)
  {
    const OwnerAnswer answer = AskDesk(_request);
    Assert::IsTrue(answer.outcome == Outcome::Rejected, _why);
    Assert::AreEqual(_detail, answer.detail, _why);
  }

  [[nodiscard]] Encoding::AskUnlockRecoveryKey Unlock(std::size_t _rootKey, std::uint8_t _secret,
                                                      LockSecretKind _kind = LockSecretKind::StandIn) const
  {
    const Secret secret = SecretOf(_secret);
    return {.rootKey = house.rootKeys[_rootKey].Name(), .kind = _kind, .secret = {secret.begin(), secret.end()}};
  }
  [[nodiscard]] Encoding::AskLockRecoveryKey Lock(std::size_t _rootKey, std::uint8_t _secret, std::uint8_t _salt) const
  {
    const Secret secret = SecretOf(_secret);
    return {.rootKey = house.rootKeys[_rootKey].Name(),
            .kind = LockSecretKind::StandIn,
            .salt = Filled(_salt),
            .secret = {secret.begin(), secret.end()}};
  }

  /// An epoch of the counter that the edge began for itself alone: the center has the key of none of its readers.
  /// Without the recovery key's wrap, the wrap in its place is for the laptop, so the recovery key opens nothing.
  [[nodiscard]] Hash256 EpochOfTheEdge(Bytes& _outKey, std::uint8_t _keyByte = 0x4B, bool _hasRecoveryWrap = true)
  {
    Encoding::EpochKey key;
    std::ranges::fill(key.Fill(), _keyByte);
    const Household::Chain& chain = house.chains[EDGE];
    Encoding::EpochRecord record{.head = {.object = house.counter,
                                          .signer = house.devices[EDGE].Signer(),
                                          .place = {.number = chain.end.number + 1, .previous = chain.end.hash},
                                          .position = house.position,
                                          .hostingDecisions = {},
                                          .keyCommitment = Crypto::CommitToEpochKey(key)},
                                 .recovery = {},
                                 .readers = {}};
    const Hash256 context = *Encoding::WrapContextOf(record.head);
    std::array<std::uint8_t, Crypto::XWING_RANDOM_BYTES> random{};
    random.fill(0x52);
    record.recovery = Held(Encoding::WrapEpochKey(
      context, Household::Wrapping(_hasRecoveryWrap ? Household::RECOVERY_KEY : Household::UnwrappingNumber(LAPTOP)), key, random));
    random.fill(0x53);
    record.readers = {Held(Encoding::WrapEpochKey(context, Household::Wrapping(Household::UnwrappingNumber(EDGE)), key, random))};
    const Bytes written = *Encoding::WriteEpochRecord(record);
    _outKey = {key.View().begin(), key.View().end()};
    return Store().TakeEpoch(written);
  }
  [[nodiscard]] Encoding::RuntimeToBrokerAnswer Find(const Hash256& _epoch)
  {
    return machine.Ask(0, Encoding::FindEpoch{.object = house.counter, .epoch = _epoch});
  }

  /// The machine that the test plays, as the device it says it is, tells the center a record of locks.
  [[nodiscard]] Session::RequestEnded TellAsStranger(const Bytes& _record)
  {
    return machine.AskAsStranger(0, Held(Encoding::WritePeerRequest(Encoding::PeerLocks{.record = _record})));
  }
  [[nodiscard]] Bytes RecordOf(const Encoding::RecoveryKeyLock& _lock) const
  {
    return Held(Encoding::WriteRecoveryKeyLocks({.identity = house.identity, .recoveryKey = recoveryKey, .locks = {_lock}}));
  }

  Household house;
  Machine machine;
  Hash256 recoveryKey{};
};

} // namespace

TEST_CLASS(RecoveryKeyTests)
{
public:
  TEST_METHOD(TheSecretOfARootKeyOpensItAndNothingElseDoes)
  {
    Home home;
    home.Start();
    Encoding::RecoveryKeyState state = home.State();
    Assert::IsFalse(state.isOpen);
    Assert::AreEqual(std::size_t{1}, state.locks.size());
    Assert::IsTrue(state.locks[0].rootKey == home.house.rootKeys[0].Name() && state.locks[0].isOfRootKey);
    Assert::IsTrue(state.locks[0].kind == LockSecretKind::StandIn && state.locks[0].salt == Filled(0x51));

    const std::uint32_t notOpened = DetailOf(ServiceDetail::RecoveryKeyNotOpened);
    home.Refused(home.Unlock(0, SECRET_TWO), notOpened, L"another secret opened it");
    home.Refused(home.Unlock(1, SECRET_ONE), notOpened, L"the secret opened it as another root key's");
    // A secret said to be a security key's opens no lock made under a stand-in.
    home.Refused(home.Unlock(0, SECRET_ONE, LockSecretKind::SecurityKeyAfterPin), notOpened, L"a lock opened as one of another kind");
    // A secret of another size is no request at all.
    Encoding::AskUnlockRecoveryKey cut = home.Unlock(0, SECRET_ONE);
    cut.secret.pop_back();
    Assert::IsFalse(Encoding::WriteBackupRequest(cut).has_value());
    Assert::IsFalse(home.State().isOpen);

    Assert::IsTrue(home.State(home.Unlock(0, SECRET_ONE)).isOpen, L"the secret of its root key did not open it");
    Assert::IsTrue(home.State().isOpen);
    // The person may shut it at any time.
    Assert::IsFalse(home.State(Encoding::AskForgetRecoveryKey{}).isOpen);
    Assert::IsFalse(home.State().isOpen);
  }

  TEST_METHOD(ItIsOpenForAnHourAndNeverAcrossAStart)
  {
    Home home;
    home.Start();
    Assert::IsTrue(home.State(home.Unlock(0, SECRET_ONE)).isOpen);
    static_cast<void>(home.machine.RunUntil([] { return false; }, BrokerCore::RECOVERY_KEY_OPEN_NANOSECONDS - Machine::MINUTE));
    Assert::IsTrue(home.State().isOpen, L"it was shut before the hour was over");
    static_cast<void>(home.machine.RunUntil([] { return false; }, 2 * Machine::MINUTE));
    Assert::IsFalse(home.State().isOpen, L"it stayed open for more than an hour");
    home.Refused(home.Lock(1, SECRET_TWO, 0x52), DetailOf(ServiceDetail::RecoveryKeyShut), L"a lock was made of a key that is shut");

    Assert::IsTrue(home.State(home.Unlock(0, SECRET_ONE)).isOpen);
    home.machine.CutPower();
    home.Start();
    Assert::IsFalse(home.State().isOpen, L"it was open after a start");
  }

  TEST_METHOD(ALockThatGivesAnotherKeyOrIsOfAnotherIdentityOpensNothing)
  {
    // Nobody signs the locks. A lock made under the right secret for the seed of another key was exchanged.
    {
      Home home;
      home.Keep({home.Locked(0, SECRET_ONE, 0x51, 5)});
      home.Start();
      home.Refused(home.Unlock(0, SECRET_ONE), DetailOf(ServiceDetail::RecoveryKeyNotOpened), L"a seed of another key was taken");
      Assert::IsFalse(home.State().isOpen);
    }
    {
      Home home;
      const Hash256 other = Filled(0x7A);
      home.Keep({home.Locked(0, SECRET_ONE, 0x51)}, &other);
      home.Start();
      home.Refused(home.Unlock(0, SECRET_ONE), DetailOf(ServiceDetail::NotHere), L"locks of another identity were used");
    }
    // What does not read is no locks at all, and the device says that it has none.
    {
      Home home;
      home.Store().brokerValues[Encoding::KEPT_RECOVERY_KEY_LOCKS] = Bytes{1, 0, 9};
      home.Start();
      Assert::IsTrue(home.State().locks.empty());
      home.Refused(home.Unlock(0, SECRET_ONE), DetailOf(ServiceDetail::NotHere), L"something was opened without locks");
    }
  }

  TEST_METHOD(WhileOpenItIsLockedAgainForAnotherRootKey)
  {
    Home home;
    home.Start();
    const std::uint32_t shut = DetailOf(ServiceDetail::RecoveryKeyShut);
    home.Refused(home.Lock(1, SECRET_TWO, 0x52), shut, L"a lock was made of a key that is shut");
    Assert::IsTrue(home.State(home.Unlock(0, SECRET_ONE)).isOpen);

    // Only for a root key that stands.
    Encoding::AskLockRecoveryKey stranger = home.Lock(1, SECRET_TWO, 0x52);
    stranger.rootKey = Filled(0x7B);
    Assert::IsTrue(home.AskDesk(stranger).outcome == Outcome::Rejected, L"a lock was made for a key that is no root key");
    Assert::AreEqual(std::size_t{1}, home.Kept().locks.size());

    const Encoding::RecoveryKeyState two = home.State(home.Lock(1, SECRET_TWO, 0x52));
    Assert::AreEqual(std::size_t{2}, two.locks.size());
    Assert::IsTrue(std::ranges::all_of(two.locks, &Encoding::ShownLock::isOfRootKey));
    const Encoding::RecoveryKeyLocks kept = home.Kept();
    Assert::AreEqual(std::size_t{2}, kept.locks.size());
    Assert::IsTrue(std::ranges::contains(kept.locks, home.Locked(0, SECRET_ONE, 0x51)), L"the lock of the other root key was lost");
    Assert::IsTrue(std::ranges::contains(kept.locks, home.Locked(1, SECRET_TWO, 0x52)));

    // Either secret opens it from now on, also after a start, and each only as its own root key's.
    home.machine.CutPower();
    home.Start();
    home.Refused(home.Unlock(0, SECRET_TWO), DetailOf(ServiceDetail::RecoveryKeyNotOpened), L"a secret opened another root key's lock");
    Assert::IsTrue(home.State(home.Unlock(1, SECRET_TWO)).isOpen);

    // A new lock for a root key takes the place of its old one: the old secret opens nothing here any more.
    Assert::AreEqual(std::size_t{2}, home.State(home.Lock(0, 0xE3, 0x53)).locks.size());
    Assert::IsFalse(std::ranges::contains(home.Kept().locks, home.Locked(0, SECRET_ONE, 0x51)));
    static_cast<void>(home.State(Encoding::AskForgetRecoveryKey{}));
    home.Refused(home.Unlock(0, SECRET_ONE), DetailOf(ServiceDetail::RecoveryKeyNotOpened), L"the secret of a replaced lock opened it");
    Assert::IsTrue(home.State(home.Unlock(0, 0xE3)).isOpen);
    Assert::IsFalse(home.Store().isBroken);
  }

  TEST_METHOD(AnEpochOfLostDevicesOpensWhileItIsOpenAndIsThenTheDevicesOwn)
  {
    Home home;
    Bytes key;
    const Hash256 epoch = home.EpochOfTheEdge(key);
    home.Start();
    const std::uint64_t before = home.Store().Number();

    // Nobody answers for the edge, and the center has no key the epoch was wrapped for.
    Assert::IsTrue(home.Find(epoch).outcome != Outcome::Done, L"an epoch opened without a key for it");
    Assert::IsTrue(home.Store().grants.empty());

    Assert::IsTrue(home.State(home.Unlock(0, SECRET_ONE)).isOpen);
    const auto found = home.Find(epoch);
    Assert::IsTrue(found.outcome == Outcome::Done, L"the recovery key did not open the epoch");
    const Encoding::SecretKeyBytes& opened = ResultOf<Encoding::EpochFound>(found).key;
    Assert::IsTrue(Bytes(opened.begin(), opened.end()) == key);

    // The device wrapped the key for itself, as one item of its own chain.
    Assert::IsTrue(home.machine.RunUntil([&home] { return !home.Store().grants.empty(); }), L"the key was not wrapped for the device");
    Assert::AreEqual(before + 1, home.Store().Number());
    const auto grant = Encoding::ReadKeyGrant(home.Store().grants.begin()->second);
    Assert::IsTrue(grant && grant->head.epoch == epoch && grant->reader.keyGroup == Household::UnwrappingGroup(CENTER));

    // So after a start, with the recovery key shut, the epoch still opens, and no second grant is signed.
    home.machine.CutPower();
    home.machine.At(0).runtimeAsked.clear();
    home.Start();
    Assert::IsFalse(home.State().isOpen);
    const auto again = home.Find(epoch);
    Assert::IsTrue(again.outcome == Outcome::Done, L"the device's own wrap did not open the epoch");
    const Encoding::SecretKeyBytes& kept = ResultOf<Encoding::EpochFound>(again).key;
    Assert::IsTrue(Bytes(kept.begin(), kept.end()) == key);
    Assert::AreEqual(before + 1, home.Store().Number(), L"a second grant was signed");
    Assert::IsFalse(home.Store().isBroken);
  }

  TEST_METHOD(AfterAnOpeningEveryEpochOfLostDevicesIsWrappedForTheDeviceAndWhatIsLeftIsListed)
  {
    // ADR-137, part 2. Three epochs that the recovery key opens, and one whose wrap for it is for another key.
    Home home;
    Bytes key;
    std::vector<Hash256> epochs;
    for (const std::uint8_t keyByte : {std::uint8_t{0x4B}, std::uint8_t{0x4C}, std::uint8_t{0x4D}})
    {
      epochs.push_back(home.EpochOfTheEdge(key, keyByte));
    }
    const Hash256 closed = home.EpochOfTheEdge(key, 0x4E, false);
    home.Start();
    const std::uint64_t before = home.Store().Number();
    // This device never came back from a backup, so nothing is counted before the recovery key opens.
    Assert::IsFalse(home.State().areEpochsCounted || home.State().isLookingAtEpochs);

    Assert::IsTrue(home.State(home.Unlock(0, SECRET_ONE)).isOpen);
    Encoding::RecoveryKeyState state;
    // Asked every tenth of a second: a question inside what the machine waits for would keep its clock from moving.
    for (int attempt = 0; attempt < 600 && !(state.areEpochsCounted && !state.isLookingAtEpochs); ++attempt)
    {
      static_cast<void>(home.machine.RunUntil([] { return false; }, Machine::MINUTE / 600));
      state = home.State();
    }
    Assert::IsTrue(state.areEpochsCounted && !state.isLookingAtEpochs, L"the look through the epochs did not end");
    // Nobody asked for any of them, and each has a grant to this device now, one item of its chain each.
    Assert::AreEqual(std::size_t{3}, home.Store().grants.size());
    Assert::AreEqual(before + 3, home.Store().Number());
    for (const Hash256& epoch : epochs)
    {
      Assert::IsTrue(home.Store().grants.contains({epoch, Household::UnwrappingGroup(CENTER)}), L"an epoch was not wrapped for the device");
    }
    // The one the recovery key does not open is what is left, and it is named.
    Assert::AreEqual(std::uint64_t{1}, state.epochsLeftCount);
    Assert::IsTrue(state.epochsLeft == std::vector{Encoding::EpochLeft{.object = home.house.counter, .epoch = closed}});

    // After a start, with the recovery key shut, all three open with the device's own wraps, and nothing more is signed.
    home.machine.CutPower();
    home.machine.At(0).runtimeAsked.clear();
    home.Start();
    Assert::IsFalse(home.State().isOpen);
    for (const Hash256& epoch : epochs)
    {
      Assert::IsTrue(home.Find(epoch).outcome == Outcome::Done, L"the device's own wrap did not open an epoch");
    }
    Assert::IsTrue(home.Find(closed).outcome != Outcome::Done);
    Assert::AreEqual(before + 3, home.Store().Number(), L"a second grant was signed");
    Assert::IsFalse(home.Store().isBroken);
  }

  TEST_METHOD(ReviewARootKeyThatWasReplacedOpensNothingHere)
  {
    // The second security key was stolen with its PIN, and its root key was replaced. The first one's lock is there.
    Home home;
    home.Keep({home.Locked(0, SECRET_ONE, 0x51), home.Locked(1, SECRET_TWO, 0x52)});
    home.Store().events.push_back(
      home.house.RootEvent(Encoding::ReplaceRootKey{.removedKey = home.house.rootKeys[1].Name(), .addedKey = TestKey(6).Group()}));
    home.Start();
    const Encoding::RecoveryKeyState state = home.State();
    Assert::AreEqual(std::ptrdiff_t{1}, std::ranges::count(state.locks, true, &Encoding::ShownLock::isOfRootKey));
    Assert::IsTrue(home.AskDesk(home.Unlock(1, SECRET_TWO)).outcome == Outcome::Rejected,
                   L"the secret of a root key that was replaced opened the recovery key");
  }

  TEST_METHOD(ReviewALockMadeAnewShutsOutTheOldSecretOnADeviceThatCameBack)
  {
    // The device came back, opened the recovery key through the edge's lock and locked it anew for the same root key,
    // because the old secret is in other hands. On a device that never was lost the old secret opens nothing from there on.
    Home home;
    home.Store().brokerValues.erase(Encoding::KEPT_RECOVERY_KEY_LOCKS);
    Encoding::RecoveryNote note;
    note.backup = {.node = {.keys = TestKey(7).Group(), .address = {.ipv6 = {}, .portNumber = 4300}, .role = Encoding::NodeRole::Backup},
                   .permit = {.permit = {1}, .signatures = {1}}};
    note.verdict = Encoding::BackupVerdict::Verified;
    note.isReadOnly = false;
    note.locks = {{.device = home.house.devices[EDGE].name,
                   .number = 1, // added for findings 38 and 39: a record says its manifest's number in the chain
                   .record = Held(Encoding::WriteRecoveryKeyLocks(
                     {.identity = home.house.identity, .recoveryKey = home.recoveryKey, .locks = {home.Locked(0, SECRET_ONE, 0x51)}}))}};
    home.Store().brokerValues[Encoding::KEPT_RECOVERY_NOTE] = Held(Encoding::WriteRecoveryNote(note));
    home.Start();
    Assert::IsTrue(home.State(home.Unlock(0, SECRET_ONE)).isOpen);
    static_cast<void>(home.State(home.Lock(0, SECRET_TWO, 0x52)));
    Assert::IsTrue(home.Kept().locks.size() == 1 && home.Kept().locks[0].salt == Filled(0x52));

    const bool isOldOpening = home.AskDesk(home.Unlock(0, SECRET_ONE)).outcome == Outcome::Done;
    Assert::IsTrue(home.Kept().locks.size() == 1 && home.Kept().locks[0].salt == Filled(0x52),
                   L"the old secret put the backup's old lock in the place of the one the person made since");
    Assert::IsTrue(home.State(home.Unlock(0, SECRET_TWO)).isOpen, L"the person's secret opens nothing any more");
    Assert::IsFalse(isOldOpening, L"the secret that was replaced still opens the recovery key");
  }

  TEST_METHOD(ALockAnotherDeviceMadeUpForARootKeyThatStandsDoesNotCloseTheLastWayIn)
  {
    // The second root key was replaced, and the only lock the center ever backed up is that key's: the person's last
    // way to what was encrypted for the lost devices. The laptop, in other hands, backed up a lock for the first root
    // key that opens nothing. Each backup's record is judged alone (ADR-137).
    for (const bool hasOwnLock : {false, true})
    {
      Home home;
      if (!hasOwnLock)
      {
        home.Store().brokerValues.erase(Encoding::KEPT_RECOVERY_KEY_LOCKS);
      }
      Encoding::RecoveryKeyLock forged = home.Locked(0, SECRET_ONE, 0x53);
      forged.sealed[0] ^= 1U;
      const auto recordOf = [&home](const Encoding::RecoveryKeyLock& _lock)
      {
        return Held(Encoding::WriteRecoveryKeyLocks({.identity = home.house.identity, .recoveryKey = home.recoveryKey, .locks = {_lock}}));
      };
      Encoding::RecoveryNote note;
      note.backup = {.node = {.keys = TestKey(7).Group(), .address = {.ipv6 = {}, .portNumber = 4300}, .role = Encoding::NodeRole::Backup},
                     .permit = {.permit = {1}, .signatures = {1}}};
      note.verdict = Encoding::BackupVerdict::Verified;
      note.isReadOnly = false;
      note.locks = {{.device = home.house.devices[EDGE].name, .number = 1, .record = recordOf(home.Locked(1, SECRET_TWO, 0x52))},
                    {.device = home.house.devices[LAPTOP].name, .number = 1, .record = recordOf(forged)}};
      std::ranges::sort(note.locks, {}, &Encoding::RestoredLocks::device);
      home.Store().brokerValues[Encoding::KEPT_RECOVERY_NOTE] = Held(Encoding::WriteRecoveryNote(note));
      home.Store().events.push_back(
        home.house.RootEvent(Encoding::ReplaceRootKey{.removedKey = home.house.rootKeys[1].Name(), .addedKey = TestKey(6).Group()}));
      home.Start();
      const Encoding::RecoveryKeyState state = home.State();
      // With a lock of its own for the first root key, the device shows no other lock of that key (finding 37).
      Assert::AreEqual(std::size_t{2}, state.locks.size(), L"the locks that backups brought are not shown");
      Assert::IsTrue(state.locks.back().ofDevice.has_value());
      if (hasOwnLock)
      {
        // A lock of a root key that stands which this device made or opened itself is no other device's word.
        home.Refused(home.Unlock(1, SECRET_TWO), DetailOf(Encoding::ServiceDetail::RecoveryKeyNotOpened),
                     L"the secret of a root key that was replaced opened the recovery key beside this device's own lock");
        continue;
      }
      home.Refused(home.Unlock(0, SECRET_ONE), DetailOf(Encoding::ServiceDetail::RecoveryKeyNotOpened), L"a lock that was made up opened");
      Assert::IsTrue(home.State(home.Unlock(1, SECRET_TWO)).isOpen,
                     L"a lock that another device made up closed the last way to the recovery key");
      Assert::IsFalse(home.Store().brokerValues.contains(Encoding::KEPT_RECOVERY_KEY_LOCKS),
                      L"the lock of a key that is no root key any more was kept as this device's own");
    }
  }

  TEST_METHOD(EveryHomeDeviceHoldsTheLocksAndLocksAnew)
  {
    // The center holds a lock for the first root key. The laptop, a home device too, holds none.
    Home home({CENTER, LAPTOP});
    const Hash256 center = home.house.devices[CENTER].name;
    const Hash256 laptop = home.house.devices[LAPTOP].name;
    home.Start();
    const auto toldAt = [&home](std::size_t _place) -> std::optional<Encoding::ToldLocks>
    {
      const auto kept = home.Store(_place).brokerValues.find(Encoding::KEPT_TOLD_LOCKS);
      return kept == home.Store(_place).brokerValues.end() ? std::nullopt : std::optional(Held(Encoding::ReadToldLocks(kept->second)));
    };
    // Once the two have heard of each other, the center tells the laptop.
    Assert::IsTrue(home.machine.AskAsStore(0, Encoding::CarrySync{laptop, {}, {5, 6}}).outcome == Outcome::Done);
    Assert::IsTrue(home.machine.RunUntil([&toldAt] { return toldAt(1).has_value(); }, 3 * Machine::MINUTE),
                   L"the laptop was not told the locks");
    const Bytes ofTheCenter = home.Store().brokerValues.at(Encoding::KEPT_RECOVERY_KEY_LOCKS);
    Assert::IsTrue(Held(toldAt(1)).tellers == std::vector{Encoding::TellersLocks{.device = center, .record = ofTheCenter}});
    Assert::IsFalse(home.Store(1).brokerValues.contains(Encoding::KEPT_RECOVERY_KEY_LOCKS),
                    L"what another device told is the laptop's own");

    // The laptop shows the lock under the center's name. The secret opens it there, and the lock is then its own.
    Encoding::RecoveryKeyState state = home.State(Encoding::AskRecoveryKeyState{}, 1);
    Assert::IsTrue(state.locks.size() == 1 && state.locks[0].ofDevice == std::optional(center) && !state.isOpen);
    Assert::IsTrue(home.AskDesk(home.Unlock(0, SECRET_TWO), 1).outcome == Outcome::Rejected, L"another secret opened it");
    Assert::IsTrue(home.State(home.Unlock(0, SECRET_ONE), 1).isOpen, L"the recovery key did not open on a device that was told the locks");
    Assert::IsTrue(home.Store(1).brokerValues.at(Encoding::KEPT_RECOVERY_KEY_LOCKS) == ofTheCenter);
    // The person locks for the second root key at the laptop, which no device could do without the first key's lock.
    state = home.State(home.Lock(1, SECRET_TWO, 0x52), 1);
    Assert::AreEqual(std::size_t{2}, state.locks.size());
    Assert::IsTrue(std::ranges::none_of(state.locks, [](const Encoding::ShownLock& _lock) { return _lock.ofDevice.has_value(); }),
                   L"a root key with a lock of the device's own is shown another device's lock too");
    // The center hears of it, and the second root key's secret opens the recovery key there as well.
    const Bytes ofTheLaptop = home.Store(1).brokerValues.at(Encoding::KEPT_RECOVERY_KEY_LOCKS);
    // It was first told the record with the one lock that the laptop took as its own, and then the one with both.
    const std::vector expected{Encoding::TellersLocks{.device = laptop, .record = ofTheLaptop}};
    Assert::IsTrue(home.machine.RunUntil([&toldAt, &expected] { return toldAt(0) && toldAt(0)->tellers == expected; }, 5 * Machine::MINUTE),
                   L"the center was not told the new lock");
    Assert::IsTrue(home.State(home.Unlock(1, SECRET_TWO), 0).isOpen, L"the lock made at the laptop does not open at the center");
    Assert::AreEqual(std::size_t{2}, home.Kept().locks.size(), L"the lock that opened at the center was not kept as its own");
    // Each keeps the other's record under the other's name over a power cut.
    home.machine.CutPower();
    home.machine.Start();
    Assert::IsTrue(home.machine.RunUntil([&home] { return home.AskDesk(Encoding::AskRecoveryKeyState{}, 1).outcome == Outcome::Done; }));
    Assert::IsTrue(toldAt(1).has_value() && toldAt(0).has_value());
    Assert::IsFalse(home.machine.At(0).store.isBroken || home.machine.At(1).store.isBroken);
  }

  TEST_METHOD(ADeviceThatIsNoHomeDeviceNeitherTellsLocksNorIsToldThem)
  {
    // The edge is a node of the household. It is given a record of locks all the same, as a thief would give it one.
    Home home({CENTER, EDGE});
    Encoding::RecoveryKeyLock forged = home.Locked(0, SECRET_ONE, 0x53);
    forged.sealed[0] ^= 1U;
    home.Store(1).brokerValues[Encoding::KEPT_RECOVERY_KEY_LOCKS] =
      Held(Encoding::WriteRecoveryKeyLocks({.identity = home.house.identity, .recoveryKey = home.recoveryKey, .locks = {forged}}));
    home.Start();
    const Hash256 edge = home.house.devices[EDGE].name;
    Assert::IsTrue(home.machine.AskAsStore(0, Encoding::CarrySync{edge, {}, {5, 6}}).outcome == Outcome::Done);
    static_cast<void>(home.machine.RunUntil([] { return false; }, 5 * Machine::MINUTE));
    Assert::IsFalse(home.Store(0).brokerValues.contains(Encoding::KEPT_TOLD_LOCKS), L"the center kept what a node told");
    Assert::IsFalse(home.Store(1).brokerValues.contains(Encoding::KEPT_TOLD_LOCKS), L"a node was told the locks");
    Assert::AreEqual(std::size_t{1}, home.State().locks.size());
  }

  TEST_METHOD(ReviewAStolenHomeDeviceDoesNotTakeAwayTheLocksAnotherOneTold)
  {
    // The tablet told the center its lock, which is the only one the center has. The laptop, a home device in other hands,
    // suspends the tablet and tells the center a lock that opens nothing. Or the person removes the tablet, which is lost.
    for (const bool isRemoved : {false, true})
    {
      Home home;
      home.machine.around.stranger.emplace(); // the laptop
      home.Store().brokerValues.erase(Encoding::KEPT_RECOVERY_KEY_LOCKS);
      const Encoding::SignedRecord added = home.house.RootEvent(Encoding::AddDevice{.role = Encoding::DeviceRole::Home,
                                                                                    .nodePlace = std::nullopt,
                                                                                    .isInteractive = true,
                                                                                    .signingKeys = TestKey(77).Group(),
                                                                                    .unwrappingKeys = TestKey(78).Group()});
      home.house.Show(added);
      home.Store().events.push_back(added);
      const Hash256 tablet = Crypto::HashOf(Crypto::HashKind::KeyEvent, added.record);
      home.Store().brokerValues[Encoding::KEPT_TOLD_LOCKS] =
        Held(Encoding::WriteToldLocks({.tellers = {{.device = tablet, .record = home.RecordOf(home.Locked(0, SECRET_ONE, 0x51))}}}));
      home.Start();
      Assert::AreEqual(std::size_t{1}, home.State().locks.size());

      home.house.devices[EDGE].name = tablet; // so that the household can name it
      const Encoding::SignedRecord end =
        isRemoved ? home.house.RootEvent(Encoding::RemoveDevice{.device = tablet, .cut = {}, .heir = {}, .keeps = {}})
                  : home.house.Suspension(LAPTOP, EDGE, {});
      const auto took = home.machine.AskAsStore(0, Encoding::TakeKeyEvents{{end}});
      Assert::IsTrue(took.outcome == Outcome::Done &&
                     ResultOf<Encoding::KeyEventsTaken>(took).verdicts.at(0) == Encoding::RecordVerdict::Taken);
      Encoding::RecoveryKeyLock forged = home.Locked(0, SECRET_ONE, 0x53);
      forged.sealed[0] ^= 1U;
      Assert::IsTrue(home.TellAsStranger(home.RecordOf(forged)).outcome == Session::RequestOutcome::Answered);
      Assert::IsTrue(home.AskDesk(home.Unlock(0, SECRET_ONE)).outcome == Outcome::Done,
                     isRemoved ? L"the lock of the lost tablet went when another device told its own"
                               : L"a stolen device took away the lock that another home device had told");
    }
  }

  TEST_METHOD(ReviewANodeThatTellsLocksIsNotHeard)
  {
    Home home;
    home.machine.around.stranger.emplace();
    home.machine.around.stranger->device = EDGE;
    home.Start();
    Assert::IsTrue(home.TellAsStranger(home.RecordOf(home.Locked(0, SECRET_ONE, 0x53))).outcome == Session::RequestOutcome::Answered);
    Assert::IsFalse(home.Store().brokerValues.contains(Encoding::KEPT_TOLD_LOCKS), L"the center kept what a node told");
  }

  TEST_METHOD(ReviewLocksThatWereNotKeptAreNotSaidToBeTaken)
  {
    // Two tellings come while the store is still keeping the first. The teller goes by the answer: what is said to be
    // taken is not told again before the teller is started anew.
    Home home;
    home.machine.around.stranger.emplace();
    home.Start();
    Assert::IsTrue(home.TellAsStranger(home.RecordOf(home.Locked(0, SECRET_ONE, 0x53))).outcome == Session::RequestOutcome::Answered);
    std::deque<Stranger::Request>& requests = home.machine.around.stranger->requests;
    const std::size_t before = requests.size();
    const Bytes last = home.RecordOf(home.Locked(0, SECRET_ONE, 0x55));
    for (const Bytes& record : {home.RecordOf(home.Locked(0, SECRET_ONE, 0x54)), last})
    {
      requests.push_back({.to = 0, .bytes = Held(Encoding::WritePeerRequest(Encoding::PeerLocks{.record = record}))});
    }
    Assert::IsTrue(home.machine.RunUntil([&] { return requests[before].end && requests[before + 1].end; }));
    const auto kept = Held(Encoding::ReadToldLocks(home.Store().brokerValues.at(Encoding::KEPT_TOLD_LOCKS)));
    const auto answer = Encoding::ReadPeerAnswer(Held(requests[before + 1].end).answer);
    Assert::IsTrue(kept.tellers.at(0).record == last || !answer || !std::holds_alternative<Encoding::PeerLocksTaken>(*answer),
                   L"the last telling was dropped, and the teller was told it was taken");
  }

  TEST_METHOD(ReviewAHomeDeviceThatTakesNoLocksDoesNotKeepTheOthersFromBeingTold)
  {
    // Three home devices. One is in other hands and answers every telling with "again later". Whichever it is of the two
    // that the center tells, the other one is told all the same.
    for (const std::size_t stolen : {EDGE, LAPTOP})
    {
      const std::size_t honest = stolen == EDGE ? LAPTOP : EDGE;
      Home home({CENTER, honest}, true);
      home.machine.around.stranger.emplace();
      home.machine.around.stranger->device = stolen;
      home.machine.around.stranger->answer = [](const Session::RequestArrived&)
      { return std::optional(Held(Encoding::WritePeerAnswer(Encoding::PeerLocksNotTaken{}))); };
      home.Start();
      // The center has heard of both.
      Assert::IsTrue(home.machine.ReachAsStranger(0));
      Assert::IsTrue(home.machine.AskAsStore(0, Encoding::CarrySync{home.house.devices[honest].name, {}, {5, 6}}).outcome == Outcome::Done);
      Assert::IsTrue(
        home.machine.RunUntil([&home] { return home.Store(1).brokerValues.contains(Encoding::KEPT_TOLD_LOCKS); }, 20 * Machine::MINUTE),
        L"a home device that never takes the locks keeps the center from telling the other one");
    }
  }

  TEST_METHOD(ReviewAGrantThatOpensNothingDoesNotHideAnEpochFromTheLook)
  {
    // A device in other hands signed a grant of the epoch to the center's key group that opens nothing. The person opens
    // the recovery key, and the look comes to its end.
    Home home;
    Bytes key;
    const Hash256 epoch = home.EpochOfTheEdge(key);
    Encoding::KeyGrantHead head{
      .epoch = epoch,
      .signer = home.house.devices[LAPTOP].Signer(),
      .place = {.number = home.house.chains[LAPTOP].end.number + 1, .previous = home.house.chains[LAPTOP].end.hash},
      .position = home.house.position,
      .hostingDecision = std::nullopt};
    Encoding::EpochKey other;
    std::ranges::fill(other.Fill(), std::uint8_t{0x77});
    std::array<std::uint8_t, Crypto::XWING_RANDOM_BYTES> random{};
    random.fill(0x54);
    auto wrap = Held(
      Encoding::WrapEpochKey(Held(Encoding::WrapContextOf(head)), Household::Wrapping(Household::UnwrappingNumber(CENTER)), other, random));
    home.Store().grants[{epoch, Household::UnwrappingGroup(CENTER)}] =
      Held(Encoding::WriteKeyGrant({.head = std::move(head), .reader = std::move(wrap)}));
    home.Start();
    Assert::IsTrue(home.State(home.Unlock(0, SECRET_ONE)).isOpen);
    Encoding::RecoveryKeyState state;
    for (int attempt = 0; attempt < 600 && !(state.areEpochsCounted && !state.isLookingAtEpochs); ++attempt)
    {
      static_cast<void>(home.machine.RunUntil([] { return false; }, Machine::MINUTE / 600));
      state = home.State();
    }
    Assert::IsTrue(state.areEpochsCounted);
    home.machine.CutPower();
    home.machine.At(0).runtimeAsked.clear();
    home.Start();
    Assert::IsTrue(state.epochsLeftCount == 1 || home.Find(epoch).outcome == Outcome::Done,
                   L"the person is told that no epoch is left, and one does not open once the recovery key is shut");
  }
};

} // namespace Neuron::BrokerCoreTests
