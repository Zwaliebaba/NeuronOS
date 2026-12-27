// Tests/BrokerCoreTests/LockedStartTests.cpp
//
// What a broker does whose keys are under a lock (ADR-144): it starts locked and serves the desk that unlocks it alone,
// receives from the person's other devices under a standing key, opens for the right secret, and locks again when it
// is told to or when nobody is at it. The other machine is played by the test.
#include "pch.h"
#include "Tests/BrokerCoreTests/ServiceScene.h"
#include "Tests/BrokerCoreTests/UnderSecurityKeyLock.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
using namespace OfService;

TEST_CLASS(LockedStartTests)
{
public:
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

  TEST_METHOD(ALockedDeviceJudgesNoOldVersionsForItsStore)
  {
    // Its store asks as any store does, and gives nothing up without a yes (ADR-130).
    Scene scene;
    StartLocked(scene);
    const auto answer =
      scene.machine.AskAsStore(0, Encoding::JudgeVersions{.object = scene.house.ledger, .version = Filled(0x51), .head = Filled(0x52)});
    Assert::IsTrue(answer.outcome == Outcome::Rejected &&
                   answer.detail == static_cast<std::uint32_t>(Encoding::ServiceDetail::DeviceLocked));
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

  // ---- A lock that a root security key opens (ADR-144, kind 2) ----

  /// A device whose keys are under locks of these security keys alone, started. None of them is plugged in.
  static void StartUnderSecurityKeys(Scene& _scene, std::vector<KnownSecurityKey*> _keys)
  {
    PutUnderSecurityKeys(_scene.Store(), _keys);
    _scene.machine.Start();
    Assert::IsTrue(_scene.machine.RunUntil([&_scene] { return _scene.machine.HasSaid("this machine is locked"); }),
                   L"it did not say that it is locked");
    const Encoding::LockStateShown state = LockStateOf(_scene);
    Assert::IsTrue(state.standing == Encoding::LockStanding::Locked &&
                   state.waysIn == std::vector{Encoding::DeviceLockKind::SecurityKeyAfterPin});
  }

  static void PlugIn(Scene& _scene, KnownSecurityKey& _key)
  {
    _scene.machine.At(0).securityKey = [&_key](std::span<const std::uint8_t> _ask) { return _key.Answer(_ask); };
  }

  [[nodiscard]] static Encoding::OwnerAnswer AskSecurityKeyToUnlock(Scene& _scene, Bytes _typed = {})
  {
    return AskLockDesk(_scene, Unlocking(std::move(_typed), Encoding::DeviceLockKind::SecurityKeyAfterPin));
  }

  static void RequireStillLockedAfter(Scene& _scene, const Encoding::OwnerAnswer& _answer)
  {
    Assert::IsTrue(_answer.outcome == Outcome::Rejected);
    Assert::AreEqual(static_cast<std::uint32_t>(ServiceDetail::WrongLockSecret), _answer.detail);
    Assert::IsTrue(LockStateOf(_scene).standing == Encoding::LockStanding::Locked);
    Assert::IsFalse(_scene.machine.HasSaid("The identity broker is ready. "));
  }

  TEST_METHOD(ADeviceUnderASecurityKeysLockOpensForWhatThatKeyGives)
  {
    Scene scene;
    KnownSecurityKey key(3);
    StartUnderSecurityKeys(scene, {&key});
    const Bytes kept = scene.Store().brokerValues.at(Encoding::KEPT_DEVICE_KEYS);

    // Nobody can be asked: there is no security key, or no screen. Nothing opens.
    RequireStillLockedAfter(scene, AskSecurityKeyToUnlock(scene));
    // A text that somebody typed opens no such lock, and neither does the secret everybody knows as a stand-in's.
    RequireStillLockedAfter(scene, AskLockDesk(scene, Unlocking()));
    Assert::IsTrue(key.uses.empty());

    PlugIn(scene, key);
    const Encoding::OwnerAnswer answer = AskSecurityKeyToUnlock(scene);
    Assert::IsTrue(answer.outcome == Outcome::Done, L"the security key's secret did not open the lock");
    Assert::IsTrue(std::holds_alternative<Encoding::DeviceUnlocked>(*Encoding::ReadLockResult(answer.body)));
    Assert::IsTrue(scene.machine.Ask(0, scene.Send()).outcome == Outcome::Done, L"an unlocked device did not serve");

    // It was asked once: for a secret, for unlocking and nothing else, with its PIN, by the one credential the lock
    // names, and with the salt that is this device's and this lock's.
    Assert::AreEqual(std::size_t{1}, key.uses.size());
    const KnownSecurityKey::Use& use = key.uses.front();
    Assert::IsTrue(use.kind == Encoding::SecurityKeyAskKind::GiveSecret && use.purpose == Crypto::SecurityKeyPurpose::UnlockingSecret);
    Assert::IsTrue(use.isPinAsked, L"a security key was asked for the secret of a lock without its PIN");
    Assert::AreEqual(std::size_t{1}, use.namedCount);
    const Encoding::DeviceKeys keys = scene.house.KeysOf(EDGE);
    const auto machine = BrokerCore::MachineNameOf(keys.deviceKeys);
    Assert::IsTrue(use.subject == Encoding::SecurityKeyLockSaltOf(keys.identity, Held(machine), RootKeyOfLock(0), SaltOfLock(0)));

    // The lock is open in the broker's memory alone, and it locks again as any device that a person unlocked.
    Assert::IsTrue(scene.Store().brokerValues.at(Encoding::KEPT_DEVICE_KEYS) == kept);
    const Encoding::LockStateShown state = LockStateOf(scene);
    Assert::IsTrue(state.standing == Encoding::LockStanding::Unlocked &&
                   state.waysIn == std::vector{Encoding::DeviceLockKind::SecurityKeyAfterPin});
    // Unlocked, the security key is asked nothing more for it.
    Assert::IsTrue(std::holds_alternative<Encoding::LockStateShown>(*Encoding::ReadLockResult(AskSecurityKeyToUnlock(scene).body)));
    Assert::AreEqual(std::size_t{1}, key.uses.size());
    Assert::IsTrue(ResultOf<Encoding::SeatTold>(TellSeat(scene, Encoding::SeatState::Taken)).isKept);
    scene.machine.At(0).runtimeAsked.emplace_back(
      RuntimeAsked{.request = Encoding::TellSeat{.seat = Encoding::SeatState::Left}, .timeLeftNanoseconds = 20 * SECOND});
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.At(0).exitStatus.has_value(); }), L"it did not end");
    Assert::AreEqual(BrokerCore::EXIT_LOCKED, Held(scene.machine.At(0).exitStatus));
  }

  TEST_METHOD(EitherRootKeysSecurityKeyOpensADeviceThatHasALockForBoth)
  {
    for (const std::size_t pluggedIn : {std::size_t{0}, std::size_t{1}})
    {
      Scene scene;
      KnownSecurityKey first(3);
      KnownSecurityKey second(4);
      StartUnderSecurityKeys(scene, {&first, &second});
      KnownSecurityKey& key = pluggedIn == 0 ? first : second;
      PlugIn(scene, key);
      const Encoding::OwnerAnswer answer = AskSecurityKeyToUnlock(scene);
      Assert::IsTrue(answer.outcome == Outcome::Done, L"the security key of one of two root keys did not open the lock");
      Assert::IsTrue(scene.machine.Ask(0, scene.Send()).outcome == Outcome::Done);
      // Each lock is asked for by itself, in the record's order, until one opens: the second key refuses the first's.
      Assert::AreEqual(pluggedIn + 1, key.uses.size());
      Assert::IsTrue(std::ranges::all_of(key.uses, [](const KnownSecurityKey::Use& _use)
                                         { return _use.isPinAsked && _use.purpose == Crypto::SecurityKeyPurpose::UnlockingSecret; }));
    }
  }

  TEST_METHOD(ASecurityKeyThatIsNotTheLocksOpensNothing)
  {
    Scene scene;
    KnownSecurityKey key(3);
    StartUnderSecurityKeys(scene, {&key});

    // Another security key that claims the lock's credential: what it signs does not hold under the public key that
    // the lock names, so its secret, which here would even be the right one, is never tried.
    KnownSecurityKey other(5);
    other.credentials = key.credentials;
    PlugIn(scene, other);
    RequireStillLockedAfter(scene, AskSecurityKeyToUnlock(scene));
    Assert::AreEqual(std::size_t{1}, other.uses.size());

    // The lock's own key whose secret is another: it answered this very question, and the lock stays shut.
    scene.machine.At(0).securityKey = [&key](std::span<const std::uint8_t> _ask)
    {
      Bytes said = key.Answer(_ask);
      auto answer = Encoding::ReadSecurityKeyAnswer(said);
      Assert::IsTrue(answer.has_value() && !Held(answer).secret.empty());
      Bytes secret(Held(answer).secret.begin(), Held(answer).secret.end());
      secret[0] ^= 1u;
      Held(answer).secret = secret;
      Assert::IsTrue(Encoding::WriteSecurityKeyAnswer(Held(answer), std::span(said).first<Encoding::SECURITY_KEY_ANSWER_BYTES>()));
      return said;
    };
    RequireStillLockedAfter(scene, AskSecurityKeyToUnlock(scene));

    // Nobody touches it, and whoever asked waits no longer: the question is given up, so that no lock opens for nobody.
    PlugIn(scene, key);
    scene.machine.At(0).isNobodyTouching = true;
    RuntimeAsked& asked = scene.machine.At(0).runtimeAsked.emplace_back(
      RuntimeAsked{.request = Encoding::OwnerAsks{*Encoding::WriteOwnerRequest(
                     {.desk = Encoding::OwnerDesk::Lock,
                      .body = *Encoding::WriteLockRequest(Unlocking({}, Encoding::DeviceLockKind::SecurityKeyAfterPin))})},
                   .timeLeftNanoseconds = 20 * SECOND});
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.At(0).openAskCount == 1; }), L"no security key was asked");
    Assert::IsTrue(scene.machine.RunUntil([&asked] { return asked.end.index() != 0; }), L"the call did not end");
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.At(0).openAskCount == 0; }),
                   L"the security key was still asked for somebody who waits no longer");
    scene.machine.At(0).isNobodyTouching = false;
    scene.machine.Wait(SECOND);
    Assert::IsTrue(LockStateOf(scene).standing == Encoding::LockStanding::Locked, L"it opened for nobody");
    Assert::IsTrue(AskSecurityKeyToUnlock(scene).outcome == Outcome::Done, L"after all that the right key did not open it");
  }

  // ---- Attacks of the review of 66b61018 ----

  // The launcher waits longer after each question that no key answered, and the other root key's refusal is such a one.
  // After two failures the wait is longer than the broker's patience with the launcher, so the second question of every
  // unlocking comes too soon, and each try makes the wait longer.
  TEST_METHOD(ReviewTheSecondRootKeysSecurityKeyStillOpensAfterTwoTriesThatFailed)
  {
    Scene scene;
    KnownSecurityKey first(3);
    KnownSecurityKey second(4);
    StartUnderSecurityKeys(scene, {&first, &second});
    scene.machine.At(0).securityKeyLimit.emplace();

    // Somebody closes Windows's window, twice.
    scene.machine.At(0).securityKey = [](std::span<const std::uint8_t>)
    {
      Bytes said(Encoding::SECURITY_KEY_ANSWER_BYTES);
      Assert::IsTrue(Encoding::WriteSecurityKeyAnswer({.outcome = Encoding::SecurityKeyOutcome::GivenUp},
                                                      std::span(said).first<Encoding::SECURITY_KEY_ANSWER_BYTES>()));
      return said;
    };
    for (int round = 0; round < 2; ++round)
    {
      RequireStillLockedAfter(scene, AskSecurityKeyToUnlock(scene));
      scene.machine.Wait(Machine::MINUTE);
    }

    // The person at it has the second root key alone. However long they wait between their tries, one must open it.
    PlugIn(scene, second);
    bool isOpen = false;
    for (int tries = 0; tries < 6 && !isOpen; ++tries)
    {
      isOpen = AskSecurityKeyToUnlock(scene).outcome == Outcome::Done;
      scene.machine.Wait(10 * Machine::MINUTE);
    }
    Assert::IsTrue(isOpen, L"the second root key's security key opens this device no more");
  }

  // A try that came too soon asked no key, so it must not use up the turn of the lock it would have begun with. A
  // count of tries alone would begin the try after it with the other root key's lock, and so with a refusal again.
  TEST_METHOD(ATryThatCameTooSoonLeavesTheNextOneToBeginWithTheSameLock)
  {
    Scene scene;
    KnownSecurityKey first(3);
    KnownSecurityKey second(4);
    StartUnderSecurityKeys(scene, {&first, &second});
    scene.machine.At(0).securityKeyLimit.emplace();
    scene.machine.At(0).securityKey = [](std::span<const std::uint8_t>)
    {
      Bytes said(Encoding::SECURITY_KEY_ANSWER_BYTES);
      Assert::IsTrue(Encoding::WriteSecurityKeyAnswer({.outcome = Encoding::SecurityKeyOutcome::GivenUp},
                                                      std::span(said).first<Encoding::SECURITY_KEY_ANSWER_BYTES>()));
      return said;
    };
    for (int round = 0; round < 4; ++round)
    {
      RequireStillLockedAfter(scene, AskSecurityKeyToUnlock(scene));
      scene.machine.Wait(10 * Machine::MINUTE);
    }

    // The second key refuses the first lock's question, and the one for its own lock comes too soon. So does a try
    // that follows at once.
    PlugIn(scene, second);
    RequireStillLockedAfter(scene, AskSecurityKeyToUnlock(scene));
    RequireStillLockedAfter(scene, AskSecurityKeyToUnlock(scene));
    scene.machine.Wait(10 * Machine::MINUTE);
    Assert::IsTrue(AskSecurityKeyToUnlock(scene).outcome == Outcome::Done,
                   L"the try after one that came too soon began with the other root key's lock again");
  }

  // Windows may keep its window open for a key that has not the credential, and ask for another one. Then no refusal
  // comes: the person closes the window, and that is all the broker hears of it.
  TEST_METHOD(ReviewTheSecondRootKeyOpensWhereWindowsWaitsForAnotherKey)
  {
    Scene scene;
    KnownSecurityKey first(3);
    KnownSecurityKey second(4);
    StartUnderSecurityKeys(scene, {&first, &second});
    scene.machine.At(0).securityKeyLimit.emplace();
    scene.machine.At(0).securityKey = [&second](std::span<const std::uint8_t> _ask)
    {
      Bytes said = second.Answer(_ask);
      const auto answer = Encoding::ReadSecurityKeyAnswer(said);
      if (answer && answer->outcome == Encoding::SecurityKeyOutcome::Refused)
      {
        Assert::IsTrue(Encoding::WriteSecurityKeyAnswer({.outcome = Encoding::SecurityKeyOutcome::GivenUp},
                                                        std::span(said).first<Encoding::SECURITY_KEY_ANSWER_BYTES>()));
      }
      return said;
    };
    bool isOpen = false;
    for (int tries = 0; tries < 6 && !isOpen; ++tries)
    {
      isOpen = AskSecurityKeyToUnlock(scene).outcome == Outcome::Done;
      scene.machine.Wait(10 * Machine::MINUTE);
    }
    Assert::IsTrue(isOpen, L"the second root key's lock was never asked for");
  }

  /// A broker that gets no turn for a time, as when the machine sleeps. What came meanwhile is there when it wakes.
  class Stalled final : public Platform::Program
  {
  public:
    Stalled(Platform::Port& _port, const bool& _isAsleep)
      : m_port(_port),
        m_broker(_port),
        m_isAsleep(_isAsleep)
    {
    }
    [[nodiscard]] Platform::NextTurn Start() noexcept override
    {
      return m_broker.Start();
    }
    [[nodiscard]] Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override
    {
      const auto* message = std::get_if<Platform::MessageArrived>(&_event);
      // It falls asleep with the security key's answer on its way, and with all that came before it done.
      if (m_isAsleep && (!m_waiting.empty() || (message != nullptr && message->bytes.size() == Encoding::SECURITY_KEY_ANSWER_BYTES)))
      {
        if (message != nullptr)
        {
          m_waiting.emplace_back(message->channel, Bytes(message->bytes.begin(), message->bytes.end()));
        }
        return {.deadlineNanoseconds = m_port.MonotonicNanoseconds() + SECOND};
      }
      for (auto& [channel, bytes] : std::exchange(m_waiting, {}))
      {
        if (const Platform::NextTurn next = m_broker.OnEvent(Platform::MessageArrived{.channel = channel, .bytes = bytes}); next.exitStatus)
        {
          return next;
        }
      }
      return m_broker.OnEvent(_event);
    }

  private:
    Platform::Port& m_port;
    BrokerCore::Broker m_broker;
    const bool& m_isAsleep;
    std::vector<std::pair<Platform::ChannelId, Bytes>> m_waiting;
  };

  TEST_METHOD(ReviewASecurityKeysAnswerThatIsReadAfterTheDeadlineOpensNothing)
  {
    const Household house;
    bool isAsleep = false;
    Machine machine(house, {EDGE}, false, 1, [&isAsleep](Platform::Port& _port) { return std::make_unique<Stalled>(_port, isAsleep); });
    KnownSecurityKey key(3);
    std::array<KnownSecurityKey*, 1> keys{&key};
    PutUnderSecurityKeys(machine.At(0).store, keys);
    machine.At(0).securityKey = [&](std::span<const std::uint8_t> _ask)
    {
      isAsleep = true;
      return key.Answer(_ask);
    };
    machine.Start();
    Assert::IsTrue(machine.RunUntil([&machine] { return machine.HasSaid("this machine is locked"); }));
    const auto lockDesk = [](const Encoding::LockRequest& _request)
    {
      return Encoding::OwnerAsks{
        *Encoding::WriteOwnerRequest({.desk = Encoding::OwnerDesk::Lock, .body = *Encoding::WriteLockRequest(_request)})};
    };
    RuntimeAsked& asked = machine.At(0).runtimeAsked.emplace_back(
      RuntimeAsked{.request = lockDesk(Unlocking({}, Encoding::DeviceLockKind::SecurityKeyAfterPin)), .timeLeftNanoseconds = 20 * SECOND});
    Assert::IsTrue(machine.RunUntil([&isAsleep] { return isAsleep; }), L"no security key was asked");
    machine.Wait(Machine::MINUTE);
    Assert::IsTrue(asked.end.index() != 0, L"the call did not end");
    isAsleep = false;
    machine.Wait(5 * SECOND);

    const auto state = machine.Ask(0, lockDesk(Encoding::AskLockState{}));
    Assert::IsTrue(state.outcome == Outcome::Done);
    const auto shown = Encoding::ReadLockResult(Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(state).answer)->body);
    Assert::IsTrue(std::get<Encoding::LockStateShown>(*shown).standing == Encoding::LockStanding::Locked,
                   L"it opened for a person whose question had ended long before");
  }

  TEST_METHOD(ReviewALockedDeviceServesNothingOfTheRootKeysDesk)
  {
    Scene scene;
    KnownSecurityKey key(3);
    StartUnderSecurityKeys(scene, {&key});
    PlugIn(scene, key);
    for (std::uint8_t kind = 0; kind < 16; ++kind)
    {
      const auto answer =
        scene.machine.Ask(0, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest({.desk = Encoding::OwnerDesk::RootKeys, .body = {kind, 0}})});
      Assert::IsTrue(answer.outcome == Outcome::Rejected, L"a locked device served the desk of the root keys");
      Assert::AreEqual(static_cast<std::uint32_t>(ServiceDetail::DeviceLocked), answer.detail);
    }
    Assert::IsTrue(key.uses.empty());
  }
};

} // namespace Neuron::BrokerCoreTests
