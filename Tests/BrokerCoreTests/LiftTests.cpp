// Tests/BrokerCoreTests/LiftTests.cpp
//
// A lift that arrives by itself (ADR-124, "A device whose suspension was lifted"): a device that holds the lift hands
// it to the device it names, which nobody speaks with otherwise. What that device is told, and that nothing comes
// back from it.
#include "pch.h"
#include "BrokerCore/Broker.h"
#include "BrokerCore/LiftCarrier.h"
#include "BrokerCore/SessionProofs.h"
#include "BrokerCore/TakenMessages.h"
#include "CppUnitTest.h"
#include "Encoding/DeviceLock.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/PeerMessages.h"
#include "Encoding/StandingCertificate.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/LockDesk.h"
#include "Tests/BrokerCoreTests/UnderLock.h"
#include "Tests/BrokerCoreTests/Books.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/HouseholdIdentity.h"
#include "Tests/BrokerCoreTests/Machine.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using Encoding::SignedRecord;
using Session::PeerKind;
using Session::PeerName;

[[nodiscard]] Hash256 NameOf(const SignedRecord& _event)
{
  return Crypto::HashOf(Crypto::HashKind::KeyEvent, _event.record);
}

/// The household's brokers, with the laptop as the device that is suspended.
struct Scene
{
  explicit Scene(std::initializer_list<std::size_t> _devices, bool _hasStranger = false)
    : machine(house, _devices, _hasStranger),
      brokerCount(_devices.size())
  {
    if (_hasStranger)
    {
      // It may also try the center as the kind of peer that it is to the center.
      Held(machine.around.stranger).alsoPeers = {{.kind = PeerKind::Lifted, .name = house.devices[CENTER].name}};
    }
  }

  [[nodiscard]] std::size_t ReadyCount()
  {
    return static_cast<std::size_t>(std::ranges::count_if(
      machine.Simulation().ConsoleLines(), [](const SimulatedPlatform::ConsoleLine& _line) { return _line.text.contains("is ready"); }));
  }
  void Start()
  {
    machine.Start();
    Assert::IsTrue(machine.RunUntil([this] { return ReadyCount() == brokerCount; }), L"the brokers did not start");
  }

  /// The store at a place hands an event over and then holds it, as it does with what sync brought.
  void Hear(std::size_t _place, const SignedRecord& _event)
  {
    const auto answer = machine.AskAsStore(_place, Encoding::TakeKeyEvents{{_event}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(answer).verdicts == std::vector{Encoding::RecordVerdict::Taken});
    machine.At(_place).store.events.push_back(_event);
  }
  /// The center suspends the laptop, and every broker hears of it.
  void Suspend()
  {
    const SignedRecord suspension = house.Suspension(CENTER, LAPTOP, house.chains[LAPTOP].end);
    house.Show(suspension);
    for (std::size_t place = 0; place < brokerCount; ++place)
    {
      Hear(place, suspension);
    }
  }
  /// A root key lifts the suspension, at the center's screen: the center alone hears of it.
  [[nodiscard]] SignedRecord Lift()
  {
    const SignedRecord lift =
      house.RootEvent(Encoding::LiftSuspension{.device = house.devices[LAPTOP].name, .accepted = Encoding::AcceptNothing{}, .reaches = {}});
    house.Show(lift);
    Hear(0, lift);
    return lift;
  }
  void Wait(std::uint64_t _nanoseconds)
  {
    static_cast<void>(machine.RunUntil([] { return false; }, _nanoseconds));
  }

  Household house;
  Machine machine;
  std::size_t brokerCount;
};

/// What the machine that the test plays was sent, as key events.
[[nodiscard]] std::vector<SignedRecord> SentTo(const Stranger& _stranger)
{
  std::vector<SignedRecord> events;
  for (const Session::RequestArrived& arrived : _stranger.arrived)
  {
    const auto request = Encoding::ReadPeerRequest(arrived.request);
    Assert::IsTrue(request && std::holds_alternative<Encoding::PeerKeyEvents>(*request), L"it was sent something that is no key event");
    std::ranges::copy(std::get<Encoding::PeerKeyEvents>(*request).events, std::back_inserter(events));
  }
  return events;
}

} // namespace

