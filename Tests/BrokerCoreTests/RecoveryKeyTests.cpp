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
  Home()
    : machine(house, {CENTER})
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
  [[nodiscard]] StoreStandIn& Store() const
  {
    return machine.At(0).store;
  }

  [[nodiscard]] OwnerAnswer AskDesk(const Encoding::BackupRequest& _request)
  {
    OwnerAnswer answer{.outcome = Outcome::Busy, .detail = 0, .body = {}};
    for (int attempt = 0; attempt < 50 && answer.outcome == Outcome::Busy; ++attempt)
    {
      if (attempt > 0)
      {
        static_cast<void>(machine.RunUntil([] { return false; }, SECOND / 10));
      }
      const auto carried = machine.Ask(0, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest(
                                            {.desk = Encoding::OwnerDesk::Backup, .body = *Encoding::WriteBackupRequest(_request)})});
      Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(carried.outcome));
      answer = *Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(carried).answer);
    }
    return answer;
  }
  [[nodiscard]] Encoding::RecoveryKeyState State(const Encoding::BackupRequest& _request = Encoding::AskRecoveryKeyState{})
  {
    const OwnerAnswer answer = AskDesk(_request);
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
  [[nodiscard]] Hash256 EpochOfTheEdge(Bytes& _outKey)
  {
    Encoding::EpochKey key;
    std::ranges::fill(key.Fill(), std::uint8_t{0x4B});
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
    record.recovery = Held(Encoding::WrapEpochKey(context, Household::Wrapping(Household::RECOVERY_KEY), key, random));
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
};

} // namespace Neuron::BrokerCoreTests
