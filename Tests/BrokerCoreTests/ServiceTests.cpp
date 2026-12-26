// Tests/BrokerCoreTests/ServiceTests.cpp
//
// What a broker does for the services of its own machine: it starts from what the store holds, answers the runtime's
// questions, commits versions, and sends calls. The other machine is played by the test, which sees what leaves.
#include "pch.h"
#include "BrokerCore/CheckRunner.h"
#include "BrokerCore/ServingParts.h"
#include "BrokerCore/SessionProofs.h"
#include "Crypto/SigningKey.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/DeviceLock.h"
#include "Encoding/StandingCertificate.h"
#include "Encoding/WorkingKeyCertificate.h"
#include "Tests/BrokerCoreTests/Books.h"
#include "Encoding/LockDesk.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/AnswerRecord.h"
#include "Encoding/AppManifest.h"
#include "Encoding/CallRecord.h"
#include "Encoding/Manifest.h"
#include "Encoding/PeerMessages.h"
#include "Tests/BrokerCoreTests/UnderLock.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/Machine.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using BrokerCore::DetailOf;
using Encoding::RIGHT_INVOKE;
using Encoding::RIGHT_READ;
using Encoding::RIGHT_WRITE;
using Encoding::ServiceDetail;
using PCode::Detail;
using PCode::Outcome;

template <class Answer> void Refused(const Answer& _answer, std::uint32_t _detail, Outcome _outcome = Outcome::Rejected)
{
  Assert::AreEqual(static_cast<std::uint32_t>(_outcome), static_cast<std::uint32_t>(_answer.outcome));
  Assert::AreEqual(_detail, _answer.detail);
}

/// One broker, on the edge unless a test says otherwise, with the other machine played by the test as the center.
struct Scene
{
  explicit Scene(std::size_t _self = EDGE)
    : machine(house, {_self}, true)
  {
    Held(machine.around.stranger).device = _self == EDGE ? CENTER : EDGE;
    Held(machine.around.stranger).answer = [](const Session::RequestArrived& _request) { return Echo(_request); };
    for (const Credential& credential : {starterHosting, counterHosting, invoke})
    {
      Store().credentials.push_back(credential);
    }
  }

  /// Answers a call with its own values, and a message of a store with itself.
  [[nodiscard]] static std::optional<Bytes> Echo(const Session::RequestArrived& _request)
  {
    const auto request = Encoding::ReadPeerRequest(_request.request);
    if (const auto* sync = std::get_if<Encoding::PeerSync>(&*request))
    {
      return *Encoding::WritePeerAnswer(Encoding::PeerSyncAnswer{.outcome = Outcome::Done, .detail = 0, .message = sync->message});
    }
    const auto call = Encoding::ReadCallRecord(std::get<Encoding::PeerCall>(*request).call);
    return *Encoding::WritePeerAnswer(Encoding::PeerCallAnswer{
      .answer =
        *Encoding::WriteAnswerRecord({.outcome = Outcome::Done, .detail = 0, .isWorkOwed = false, .handles = {}, .values = call->values}),
      .credentials = *Encoding::WriteCredentials({})});
  }

  void Start()
  {
    machine.Start();
    Assert::IsTrue(machine.RunUntil([this] { return machine.HasSaid("is ready"); }), L"the broker did not start");
  }

  [[nodiscard]] Encoding::SendCall Send() const
  {
    return {.caller = ObjectPrincipal(house.starter),
            .receiver = house.devices[CENTER].name,
            .capability = {.object = house.counter,
                           .delegation = Encoding::Delegation{Encoding::NameOf(invoke), Encoding::NameOf(starterHosting)}},
            .interfaceHash = Filled(0x52),
            .operation = 3,
            .purpose = Encoding::ReadPurpose{},
            .evidence = Encoding::EvidencePolicy::Yours,
            .passedHandles = {},
            .values = {1, 2, 3},
            .kept = {},
            .task = {}};
  }
  [[nodiscard]] Encoding::SendCall FirstSend(std::uint8_t _intent = 5) const
  {
    Encoding::SendCall send = Send();
    send.purpose = Encoding::FirstSend{.intent = Filled(_intent), .endsAtNanoseconds = WALL_START + DAY};
    send.kept = {{.name = Filled(_intent), .bytes = {_intent}}};
    return send;
  }
  /// A version as the runtime asks for one: its chunk is under the epoch the broker found for it. Where the broker finds
  /// none, the version names one that is not, and the broker has its reason to refuse it.
  [[nodiscard]] Encoding::CommitVersion Version(const Hash256& _object, std::uint32_t _type)
  {
    Encoding::ManifestChunk chunk{.address = Filled(1), .epoch = Filled(2), .writer = Filled(3)};
    const auto epoch = machine.Ask(0, Encoding::FindEpoch{.object = _object, .epoch = {}});
    if (epoch.outcome == Outcome::Done)
    {
      const auto& found = ResultOf<Encoding::EpochFound>(epoch);
      chunk.epoch = found.epoch;
      chunk.writer = found.writer;
    }
    return {.object = _object,
            .follows = {_object},
            .delegation = {},
            .intent = {},
            .objectType = _type,
            .contentVersion = 1,
            .chunks = {chunk},
            .served = {},
            .kept = {}};
  }

  /// What hands `_holder` more objects than one check has rounds in which to ask the store for a creation. The store holds
  /// the creations, and the broker has not read them.
  [[nodiscard]] std::vector<Encoding::RemoteCapability> HandOver(const Hash256& _holder, std::vector<Credential>& _outTokens)
  {
    std::vector<Encoding::RemoteCapability> handles;
    for (const Hash256& object : house.CreateMany(BrokerCore::CHECK_ROUNDS_MAX + 5))
    {
      _outTokens.push_back(house.Token(CENTER, ObjectPrincipal(_holder), object, RIGHT_INVOKE));
      handles.push_back({object, Encoding::Delegation{Encoding::NameOf(_outTokens.back()), {}}});
    }
    machine.At(0).store.creations.insert(house.creations.begin(), house.creations.end());
    return handles;
  }

  [[nodiscard]] StoreStandIn& Store() const
  {
    return machine.At(0).store;
  }
  [[nodiscard]] std::vector<Session::RequestArrived>& Left()
  {
    return Held(machine.around.stranger).arrived;
  }
  [[nodiscard]] Encoding::PeerCall LastCall()
  {
    return std::get<Encoding::PeerCall>(*Encoding::ReadPeerRequest(Left().back().request));
  }
  void RefusesToSend(const Encoding::SendCall& _send, std::uint32_t _detail, Outcome _outcome = Outcome::Rejected)
  {
    const std::uint64_t before = Store().Number();
    Refused(machine.Ask(0, _send), _detail, _outcome);
    Assert::IsTrue(Left().empty(), L"it left all the same");
    Assert::AreEqual(before, Store().Number(), L"it took a number all the same");
  }

  Household house;
  Credential starterHosting = house.Hosting(CENTER, house.starter, EDGE, house.task);
  Credential counterHosting = house.Hosting(CENTER, house.counter, CENTER, house.task);
  Credential invoke = house.Token(CENTER, ObjectPrincipal(house.starter), house.counter, RIGHT_INVOKE);
  Machine machine;
};

} // namespace