TEST_CLASS(LiftTests)
{
public:
  TEST_METHOD(ANewWorkingKeyIsKeptUnderTheLockTheOldOneWasUnder)
  {
    // The lock record is written again when the working key is made anew, under the same record key and with the same
    // ways in (ADR-144). Nothing of the new key is in the store in the clear.
    Scene scene({CENTER, LAPTOP});
    StoreStandIn& store = scene.machine.At(1).store;
    PutUnderLock(store);
    const Bytes keptBefore = store.brokerValues.at(Encoding::KEPT_DEVICE_KEYS);
    scene.Start();
    scene.Suspend();
    static_cast<void>(scene.Lift());
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.At(1).exitStatus.has_value(); }),
                   L"the lift did not reach the suspended device");
    Assert::AreEqual(BrokerCore::EXIT_RENEWED, Held(scene.machine.At(1).exitStatus));

    const Bytes keptAfter = store.brokerValues.at(Encoding::KEPT_DEVICE_KEYS);
    Assert::IsTrue(Encoding::IsDeviceLockRecord(keptAfter) && keptAfter != keptBefore, L"the new key is not under the lock");
    const auto before = Encoding::ReadDeviceLockRecord(keptBefore);
    const auto after = Encoding::ReadDeviceLockRecord(keptAfter);
    Assert::IsTrue(before.has_value() && after.has_value());
    Assert::IsTrue(after->locks == before->locks && after->machine == before->machine && after->device == before->device);
    Assert::IsFalse(after->certificate == before->certificate);
    const auto keysBefore = Encoding::ReadKeptDeviceKeys(keptBefore);
    const auto keysAfter = Encoding::ReadKeptDeviceKeys(keptAfter);
    Assert::IsTrue(keysBefore.has_value() && keysAfter.has_value());
    Assert::IsFalse(Held(keysAfter).workingKeys == Held(keysBefore).workingKeys);
    Assert::IsTrue(Held(keysAfter).deviceKeys == Held(keysBefore).deviceKeys);
    Assert::IsTrue(std::ranges::search(keptAfter, Held(keysAfter).workingKeys.front().Bytes().first(16)).empty(),
                   L"the new working key stands in the store in the clear");

    // Started again, it serves under the new key.
    scene.machine.At(1).isRestartAsked = true;
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.ReadyCount() == 3; }), L"it did not start under its new key");
  }

  // A device that a person unlocked keeps a standing key, and a renewal ends the working key that signed it. The next
  // standing key is kept with the renewal, so the device receives when it starts again locked (ADR-144, review 26).
  TEST_METHOD(ARenewalKeepsAStandingKeyUnderTheNewWorkingKey)
  {
    Scene scene({CENTER, LAPTOP});
    StoreStandIn& store = scene.machine.At(1).store;
    PutUnderLock(store, LockSecretOfTheTests());
    const auto unlock = [&scene]
    {
      const auto answer = scene.machine.Ask(
        1, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest({.desk = Encoding::OwnerDesk::Lock,
                                                             .body = *Encoding::WriteLockRequest(Encoding::AskUnlock{
                                                               .kind = Encoding::DeviceLockKind::StandIn, .typed = TypedOfTheTests()})})});
      Assert::IsTrue(Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer)->outcome == PCode::Outcome::Done);
    };
    scene.machine.Start();
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.HasSaid("this machine is locked"); }));
    unlock();
    Assert::IsTrue(scene.machine.RunUntil([&store] { return store.brokerValues.contains(Encoding::KEPT_STANDING_KEYS); }));
    const Bytes standingBefore = store.brokerValues.at(Encoding::KEPT_STANDING_KEYS);

    // Suspended, it locks, and is unlocked again. Then the lift reaches it.
    scene.Suspend();
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.At(1).exitStatus == BrokerCore::EXIT_LOCKED; }),
                   L"a device that a person unlocked did not lock when it heard of its suspension");
    scene.machine.At(1).isRestartAsked = true;
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.SaidCount("this machine is locked") == 2; }));
    unlock();
    static_cast<void>(scene.Lift());
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.At(1).exitStatus.has_value(); }, 5 * Machine::MINUTE),
                   L"the lift did not reach the suspended device");
    Assert::AreEqual(BrokerCore::EXIT_RENEWED, Held(scene.machine.At(1).exitStatus));

    // The standing key it keeps now names the new certificate, which is the last the store was handed.
    const auto standing = Encoding::ReadStandingKeys(store.brokerValues.at(Encoding::KEPT_STANDING_KEYS));
    Assert::IsTrue(standing.has_value() && store.brokerValues.at(Encoding::KEPT_STANDING_KEYS) != standingBefore);
    const auto certificate = Encoding::ReadStandingCertificate(standing->certificate);
    Assert::IsTrue(certificate.has_value());
    Assert::IsTrue(certificate->signer.certificate == Encoding::NameOf(store.credentials.back()),
                   L"the standing key rests on the working key that was replaced");
    // So it starts again as a locked device that receives.
    scene.machine.At(1).isRestartAsked = true;
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.HasSaid("It receives from your other devices"); }),
                   L"after a renewal the locked device receives nothing");
    Assert::IsFalse(store.isBroken || scene.machine.around.isBroken);
  }

  TEST_METHOD(ALiftReachesASuspendedDeviceThatNobodyTouches)
  {
    Scene scene({CENTER, LAPTOP});
    scene.Start();
    scene.Suspend();
    StoreStandIn& store = scene.machine.At(1).store;
    const Encoding::DeviceKeys before = *Encoding::ReadDeviceKeys(store.brokerValues.at(Encoding::KEPT_DEVICE_KEYS));
    const SignedRecord lift = scene.Lift();

    // Nobody is at the laptop. It is handed the lift, keeps it, makes a new working key and ends to start under it.
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.At(1).exitStatus.has_value(); }),
                   L"the lift did not reach the suspended device");
    Assert::AreEqual(BrokerCore::EXIT_RENEWED, Held(scene.machine.At(1).exitStatus));
    Assert::IsFalse(store.isBroken);
    Assert::IsTrue(std::ranges::count(store.events, lift) == 1, L"the store of the lifted device does not hold the lift");
    const Encoding::DeviceKeys after = *Encoding::ReadDeviceKeys(store.brokerValues.at(Encoding::KEPT_DEVICE_KEYS));
    Assert::IsFalse(after.workingKeys == before.workingKeys);

    // None of it was a sync, at either end.
    Assert::IsTrue(scene.machine.At(0).store.syncsServed.empty() && store.syncsServed.empty());
    Assert::IsFalse(scene.machine.At(0).exitStatus.has_value());

    // Started again, it is a device like any other: the two sync as two devices do.
    scene.machine.At(1).isRestartAsked = true;
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.ReadyCount() == scene.brokerCount + 1; }),
                   L"the lifted device did not start");
    const auto carried = scene.machine.AskAsStore(1, Encoding::CarrySync{scene.house.devices[CENTER].name, {}, {5, 6}});
    Assert::IsTrue(carried.outcome == PCode::Outcome::Done, L"the lifted device's store reached nobody");
    const std::vector<Encoding::ServeSync>& served = scene.machine.At(0).store.syncsServed;
    Assert::IsTrue(!served.empty() && served.back().device == scene.house.devices[LAPTOP].name);
    // The center goes on trying for a while, and the laptop is no lifted device to it any more: nothing breaks.
    scene.Wait(3 * Machine::MINUTE);
    Assert::IsFalse(scene.machine.At(0).exitStatus.has_value() || scene.machine.At(1).exitStatus.has_value());
    Assert::IsFalse(scene.machine.around.isBroken);
  }

  TEST_METHOD(ReviewALiftReachesADeviceThatHoldsAnotherReplacementOfARootKey)
  {
    // The laptop took a replacement of the second root key that the center never heard of. The center took another one,
    // which stands between the two (ADR-151). Nothing but the lift and what it rests on ever reaches a suspended
    // device, so the replacement that stands comes with the lift, at a device where its key is no root key any more.
    Scene scene({CENTER, LAPTOP});
    const Hash256 replaced = scene.house.rootKeys[1].Name();
    const auto replacedBy = [&](std::uint8_t _key)
    { return scene.house.RootEvent(Encoding::ReplaceRootKey{.removedKey = replaced, .addedKey = TestKey(_key).Group()}); };
    const TestKey standing(70);
    const SignedRecord stands = replacedBy(70);
    std::uint8_t number = 71;
    while (NameOf(replacedBy(number)) < NameOf(stands))
    {
      ++number;
    }
    const SignedRecord loses = replacedBy(number);
    scene.Start();
    scene.Suspend();
    scene.Hear(1, loses);
    scene.house.Show(stands);
    scene.Hear(0, stands);
    const SignedRecord lift =
      scene.house.RootSigned(scene.house.author->WithLists({.restsOn = {},
                                                            .hadSeen = {},
                                                            .body = Encoding::LiftSuspension{.device = scene.house.devices[LAPTOP].name,
                                                                                             .accepted = Encoding::AcceptNothing{},
                                                                                             .reaches = {}}},
                                                           standing.Name()),
                             standing);
    scene.house.Show(lift);
    scene.Hear(0, lift);
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.At(1).exitStatus.has_value(); }, 10 * Machine::MINUTE),
                   L"the lift did not reach the suspended device");
    Assert::AreEqual(BrokerCore::EXIT_RENEWED, Held(scene.machine.At(1).exitStatus));
    Assert::IsTrue(std::ranges::count(scene.machine.At(1).store.events, lift) == 1);
    Assert::IsFalse(scene.machine.At(1).store.isBroken || scene.machine.around.isBroken);
  }

  TEST_METHOD(ASuspendedDeviceGetsNoOtherItemAndHandsOverNone)
  {
    // The test plays the laptop, with the keys it had before: the thief who holds it.
    Scene scene({CENTER}, true);
    Stranger& thief = Held(scene.machine.around.stranger);
    thief.answer = [](const Session::RequestArrived&)
    { return std::optional<Bytes>(*Encoding::WritePeerAnswer(Encoding::PeerAnswer{Encoding::PeerKeyEventsTaken{}})); };
    scene.Start();
    scene.Suspend();
    const SignedRecord lift = scene.Lift();
    // What the person did afterwards is none of its business: the edge is removed.
    const SignedRecord later =
      scene.house.RootEvent(Encoding::RemoveDevice{.device = scene.house.devices[EDGE].name, .cut = {}, .heir = {}, .keeps = {}});
    scene.house.Show(later);
    scene.Hear(0, later);
    StoreStandIn& store = scene.machine.At(0).store;
    const std::size_t eventCount = store.events.size();

    Assert::IsTrue(scene.machine.RunUntil([&thief] { return !thief.arrived.empty(); }), L"the lifted device was handed nothing");
    scene.Wait(5 * SECOND);
    const std::vector<SignedRecord> sent = SentTo(thief);
    Assert::IsTrue(!sent.empty() && sent.back() == lift, L"the lift was not what it was handed last");
    for (const SignedRecord& event : sent)
    {
      const auto read = Encoding::ReadKeyEvent(event.record);
      Assert::IsTrue(read.has_value());
      Assert::IsFalse(std::holds_alternative<Encoding::SuspendDevice>(read->body) ||
                      std::holds_alternative<Encoding::Inception>(read->body));
      Assert::IsFalse(event == later, L"it was shown what happened after the lift");
      Assert::IsTrue(event == lift || std::ranges::count(store.events, event) == 1);
    }
    Assert::IsTrue(sent.size() <= eventCount - 2, L"it was handed the whole log");

    // The other way there is nothing. Over the session that the center made it asks what a device asks, and hands in an
    // event: the connection ends, and neither reached the store or the log.
    const Bytes round = *Encoding::WritePeerRequest(Encoding::PeerSync{10 * SECOND, {5, 6}});
    Assert::IsTrue(scene.machine.AskAsStranger(0, round).outcome != Session::RequestOutcome::Answered);
    const SignedRecord forged = scene.house.Suspension(LAPTOP, CENTER, {});
    const Bytes handed = *Encoding::WritePeerRequest(Encoding::PeerKeyEvents{{forged}});
    Assert::IsTrue(scene.machine.AskAsStranger(0, handed).outcome != Session::RequestOutcome::Answered);
    // Nor as the kind of peer that it is to the center, nor under its old key as a device.
    const PeerName center{.kind = PeerKind::Lifted, .name = scene.house.devices[CENTER].name};
    Assert::IsFalse(scene.machine.ReachAsStranger(0, center));
    Assert::IsTrue(scene.machine.AskAsStranger(0, handed, center).outcome != Session::RequestOutcome::Answered);
    Assert::IsTrue(store.syncsServed.empty(), L"a round of sync with a device that is not accepted was served");
    Assert::AreEqual(eventCount, store.events.size());
    Assert::IsFalse(store.isBroken || scene.machine.around.isBroken);
    Assert::IsFalse(scene.machine.At(0).exitStatus.has_value());
  }

  TEST_METHOD(ADeviceThatIsStillSuspendedOrWasRemovedGetsNothing)
  {
    Scene scene({CENTER}, true);
    Stranger& thief = Held(scene.machine.around.stranger);
    scene.Start();
    scene.Suspend();
    scene.Wait(2 * Machine::MINUTE);
    Assert::IsTrue(thief.arrived.empty(), L"a suspended device was dialled");
    // What it gets when it comes is the news and nothing else (Tests/BrokerCoreTests/NewsTests.cpp). Not a lift.
    Assert::IsFalse(scene.machine.ReachAsStranger(0, PeerName{.kind = PeerKind::Lifted, .name = scene.house.devices[CENTER].name}));

    // Lifted and removed in one go: the center hears both before it turns to anyone.
    const Hash256 laptop = scene.house.devices[LAPTOP].name;
    const SignedRecord lift =
      scene.house.RootEvent(Encoding::LiftSuspension{.device = laptop, .accepted = Encoding::AcceptNothing{}, .reaches = {}});
    scene.house.Show(lift);
    const SignedRecord removal =
      scene.house.RootEvent(Encoding::RemoveDevice{.device = laptop, .cut = scene.house.chains[LAPTOP].end, .heir = {}, .keeps = {}});
    scene.house.Show(removal);
    const auto answer = scene.machine.AskAsStore(0, Encoding::TakeKeyEvents{{lift, removal}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(answer).verdicts ==
                   std::vector{Encoding::RecordVerdict::Taken, Encoding::RecordVerdict::Taken});
    scene.machine.At(0).store.events.push_back(lift);
    scene.machine.At(0).store.events.push_back(removal);
    scene.Wait(2 * Machine::MINUTE);
    Assert::IsTrue(thief.arrived.empty(), L"a removed device was dialled");
    Assert::IsFalse(scene.machine.ReachAsStranger(0, PeerName{.kind = PeerKind::Lifted, .name = scene.house.devices[CENTER].name}));
  }

  TEST_METHOD(ALiftedDeviceIsOneOnlyToWhoeverDialsIt)
  {
    Household house;
    Books books(house);
    BrokerCore::SessionProofs proofs(*books.port, {.identity = books.identity.get(), .machine = nullptr, .clock = &books.identity->clock});
    Crypto::SessionPublicKey key{};
    key.fill(7);
    const Household::Device& laptop = house.devices[LAPTOP];
    const Bytes old = *Encoding::WriteSessionProof(SessionProofOf(laptop, SessionCertificateOf(laptop, key), laptop.workingKey));
    const auto ownerAs = [&](Session::HandshakeRole _role, const Bytes& _proof) { return proofs.OwnerOf(_role, key, _proof); };
    const PeerName lifted{.kind = PeerKind::Lifted, .name = laptop.name};
    const PeerName device{.kind = PeerKind::Device, .name = laptop.name};

    Assert::IsTrue(ownerAs(Session::HandshakeRole::Starter, old) == device);
    const SignedRecord suspension = house.Suspension(CENTER, LAPTOP, {});
    house.Show(suspension);
    books.TakeEvent(suspension);
    Assert::IsFalse(ownerAs(Session::HandshakeRole::Starter, old).has_value(), L"a suspended device has a session");
    Assert::IsFalse(proofs.StillStands(lifted, old));

    const Hash256 lift =
      house.AddRootEvent(Encoding::LiftSuspension{.device = laptop.name, .accepted = Encoding::AcceptNothing{}, .reaches = {}});
    books.TakeEvent(house.events.back());
    Assert::IsTrue(ownerAs(Session::HandshakeRole::Starter, old) == lifted);
    Assert::IsFalse(ownerAs(Session::HandshakeRole::Answerer, old).has_value(), L"whoever holds the old key dialled in");
    Assert::IsTrue(proofs.StillStands(lifted, old));
    Assert::IsFalse(proofs.StillStands(device, old));

    // With a key made after the lift it is a device, and no lifted one.
    Household renewed = house;
    renewed.position = {lift};
    renewed.Certify(renewed.devices[LAPTOP], WALL_START - HOUR, WALL_START + DAY);
    const Household::Device& again = renewed.devices[LAPTOP];
    const Bytes fresh = *Encoding::WriteSessionProof(SessionProofOf(again, SessionCertificateOf(again, key), again.workingKey));
    Assert::IsTrue(ownerAs(Session::HandshakeRole::Starter, fresh) == device);
    Assert::IsTrue(ownerAs(Session::HandshakeRole::Answerer, fresh) == device);

    // Removed, it is nobody.
    house.AddRootEvent(Encoding::RemoveDevice{.device = laptop.name, .cut = {}, .heir = std::nullopt, .keeps = {}});
    books.TakeEvent(house.events.back());
    Assert::IsFalse(ownerAs(Session::HandshakeRole::Starter, old).has_value());
    Assert::IsFalse(proofs.StillStands(lifted, old));
  }

  TEST_METHOD(NothingIsTakenFromALiftedDeviceAndADeviceTakesKeyEvents)
  {
    using BrokerCore::IsTaken;
    using BrokerCore::Standing;
    const std::vector<Encoding::PeerRequest> all{Encoding::PeerCall{},      Encoding::PeerSync{},           Encoding::PeerKeyAsk{},
                                                 Encoding::PairingCommit{}, Encoding::PairingOpen{},        Encoding::PairingFetch{},
                                                 Encoding::PeerKeyEvents{}, Encoding::PeerBackup{},         Encoding::PeerAddresses{},
                                                 Encoding::PeerLocks{},     Encoding::IntroductionCommit{}, Encoding::IntroductionOpen{},
                                                 Encoding::OutsideDo{},     Encoding::OutsideFind{},        Encoding::PeerSuspension{}};
    Assert::AreEqual(std::variant_size_v<Encoding::PeerRequest>, all.size());
    for (const Encoding::PeerRequest& request : all)
    {
      Assert::IsFalse(IsTaken(Standing::Device, PeerKind::Lifted, request));
      Assert::IsFalse(IsTaken(Standing::Joining, PeerKind::Lifted, request));
      // Nor from a device that is suspended or removed, which is told and asked nothing (ADR-144).
      Assert::IsFalse(IsTaken(Standing::Device, PeerKind::Told, request));
      Assert::IsFalse(IsTaken(Standing::Joining, PeerKind::Told, request));
      Assert::IsFalse(IsTaken(Standing::Node, PeerKind::Told, request));
    }
    Assert::IsTrue(IsTaken(Standing::Device, PeerKind::Device, Encoding::PeerKeyEvents{}));
    // A suspension of itself is what a device takes from a device of yours, and from nobody else.
    Assert::IsTrue(IsTaken(Standing::Device, PeerKind::Device, Encoding::PeerSuspension{}));
    for (const PeerKind kind :
         {PeerKind::Machine, PeerKind::Pairing, PeerKind::Reader, PeerKind::Lifted, PeerKind::Introduced, PeerKind::Locked, PeerKind::Told})
    {
      Assert::IsFalse(IsTaken(Standing::Device, kind, Encoding::PeerSuspension{}));
    }
    Assert::IsFalse(IsTaken(Standing::Joining, PeerKind::Device, Encoding::PeerSuspension{}));
    Assert::IsFalse(IsTaken(Standing::Device, PeerKind::Machine, Encoding::PeerKeyEvents{}));
    Assert::IsFalse(IsTaken(Standing::Device, PeerKind::Pairing, Encoding::PeerKeyEvents{}));
    Assert::IsFalse(IsTaken(Standing::Joining, PeerKind::Device, Encoding::PeerKeyEvents{}));
    // A machine that a void device lets in to hand it a switch hands over key events, and nothing else (ADR-148).
    for (const Encoding::PeerRequest& request : all)
    {
      Assert::AreEqual(std::holds_alternative<Encoding::PeerKeyEvents>(request), IsTaken(Standing::Device, PeerKind::Switched, request));
      Assert::IsFalse(IsTaken(Standing::Joining, PeerKind::Switched, request));
      Assert::IsFalse(IsTaken(Standing::Node, PeerKind::Switched, request));
    }
  }

  TEST_METHOD(WhatIsHandedOverIsTheLiftAndWhatItRestsOn)
  {
    // A log of the household's own events, a suspension, a lift, and an event that came after.
    Household house;
    const SignedRecord suspension = house.Suspension(CENTER, LAPTOP, {});
    house.Show(suspension);
    std::vector<SignedRecord> log = house.events;
    log.push_back(suspension);
    house.AddRootEvent(
      Encoding::LiftSuspension{.device = house.devices[LAPTOP].name, .accepted = Encoding::AcceptNothing{}, .reaches = {}});
    const SignedRecord lift = house.events.back();
    log.push_back(lift);
    house.AddRootEvent(Encoding::RemoveDevice{.device = house.devices[EDGE].name, .cut = {}, .heir = {}, .keeps = {}});
    log.push_back(house.events.back());

    const std::vector<Hash256> lifts{NameOf(lift)};
    const auto messages = BrokerCore::LiftMessages(log, lifts);
    std::vector<SignedRecord> sent;
    for (const Encoding::PeerKeyEvents& message : messages)
    {
      Assert::IsTrue(!message.events.empty() && message.events.size() <= Encoding::PAIRING_EVENTS_MAX);
      Assert::IsTrue(Encoding::WritePeerRequest(Encoding::PeerRequest{message}).has_value());
      std::ranges::copy(message.events, std::back_inserter(sent));
    }
    Assert::IsTrue(!sent.empty() && sent.back() == lift);
    // Each rests only on what came before it, or on the inception, which is left out.
    std::vector<Hash256> held{NameOf(log.front())};
    for (const SignedRecord& event : sent)
    {
      const auto read = Encoding::ReadKeyEvent(event.record);
      Assert::IsFalse(std::holds_alternative<Encoding::SuspendDevice>(read->body) ||
                      std::holds_alternative<Encoding::Inception>(read->body));
      for (const Hash256& rested : Encoding::WhatItRestsOn(*read))
      {
        Assert::IsTrue(std::ranges::find(held, rested) != held.end(), L"an event came before what it rests on");
      }
      held.push_back(NameOf(event));
    }
    Assert::IsTrue(std::ranges::find(sent, log.back()) == sent.end(), L"what came after the lift was handed over");
    Assert::IsTrue(BrokerCore::LiftMessages(log, std::vector{Filled(0xEE)}).empty(), L"a lift that the store does not hold");
  }
};

} // namespace Neuron::BrokerCoreTests