TEST_CLASS(StartTests)
{
public:
  static void EndsWith(Scene& _scene, std::string_view _words)
  {
    _scene.machine.Start();
    Assert::IsTrue(_scene.machine.RunUntil([&_scene] { return _scene.machine.At(0).exitStatus.has_value(); }), L"it did not end");
    Assert::AreEqual(BrokerCore::EXIT_NOT_STARTED, Held(_scene.machine.At(0).exitStatus));
    Assert::IsTrue(_scene.machine.HasSaid(_words), L"it did not say why");
  }

  TEST_METHOD(ABrokerSaysWhatItDoesNotProtect)
  {
    Scene scene;
    scene.Start();
    Assert::IsTrue(scene.machine.HasSaid("fixture keys"));
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.HasSaid("no independent expert has reviewed"); }));
  }

  TEST_METHOD(AStoreWithoutKeysIsThatOfAMachineThatIsNoDeviceYet)
  {
    // It starts, and serves nothing (ADR-125; KnownMachineTests has the rest).
    Scene scene;
    scene.Store().brokerValues.clear();
    scene.machine.Start();
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.HasSaid("no device of anyone's yet"); }));
    Assert::IsFalse(scene.machine.At(0).exitStatus.has_value());
    Assert::IsFalse(scene.machine.HasSaid("The identity broker is ready. "));
  }

  TEST_METHOD(KeysThatDoNotRead)
  {
    Scene scene;
    scene.Store().brokerValues[Encoding::KEPT_DEVICE_KEYS].pop_back();
    EndsWith(scene, "keys can't be read");
  }

  TEST_METHOD(KeysUnderTheLockOfATestAreOpenedAtTheStart)
  {
    // A device whose keys were never in the store in the clear (ADR-144). In this stage its lock is a stand-in's, which
    // the broker opens by itself, and it says so.
    Scene scene;
    PutUnderLock(scene.Store());
    const Bytes kept = scene.Store().brokerValues.at(Encoding::KEPT_DEVICE_KEYS);
    scene.machine.Start();
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.HasSaid("The identity broker is ready. "); }),
                   L"a device under a stand-in's lock did not start");
    Assert::IsTrue(scene.machine.HasSaid("under the lock of a test"));
    Assert::IsFalse(scene.machine.HasSaid("lie open in the store"));
    Assert::IsTrue(scene.Store().brokerValues.at(Encoding::KEPT_DEVICE_KEYS) == kept, L"starting wrote the keys again");
  }

  // ---- A device that starts locked (ADR-144) ----

  using Secret = std::array<std::uint8_t, Encoding::DEVICE_LOCK_SECRET_BYTES>;

  [[nodiscard]] static Secret SecretOfTheTest()
  {
    return LockSecretOfTheTests();
  }

  /// A device whose keys are under a lock that nothing opens by itself, started.
  static void StartLocked(Scene& _scene)
  {
    PutUnderLock(_scene.Store(), SecretOfTheTest());
    _scene.machine.Start();
    Assert::IsTrue(_scene.machine.RunUntil([&_scene] { return _scene.machine.HasSaid("this machine is locked"); }),
                   L"it did not say that it is locked");
    Assert::IsFalse(_scene.machine.At(0).exitStatus.has_value(), L"a locked broker ended");
  }

  [[nodiscard]] static Encoding::OwnerAnswer AskLockDesk(Scene& _scene, const Encoding::LockRequest& _request)
  {
    const auto answer = _scene.machine.Ask(0, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest(
                                                {.desk = Encoding::OwnerDesk::Lock, .body = *Encoding::WriteLockRequest(_request)})});
    Assert::IsTrue(answer.outcome == Outcome::Done, L"the desk where a device is unlocked did not answer");
    return *Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer);
  }

  [[nodiscard]] static Encoding::LockStateShown LockStateOf(Scene& _scene)
  {
    const Encoding::OwnerAnswer answer = AskLockDesk(_scene, Encoding::AskLockState{});
    Assert::IsTrue(answer.outcome == Outcome::Done);
    return std::get<Encoding::LockStateShown>(*Encoding::ReadLockResult(answer.body));
  }

  [[nodiscard]] static Encoding::AskUnlock Unlocking(Bytes _typed = TypedOfTheTests(),
                                                     Encoding::DeviceLockKind _kind = Encoding::DeviceLockKind::StandIn)
  {
    return {.kind = _kind, .typed = std::move(_typed)};
  }

  static void RequireLocked(Scene& _scene)
  {
    const Encoding::LockStateShown state = LockStateOf(_scene);
    Assert::IsTrue(state.standing == Encoding::LockStanding::Locked && state.waysIn == std::vector{Encoding::DeviceLockKind::StandIn});
  }

  TEST_METHOD(ADeviceWhoseLockNothingOpensStartsLockedAndServesNothing)
  {
    Scene scene;
    StartLocked(scene);
    const Bytes kept = scene.Store().brokerValues.at(Encoding::KEPT_DEVICE_KEYS);
    RequireLocked(scene);

    // Whatever the runtime or the store asks gets the one answer, and nothing leaves the machine.
    const std::uint32_t locked = static_cast<std::uint32_t>(Encoding::ServiceDetail::DeviceLocked);
    for (const Encoding::RuntimeToBroker& request :
         {Encoding::RuntimeToBroker{scene.Send()}, Encoding::RuntimeToBroker{Encoding::FindHosts{scene.house.counter}},
          Encoding::RuntimeToBroker{Encoding::OwnerAsks{*Encoding::WriteOwnerRequest(
            {.desk = Encoding::OwnerDesk::Identity, .body = *Encoding::WriteIdentityRequest(Encoding::AskDevices{})})}}})
    {
      const auto answer = scene.machine.Ask(0, request);
      Assert::IsTrue(answer.outcome == Outcome::Rejected && answer.detail == locked, L"a locked broker served the runtime");
    }
    const auto asStore = scene.machine.AskAsStore(0, Encoding::TakeKeyEvents{{scene.Store().events.front()}});
    Assert::IsTrue(asStore.outcome == Outcome::Rejected && asStore.detail == locked, L"a locked broker served the store");
    Assert::IsTrue(scene.Left().empty(), L"a locked broker sent something");
    // Nobody reaches it: it has no key to prove a session with.
    Assert::IsFalse(scene.machine.ReachAsStranger(0), L"a locked broker took a session");

    // It wrote nothing, and drew no keys in place of those it can't read.
    Assert::IsTrue(scene.Store().brokerValues.at(Encoding::KEPT_DEVICE_KEYS) == kept);
    Assert::IsFalse(scene.Store().brokerValues.contains(Encoding::KEPT_MACHINE_KEYS));
    Assert::IsFalse(scene.machine.At(0).exitStatus.has_value());
  }

  TEST_METHOD(ALockedDeviceStaysLockedForAWrongSecret)
  {
    Scene scene;
    StartLocked(scene);
    const std::uint32_t wrong = static_cast<std::uint32_t>(Encoding::ServiceDetail::WrongLockSecret);
    Bytes other = TypedOfTheTests();
    other.back() ^= 1u;
    Bytes longer = TypedOfTheTests();
    longer.push_back('0');
    const Secret secret = SecretOfTheTest();
    const Secret known = Encoding::StandInLockSecret();
    // Another text, nothing, the secret itself and the secret everybody knows in the place of what is typed, and the
    // right text for a way in of another kind.
    for (const Encoding::AskUnlock& asked :
         {Unlocking(other), Unlocking(longer), Unlocking(Bytes{}), Unlocking(Bytes(secret.begin(), secret.end())),
          Unlocking(Bytes(known.begin(), known.end())), Unlocking(TypedOfTheTests(), Encoding::DeviceLockKind::PinAndChip),
          Unlocking(TypedOfTheTests(), Encoding::DeviceLockKind::SecurityKeyAfterPin),
          Unlocking(TypedOfTheTests(), Encoding::DeviceLockKind::ByItself)})
    {
      const Encoding::OwnerAnswer answer = AskLockDesk(scene, asked);
      Assert::IsTrue(answer.outcome == Outcome::Rejected && answer.detail == wrong && answer.body.empty(),
                     L"a wrong secret was not refused");
    }
    // What does not read as a request of this desk is refused as that.
    const auto unread =
      scene.machine.Ask(0, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest({.desk = Encoding::OwnerDesk::Lock, .body = Bytes{1, 0, 9}})});
    const auto answer = *Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(unread).answer);
    Assert::IsTrue(answer.outcome == Outcome::Rejected && answer.detail == static_cast<std::uint32_t>(PCode::Detail::BadValue));
    RequireLocked(scene);
    Assert::IsFalse(scene.machine.HasSaid("The identity broker is ready. "));
  }

  TEST_METHOD(ALockedDeviceServesOnceItsLockIsOpened)
  {
    Scene scene;
    StartLocked(scene);
    const Bytes kept = scene.Store().brokerValues.at(Encoding::KEPT_DEVICE_KEYS);
    const Encoding::OwnerAnswer answer = AskLockDesk(scene, Unlocking());
    Assert::IsTrue(answer.outcome == Outcome::Done);
    Assert::IsTrue(std::holds_alternative<Encoding::DeviceUnlocked>(*Encoding::ReadLockResult(answer.body)));
    // What is asked before it has read the rest waits, as at any start, and is served.
    Assert::IsTrue(scene.machine.Ask(0, scene.Send()).outcome == Outcome::Done, L"an unlocked device did not serve");
    Assert::IsTrue(scene.machine.HasSaid("The identity broker is ready. "));
    Assert::AreEqual(std::size_t{1}, scene.Left().size());

    // The lock is open in the broker's memory alone: the store holds what it held.
    Assert::IsTrue(scene.Store().brokerValues.at(Encoding::KEPT_DEVICE_KEYS) == kept);
    const Encoding::LockStateShown state = LockStateOf(scene);
    Assert::IsTrue(state.standing == Encoding::LockStanding::Unlocked && state.waysIn == std::vector{Encoding::DeviceLockKind::StandIn});
    // A secret given to an unlocked device is tried against nothing: right or wrong, the answer is how the lock stands.
    for (const Bytes& typed : {TypedOfTheTests(), Bytes(6, '0')})
    {
      const Encoding::OwnerAnswer again = AskLockDesk(scene, Unlocking(typed));
      Assert::IsTrue(again.outcome == Outcome::Done);
      Assert::IsTrue(std::get<Encoding::LockStateShown>(*Encoding::ReadLockResult(again.body)) == state);
    }
  }

  // ---- Locking is stopping (ADR-144) ----

  [[nodiscard]] static Encoding::RuntimeToBrokerAnswer TellSeat(Scene& _scene, Encoding::SeatState _seat)
  {
    return _scene.machine.Ask(0, Encoding::TellSeat{.seat = _seat});
  }

  TEST_METHOD(ADeviceThatAPersonUnlockedLocksWhenItIsToldThatTheSeatWasLeft)
  {
    Scene scene;
    StartLocked(scene);
    Assert::IsTrue(AskLockDesk(scene, Unlocking()).outcome == Outcome::Done);
    Assert::IsTrue(scene.machine.Ask(0, scene.Send()).outcome == Outcome::Done);
    const Bytes kept = scene.Store().brokerValues.at(Encoding::KEPT_DEVICE_KEYS);

    // Somebody is at it: nothing ends, and the broker says that it goes by the seat.
    const auto taken = TellSeat(scene, Encoding::SeatState::Taken);
    Assert::IsTrue(taken.outcome == Outcome::Done && ResultOf<Encoding::SeatTold>(taken).isKept);
    Assert::IsFalse(scene.machine.At(0).exitStatus.has_value());

    // The seat was left: the broker says that it locks, and ends with the status the launcher starts everything again
    // for. It ends in the turn in which it answers, so the answer may be lost with it, and nobody waits for one here.
    scene.machine.At(0).runtimeAsked.emplace_back(
      RuntimeAsked{.request = Encoding::TellSeat{.seat = Encoding::SeatState::Left}, .timeLeftNanoseconds = 20 * SECOND});
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.At(0).exitStatus.has_value(); }), L"it did not end");
    Assert::AreEqual(BrokerCore::EXIT_LOCKED, Held(scene.machine.At(0).exitStatus));
    Assert::AreEqual(Encoding::STATUS_DEVICE_LOCKS, BrokerCore::EXIT_LOCKED);
    Assert::IsTrue(scene.Store().brokerValues.at(Encoding::KEPT_DEVICE_KEYS) == kept, L"locking wrote the keys");

    // What starts again is locked, as at any start, and opens for the same secret.
    scene.machine.Start();
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return LockStateOf(scene).standing == Encoding::LockStanding::Locked; }));
    Assert::IsTrue(AskLockDesk(scene, Unlocking()).outcome == Outcome::Done);
    Assert::IsTrue(scene.machine.Ask(0, scene.Send()).outcome == Outcome::Done, L"it did not serve after the second unlocking");
  }

  TEST_METHOD(ADeviceThatAPersonUnlockedLocksWhenNobodySaysThatSomebodyIsAtIt)
  {
    Scene scene;
    StartLocked(scene);
    Assert::IsTrue(AskLockDesk(scene, Unlocking()).outcome == Outcome::Done);
    Assert::IsTrue(scene.machine.Ask(0, scene.Send()).outcome == Outcome::Done);

    // While it is told every ten minutes that somebody is there, it stays open for an hour. Asking how the lock stands,
    // or anything else, is no sign of a person.
    for (int tenMinutes = 0; tenMinutes < 6; ++tenMinutes)
    {
      scene.machine.Wait(10 * Machine::MINUTE);
      Assert::IsFalse(scene.machine.At(0).exitStatus.has_value(), L"it locked while somebody was at it");
      Assert::IsTrue(TellSeat(scene, Encoding::SeatState::Taken).outcome == Outcome::Done);
    }
    scene.machine.Wait(BrokerCore::SEAT_IDLE_NANOSECONDS - Machine::MINUTE);
    Assert::IsTrue(LockStateOf(scene).standing == Encoding::LockStanding::Unlocked);
    Assert::IsFalse(scene.machine.At(0).exitStatus.has_value(), L"it locked before the quarter of an hour was over");
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.At(0).exitStatus.has_value(); }, 2 * Machine::MINUTE),
                   L"a device that nobody was at stayed open");
    Assert::AreEqual(BrokerCore::EXIT_LOCKED, Held(scene.machine.At(0).exitStatus));
    Assert::IsTrue(scene.machine.HasSaid("nobody was at it"));
  }

  // Attack on 97d484e. The monotonic clock goes on while a machine sleeps (QueryInterruptTimePrecise), and no process
  // gets a turn meanwhile. What wakes it is also what the runtime takes for a person.
  class Sleeper final : public Platform::Program
  {
  public:
    Sleeper(Platform::Port& _port, const std::uint64_t& _untilNanoseconds)
      : m_port(_port),
        m_broker(_port),
        m_untilNanoseconds(_untilNanoseconds)
    {
    }
    [[nodiscard]] Platform::NextTurn Start() noexcept override
    {
      return m_broker.Start();
    }
    [[nodiscard]] Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override
    {
      if (std::holds_alternative<Platform::TimedOut>(_event) && m_port.MonotonicNanoseconds() < m_untilNanoseconds)
      {
        return {.deadlineNanoseconds = m_untilNanoseconds + 10 * SECOND}; // asleep: nothing runs, and time goes on
      }
      return m_broker.OnEvent(_event);
    }

  private:
    Platform::Port& m_port;
    BrokerCore::Broker m_broker;
    const std::uint64_t& m_untilNanoseconds;
  };

  TEST_METHOD(ADeviceThatSleptLongerThanAQuarterOfAnHourLocksWhateverWakesIt)
  {
    const Household house;
    std::uint64_t asleepUntil = 0;
    Machine machine(house, {EDGE}, false, 1,
                    [&asleepUntil](Platform::Port& _port) { return std::make_unique<Sleeper>(_port, asleepUntil); });
    PutUnderLock(machine.At(0).store, SecretOfTheTest());
    machine.Start();
    Assert::IsTrue(machine.RunUntil([&machine] { return machine.HasSaid("this machine is locked"); }));
    const auto lock = machine.Ask(0, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest(
                                       {.desk = Encoding::OwnerDesk::Lock, .body = *Encoding::WriteLockRequest(Unlocking())})});
    Assert::IsTrue(lock.outcome == Outcome::Done);
    Assert::IsTrue(machine.Ask(0, Encoding::TellSeat{.seat = Encoding::SeatState::Taken}).outcome == Outcome::Done);
    machine.Wait(Machine::MINUTE);

    // The lid is closed for eight hours, and then somebody touches the pointer.
    asleepUntil = UINT64_MAX / 2;
    machine.Wait(8 * HOUR);
    machine.At(0).runtimeAsked.emplace_back(
      RuntimeAsked{.request = Encoding::TellSeat{.seat = Encoding::SeatState::Taken}, .timeLeftNanoseconds = 20 * SECOND});
    Assert::IsTrue(machine.RunUntil([&machine] { return machine.At(0).exitStatus.has_value(); }),
                   L"a device that nobody was at for eight hours stayed open for whoever woke it");
    Assert::AreEqual(BrokerCore::EXIT_LOCKED, Held(machine.At(0).exitStatus));
  }

  TEST_METHOD(ADeviceWhoseLockOpensByItselfHasNothingToLockWith)
  {
    // A node, a cache device that nobody sits at, and in this stage every device the product makes. It would only start
    // again and open itself, so it says that it doesn't lock, and no time without a person ends it.
    Scene scene;
    PutUnderLock(scene.Store());
    scene.machine.Start();
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.HasSaid("The identity broker is ready. "); }));
    const auto left = TellSeat(scene, Encoding::SeatState::Left);
    Assert::IsTrue(left.outcome == Outcome::Done && !ResultOf<Encoding::SeatTold>(left).isKept);
    scene.machine.Wait(2 * BrokerCore::SEAT_IDLE_NANOSECONDS);
    Assert::IsFalse(scene.machine.At(0).exitStatus.has_value(), L"a device that opens by itself locked");
    Assert::IsTrue(scene.machine.Ask(0, scene.Send()).outcome == Outcome::Done);
  }

  TEST_METHOD(ALockedDeviceIsToldNothingAboutItsSeat)
  {
    Scene scene;
    StartLocked(scene);
    for (const Encoding::SeatState seat : {Encoding::SeatState::Taken, Encoding::SeatState::Left})
    {
      const auto answer = TellSeat(scene, seat);
      Assert::IsTrue(answer.outcome == Outcome::Rejected &&
                     answer.detail == static_cast<std::uint32_t>(Encoding::ServiceDetail::DeviceLocked));
    }
    scene.machine.Wait(2 * BrokerCore::SEAT_IDLE_NANOSECONDS);
    Assert::IsFalse(scene.machine.At(0).exitStatus.has_value(), L"a locked broker ended");
    RequireLocked(scene);
  }

  // What the device is to the others when it is locked next (ADR-144).
  TEST_METHOD(ADeviceThatAPersonUnlockedKeepsANewStandingKeyThatAnotherDeviceTakes)
  {
    Scene scene;
    StartLocked(scene);
    const auto isKept = [&scene] { return scene.Store().brokerValues.contains(Encoding::KEPT_STANDING_KEYS); };
    Assert::IsFalse(isKept(), L"a device that nobody unlocked has a standing key");
    Assert::IsTrue(AskLockDesk(scene, Unlocking()).outcome == Outcome::Done);
    Assert::IsTrue(scene.machine.RunUntil(isKept), L"an unlocked device kept no standing key");

    const Household::Device& edge = scene.house.devices[EDGE];
    const auto kept = Encoding::ReadStandingKeys(scene.Store().brokerValues.at(Encoding::KEPT_STANDING_KEYS));
    Assert::IsTrue(kept.has_value() && kept->secrets.size() == 1, L"what it kept does not read");
    const auto standing = Encoding::ReadStandingCertificate(kept->certificate);
    const auto working = Encoding::ReadWorkingKeyCertificate(edge.certificate.item);
    Assert::IsTrue(standing.has_value() && working.has_value());
    Assert::IsTrue(standing->signer == edge.Signer());
    // It is no key the device has otherwise, and it ends after 30 days or with the working key's certificate.
    Assert::IsFalse(standing->standingKeys == edge.workingKey.Group() || standing->standingKeys == edge.deviceKey.Group());
    Assert::IsTrue(standing->issuedAtNanoseconds >= WALL_START && standing->issuedAtNanoseconds < WALL_START + HOUR);
    Assert::AreEqual(std::min(standing->issuedAtNanoseconds + 30 * DAY, working->expiresAtNanoseconds), standing->expiresAtNanoseconds);

    // With what the store holds in the clear, and nothing else, a session key is proved to another device of yours.
    const Crypto::SigningKey key(kept->secrets[0].Bytes().first<Crypto::ED25519_SEED_BYTES>());
    const auto proofOf = [&](const Encoding::StandingKeys& _kept, const Crypto::SessionPublicKey& _sessionKey)
    {
      const Bytes session = *Encoding::WriteLockedSessionCertificate(
        {.device = edge.name,
         .standingCertificate = Crypto::HashOf(Crypto::HashKind::StandingCertificate, _kept.certificate),
         .sessionKey = _sessionKey,
         .issuedAtNanoseconds = WALL_START,
         .expiresAtNanoseconds = WALL_START + DAY});
      const Hash256 name = Crypto::HashOf(Crypto::HashKind::LockedSessionCertificate, session);
      Encoding::Signature signature{.algorithm = static_cast<std::uint32_t>(key.Algorithm()), .bytes = Bytes(key.SignatureBytes())};
      Assert::IsTrue(key.Sign(name, signature.bytes));
      return *Encoding::WriteLockedSessionProof(
        {.machineKeys = edge.deviceKey.Group(),
         .workingKeyCertificate = edge.certificate.item,
         .workingKeySignatures = edge.certificate.signatures,
         .standingCertificate = _kept.certificate,
         .standingSignatures = _kept.signatures,
         .sessionCertificate = session,
         .sessionSignatures = *Encoding::WriteSignatureRecord(
           {.subject = name, .groups = {{.keyGroup = *Encoding::NameOf(standing->standingKeys), .signatures = {std::move(signature)}}}})});
    };
    const Books center(scene.house);
    BrokerCore::SessionProofs proofs(*center.port,
                                     {.identity = center.identity.get(), .machine = nullptr, .clock = &center.identity->clock});
    Crypto::SessionPublicKey sessionKey{};
    sessionKey.fill(7);
    Assert::IsTrue(proofs.OwnerOf(Session::HandshakeRole::Answerer, sessionKey, proofOf(*kept, sessionKey)) ==
                     Session::PeerName{.kind = Session::PeerKind::Locked, .name = edge.name},
                   L"another device does not take the standing key that was kept");

    // The next unlocking makes another, in the place of this one.
    scene.machine.CutPower();
    scene.machine.Start();
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.HasSaid("this machine is locked"); }));
    Assert::IsTrue(scene.Store().brokerValues.at(Encoding::KEPT_STANDING_KEYS) == *Encoding::WriteStandingKeys(*kept),
                   L"a start changed the standing key");
    Assert::IsTrue(AskLockDesk(scene, Unlocking()).outcome == Outcome::Done);
    Assert::IsTrue(scene.machine.RunUntil(
                     [&scene, &kept]
                     { return scene.Store().brokerValues.at(Encoding::KEPT_STANDING_KEYS) != *Encoding::WriteStandingKeys(*kept); }),
                   L"the second unlocking made no new standing key");
    const auto next = Encoding::ReadStandingKeys(scene.Store().brokerValues.at(Encoding::KEPT_STANDING_KEYS));
    Assert::IsTrue(next.has_value() && !(next->secrets == kept->secrets));
  }

  // The whole of it with two brokers: the edge is unlocked once, locked again by a new start, and then syncs with the
  // center as a locked device, in both directions, until somebody unlocks it (ADR-144).
  TEST_METHOD(ALockedDeviceSyncsWithAnotherUnderItsStandingKeyUntilItIsUnlocked)
  {
    const Household house;
    Machine machine(house, {EDGE, CENTER});
    StoreStandIn& edge = machine.At(0).store;
    StoreStandIn& center = machine.At(1).store;
    const Hash256 edgeName = house.devices[EDGE].name;
    const Hash256 centerName = house.devices[CENTER].name;
    PutUnderLock(edge, SecretOfTheTest());
    const auto unlock = [&machine]
    {
      const auto answer = machine.Ask(0, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest(
                                           {.desk = Encoding::OwnerDesk::Lock, .body = *Encoding::WriteLockRequest(Unlocking())})});
      return Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer)->outcome == Outcome::Done;
    };
    const auto round = [&machine](std::size_t _from, const Hash256& _to, Bytes _message)
    { return machine.AskAsStore(_from, Encoding::CarrySync{.device = _to, .objects = {}, .message = std::move(_message)}); };
    machine.Start();
    Assert::IsTrue(machine.RunUntil([&machine] { return machine.HasSaid("this machine is locked"); }));
    // Never unlocked, it has no standing key, and so it is nobody to the center.
    Assert::IsFalse(machine.HasSaid("It receives from your other devices"));
    Assert::IsTrue(round(0, centerName, {1}).detail == static_cast<std::uint32_t>(Encoding::ServiceDetail::DeviceLocked));

    Assert::IsTrue(unlock());
    Assert::IsTrue(machine.RunUntil([&edge] { return edge.brokerValues.contains(Encoding::KEPT_STANDING_KEYS); }));
    machine.CutPower();
    machine.Start();
    Assert::IsTrue(machine.RunUntil([&machine] { return machine.HasSaid("It receives from your other devices"); }),
                   L"a device with a standing key did not start as one that receives");

    // The edge's store asks a round of the center. The center answers a locked device, and its store is told so.
    center.syncAnswer = {.objects = {}, .described = {}, .message = {7, 7}};
    edge.syncAnswer = {.objects = {}, .described = {}, .message = {9}};
    const auto asked = round(0, centerName, {5, 6});
    Assert::IsTrue(asked.outcome == Outcome::Done, L"a locked device's round did not reach the center");
    Assert::IsTrue(ResultOf<Encoding::SyncCarried>(asked) == Encoding::SyncCarried{.message = {7, 7}, .isBelieved = true});
    Assert::AreEqual(std::size_t{1}, center.syncsServed.size());
    Assert::IsTrue(center.syncsServed[0].device == edgeName && center.syncsServed[0].message == Bytes{5, 6});
    Assert::IsFalse(center.syncsServed[0].isBelieved, L"the center's store was not told that the device is locked");

    // And the center's round is carried to it over the session the edge made. The edge believes the center.
    const auto carried = round(1, edgeName, {8});
    Assert::IsTrue(carried.outcome == Outcome::Done, L"no round was carried to the locked device");
    Assert::IsTrue(ResultOf<Encoding::SyncCarried>(carried) == Encoding::SyncCarried{.message = {9}, .isBelieved = false});
    Assert::AreEqual(std::size_t{1}, edge.syncsServed.size());
    Assert::IsTrue(edge.syncsServed[0].device == centerName && edge.syncsServed[0].isBelieved);

    // What the round brings is judged by the log, as on any device. Everything else is still answered as locked.
    const auto taken = machine.AskAsStore(0, Encoding::TakeKeyEvents{.events = {house.events.back()}});
    Assert::IsTrue(taken.outcome == Outcome::Done, L"a locked device did not judge a key event");
    const auto refused = machine.Ask(0, Encoding::FindHosts{house.counter});
    Assert::IsTrue(refused.outcome == Outcome::Rejected &&
                   refused.detail == static_cast<std::uint32_t>(Encoding::ServiceDetail::DeviceLocked));
    const std::uint64_t numberBefore = edge.Number();

    // Unlocked, it is the device again: its locked session is gone, and the center believes what it answers.
    Assert::IsTrue(unlock());
    Assert::IsTrue(machine.RunUntil([&machine] { return machine.HasSaid("The identity broker is ready. "); }));
    Assert::AreEqual(numberBefore, edge.Number(), L"a locked device put something on its chain");
    Assert::IsTrue(machine.RunUntil(
                     [&]
                     {
                       const auto again = round(1, edgeName, {8});
                       return again.outcome == Outcome::Done && ResultOf<Encoding::SyncCarried>(again).isBelieved;
                     },
                     std::uint64_t{300} * SECOND),
                   L"the unlocked device was not reached as itself");
    Assert::IsTrue(edge.syncsServed.back().isBelieved);
  }

  // The round of another device is still with the locked device's store when somebody unlocks the device. The answer
  // comes back to a broker that has ended what asked for it.
  TEST_METHOD(ReviewAnAnswerThatComesAfterTheUnlockingFindsNobodyWhoIsGone)
  {
    const Household house;
    Machine machine(house, {EDGE, CENTER});
    StoreStandIn& edge = machine.At(0).store;
    PutUnderLock(edge, SecretOfTheTest());
    const auto unlock = [&machine]
    {
      const auto answer = machine.Ask(0, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest(
                                           {.desk = Encoding::OwnerDesk::Lock, .body = *Encoding::WriteLockRequest(Unlocking())})});
      return Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer)->outcome == Outcome::Done;
    };
    machine.Start();
    Assert::IsTrue(machine.RunUntil([&machine] { return machine.HasSaid("this machine is locked"); }));
    Assert::IsTrue(unlock());
    Assert::IsTrue(machine.RunUntil([&edge] { return edge.brokerValues.contains(Encoding::KEPT_STANDING_KEYS); }));
    machine.CutPower();
    machine.Start();
    Assert::IsTrue(machine.RunUntil([&machine] { return machine.HasSaid("It receives from your other devices"); }));
    // The edge makes its locked session, and then the center asks.
    Assert::IsTrue(
      machine.AskAsStore(0, Encoding::CarrySync{.device = house.devices[CENTER].name, .objects = {}, .message = {5}}).outcome ==
      Outcome::Done);
    edge.isSlowToServe = true;
    machine.At(1).storeAsked.emplace_back(
      StoreAsked{.request = Encoding::CarrySync{.device = house.devices[EDGE].name, .objects = {}, .message = {8}},
                 .timeLeftNanoseconds = 20 * SECOND});
    static_cast<void>(machine.RunUntil([] { return false; }, 2 * SECOND));
    const std::size_t readyCount = machine.SaidCount("The identity broker is ready. ");
    Assert::IsTrue(unlock());
    edge.isSlowToServe = false;
    Assert::IsTrue(machine.RunUntil([&] { return machine.SaidCount("The identity broker is ready. ") > readyCount; }));
    static_cast<void>(machine.RunUntil([] { return false; }, 5 * SECOND));
    Assert::AreEqual(std::size_t{1}, edge.syncsServed.size(), L"the round was not with the store at the unlocking");
    Assert::IsFalse(machine.At(0).exitStatus.has_value());
  }

  // Whoever writes to a locked device's disk writes the standing key too. A locked broker takes one only where the
  // log bears it out, and otherwise stays shut to everybody.
  TEST_METHOD(ALockedDeviceReceivesNothingUnderAStandingKeyThatTheLogDoesNotBearOut)
  {
    Scene scene;
    StartLocked(scene);
    Assert::IsTrue(AskLockDesk(scene, Unlocking()).outcome == Outcome::Done);
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.Store().brokerValues.contains(Encoding::KEPT_STANDING_KEYS); }));
    const Bytes good = scene.Store().brokerValues.at(Encoding::KEPT_STANDING_KEYS);
    const Encoding::StandingKeys kept = *Encoding::ReadStandingKeys(good);
    const Encoding::StandingCertificate standing = *Encoding::ReadStandingCertificate(kept.certificate);
    const Household::Device& edge = scene.house.devices[EDGE];
    const Household::Device& center = scene.house.devices[CENTER];
    const auto signedBy = [&kept](const Encoding::StandingCertificate& _certificate, const TestKey& _key)
    {
      Encoding::StandingKeys changed = kept;
      changed.certificate = *Encoding::WriteStandingCertificate(_certificate);
      changed.signatures = _key.Sign(Crypto::HashOf(Crypto::HashKind::StandingCertificate, changed.certificate));
      return *Encoding::WriteStandingKeys(changed);
    };
    const auto startsReceiving = [&scene](const Bytes& _standing, std::optional<std::uint64_t> _wallClock = {})
    {
      const std::size_t lockedCount = scene.machine.SaidCount("until it is unlocked."); // the last line it says
      const std::size_t receivingCount = scene.machine.SaidCount("It receives from your other devices");
      scene.machine.CutPower();
      scene.Store().brokerValues[Encoding::KEPT_STANDING_KEYS] = _standing;
      if (_wallClock)
      {
        scene.machine.SetWallClock(*_wallClock);
      }
      scene.machine.Start();
      Assert::IsTrue(scene.machine.RunUntil([&] { return scene.machine.SaidCount("until it is unlocked.") > lockedCount; }),
                     L"it did not start locked");
      return scene.machine.SaidCount("It receives from your other devices") > receivingCount;
    };
    Assert::IsTrue(startsReceiving(good), L"the standing key it kept itself is not taken");

    // Secrets of another key than the certificate names.
    Encoding::StandingKeys other = kept;
    other.secrets = {TestKey(77).Secret()};
    Assert::IsFalse(startsReceiving(*Encoding::WriteStandingKeys(other)));
    // A key that the test certifies itself: signed by nobody, by the device key, by another device's working key, for
    // another device, for too long, or the working key itself.
    Encoding::StandingCertificate forged = standing;
    forged.standingKeys = TestKey(77).Group();
    other.certificate = *Encoding::WriteStandingCertificate(forged);
    Assert::IsFalse(startsReceiving(*Encoding::WriteStandingKeys(other)), L"a certificate that nobody signed was taken");
    Assert::IsFalse(startsReceiving(signedBy(standing, edge.deviceKey)));
    Assert::IsFalse(startsReceiving(signedBy(standing, center.workingKey)));
    forged = standing;
    forged.signer = center.Signer();
    Assert::IsFalse(startsReceiving(signedBy(forged, center.workingKey)), L"another device's standing key was taken");
    forged = standing;
    forged.expiresAtNanoseconds = forged.issuedAtNanoseconds + 31 * DAY;
    Assert::IsFalse(startsReceiving(signedBy(forged, edge.workingKey)), L"a standing key for more than 30 days was taken");
    forged = standing;
    forged.standingKeys = edge.workingKey.Group();
    other = kept;
    other.certificate = *Encoding::WriteStandingCertificate(forged);
    other.signatures = edge.workingKey.Sign(Crypto::HashOf(Crypto::HashKind::StandingCertificate, other.certificate));
    other.secrets = {edge.workingKey.Secret()};
    Assert::IsFalse(startsReceiving(*Encoding::WriteStandingKeys(other)), L"the working key was taken as a standing key");
    // What does not read, and a key whose time is over.
    Assert::IsFalse(startsReceiving(Bytes{1, 0, 9}));
    Assert::IsFalse(startsReceiving(good, standing.expiresAtNanoseconds + 2 * DAY), L"a standing key was taken after its time");
    // Whatever stands there, the device still unlocks.
    Assert::IsTrue(AskLockDesk(scene, Unlocking()).outcome == Outcome::Done);
  }

  // A device whose lock anybody opens is never locked, and so has nothing to be when it is.
  TEST_METHOD(ADeviceThatOpensItselfKeepsNoStandingKey)
  {
    Scene scene;
    PutUnderLock(scene.Store());
    scene.Start();
    Assert::IsTrue(scene.machine.Ask(0, scene.Send()).outcome == Outcome::Done);
    static_cast<void>(scene.machine.RunUntil([] { return false; }, 10 * SECOND));
    Assert::IsFalse(scene.Store().brokerValues.contains(Encoding::KEPT_STANDING_KEYS));
  }

  TEST_METHOD(AnUnlockedDeviceIsLockedAgainAfterItStartsAgain)
  {
    // Unlocked is a state of the broker's memory. Whatever ends the broker ends it.
    Scene scene;
    StartLocked(scene);
    Assert::IsTrue(AskLockDesk(scene, Unlocking()).outcome == Outcome::Done);
    Assert::IsTrue(scene.machine.Ask(0, scene.Send()).outcome == Outcome::Done);
    scene.machine.CutPower();
    scene.machine.Start();
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.HasSaid("this machine is locked"); }));
    RequireLocked(scene);
    const auto answer = scene.machine.Ask(0, scene.Send());
    Assert::IsTrue(answer.outcome == Outcome::Rejected &&
                   answer.detail == static_cast<std::uint32_t>(Encoding::ServiceDetail::DeviceLocked));
  }

  [[nodiscard]] static Encoding::OwnerAnswer AskIdentityDesk(Scene& _scene, const Encoding::IdentityRequest& _request)
  {
    const auto answer =
      _scene.machine.Ask(0, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest(
                              {.desk = Encoding::OwnerDesk::Identity, .body = *Encoding::WriteIdentityRequest(_request)})});
    Assert::IsTrue(answer.outcome == Outcome::Done, L"the identity's desk did not answer");
    return *Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer);
  }

  TEST_METHOD(AnEventThatARootKeySignedIsHandedInAtALockedDevice)
  {
    // A lift is what lets a suspended device work again, and it is checked by the log alone. So a locked device that
    // reads its log takes one at its screen, and has its store keep it (ADR-144). Here the event is a removal, which
    // is taken the same way.
    Scene scene;
    StartLocked(scene);
    const Hash256 center = scene.house.devices[CENTER].name;
    const auto locked = static_cast<std::uint32_t>(Encoding::ServiceDetail::DeviceLocked);
    Assert::IsTrue(AskLockDesk(scene, Unlocking()).outcome == Outcome::Done);
    const Encoding::AskPrepare wish{.rootKey = scene.house.rootKeys[0].Name(),
                                    .wish = Encoding::RemoveWish{.device = center, .isInherited = false, .keeps = {}}};
    const Encoding::OwnerAnswer prepared = AskIdentityDesk(scene, wish);
    Assert::IsTrue(prepared.outcome == Outcome::Done);
    const auto removal = std::get<Encoding::EventPrepared>(*Encoding::ReadIdentityResult(prepared.body));
    const Hash256 name = Crypto::HashOf(Crypto::HashKind::KeyEvent, removal.event);
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.Store().brokerValues.contains(Encoding::KEPT_STANDING_KEYS); }));
    scene.machine.CutPower();
    scene.machine.Start();
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.HasSaid("It receives from your other devices"); }));
    RequireLocked(scene);

    // Nothing else of that desk is served: each of the others says or signs something of this device.
    for (const Encoding::IdentityRequest& asked : {Encoding::IdentityRequest{wish}, Encoding::IdentityRequest{Encoding::AskSuspend{center}},
                                                   Encoding::IdentityRequest{Encoding::AskDevices{}}})
    {
      const Encoding::OwnerAnswer answer = AskIdentityDesk(scene, asked);
      Assert::IsTrue(answer.outcome == Outcome::Rejected && answer.detail == locked && answer.body.empty());
    }
    // An event that no root key signed is refused as at any device, and nothing is kept.
    const auto commitCount = [&scene] { return scene.Store().events.size(); };
    const std::size_t before = commitCount();
    const Encoding::OwnerAnswer forged =
      AskIdentityDesk(scene, Encoding::AskSubmit{{.record = removal.event, .signatures = scene.house.rootKeys[1].Sign(Filled(0x77))}});
    Assert::IsTrue(forged.outcome == Outcome::Rejected);
    Assert::AreEqual(before, commitCount());

    const Encoding::OwnerAnswer submitted =
      AskIdentityDesk(scene, Encoding::AskSubmit{{.record = removal.event, .signatures = scene.house.rootKeys[0].Sign(name)}});
    Assert::IsTrue(submitted.outcome == Outcome::Done, L"a locked device did not take an event that a root key signed");
    const auto taken = std::get<Encoding::EventSubmitted>(*Encoding::ReadIdentityResult(submitted.body));
    Assert::IsTrue(taken.verdict == Encoding::RecordVerdict::Taken && taken.counts);
    Assert::IsTrue(commitCount() > before, L"the store was not handed the event");
    RequireLocked(scene);
    Assert::IsFalse(scene.machine.At(0).exitStatus.has_value());

    // Unlocked, it reads its log from the store, and the event is in it.
    Assert::IsTrue(AskLockDesk(scene, Unlocking()).outcome == Outcome::Done);
    const Encoding::OwnerAnswer known = AskIdentityDesk(scene, Encoding::AskDevices{});
    Assert::IsTrue(known.outcome == Outcome::Done);
    const auto devices = std::get<Encoding::DevicesKnown>(*Encoding::ReadIdentityResult(known.body));
    const bool isRemoved = std::ranges::any_of(devices.devices, [&center](const Encoding::KnownDevice& _device)
                                               { return _device.device == center && _device.isRemoved; });
    Assert::IsTrue(isRemoved, L"what was handed in while locked was not there after the unlocking");
  }

  TEST_METHOD(ReviewWhatWaitsForACommitAtTheUnlockingIsAnswered)
  {
    // Two events are handed in at a locked device while its store is slow: the first commit is under way, the second
    // waits behind it. Then somebody unlocks. The part that served while locked gets no turn any more, so what waited
    // is told that it needs checking, and is not left without an answer.
    Scene scene;
    StartLocked(scene);
    Assert::IsTrue(AskLockDesk(scene, Unlocking()).outcome == Outcome::Done);
    const auto prepare = [&scene](std::size_t _device)
    {
      const Encoding::OwnerAnswer prepared = AskIdentityDesk(
        scene,
        Encoding::AskPrepare{.rootKey = scene.house.rootKeys[0].Name(),
                             .wish = Encoding::RemoveWish{.device = scene.house.devices[_device].name, .isInherited = false, .keeps = {}}});
      Assert::IsTrue(prepared.outcome == Outcome::Done);
      const Bytes event = std::get<Encoding::EventPrepared>(*Encoding::ReadIdentityResult(prepared.body)).event;
      return Encoding::SignedRecord{.record = event,
                                    .signatures = scene.house.rootKeys[0].Sign(Crypto::HashOf(Crypto::HashKind::KeyEvent, event))};
    };
    const Encoding::SignedRecord first = prepare(CENTER);
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.Store().brokerValues.contains(Encoding::KEPT_STANDING_KEYS); }));
    scene.machine.CutPower();
    scene.machine.Start();
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.HasSaid("It receives from your other devices"); }));

    scene.Store().isSlowToCommit = true;
    const auto handIn = [&scene](const Encoding::SignedRecord& _event) -> RuntimeAsked&
    {
      return scene.machine.At(0).runtimeAsked.emplace_back(
        RuntimeAsked{.request = Encoding::OwnerAsks{*Encoding::WriteOwnerRequest(
                       {.desk = Encoding::OwnerDesk::Identity, .body = *Encoding::WriteIdentityRequest(Encoding::AskSubmit{_event})})},
                     .timeLeftNanoseconds = 30 * SECOND});
    };
    RuntimeAsked& under = handIn(first);
    RuntimeAsked& waiting = handIn(first);
    static_cast<void>(scene.machine.RunUntil([] { return false; }, 2 * SECOND));
    Assert::IsTrue(under.end.index() == 0 && waiting.end.index() == 0, L"a commit ended while the store was slow");

    Assert::IsTrue(AskLockDesk(scene, Unlocking()).outcome == Outcome::Done);
    scene.Store().isSlowToCommit = false;
    Assert::IsTrue(scene.machine.RunUntil([&under, &waiting] { return under.end.index() != 0 && waiting.end.index() != 0; }, 10 * SECOND),
                   L"what waited at the unlocking was left without an answer");
    Assert::IsFalse(scene.machine.At(0).exitStatus.has_value());
    Assert::IsTrue(LockStateOf(scene).standing == Encoding::LockStanding::Unlocked);
    Assert::IsTrue(AskIdentityDesk(scene, Encoding::AskDevices{}).outcome == Outcome::Done, L"the unlocked device does not serve");
  }

  TEST_METHOD(ALockedDeviceStopsWhenItIsAsked)
  {
    Scene scene;
    StartLocked(scene);
    scene.machine.At(0).isStopAsked = true;
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.At(0).exitStatus.has_value(); }), L"it did not stop");
    Assert::AreEqual(BrokerCore::EXIT_STOPPED, Held(scene.machine.At(0).exitStatus));
  }

  // ---- Another device that comes locked (ADR-144) ----

  [[nodiscard]] static Bytes SyncOf(std::uint8_t _fill)
  {
    return *Encoding::WritePeerRequest(Encoding::PeerSync{.timeLeftNanoseconds = 10 * SECOND, .message = Bytes(3, _fill)});
  }

  /// The machine the test plays comes anew: as the center locked, or as the center itself.
  static void ComeAs(Scene& _scene, bool _isLocked)
  {
    Held(_scene.machine.around.stranger).isLocked = _isLocked;
    Held(_scene.machine.around.stranger).isAnotherMachine = true;
  }

  TEST_METHOD(ALockedDeviceIsAnsweredARoundOfSyncAndTheStoreIsToldNotToBelieveIt)
  {
    Scene scene;
    Held(scene.machine.around.stranger).isLocked = true;
    scene.Start();
    const Hash256 center = scene.house.devices[CENTER].name;
    const auto ended = scene.machine.AskAsStranger(0, SyncOf(0x61));
    Assert::IsTrue(ended.outcome == Session::RequestOutcome::Answered, L"a locked device was not answered a round of sync");
    Assert::IsTrue(std::holds_alternative<Encoding::PeerSyncAnswer>(*Encoding::ReadPeerAnswer(ended.answer)));
    Assert::AreEqual(std::size_t{1}, scene.Store().syncsServed.size());
    Assert::IsTrue(scene.Store().syncsServed.back().device == center && scene.Store().syncsServed.back().message == Bytes(3, 0x61));
    Assert::IsFalse(scene.Store().syncsServed.back().isBelieved, L"the store was told to believe what a locked device states");

    // The same device, unlocked, is believed.
    ComeAs(scene, false);
    Assert::IsTrue(scene.machine.AskAsStranger(0, SyncOf(0x62)).outcome == Session::RequestOutcome::Answered);
    Assert::IsTrue(scene.Store().syncsServed.back().isBelieved);
  }

  TEST_METHOD(ALockedDeviceMayAskTheRoundOfSyncAlone)
  {
    Scene scene;
    Held(scene.machine.around.stranger).isLocked = true;
    scene.Start();
    const std::uint64_t before = scene.Store().Number();
    const std::vector<Encoding::PeerRequest> others{
      Encoding::PeerCall{.place = {}, .call = Bytes(8, 1), .signatures = Bytes(8, 2), .credentials = *Encoding::WriteCredentials({})},
      Encoding::PeerKeyAsk{.object = scene.house.counter, .epoch = Filled(0x31)},
      Encoding::PeerKeyEvents{.events = {scene.house.events.back()}},
      Encoding::PeerAddresses{
        .addresses = {{.device = scene.house.devices[LAPTOP].name, .address = {.ipv6 = {0xFD, 1}, .portNumber = 4000}}}},
    };
    for (const Encoding::PeerRequest& request : others)
    {
      // The session is there, and what is not on its list ends the connection without a word.
      Assert::IsTrue(scene.machine.AskAsStranger(0, SyncOf(0x61)).outcome == Session::RequestOutcome::Answered);
      const auto written = Encoding::WritePeerRequest(request);
      Assert::IsTrue(written.has_value(), L"the test's request does not write");
      const auto ended = scene.machine.AskAsStranger(0, *written);
      Assert::IsTrue(ended.outcome != Session::RequestOutcome::Answered, L"a locked device was answered something else than sync");
    }
    Assert::AreEqual(before, scene.Store().Number(), L"something a locked device asked was written");
  }

  TEST_METHOD(ARoundIsCarriedToALockedDeviceOverTheSessionItMade)
  {
    Scene scene;
    Held(scene.machine.around.stranger).isLocked = true;
    scene.Start();
    const Hash256 center = scene.house.devices[CENTER].name;
    Assert::IsTrue(scene.machine.AskAsStranger(0, SyncOf(0x61)).outcome == Session::RequestOutcome::Answered);
    // The store's own round with that device goes over the same session, and the answer comes back to the store.
    const auto carried = scene.machine.AskAsStore(0, Encoding::CarrySync{.device = center, .objects = {}, .message = Bytes(4, 0x71)});
    Assert::IsTrue(carried.outcome == Outcome::Done, L"nothing was carried to a locked device");
    Assert::IsTrue(ResultOf<Encoding::SyncCarried>(carried).message == Bytes(4, 0x71));
    Assert::AreEqual(std::size_t{1}, scene.Left().size());
    // A call is never sent to it: it has no working key to answer a device's session with.
    const auto call = scene.machine.Ask(0, scene.Send());
    Assert::IsTrue(call.outcome == Outcome::Unreachable, L"a call was sent to a locked device");
    Assert::AreEqual(static_cast<std::uint32_t>(Encoding::ServiceDetail::DeviceLocked), call.detail,
                     L"the caller was not told that the device is locked");
    Assert::AreEqual(std::size_t{1}, scene.Left().size());
    // Whoever waits for the device is told the same, and nobody plans work on it.
    const auto awaited = scene.machine.Ask(0, Encoding::AwaitDevice{center}, 5 * SECOND);
    Assert::IsTrue(awaited.outcome == Outcome::Unreachable &&
                   awaited.detail == static_cast<std::uint32_t>(Encoding::ServiceDetail::DeviceLocked));
    const auto hosts = scene.machine.Ask(0, Encoding::FindHosts{scene.house.counter});
    Assert::IsTrue(hosts.outcome == Outcome::Done);
    for (const Encoding::HostCandidate& host : ResultOf<Encoding::HostsFound>(hosts).hosts)
    {
      Assert::IsTrue(host.isThisDevice || !host.isReachable, L"a locked device was offered as a place to run work");
    }
  }

  TEST_METHOD(NobodyIsHereAsADeviceAndAsTheSameDeviceLocked)
  {
    Scene scene;
    scene.Start();
    // The center is here as itself. Whoever comes as the center locked holds a copy of its standing key, and is refused.
    Assert::IsTrue(scene.machine.AskAsStranger(0, SyncOf(0x61)).outcome == Session::RequestOutcome::Answered);
    ComeAs(scene, true);
    Assert::IsTrue(scene.machine.AskAsStranger(0, SyncOf(0x62)).outcome != Session::RequestOutcome::Answered,
                   L"a device was taken as itself and as locked at once");
    Assert::AreEqual(std::size_t{1}, scene.Store().syncsServed.size());
  }

  TEST_METHOD(ALockedSessionEndsWhenTheDeviceComesAsItself)
  {
    Scene scene;
    Held(scene.machine.around.stranger).isLocked = true;
    scene.Start();
    const Hash256 center = scene.house.devices[CENTER].name;
    Assert::IsTrue(scene.machine.AskAsStranger(0, SyncOf(0x61)).outcome == Session::RequestOutcome::Answered);
    ComeAs(scene, false);
    Assert::IsTrue(scene.machine.AskAsStranger(0, SyncOf(0x62)).outcome == Session::RequestOutcome::Answered);
    Assert::IsTrue(scene.Store().syncsServed.back().isBelieved);
    // What is carried to the device now goes to the device, and a call is sent again.
    const auto carried = scene.machine.AskAsStore(0, Encoding::CarrySync{.device = center, .objects = {}, .message = Bytes(4, 0x72)});
    Assert::IsTrue(carried.outcome == Outcome::Done);
    Assert::IsTrue(scene.machine.Ask(0, scene.Send()).outcome == Outcome::Done);
    // And whoever kept the standing key does not come back beside it.
    ComeAs(scene, true);
    Assert::IsTrue(scene.machine.AskAsStranger(0, SyncOf(0x63)).outcome != Session::RequestOutcome::Answered);
  }

  TEST_METHOD(ADeviceWithoutALockSaysSo)
  {
    // The keys of this stage's tests lie open. There is nothing to unlock, and nothing is tried.
    Scene scene;
    scene.Start();
    const Encoding::LockStateShown state = LockStateOf(scene);
    Assert::IsTrue(state.standing == Encoding::LockStanding::NoLock && state.waysIn.empty());
    const Encoding::OwnerAnswer answer = AskLockDesk(scene, Unlocking());
    Assert::IsTrue(answer.outcome == Outcome::Done && std::get<Encoding::LockStateShown>(*Encoding::ReadLockResult(answer.body)) == state);
  }

  TEST_METHOD(ALockRecordThatDoesNotRead)
  {
    Scene scene;
    PutUnderLock(scene.Store());
    scene.Store().brokerValues[Encoding::KEPT_DEVICE_KEYS].pop_back();
    EndsWith(scene, "lock on this machine's keys can't be read");
  }

  TEST_METHOD(ALockRecordThatSaysItIsAnotherDevice)
  {
    // What a locked broker reads of the device stands in the clear and under the seal: changed, the record does not open.
    Scene scene;
    PutUnderLock(scene.Store());
    auto record = Encoding::ReadDeviceLockRecord(scene.Store().brokerValues.at(Encoding::KEPT_DEVICE_KEYS));
    Assert::IsTrue(record.has_value());
    record->device = scene.house.devices[CENTER].name;
    scene.Store().brokerValues[Encoding::KEPT_DEVICE_KEYS] = *Encoding::WriteDeviceLockRecord(*record);
    EndsWith(scene, "keys can't be read");
  }

  TEST_METHOD(KeysOfAnotherDevice)
  {
    Scene scene;
    Encoding::DeviceKeys keys = scene.house.KeysOf(EDGE);
    keys.workingKeys = scene.house.KeysOf(CENTER).workingKeys;
    scene.Store().brokerValues[Encoding::KEPT_DEVICE_KEYS] = *Encoding::WriteDeviceKeys(keys);
    EndsWith(scene, "working key");
  }

  TEST_METHOD(AFloorThatDoesNotRead)
  {
    Scene scene;
    scene.Store().brokerValues[Encoding::KEPT_TIME_FLOOR] = Bytes{1};
    EndsWith(scene, "time floor");
  }

  TEST_METHOD(ALogThatWasTamperedWith)
  {
    Scene scene;
    scene.Store().events.back().record.back() ^= 1u;
    EndsWith(scene, "log does not hold");
  }

  TEST_METHOD(AnEmptyLog)
  {
    Scene scene;
    scene.Store().events.clear();
    EndsWith(scene, "log does not hold");
  }

  TEST_METHOD(ItsOwnChainWithALinkItDidNotSign)
  {
    Scene scene(CENTER);
    scene.Store().chains[scene.Store().self].items.push_back({.kind = Encoding::LinkKind::Change, .name = Filled(1)});
    EndsWith(scene, "signing chain");
  }

  TEST_METHOD(ASuspensionInTheLogIsReadAfterItsCertificate)
  {
    Scene scene;
    scene.Store().events.push_back(scene.house.Suspension(LAPTOP, CENTER, {}));
    scene.Start();
    // And it counts: the center is spoken to no more.
    scene.RefusesToSend(scene.Send(), DetailOf(Detail::CapabilityRevoked));
  }

  TEST_METHOD(TheStoreDropsWhatALaterEventMakesSpent)
  {
    Scene scene;
    scene.Start();
    const auto taken = [&scene](const Encoding::SignedRecord& _event)
    {
      const auto answer = scene.machine.AskAsStore(0, Encoding::TakeKeyEvents{{_event}});
      return ResultOf<Encoding::KeyEventsTaken>(answer).verdicts == std::vector{Encoding::RecordVerdict::Taken};
    };
    // The laptop suspends the center, and is then removed. The removal keeps nothing of what the laptop signed.
    const Encoding::SignedRecord suspension = scene.house.Suspension(LAPTOP, CENTER, {});
    Assert::IsTrue(taken(suspension));
    scene.Store().events.push_back(suspension);
    scene.RefusesToSend(scene.Send(), DetailOf(Detail::CapabilityRevoked));
    Assert::IsTrue(scene.Store().drops.empty());

    const Encoding::SignedRecord removal =
      scene.house.RootEvent(Encoding::RemoveDevice{.device = scene.house.devices[LAPTOP].name, .cut = {}, .heir = {}, .keeps = {}});
    const std::size_t before = scene.Store().events.size();
    Assert::IsTrue(taken(removal));
    // The store does not hold the removal yet, so it drops nothing: a crash now may not keep the drop without its cause.
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.Store().drops.size() == 1; }), L"the broker named nothing to drop");
    Assert::AreEqual(before, scene.Store().events.size());

    // Once it does, the same events are named again and go.
    scene.Store().events.push_back(removal);
    Assert::IsTrue(taken(removal));
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.Store().drops.size() == 2; }), L"the broker did not name them again");
    Assert::IsTrue(scene.Store().drops[0] == scene.Store().drops[1]);
    Assert::IsTrue(scene.Store().drops[1].names == std::vector{Crypto::HashOf(Crypto::HashKind::KeyEvent, suspension.record)});
    Assert::AreEqual(before, scene.Store().events.size());
    Assert::IsFalse(scene.Store().isBroken);
    // And there it ends.
    Assert::IsTrue(taken(removal));
    Assert::IsFalse(scene.machine.RunUntil([&scene] { return scene.Store().drops.size() == 3; }, 10 * SECOND));
  }

  TEST_METHOD(ADropThatACrashKeptFromTheStoreIsMadeAtTheNextStart)
  {
    Scene scene;
    const Encoding::SignedRecord suspension = scene.house.Suspension(LAPTOP, CENTER, {});
    scene.Store().events.push_back(suspension);
    scene.Store().events.push_back(
      scene.house.RootEvent(Encoding::RemoveDevice{.device = scene.house.devices[LAPTOP].name, .cut = {}, .heir = {}, .keeps = {}}));
    const std::size_t before = scene.Store().events.size();
    scene.Start();
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return !scene.Store().drops.empty(); }), L"the broker named nothing to drop");
    Assert::IsTrue(scene.Store().drops.front().after.empty());
    Assert::AreEqual(before - 1, scene.Store().events.size());
    Assert::IsFalse(scene.Store().isBroken);
  }

  TEST_METHOD(ItStopsWhenItIsAsked)
  {
    Scene scene;
    scene.Start();
    scene.machine.At(0).isStopAsked = true;
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.At(0).exitStatus.has_value(); }));
    Assert::AreEqual(BrokerCore::EXIT_STOPPED, Held(scene.machine.At(0).exitStatus));
  }

  TEST_METHOD(CallsThatComeBeforeItIsReadyWait)
  {
    Scene scene;
    scene.machine.Start();
    Assert::IsTrue(scene.machine.Ask(0, Encoding::FindHosts{scene.house.counter}).outcome == Outcome::Done);
  }

  TEST_METHOD(AChannelThatIsNotTheGatesIsClosed)
  {
    Scene scene;
    scene.Start();
    for (const std::uint64_t label : {std::uint64_t{1}, Encoding::LabelOf(Encoding::InstallationProcess::ObjectStore),
                                      Encoding::LabelOf(Encoding::InstallationProcess::Launcher)})
    {
      scene.machine.At(0).strayLabel = label;
      Assert::IsTrue(scene.machine.RunUntil([&scene] { return std::exchange(scene.machine.At(0).isStrayClosed, false); }));
    }
    Assert::IsTrue(scene.machine.Ask(0, scene.Send()).outcome == Outcome::Done);
  }

  TEST_METHOD(ASessionOutlivesTheGate)
  {
    Scene scene;
    scene.Start();
    Assert::IsTrue(scene.machine.Ask(0, scene.Send()).outcome == Outcome::Done);
    for (const auto change : {Installation::GateChange::OldFirst, Installation::GateChange::NewFirst, Installation::GateChange::NewFirst})
    {
      scene.machine.At(0).gateChange = change;
      Assert::IsTrue(scene.machine.Ask(0, scene.Send()).outcome == Outcome::Done);
    }
    // It is still the one connection that was made at first.
    Assert::AreEqual(std::size_t{4}, scene.Left().size());
    Assert::IsTrue(std::ranges::all_of(scene.Left(), [&scene](const Session::RequestArrived& _one)
                                       { return _one.exchange.connection == scene.Left().front().exchange.connection; }));
  }

  TEST_METHOD(TheTimeFloorIsKept)
  {
    Scene scene;
    scene.Start();
    auto& values = scene.Store().brokerValues;
    Assert::IsTrue(scene.machine.RunUntil([&values] { return values.contains(Encoding::KEPT_TIME_FLOOR); }));
    scene.machine.SetWallClock(WALL_START + 5 * DAY);
    const auto isKept = [&values]
    { return Encoding::ReadTimeFloor(values.at(Encoding::KEPT_TIME_FLOOR))->timeNanoseconds >= WALL_START + 5 * DAY; };
    Assert::IsTrue(scene.machine.RunUntil(isKept, SECOND * 60 * 20));
    // The clock goes back, and the machine is switched off: what had expired stays so.
    scene.machine.CutPower();
    scene.machine.SetWallClock(WALL_START);
    scene.Store().credentials.push_back(scene.house.Token(CENTER, ObjectPrincipal(scene.house.starter), scene.house.counter, RIGHT_READ,
                                                          {.expiresAtNanoseconds = WALL_START + 4 * DAY}));
    scene.machine.Start();
    const auto found = scene.machine.Ask(0, Encoding::FindCapabilities{ObjectPrincipal(scene.house.starter)});
    Assert::AreEqual(std::size_t{1}, ResultOf<Encoding::CapabilitiesFound>(found).capabilities.size());
  }
};

TEST_CLASS(RuntimeAskTests)
{
public:
  TEST_METHOD(EveryCapabilityIsFoundHoweverManyObjectsAreNotHere)
  {
    // More than a check has rounds, so all the creations have to be asked for in one.
    constexpr std::uint8_t TOKEN_COUNT = 30;
    Scene scene;
    for (std::uint8_t number = 0; number < TOKEN_COUNT; ++number)
    {
      scene.Store().credentials.push_back(scene.house.Token(CENTER, ObjectPrincipal(scene.house.starter),
                                                            Filled(static_cast<std::uint8_t>(0x60 + number)), RIGHT_INVOKE | RIGHT_WRITE));
    }
    scene.Start();
    const auto answer = scene.machine.Ask(0, Encoding::FindCapabilities{ObjectPrincipal(scene.house.starter)});
    const auto found = ResultOf<Encoding::CapabilitiesFound>(answer).capabilities;
    Assert::AreEqual(std::size_t{TOKEN_COUNT} + 1, found.size(), L"these and the one to call the central object");
    Assert::IsTrue(
      std::ranges::none_of(found, [](const Encoding::GrantedCapability& _granted) { return (_granted.rights & RIGHT_WRITE) != 0; }),
      L"none of them can be written here");
  }

  TEST_METHOD(TheHostsOfAnObject)
  {
    Scene scene;
    scene.Store().credentials.push_back(scene.house.Hosting(CENTER, scene.house.counter, EDGE, scene.house.task));
    scene.Start();
    const auto find = [&scene](const Hash256& _object)
    {
      const auto answer = scene.machine.Ask(0, Encoding::FindHosts{_object});
      Assert::IsTrue(answer.outcome == Outcome::Done);
      return ResultOf<Encoding::HostsFound>(answer).hosts;
    };
    Assert::IsTrue(
      scene.machine.RunUntil([&] { return std::ranges::all_of(find(scene.house.counter), &Encoding::HostCandidate::isReachable); }));
    // Being there takes a proof and measures nothing. The first thing that is acknowledged does.
    Assert::IsTrue(scene.machine.Ask(0, scene.Send()).outcome == Outcome::Done);
    const auto hosts = find(scene.house.counter);
    Assert::AreEqual(std::size_t{2}, hosts.size());
    Assert::IsTrue(hosts[0].device < hosts[1].device);
    const auto& edge = hosts[0].isThisDevice ? hosts[0] : hosts[1];
    Assert::IsTrue(edge.device == scene.house.devices[EDGE].name && edge.role == Encoding::DeviceRole::Node &&
                   edge.nodePlace == Encoding::NodePlace::OnPremises);
    const auto& center = hosts[0].isThisDevice ? hosts[1] : hosts[0];
    Assert::IsFalse(edge.latencyMicroseconds.has_value(), L"there is no way to this device");
    Assert::IsTrue(center.latencyMicroseconds.value_or(0) != 0, L"the session with the other measured it");
    Assert::IsTrue(find(scene.house.ledger).empty());
    Assert::IsTrue(find(Filled(9)).empty());
  }

  TEST_METHOD(WhatAnObjectHolds)
  {
    Scene scene;
    scene.Start();
    const auto find = [&scene](const Principal& _holder)
    {
      const auto answer = scene.machine.Ask(0, Encoding::FindCapabilities{_holder});
      return ResultOf<Encoding::CapabilitiesFound>(answer).capabilities;
    };
    const auto held = find(ObjectPrincipal(scene.house.starter));
    Assert::AreEqual(std::size_t{1}, held.size());
    Assert::IsTrue(held.front().capability == scene.Send().capability);
    Assert::IsTrue(find(ObjectPrincipal(scene.house.counter)).empty()); // it is not hosted here
    Assert::IsTrue(find(DevicePrincipal(scene.house.devices[EDGE].name)).empty());

    // Each one it names checks out by itself too.
    const Principal starter = ObjectPrincipal(scene.house.starter);
    Assert::IsTrue(scene.machine.Ask(0, Encoding::CheckCapability{starter, held.front().capability}).outcome == Outcome::Done);
    Encoding::RemoteCapability unknown = held.front().capability;
    Held(unknown.delegation).token = Filled(1);
    Refused(scene.machine.Ask(0, Encoding::CheckCapability{starter, unknown}), DetailOf(Detail::CapabilityInvalid));
    scene.machine.SetWallClock(WALL_START + 40 * DAY);
    Refused(scene.machine.Ask(0, Encoding::CheckCapability{starter, held.front().capability}), DetailOf(Detail::CapabilityExpired));
  }

  TEST_METHOD(TheRuntimeIsToldWhenSomethingExpires)
  {
    Scene scene;
    scene.Store().credentials.push_back(scene.house.Token(CENTER, ObjectPrincipal(scene.house.starter), scene.house.counter, RIGHT_READ,
                                                          {.expiresAtNanoseconds = WALL_START + 30 * SECOND}));
    scene.Start();
    static_cast<void>(scene.machine.RunUntil([] { return false; }, 20 * SECOND));
    Assert::IsTrue(scene.machine.At(0).viewsTold.empty());
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return !scene.machine.At(0).viewsTold.empty(); }));
    // Once, and not again and again.
    static_cast<void>(scene.machine.RunUntil([] { return false; }));
    Assert::AreEqual(std::size_t{1}, scene.machine.At(0).viewsTold.size());
  }

  TEST_METHOD(WhichChangesCount)
  {
    Scene scene;
    scene.Start();
    const auto judged =
      scene.machine.Ask(0, Encoding::JudgeChanges{{scene.house.creations[0].second, scene.house.creations[1].second, Bytes{1, 2}}});
    using Encoding::ChangeVerdict;
    Assert::IsTrue(ResultOf<Encoding::ChangesJudged>(judged).verdicts ==
                   std::vector{ChangeVerdict::Admitted, ChangeVerdict::Admitted, ChangeVerdict::Refused});
  }

  TEST_METHOD(TheEpochOfAnObject)
  {
    Scene scene;
    scene.Start();
    // The counter is not hosted on this node, so it seals nothing for it and opens nothing of it.
    Refused(scene.machine.Ask(0, Encoding::FindEpoch{scene.house.counter, {}}), DetailOf(ServiceDetail::NotAHost));
    Refused(scene.machine.Ask(0, Encoding::FindEpoch{scene.house.counter, Filled(8)}), DetailOf(ServiceDetail::NotAHost));
    Refused(scene.machine.Ask(0, Encoding::FindEpoch{Filled(9), {}}), DetailOf(ServiceDetail::NotHere));
    Assert::AreEqual(std::size_t{0}, scene.Store().epochs.size());
  }

  TEST_METHOD(WaitingForADevice)
  {
    Scene scene;
    scene.machine.At(0).isUnplugged = true;
    scene.Start();
    const Hash256 center = scene.house.devices[CENTER].name;
    Refused(scene.machine.Ask(0, Encoding::AwaitDevice{Filled(9)}), DetailOf(ServiceDetail::DeviceUnknown));
    Refused(scene.machine.Ask(0, Encoding::AwaitDevice{center}, 0), DetailOf(Detail::BadValue)); // for ever is no deadline
    Assert::IsTrue(scene.machine.Ask(0, Encoding::AwaitDevice{scene.house.devices[EDGE].name}).outcome == Outcome::Done);

    RuntimeAsked& waiting = scene.machine.At(0).runtimeAsked.emplace_back(
      RuntimeAsked{.request = Encoding::AwaitDevice{center}, .timeLeftNanoseconds = 60 * SECOND});
    Assert::IsFalse(scene.machine.RunUntil([&waiting] { return waiting.end.index() != 0; }, 30 * SECOND));
    scene.machine.At(0).isUnplugged = false;
    Assert::IsTrue(scene.machine.RunUntil([&waiting] { return waiting.end.index() != 0; }, 10 * SECOND));
    Assert::IsTrue(std::get<Encoding::RuntimeToBrokerAnswer>(waiting.end).outcome == Outcome::Done);
  }
};

TEST_CLASS(VersionTests)
{
public:
  TEST_METHOD(AVersionIsNumberedSignedAndCommitted)
  {
    Scene scene(CENTER);
    scene.Start();
    Encoding::CommitVersion version = scene.Version(scene.house.counter, 2);
    const std::uint64_t before = scene.Store().Number();
    version.kept = {{.name = Filled(1), .bytes = {1}}};
    version.served = Encoding::ServedIntent{.intent = Filled(5),
                                            .caller = ObjectPrincipal(scene.house.starter),
                                            .fingerprint = Filled(6),
                                            .endsAtNanoseconds = WALL_START + DAY,
                                            .reply = {1}};
    const auto answer = scene.machine.Ask(0, version);
    Assert::IsTrue(answer.outcome == Outcome::Done);
    const StoreStandIn& store = scene.Store();
    const auto change = Held(ResultOf<Encoding::VersionCommitted>(answer).change);
    Assert::AreEqual(before + 1, change.number);
    Assert::IsTrue(change.hash == Crypto::HashOf(Crypto::HashKind::Change, store.changes.back()));
    Assert::IsFalse(store.isBroken);

    const auto written = Encoding::ReadChange(store.changes.back());
    const auto manifest = Encoding::ReadManifest(store.manifests.back());
    Assert::IsTrue(std::get<Encoding::WriteObject>(written->body).manifest ==
                   Crypto::HashOf(Crypto::HashKind::Manifest, store.manifests.back()));
    Assert::IsTrue(manifest->number == before + 1 && manifest->chunks == version.chunks);
    Assert::IsTrue(written->position == scene.house.position);
    Assert::AreEqual(std::size_t{1}, store.served.size());
    Assert::IsTrue(store.runtimeValues.contains(Filled(1)));
    // It counts at once, by this broker's own judgment.
    const auto judged = scene.machine.Ask(0, Encoding::JudgeChanges{Only(store.changes.back())});
    Assert::IsTrue(ResultOf<Encoding::ChangesJudged>(judged).verdicts == std::vector{Encoding::ChangeVerdict::Admitted});
  }

  TEST_METHOD(AnObjectIsCreatedAndWrittenAtOnce)
  {
    Scene scene(CENTER);
    scene.Start();
    const auto create = [&scene](const Encoding::CreateObject& _creation)
    { return scene.machine.Ask(0, Encoding::CommitCreation{.creation = _creation, .kept = {{.name = Filled(1), .bytes = {7}}}}); };
    const Encoding::DecidedByOneDevice byThis{scene.house.devices[CENTER].name};
    const auto task = create({.mode = byThis, .objectType = Encoding::TASK_OBJECT_TYPE, .owningTask = {}, .binding = {}});
    Assert::IsTrue(task.outcome == Outcome::Done);
    const Hash256 taskName = Held(ResultOf<Encoding::ObjectCreated>(task).change).hash;
    const StoreStandIn& store = scene.Store();
    Assert::IsTrue(taskName == Crypto::HashOf(Crypto::HashKind::Change, store.changes.back()));
    Assert::IsFalse(store.isBroken);
    Assert::IsTrue(store.runtimeValues.contains(Filled(1)));

    // The task was made a moment ago, and an object of it can be made and written before anything is read back.
    const auto note = create({.mode = Encoding::MergeMode{}, .objectType = 6, .owningTask = taskName, .binding = {}});
    const Hash256 noteName = Held(ResultOf<Encoding::ObjectCreated>(note).change).hash;
    Assert::IsTrue(scene.machine.Ask(0, scene.Version(noteName, 6)).outcome == Outcome::Done);
    Assert::IsFalse(store.isBroken);
  }

  TEST_METHOD(NothingIsCreatedThatThisDeviceCouldNotWrite)
  {
    Scene scene(CENTER);
    scene.Start();
    const auto refused = [&scene](const Encoding::CreateObject& _creation)
    {
      const auto answer = scene.machine.Ask(0, Encoding::CommitCreation{.creation = _creation, .kept = {}});
      Assert::IsTrue(answer.outcome == Outcome::Rejected);
      return answer.detail;
    };
    const std::uint32_t type = Encoding::TASK_OBJECT_TYPE;
    const Encoding::DecidedByOneDevice byEdge{scene.house.devices[EDGE].name};
    const Encoding::DecidedByOneDevice byThis{scene.house.devices[CENTER].name};
    Assert::AreEqual(BrokerCore::DetailOf(ServiceDetail::NotDecidedHere),
                     refused({.mode = byEdge, .objectType = 6, .owningTask = {}, .binding = {}}));
    Assert::AreEqual(BrokerCore::DetailOf(PCode::Detail::BadValue),
                     refused({.mode = Encoding::MergeMode{}, .objectType = type, .owningTask = {}, .binding = {}}));
    Assert::AreEqual(BrokerCore::DetailOf(PCode::Detail::BadValue),
                     refused({.mode = byThis, .objectType = type, .owningTask = scene.house.task, .binding = {}}));
    Assert::AreEqual(BrokerCore::DetailOf(ServiceDetail::NotHere),
                     refused({.mode = Encoding::MergeMode{}, .objectType = 6, .owningTask = Filled(9), .binding = {}}));
    Assert::AreEqual(BrokerCore::DetailOf(PCode::Detail::BadValue),
                     refused({.mode = Encoding::MergeMode{}, .objectType = 6, .owningTask = scene.house.counter, .binding = {}}));

    // An active object is bound to an app that is known here, is a task's, and is nothing that NeuronCore reads itself.
    const auto app = scene.machine.Ask(
      0,
      Encoding::CommitCreation{
        .creation = {.mode = Encoding::MergeMode{}, .objectType = Encoding::APP_OBJECT_TYPE, .owningTask = scene.house.task, .binding = {}},
        .kept = {}});
    const Encoding::ActiveBinding binding{
      .app = Held(ResultOf<Encoding::ObjectCreated>(app).change).hash, .component = Filled(2), .exportedInterface = Filled(3)};
    Encoding::CreateObject active{
      .mode = Encoding::MergeMode{}, .objectType = Encoding::COUNTER_OBJECT_TYPE, .owningTask = scene.house.task, .binding = binding};
    Assert::IsTrue(scene.machine.Ask(0, Encoding::CommitCreation{.creation = active, .kept = {}}).outcome == Outcome::Done);
    active.objectType = 6;
    Assert::AreEqual(BrokerCore::DetailOf(PCode::Detail::BadValue), refused(active));
    active.objectType = Encoding::VALUE_OBJECT_TYPE;
    active.mode = byEdge;
    Assert::AreEqual(BrokerCore::DetailOf(ServiceDetail::NotDecidedHere), refused(active));
    active.mode = byThis;
    active.binding->app = scene.house.counter;
    Assert::AreEqual(BrokerCore::DetailOf(PCode::Detail::BadValue), refused(active));
    active.binding->app = Filled(9);
    Assert::AreEqual(BrokerCore::DetailOf(ServiceDetail::NotHere), refused(active));
    // What an app runs on belongs to a task, and to no other object that one device decides.
    active = {
      .mode = Encoding::MergeMode{}, .objectType = Encoding::COUNTER_OBJECT_TYPE, .owningTask = scene.house.otherTask, .binding = binding};
    Assert::AreEqual(BrokerCore::DetailOf(PCode::Detail::BadValue), refused(active));

    Scene node(EDGE);
    node.Start();
    const auto answer = node.machine.Ask(
      0,
      Encoding::CommitCreation{.creation = {.mode = Encoding::MergeMode{}, .objectType = 6, .owningTask = {}, .binding = {}}, .kept = {}});
    Assert::AreEqual(BrokerCore::DetailOf(PCode::Detail::CapabilityInvalid), answer.detail);
  }

  TEST_METHOD(ManyVersionsAtOnceFollowEachOther)
  {
    Scene scene(CENTER);
    scene.Start();
    const Encoding::CommitVersion version = scene.Version(scene.house.counter, 2);
    const std::uint64_t before = scene.Store().Number();
    auto& asked = scene.machine.At(0).runtimeAsked;
    for (std::size_t count = 0; count < 20; ++count)
    {
      asked.push_back({.request = version, .timeLeftNanoseconds = 20 * SECOND});
    }
    Assert::IsTrue(scene.machine.RunUntil(
      [&asked] { return std::ranges::all_of(asked, [](const RuntimeAsked& _one) { return _one.end.index() != 0; }); }));
    Assert::AreEqual(before + 20, scene.Store().Number());
    Assert::IsFalse(scene.Store().isBroken);
  }

  TEST_METHOD(AVersionThatIsRefused)
  {
    Scene scene(CENTER);
    scene.Start();
    static_cast<void>(scene.Version(scene.house.counter, 2)); // the epoch takes a number, and no refusal does
    const std::uint64_t before = scene.Store().Number();
    Refused(scene.machine.Ask(0, scene.Version(Filled(9), 2)), DetailOf(ServiceDetail::NotHere));
    Refused(scene.machine.Ask(0, scene.Version(scene.house.counter, 3)), DetailOf(Detail::BadValue)); // another type
    Encoding::CommitVersion version = scene.Version(scene.house.counter, 2);
    version.delegation = Encoding::Delegation{Filled(1), {}};
    Refused(scene.machine.Ask(0, version), DetailOf(Detail::CapabilityInvalid));
    scene.machine.SetWallClock(WALL_START + 366 * DAY);
    Refused(scene.machine.Ask(0, scene.Version(scene.house.counter, 2)), DetailOf(Detail::CapabilityExpired));
    Assert::AreEqual(before, scene.Store().Number());
  }

  TEST_METHOD(AVersionOfWhatAnotherDeviceDecides)
  {
    Scene scene;
    scene.Start();
    Refused(scene.machine.Ask(0, scene.Version(scene.house.ledger, 3)), DetailOf(ServiceDetail::NotDecidedHere));
  }

  TEST_METHOD(ANodeWritesOnlyWhatItHosts)
  {
    Scene scene;
    scene.Start();
    Refused(scene.machine.Ask(0, scene.Version(scene.house.counter, 2)), DetailOf(Detail::CapabilityInvalid));
    Assert::IsTrue(scene.machine.Ask(0, scene.Version(scene.house.starter, 6)).outcome == Outcome::Done);
  }

  TEST_METHOD(AnObjectWritesByItsToken)
  {
    Scene scene;
    const Principal starter = ObjectPrincipal(scene.house.starter);
    const Credential write = scene.house.Token(CENTER, starter, scene.house.counter, RIGHT_WRITE);
    scene.Store().credentials.push_back(write);
    scene.Start();
    Encoding::CommitVersion version = scene.Version(scene.house.counter, 2);
    version.delegation = Encoding::Delegation{Encoding::NameOf(scene.invoke), Encoding::NameOf(scene.starterHosting)};
    Refused(scene.machine.Ask(0, version), DetailOf(Detail::CapabilityInvalid));
    Held(version.delegation).token = Encoding::NameOf(write);
    // The token gives the right. A node still seals nothing for an object that is not placed on it, so it has no epoch
    // to write this one under.
    Refused(scene.machine.Ask(0, version), DetailOf(ServiceDetail::EpochEnded));
    // On a home device, which reads all that is yours, the same write goes through.
    Scene home(CENTER);
    home.Store().credentials.push_back(write);
    const Credential hosting = home.house.Hosting(CENTER, home.house.starter, CENTER, home.house.task);
    home.Store().credentials.push_back(hosting);
    home.Start();
    Encoding::CommitVersion written = home.Version(home.house.counter, 2);
    written.delegation = Encoding::Delegation{Encoding::NameOf(write), Encoding::NameOf(hosting)};
    Assert::IsTrue(home.machine.Ask(0, written).outcome == Outcome::Done);
    Assert::IsTrue(Encoding::ReadChange(home.Store().changes.back())->delegation == written.delegation);
  }

  TEST_METHOD(ASuspendedDeviceWritesNothing)
  {
    Scene scene;
    scene.Start();
    static_cast<void>(scene.machine.AskAsStore(0, Encoding::TakeKeyEvents{{scene.house.Suspension(CENTER, EDGE, {})}}));
    Refused(scene.machine.Ask(0, scene.Version(scene.house.starter, 6)), DetailOf(Detail::CapabilityRevoked));
  }

  TEST_METHOD(AStoresRefusalUsesNoNumber)
  {
    Scene scene(CENTER);
    scene.Start();
    const Encoding::CommitVersion version = scene.Version(scene.house.counter, 2);
    const std::uint64_t before = scene.Store().Number();
    scene.Store().refusal = Encoding::BrokerToStoreAnswer{
      .outcome = Outcome::Conflict,
      .detail = DetailOf(ServiceDetail::HeadsMoved),
      .results = Encoding::EntriesCommitted{.refusal = {.heads = {Filled(4)}, .knownIntent = {}, .chainEnd = {}}}};
    const auto refused = scene.machine.Ask(0, version);
    Refused(refused, DetailOf(ServiceDetail::HeadsMoved), Outcome::Conflict);
    Assert::IsTrue(ResultOf<Encoding::VersionCommitted>(refused).refusal.heads == std::vector{Filled(4)});
    const auto answer = scene.machine.Ask(0, scene.Version(scene.house.counter, 2));
    Assert::AreEqual(before + 1, Held(ResultOf<Encoding::VersionCommitted>(answer).change).number);
  }

  TEST_METHOD(ABrokerThatLostItsPlaceEnds)
  {
    for (const Encoding::BrokerToStoreAnswer& answer :
         {Encoding::BrokerToStoreAnswer{.outcome = Outcome::Rejected, .detail = DetailOf(ServiceDetail::ChainMoved), .results = {}},
          Encoding::BrokerToStoreAnswer{.outcome = Outcome::NeedsChecking, .detail = 0, .results = {}}})
    {
      Scene scene(CENTER);
      scene.Start();
      Encoding::CommitVersion version = scene.Version(scene.house.counter, 2);
      scene.Store().refusal = answer;
      scene.machine.At(0).runtimeAsked.push_back({.request = std::move(version), .timeLeftNanoseconds = 20 * SECOND});
      Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.At(0).exitStatus.has_value(); }));
      Assert::AreEqual(BrokerCore::EXIT_LOST, Held(scene.machine.At(0).exitStatus));
    }
  }
};

TEST_CLASS(SendingTests)
{
public:
  /// The label of an instance (ADR-088): the broker reads the caller's task from its creation, and everything a call
  /// names is of that task.
  TEST_METHOD(ACallNamesObjectsOfTheCallersTaskOnly)
  {
    Scene scene;
    // A token that lets the starter call an object of another task, which nothing else would stop.
    const Credential foreign = scene.house.Token(CENTER, ObjectPrincipal(scene.house.starter), scene.house.stranger, RIGHT_INVOKE);
    scene.Store().credentials.push_back(foreign);
    scene.Start();
    Encoding::SendCall send = scene.Send();
    Assert::IsTrue(scene.machine.Ask(0, send).outcome == Outcome::Done);
    // What the runtime says is held against what the broker reads.
    send.task = scene.house.task;
    Assert::IsTrue(scene.machine.Ask(0, send).outcome == Outcome::Done);
    send.task = scene.house.otherTask;
    Refused(scene.machine.Ask(0, send), DetailOf(ServiceDetail::TaskMismatch));
    // The callee is of another task.
    send = scene.Send();
    send.capability = {.object = scene.house.stranger,
                       .delegation = Encoding::Delegation{Encoding::NameOf(foreign), Encoding::NameOf(scene.starterHosting)}};
    Refused(scene.machine.Ask(0, send), DetailOf(ServiceDetail::TaskMismatch));
  }

  TEST_METHOD(ACallToAnObjectThatIsNotHereLeavesWhateverElseItsTokenGives)
  {
    // The object is the other device's, and this one's store has never had it.
    for (const std::uint32_t rights : {RIGHT_INVOKE, RIGHT_INVOKE | RIGHT_WRITE})
    {
      Scene scene;
      const Hash256 away = Filled(0x66);
      const Credential token = scene.house.Token(CENTER, ObjectPrincipal(scene.house.starter), away, rights);
      scene.Store().credentials.push_back(token);
      scene.Start();
      Encoding::SendCall send = scene.Send();
      send.capability = {.object = away,
                         .delegation = Encoding::Delegation{Encoding::NameOf(token), Encoding::NameOf(scene.starterHosting)}};
      Assert::IsTrue(scene.machine.Ask(0, send).outcome == Outcome::Done);
    }
  }

  TEST_METHOD(ACallIsSignedAndItsAnswerComesBack)
  {
    Scene scene;
    scene.Start();
    const std::uint64_t before = scene.Store().Number();
    const auto answer = scene.machine.Ask(0, scene.Send());
    Assert::IsTrue(answer.outcome == Outcome::Done);
    Assert::IsTrue(ResultOf<Encoding::CallAnswered>(answer).values == Bytes{1, 2, 3});
    const Encoding::PeerCall sent = scene.LastCall();
    Assert::IsFalse(sent.place.has_value());
    Assert::AreEqual(before, scene.Store().Number()); // a read has no number
    // Everything the receiver needs for its checks went along.
    const auto credentials = Encoding::ReadCredentials(sent.credentials);
    for (const Credential& needed : {scene.invoke, scene.starterHosting, scene.house.devices[EDGE].certificate})
    {
      Assert::IsTrue(std::ranges::find(credentials->items, needed) != credentials->items.end());
    }
    const auto call = Encoding::ReadCallRecord(sent.call);
    Assert::IsTrue(call->route.receiver == scene.house.devices[CENTER].name && call->route.signer == scene.house.devices[EDGE].Signer());
    Assert::IsTrue(call->route.timeLeftNanoseconds > 0 && call->route.timeLeftNanoseconds <= 20 * SECOND);
  }

  TEST_METHOD(AFirstSendIsDurableBeforeItLeaves)
  {
    Scene scene;
    scene.Start();
    const std::uint64_t before = scene.Store().Number();
    std::uint64_t numberWhenItLeft = 0;
    bool wasKept = false;
    scene.machine.around.onLeft = [&]
    {
      numberWhenItLeft = scene.Store().Number();
      wasKept = scene.Store().runtimeValues.contains(Filled(5));
    };
    Assert::IsTrue(scene.machine.Ask(0, scene.FirstSend()).outcome == Outcome::Done);
    Assert::AreEqual(before + 1, numberWhenItLeft);
    Assert::IsTrue(wasKept);
    const Encoding::PeerCall sent = scene.LastCall();
    Assert::IsTrue(sent.place.has_value() && sent.place->number == before + 1);
    Assert::IsTrue(scene.Store().chains.at(scene.Store().self).items.back() ==
                   Encoding::LinkedItem{.kind = Encoding::LinkKind::Call, .name = Crypto::HashOf(Crypto::HashKind::Call, sent.call)});

    Encoding::SendCall retry = scene.Send();
    retry.purpose =
      Encoding::Retry{.intent = Filled(5), .endsAtNanoseconds = WALL_START + DAY, .boundTo = scene.house.devices[CENTER].name};
    Assert::IsTrue(scene.machine.Ask(0, retry).outcome == Outcome::Done);
    Assert::AreEqual(before + 1, scene.Store().Number()); // a retry has no number of its own

    Encoding::SendCall lookUp = scene.Send();
    lookUp.purpose =
      Encoding::LookUp{.intent = Filled(5), .endsAtNanoseconds = WALL_START + DAY, .boundTo = scene.house.devices[CENTER].name};
    Assert::IsTrue(scene.machine.Ask(0, lookUp).outcome == Outcome::Done);
    Assert::AreEqual(before + 1, scene.Store().Number()); // and neither has a question
    Assert::IsTrue(Encoding::ReadCallRecord(scene.LastCall().call)->purpose == lookUp.purpose);
    lookUp.kept = scene.FirstSend().kept;
    Assert::IsFalse(Encoding::WriteRuntimeToBroker(lookUp).has_value()); // which leaves nothing to keep, so none can be written
  }

  TEST_METHOD(ACallThatCannotLeaveUsesNoNumber)
  {
    Scene scene;
    scene.machine.At(0).isUnplugged = true;
    scene.Start();
    scene.RefusesToSend(scene.FirstSend(), 0, Outcome::Unreachable);
    scene.RefusesToSend(scene.Send(), 0, Outcome::Unreachable);
    Assert::IsTrue(scene.Store().runtimeValues.empty());
  }

  TEST_METHOD(ACallWithoutAnAnswerTimesOut)
  {
    Scene scene;
    Held(scene.machine.around.stranger).answer = [](const Session::RequestArrived&) { return std::optional<Bytes>(); };
    scene.Start();
    RuntimeAsked& asked =
      scene.machine.At(0).runtimeAsked.emplace_back(RuntimeAsked{.request = scene.FirstSend(), .timeLeftNanoseconds = 3 * SECOND});
    Assert::IsTrue(scene.machine.RunUntil([&asked] { return asked.end.index() != 0; }));
    // Both ends wait for the same deadline, and whichever says so first says the same.
    const auto* end = std::get_if<Ipc::CallEnd>(&asked.end);
    Assert::IsTrue(end != nullptr ? *end == Ipc::CallEnd::TimedOut
                                  : std::get<Encoding::RuntimeToBrokerAnswer>(asked.end).outcome == Outcome::TimedOut);
  }

  TEST_METHOD(AnAnswerThatDoesNotRead)
  {
    Scene scene;
    Held(scene.machine.around.stranger).answer = [](const Session::RequestArrived&) { return std::optional(Bytes{1, 2, 3}); };
    scene.Start();
    Refused(scene.machine.Ask(0, scene.Send()), DetailOf(Detail::Faulted), Outcome::NeedsChecking);
  }

  TEST_METHOD(AHandleThatComesBackHasToHold)
  {
    Scene scene;
    const Credential handed = scene.house.Token(CENTER, ObjectPrincipal(scene.house.starter), scene.house.ledger, RIGHT_INVOKE);
    Encoding::RemoteCapability handle{scene.house.ledger, Encoding::Delegation{Encoding::NameOf(handed), {}}};
    Held(scene.machine.around.stranger).answer = [&handed, &handle](const Session::RequestArrived&)
    {
      return std::optional(*Encoding::WritePeerAnswer(Encoding::PeerCallAnswer{
        .answer =
          *Encoding::WriteAnswerRecord({.outcome = Outcome::Done, .detail = 0, .isWorkOwed = false, .handles = {handle}, .values = {}}),
        .credentials = *Encoding::WriteCredentials(Household::Together({handed}))}));
    };
    scene.Start();
    const auto good = scene.machine.Ask(0, scene.Send());
    Assert::IsTrue(good.outcome == Outcome::Done);
    const auto& handles = ResultOf<Encoding::CallAnswered>(good).handles;
    Assert::IsTrue(handles.size() == 1 && handles.front().rights == RIGHT_INVOKE);
    handle.object = scene.house.counter;
    Refused(scene.machine.Ask(0, scene.Send()), DetailOf(Detail::CapabilityInvalid));
  }

  // ── What may not leave ──

  TEST_METHOD(ACallWithoutADeadline)
  {
    Scene scene;
    scene.Start();
    Refused(scene.machine.Ask(0, scene.Send(), 0), DetailOf(Detail::BadValue));
    Assert::IsTrue(scene.Left().empty());
  }

  TEST_METHOD(ACallToADeviceThatIsNotYours)
  {
    Scene scene;
    scene.Start();
    Encoding::SendCall send = scene.Send();
    send.receiver = Filled(9);
    scene.RefusesToSend(send, DetailOf(ServiceDetail::DeviceUnknown));
  }

  TEST_METHOD(ACallToARemovedDevice)
  {
    Scene scene;
    scene.Start();
    const Encoding::SignedRecord removal =
      scene.house.RootEvent(Encoding::RemoveDevice{.device = scene.house.devices[LAPTOP].name, .cut = {}, .heir = {}, .keeps = {}});
    static_cast<void>(scene.machine.AskAsStore(0, Encoding::TakeKeyEvents{{removal}}));
    Encoding::SendCall send = scene.FirstSend();
    send.receiver = scene.house.devices[LAPTOP].name;
    scene.RefusesToSend(send, DetailOf(ServiceDetail::EgressRefused));
  }

  TEST_METHOD(ACallToANodeForWhatItDoesNotHost)
  {
    Scene scene(CENTER);
    scene.Start();
    Encoding::SendCall send = scene.FirstSend();
    send.caller = DevicePrincipal(scene.house.devices[CENTER].name);
    send.capability = {.object = scene.house.ledger, .delegation = {}};
    send.receiver = scene.house.devices[EDGE].name;
    scene.RefusesToSend(send, DetailOf(ServiceDetail::EgressRefused));
    send.capability.object = scene.house.starter;
    Assert::IsTrue(scene.machine.Ask(0, send).outcome == Outcome::Done);
  }

  TEST_METHOD(ACallTheCallerMayNotMake)
  {
    Scene scene;
    scene.Start();
    Encoding::SendCall send = scene.FirstSend();
    Held(send.capability.delegation).token = Filled(1);
    scene.RefusesToSend(send, DetailOf(ServiceDetail::TooFarBehind));
    send = scene.FirstSend();
    send.caller = ObjectPrincipal(scene.house.counter);
    scene.RefusesToSend(send, DetailOf(Detail::CapabilityInvalid));
    send = scene.FirstSend();
    send.caller = DevicePrincipal(scene.house.devices[EDGE].name);
    send.capability.delegation.reset();
    scene.RefusesToSend(send, DetailOf(Detail::CapabilityInvalid)); // a node takes a token like everyone it hosts
    scene.machine.SetWallClock(WALL_START + 40 * DAY);
    scene.RefusesToSend(scene.FirstSend(), DetailOf(Detail::CapabilityExpired));
  }

  TEST_METHOD(AHandleTheCalleeMayNotHave)
  {
    Scene scene;
    const Credential foreign = scene.house.Token(CENTER, ObjectPrincipal(scene.house.counter), scene.house.stranger, RIGHT_INVOKE);
    const Credential good = scene.house.Token(CENTER, ObjectPrincipal(scene.house.counter), scene.house.ledger, RIGHT_INVOKE);
    scene.Store().credentials.push_back(foreign);
    scene.Store().credentials.push_back(good);
    scene.Start();
    Encoding::SendCall send = scene.FirstSend();
    send.passedHandles = {{scene.house.stranger, Encoding::Delegation{Encoding::NameOf(foreign), {}}}};
    scene.RefusesToSend(send, DetailOf(Detail::CapabilityInvalid)); // of another task
    send.passedHandles = {{scene.house.ledger, Encoding::Delegation{Encoding::NameOf(good), {}}}};
    Assert::IsTrue(scene.machine.Ask(0, send).outcome == Outcome::Done);
  }

  TEST_METHOD(ACallThatHandsOverManyObjects)
  {
    Scene scene;
    Encoding::SendCall send = scene.FirstSend();
    send.passedHandles = scene.HandOver(scene.house.counter, scene.Store().credentials);
    scene.Start();
    Assert::IsTrue(scene.machine.Ask(0, send).outcome == Outcome::Done);
  }

  TEST_METHOD(AnAnswerThatHandsBackManyObjects)
  {
    Scene scene;
    std::vector<Credential> tokens;
    const std::vector<Encoding::RemoteCapability> handles = scene.HandOver(scene.house.starter, tokens);
    Held(scene.machine.around.stranger).answer = [&tokens, &handles](const Session::RequestArrived&)
    {
      return std::optional(*Encoding::WritePeerAnswer(Encoding::PeerCallAnswer{
        .answer =
          *Encoding::WriteAnswerRecord({.outcome = Outcome::Done, .detail = 0, .isWorkOwed = false, .handles = handles, .values = {}}),
        .credentials = *Encoding::WriteCredentials(Household::Together(tokens))}));
    };
    scene.Start();
    const auto answer = scene.machine.Ask(0, scene.Send());
    Assert::IsTrue(answer.outcome == Outcome::Done);
    Assert::AreEqual(handles.size(), ResultOf<Encoding::CallAnswered>(answer).handles.size());
  }

  TEST_METHOD(ACallToAnObjectHereDoesNotPassTheGate)
  {
    Scene scene(CENTER);
    scene.Start();
    const std::uint64_t before = scene.Store().Number();
    Encoding::SendCall send = scene.FirstSend();
    send.caller = DevicePrincipal(scene.house.devices[CENTER].name);
    send.capability.delegation.reset();
    const auto answer = scene.machine.Ask(0, send);
    Assert::IsTrue(answer.outcome == Outcome::Done);
    Assert::IsTrue(ResultOf<Encoding::CallAnswered>(answer).values == send.values);
    Assert::AreEqual(std::size_t{1}, scene.machine.At(0).served.size());
    Assert::IsTrue(scene.Left().empty());
    Assert::AreEqual(before + 1, scene.Store().Number());
    send.capability.object = scene.house.ledger; // hosted nowhere
    send.purpose = Encoding::ReadPurpose{};
    send.kept.clear();
    Refused(scene.machine.Ask(0, send), DetailOf(ServiceDetail::NotAHost));
  }

  TEST_METHOD(ASuspensionStopsACallThatWaits)
  {
    // It waits for the other machine, which can't be reached, and meanwhile the news arrives.
    Scene scene;
    scene.machine.At(0).isUnplugged = true;
    scene.Start();
    RuntimeAsked& asked =
      scene.machine.At(0).runtimeAsked.emplace_back(RuntimeAsked{.request = scene.FirstSend(), .timeLeftNanoseconds = 20 * SECOND});
    static_cast<void>(scene.machine.RunUntil([] { return false; }, SECOND));
    static_cast<void>(scene.machine.AskAsStore(0, Encoding::TakeKeyEvents{{scene.house.Suspension(LAPTOP, CENTER, {})}}));
    scene.machine.At(0).isUnplugged = false;
    Assert::IsTrue(scene.machine.RunUntil([&asked] { return asked.end.index() != 0; }));
    Assert::IsTrue(PCode::EffectOf(std::get<Encoding::RuntimeToBrokerAnswer>(asked.end).outcome) == PCode::Effect::None);
    Assert::IsTrue(scene.Left().empty());
  }
};

TEST_CLASS(StoreAskTests)
{
public:
  TEST_METHOD(AMessageIsCarriedToTheOtherStore)
  {
    Scene scene(CENTER);
    scene.Start();
    const Hash256 edge = scene.house.devices[EDGE].name;
    const auto carry = [&scene](const Hash256& _device, std::vector<Hash256> _objects, std::uint64_t _timeLeft = 20 * SECOND)
    { return scene.machine.AskAsStore(0, Encoding::CarrySync{_device, std::move(_objects), {5, 6}}, _timeLeft); };
    const auto answer = carry(edge, {scene.house.starter});
    Assert::IsTrue(answer.outcome == Outcome::Done);
    Assert::IsTrue(ResultOf<Encoding::SyncCarried>(answer).message == Bytes{5, 6});
    Assert::AreEqual(std::size_t{1}, scene.Left().size());

    Refused(carry(edge, {scene.house.ledger}), DetailOf(ServiceDetail::EgressRefused));
    Refused(carry(Filled(9), {}), DetailOf(ServiceDetail::DeviceUnknown));
    Refused(carry(scene.house.devices[CENTER].name, {}), DetailOf(ServiceDetail::DeviceUnknown));
    Refused(carry(edge, {}, 0), DetailOf(Detail::BadValue));
    Assert::AreEqual(std::size_t{1}, scene.Left().size());
  }

  TEST_METHOD(TheScopeOfSyncWithADevice)
  {
    Scene scene(CENTER);
    scene.Start();
    const auto read = [&scene](const Hash256& _device)
    { return scene.machine.AskAsStore(0, Encoding::ReadSyncScope{.device = _device, .hasReadLog = false}); };
    const auto home = read(scene.house.devices[LAPTOP].name);
    Assert::IsTrue(std::holds_alternative<Encoding::EveryObject>(ResultOf<Encoding::SyncScopeRead>(home).scope));
    // The creations are fetched from the store before the answer.
    const auto node = read(scene.house.devices[EDGE].name);
    const auto& named = std::get<Encoding::NamedObjects>(ResultOf<Encoding::SyncScopeRead>(node).scope);
    const auto starter = std::ranges::find(named.objects, scene.house.starter, &Encoding::ScopedObject::object);
    Assert::IsTrue(starter != named.objects.end() && starter->reach == Encoding::ScopeReach::Content);

    Refused(read(scene.house.devices[CENTER].name), DetailOf(ServiceDetail::DeviceUnknown));
    Refused(read(Filled(9)), DetailOf(ServiceDetail::DeviceUnknown));
  }

  TEST_METHOD(ChainsFromAnotherDevice)
  {
    Scene scene(CENTER);
    scene.Start();
    const std::uint64_t before = scene.house.chains[LAPTOP].end.number;
    scene.house.Extend(LAPTOP, Filled(1), Encoding::LinkKind::Change);
    const Hash256 laptop = scene.house.devices[LAPTOP].name;
    const auto take = [&scene](const Hash256& _device, const Bytes& _signatures)
    {
      return scene.machine.AskAsStore(
        0, Encoding::TakeChain{.device = _device,
                               .stretch = {.start = {}, .items = {{.kind = Encoding::LinkKind::Change, .name = Filled(1)}}},
                               .signatures = Only(_signatures)});
    };
    Assert::AreEqual(before, ResultOf<Encoding::ChainTaken>(take(laptop, scene.house.chains[CENTER].signatures)).signedUpTo);
    Assert::AreEqual(before + 1, ResultOf<Encoding::ChainTaken>(take(laptop, scene.house.chains[LAPTOP].signatures)).signedUpTo);
    // More of its own chain than it made itself can only come from a copy of it.
    Refused(take(scene.house.devices[CENTER].name, scene.house.chains[CENTER].signatures), DetailOf(Detail::BadValue));
  }

  TEST_METHOD(CredentialsThatSyncBrings)
  {
    Scene scene;
    scene.Start();
    Credential forged = scene.house.Token(CENTER, ObjectPrincipal(scene.house.starter), scene.house.ledger, RIGHT_INVOKE);
    const Credential sound = forged;
    forged.signatures = scene.house.strangeKey.Sign(Encoding::NameOf(forged));
    const auto take = [&scene](const Credential& _credential)
    {
      const auto answer =
        scene.machine.AskAsStore(0, Encoding::TakeCredentials{*Encoding::WriteCredentials(Household::Together({_credential}))});
      return ResultOf<Encoding::CredentialsTaken>(answer).verdicts.front();
    };
    Assert::IsFalse(take(forged) == Encoding::RecordVerdict::Taken);
    Assert::IsTrue(take(sound) == Encoding::RecordVerdict::Taken);
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return !scene.machine.At(0).viewsTold.empty(); }));
  }
};

} // namespace Neuron::BrokerCoreTests
