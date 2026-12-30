// Tests/BrokerCoreTests/NewsTests.cpp
//
// A device that is suspended or removed is told when it comes, locked or not (ADR-144, "A suspended or removed
// device"): what it is sent, that nothing is taken from it, and what a device does that is told.
#include "pch.h"
#include "BrokerCore/Broker.h"
#include "BrokerCore/NewsCarrier.h"
#include "CppUnitTest.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/DeviceLock.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/LockDesk.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/PeerMessages.h"
#include "Tests/BrokerCoreTests/Books.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/HouseholdIdentity.h"
#include "Tests/BrokerCoreTests/Machine.h"
#include "Tests/BrokerCoreTests/UnderLock.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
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

/// What the machine that the test plays answers a device that tells it something: that it looked.
[[nodiscard]] std::optional<Bytes> Looked(const Session::RequestArrived& _arrived)
{
  const auto request = Encoding::ReadPeerRequest(_arrived.request);
  if (request && std::holds_alternative<Encoding::PeerKeyEvents>(*request))
  {
    return *Encoding::WritePeerAnswer(Encoding::PeerKeyEventsTaken{});
  }
  if (request && std::holds_alternative<Encoding::PeerSuspension>(*request))
  {
    return *Encoding::WritePeerAnswer(Encoding::PeerSuspensionTaken{});
  }
  return std::nullopt;
}

/// The center's broker, and the laptop as the machine that the test plays.
struct Scene
{
  explicit Scene(bool _isLocked = false)
    : machine(house, {CENTER}, true)
  {
    Stranger& laptop = Held(machine.around.stranger);
    laptop.isLocked = _isLocked;
    laptop.answer = Looked;
  }

  void Start()
  {
    machine.Start();
    Assert::IsTrue(machine.RunUntil([this] { return machine.HasSaid("is ready"); }), L"the broker did not start");
  }
  /// The center's store hands an event over and then holds it, as it does with what sync brought.
  void Hear(const SignedRecord& _event)
  {
    const auto answer = machine.AskAsStore(0, Encoding::TakeKeyEvents{{_event}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(answer).verdicts == std::vector{Encoding::RecordVerdict::Taken});
    machine.At(0).store.events.push_back(_event);
  }
  [[nodiscard]] SignedRecord Suspend()
  {
    const SignedRecord suspension = house.Suspension(CENTER, LAPTOP, house.chains[LAPTOP].end);
    house.Show(suspension);
    Hear(suspension);
    return suspension;
  }
  void Wait(std::uint64_t _nanoseconds)
  {
    static_cast<void>(machine.RunUntil([] { return false; }, _nanoseconds));
  }
  /// The laptop comes and asks a round of sync, as a device that has not heard does. Whether it was answered.
  [[nodiscard]] bool Comes()
  {
    return machine.AskAsStranger(0, *Encoding::WritePeerRequest(Encoding::PeerSync{10 * SECOND, {5, 6}})).outcome ==
           Session::RequestOutcome::Answered;
  }
  [[nodiscard]] std::vector<Encoding::PeerRequest> Told()
  {
    std::vector<Encoding::PeerRequest> told;
    for (const Session::RequestArrived& arrived : Held(machine.around.stranger).arrived)
    {
      const auto request = Encoding::ReadPeerRequest(arrived.request);
      Assert::IsTrue(request.has_value(), L"it was sent something that does not read");
      told.push_back(*request);
    }
    return told;
  }

  Household house;
  Machine machine;
};

/// The store of the broker at place 0 has a round of sync for a device, so its broker comes to that device. Nobody
/// waits for how the round ends: a device that is told gets no answer to it.
void Come(Machine& _machine, const Hash256& _to)
{
  _machine.around.installations[0]->storeAsked.emplace_back(
    StoreAsked{.request = Encoding::CarrySync{.device = _to, .objects = {}, .message = {5}}, .timeLeftNanoseconds = 20 * SECOND});
}

using Secret = std::array<std::uint8_t, Encoding::DEVICE_LOCK_SECRET_BYTES>;

[[nodiscard]] Secret SecretOfTheTest()
{
  return LockSecretOfTheTests();
}

} // namespace

TEST_CLASS(NewsTests)
{
public:
  TEST_METHOD(ASuspendedDeviceThatComesIsToldTheSuspensionAndNothingIsTakenFromIt)
  {
    for (const bool isLocked : {false, true})
    {
      Scene scene(isLocked);
      // What the laptop holds before it is told: everything but the suspension.
      Books laptop(scene.house);
      scene.Start();
      const SignedRecord suspension = scene.Suspend();
      scene.Wait(2 * Machine::MINUTE);
      Assert::IsTrue(scene.Told().empty(), L"a suspended device was dialled");

      Assert::IsFalse(scene.Comes(), L"a suspended device's round of sync was answered");
      Assert::IsTrue(scene.machine.RunUntil(
                       [&scene]
                       {
                         const std::vector<Encoding::PeerRequest> told = scene.Told();
                         return !told.empty() && std::holds_alternative<Encoding::PeerSuspension>(told.back());
                       }),
                     L"a suspended device that came was told nothing");
      scene.Wait(10 * SECOND);
      const std::vector<Encoding::PeerRequest> told = scene.Told();
      // Key events first, and none of them a suspension. Then the one suspension, with the center's certificate.
      Assert::IsTrue(told.size() >= 2);
      for (std::size_t index = 0; index + 1 < told.size(); ++index)
      {
        const auto* events = std::get_if<Encoding::PeerKeyEvents>(&told[index]);
        Assert::IsTrue(events != nullptr, L"something else than key events came before the suspension");
        for (const SignedRecord& event : events->events)
        {
          const auto read = Encoding::ReadKeyEvent(event.record);
          Assert::IsTrue(read && !std::holds_alternative<Encoding::SuspendDevice>(read->body));
          Assert::IsTrue(std::ranges::find(scene.house.events, event) != scene.house.events.end(), L"an event of nobody's log was sent");
        }
      }
      const auto* last = std::get_if<Encoding::PeerSuspension>(&told.back());
      Assert::IsTrue(last != nullptr, L"no suspension was sent");
      Assert::IsTrue(last->suspension == suspension);
      const Credential& certificate = scene.house.devices[CENTER].certificate;
      Assert::IsTrue(last->certificate == SignedRecord{.record = certificate.item, .signatures = certificate.signatures});

      // With that, and what it held, the laptop's log says that it is suspended.
      const Hash256 name = scene.house.devices[LAPTOP].name;
      Assert::IsTrue(laptop.identity->log.IsAccepted(name));
      Assert::IsTrue(laptop.identity->log.TakeCertificate(last->certificate.record, last->certificate.signatures) ==
                     Encoding::RecordVerdict::Taken);
      Assert::IsTrue(laptop.identity->log.TakeEvents(std::span<const SignedRecord>(&last->suspension, 1)) ==
                     std::vector{Encoding::RecordVerdict::Taken});
      Assert::IsFalse(laptop.identity->log.IsAccepted(name));
      Assert::IsTrue(laptop.identity->log.NewsOf(name) == std::vector{NameOf(suspension)});

      // Nothing of the laptop's reached the store, and its session is over.
      const StoreStandIn& store = scene.machine.At(0).store;
      Assert::IsTrue(store.syncsServed.empty(), L"a round of sync with a suspended device was served");
      // Coming again at once gets it nothing. After a while it is told again.
      const std::size_t count = told.size();
      Assert::IsFalse(scene.Comes());
      scene.Wait(20 * SECOND);
      Assert::AreEqual(count, scene.Told().size(), L"it was told again at once");
      scene.Wait(Machine::MINUTE);
      Assert::IsFalse(scene.Comes());
      Assert::IsTrue(scene.machine.RunUntil([&scene, count] { return scene.Told().size() >= 2 * count; }), L"it was not told again later");
      Assert::IsTrue(store.syncsServed.empty());
      Assert::IsFalse(store.isBroken || scene.machine.around.isBroken);
      Assert::IsFalse(scene.machine.At(0).exitStatus.has_value());
    }
  }

  TEST_METHOD(ARemovedDeviceThatComesIsToldTheRemoval)
  {
    Scene scene;
    scene.Start();
    const SignedRecord removal = scene.house.RootEvent(
      Encoding::RemoveDevice{.device = scene.house.devices[LAPTOP].name, .cut = scene.house.chains[LAPTOP].end, .heir = {}, .keeps = {}});
    scene.house.Show(removal);
    scene.Hear(removal);
    Assert::IsFalse(scene.Comes(), L"a removed device's round of sync was answered");
    scene.Wait(10 * SECOND);
    bool isTold = false;
    for (const Encoding::PeerRequest& request : scene.Told())
    {
      const auto* events = std::get_if<Encoding::PeerKeyEvents>(&request);
      Assert::IsTrue(events != nullptr, L"a removed device was sent something that is no key event");
      isTold = isTold || std::ranges::find(events->events, removal) != events->events.end();
    }
    Assert::IsTrue(isTold, L"a removed device that came was not told");
    Assert::IsTrue(scene.machine.At(0).store.syncsServed.empty());
  }

  TEST_METHOD(ADeviceThatIsNeitherIsToldNothingAndNobodyElseIsToldOfIt)
  {
    // The laptop is fine: it is a device, and its round is served. The edge is suspended: the laptop is not told that.
    Scene scene;
    scene.Start();
    const SignedRecord suspension = scene.house.Suspension(CENTER, EDGE, scene.house.chains[EDGE].end);
    scene.house.Show(suspension);
    scene.Hear(suspension);
    scene.machine.At(0).store.syncAnswer = {.objects = {}, .described = {}, .message = {7}};
    Assert::IsTrue(scene.Comes());
    scene.Wait(2 * Machine::MINUTE);
    for (const Encoding::PeerRequest& request : scene.Told())
    {
      Assert::IsFalse(std::holds_alternative<Encoding::PeerSuspension>(request));
    }
  }

  // The device that is told, as a whole broker: the edge, which a person unlocked. It locks once, and not again for
  // the same news after it was unlocked.
  TEST_METHOD(ADeviceThatAPersonUnlockedLocksOnceWhenItIsToldThatItIsSuspended)
  {
    Household house;
    Machine machine(house, {EDGE, CENTER});
    StoreStandIn& edge = machine.At(0).store;
    const Hash256 centerName = house.devices[CENTER].name;
    PutUnderLock(edge, SecretOfTheTest());
    const auto unlock = [&machine]
    {
      const auto answer = machine.Ask(
        0, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest({.desk = Encoding::OwnerDesk::Lock,
                                                             .body = *Encoding::WriteLockRequest(Encoding::AskUnlock{
                                                               .kind = Encoding::DeviceLockKind::StandIn, .typed = TypedOfTheTests()})})});
      return Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer)->outcome == PCode::Outcome::Done;
    };
    const auto comes = [&machine, &centerName] { Come(machine, centerName); };
    machine.Start();
    Assert::IsTrue(machine.RunUntil([&machine] { return machine.HasSaid("this machine is locked"); }));
    Assert::IsTrue(unlock());
    Assert::IsTrue(machine.RunUntil([&edge] { return edge.brokerValues.contains(Encoding::KEPT_STANDING_KEYS); }));

    // The center suspends the edge, and only the center hears of it.
    const SignedRecord suspension = house.Suspension(CENTER, EDGE, house.chains[EDGE].end);
    house.Show(suspension);
    const auto heard = machine.AskAsStore(1, Encoding::TakeKeyEvents{{suspension}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(heard).verdicts == std::vector{Encoding::RecordVerdict::Taken});
    machine.At(1).store.events.push_back(suspension);
    Assert::IsFalse(machine.At(0).exitStatus.has_value());

    // The edge comes to the center with a round of sync, and is told. It keeps what it locks for, and then it ends.
    comes();
    Assert::IsTrue(machine.RunUntil([&machine] { return machine.At(0).exitStatus.has_value(); }), L"a device that was told did not lock");
    Assert::AreEqual(BrokerCore::EXIT_LOCKED, Held(machine.At(0).exitStatus));
    Assert::IsTrue(machine.HasSaid("This device was suspended by one of your devices."));
    const auto kept = Encoding::ReadNewsLockedFor(edge.brokerValues.at(Encoding::KEPT_NEWS_LOCKED_FOR));
    Assert::IsTrue(kept.has_value() && kept->events == std::vector{NameOf(suspension)}, L"what it locked for was not kept first");
    Assert::IsTrue(machine.At(1).store.syncsServed.empty(), L"the center served a suspended device a round of sync");
    Assert::IsTrue(std::ranges::find(edge.events, suspension) == edge.events.end(), L"the store was handed a suspension outside a round");

    // It starts again locked, as the launcher has it, and can be unlocked. Told the same again, it stays unlocked.
    machine.At(0).isRestartAsked = true;
    Assert::IsTrue(machine.RunUntil([&machine] { return machine.SaidCount("this machine is locked") == 2; }), L"it did not start locked");
    Assert::IsTrue(unlock(), L"a suspended device can't be unlocked");
    Assert::IsTrue(machine.RunUntil([&machine] { return machine.HasSaid("The identity broker is ready. "); }));
    static_cast<void>(machine.RunUntil([] { return false; }, 2 * Machine::MINUTE));
    const std::size_t saidCount = machine.SaidCount("This device was suspended");
    comes();
    static_cast<void>(machine.RunUntil([] { return false; }, Machine::MINUTE));
    Assert::IsFalse(machine.At(0).exitStatus.has_value(), L"the same news locked it twice");
    Assert::AreEqual(saidCount, machine.SaidCount("This device was suspended"));
    Assert::IsTrue(edge.brokerValues.at(Encoding::KEPT_NEWS_LOCKED_FOR) == *Encoding::WriteNewsLockedFor(*kept));
    Assert::IsFalse(edge.isBroken || machine.At(1).store.isBroken || machine.around.isBroken);
  }

  // A device whose lock opens by itself has nothing to lock with. It is told like any other, takes nothing of a
  // suspension, and goes on as a device that has not heard.
  TEST_METHOD(ADeviceThatOpensByItselfGoesOnWhenItIsToldThatItIsSuspended)
  {
    Household house;
    Machine machine(house, {EDGE, CENTER});
    const Hash256 centerName = house.devices[CENTER].name;
    machine.Start();
    Assert::IsTrue(machine.RunUntil([&machine] { return machine.SaidCount("is ready") == 2; }));
    const SignedRecord suspension = house.Suspension(CENTER, EDGE, house.chains[EDGE].end);
    house.Show(suspension);
    const auto heard = machine.AskAsStore(1, Encoding::TakeKeyEvents{{suspension}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(heard).verdicts == std::vector{Encoding::RecordVerdict::Taken});
    machine.At(1).store.events.push_back(suspension);
    Come(machine, centerName);
    static_cast<void>(machine.RunUntil([] { return false; }, Machine::MINUTE));
    Assert::IsFalse(machine.At(0).exitStatus.has_value(), L"a device with nothing to lock with ended");
    Assert::IsFalse(machine.At(0).store.brokerValues.contains(Encoding::KEPT_NEWS_LOCKED_FOR));
    Assert::IsFalse(machine.HasSaid("This device was suspended"));
    Assert::IsTrue(machine.At(1).store.syncsServed.empty(), L"the center served a suspended device a round of sync");
    // It still is a device to itself: what its store shows it of its own is judged as before.
    const auto own = machine.AskAsStore(0, Encoding::ReadSyncScope{.device = centerName, .hasReadLog = false});
    Assert::IsTrue(own.outcome == PCode::Outcome::Done);
  }

  // A locked device's store is handed nothing of what the device is told. So when a round of sync brings the store the
  // same event later, or one that rests on it, the broker has to judge it by what the store holds. What it calls taken
  // is kept, and a log that is kept with a gap or without a signature that holds can't be read at the next start.
  TEST_METHOD(ReviewWhatALockedDeviceWasToldDoesNotStandForWhatItsStoreHolds)
  {
    Household house;
    Machine machine(house, {EDGE}, true);
    StoreStandIn& edge = machine.At(0).store;
    PutUnderLock(edge, SecretOfTheTest());
    const auto unlock = [&machine]
    {
      const auto answer = machine.Ask(
        0, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest({.desk = Encoding::OwnerDesk::Lock,
                                                             .body = *Encoding::WriteLockRequest(Encoding::AskUnlock{
                                                               .kind = Encoding::DeviceLockKind::StandIn, .typed = TypedOfTheTests()})})});
      return Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer)->outcome == PCode::Outcome::Done;
    };
    machine.Start();
    Assert::IsTrue(machine.RunUntil([&machine] { return machine.HasSaid("this machine is locked"); }));
    Assert::IsTrue(unlock());
    Assert::IsTrue(machine.RunUntil([&edge] { return edge.brokerValues.contains(Encoding::KEPT_STANDING_KEYS); }));
    machine.CutPower();
    machine.Start();
    Assert::IsTrue(machine.RunUntil([&machine] { return machine.HasSaid("It receives from your other devices"); }));

    // The laptop, which somebody has taken over, tells the locked edge one event that a root key signed.
    const SignedRecord first = house.RootEvent(
      Encoding::RemoveDevice{.device = house.devices[CENTER].name, .cut = house.chains[CENTER].end, .heir = {}, .keeps = {}});
    house.Show(first);
    const SignedRecord second = house.RootEvent(
      Encoding::NameHeir{.removedDevice = house.devices[CENTER].name, .heir = {.device = house.devices[LAPTOP].name, .start = {}}});
    const auto secondEvent = Encoding::ReadKeyEvent(second.record);
    Assert::IsTrue(secondEvent.has_value() && std::ranges::contains(secondEvent->restsOn, NameOf(first)));
    Held(machine.around.stranger).alsoPeers = {PeerName{.kind = PeerKind::Locked, .name = house.devices[EDGE].name}};
    const auto told = machine.AskAsStranger(0, *Encoding::WritePeerRequest(Encoding::PeerKeyEvents{{first}}),
                                            PeerName{.kind = PeerKind::Locked, .name = house.devices[EDGE].name});
    Assert::IsTrue(told.outcome == Session::RequestOutcome::Answered, L"the locked device took nothing");

    // Then its round of sync gives the edge's store the next event and leaves out the first, which it lacks.
    const auto verdictOf = [&machine](const SignedRecord& _event)
    { return ResultOf<Encoding::KeyEventsTaken>(machine.AskAsStore(0, Encoding::TakeKeyEvents{{_event}})).verdicts.at(0); };
    const bool isGapTaken = verdictOf(second) == Encoding::RecordVerdict::Taken;
    // Or the first with a signature that is another event's.
    const SignedRecord unsignedFirst{.record = first.record, .signatures = second.signatures};
    const bool isUnsignedTaken = verdictOf(unsignedFirst) == Encoding::RecordVerdict::Taken;
    // The store keeps what was called taken, and the device is unlocked.
    if (isGapTaken)
    {
      edge.events.push_back(second);
    }
    Assert::IsTrue(unlock());
    static_cast<void>(machine.RunUntil([] { return false; }, 10 * SECOND));
    Assert::IsFalse(machine.At(0).exitStatus.has_value(), L"the device can't be started any more");
    const bool isFirstHeld = std::ranges::find(edge.events, first) != edge.events.end();
    Assert::IsTrue(isFirstHeld || !isGapTaken, L"an event was taken that rests on one the store lacks");
    Assert::IsTrue(!isUnsignedTaken, L"an event was taken under a signature that does not hold");
  }

  /// The edge, locked, as a machine that starts so and receives from the other devices.
  static void StartLockedEdge(Machine& _machine)
  {
    StoreStandIn& edge = _machine.At(0).store;
    PutUnderLock(edge, SecretOfTheTest());
    _machine.Start();
    Assert::IsTrue(_machine.RunUntil([&_machine] { return _machine.HasSaid("this machine is locked"); }));
    const auto unlocked = _machine.Ask(
      0, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest({.desk = Encoding::OwnerDesk::Lock,
                                                           .body = *Encoding::WriteLockRequest(Encoding::AskUnlock{
                                                             .kind = Encoding::DeviceLockKind::StandIn, .typed = TypedOfTheTests()})})});
    Assert::IsTrue(unlocked.outcome == PCode::Outcome::Done);
    Assert::IsTrue(_machine.RunUntil([&edge] { return edge.brokerValues.contains(Encoding::KEPT_STANDING_KEYS); }));
    _machine.CutPower();
    _machine.Start();
    Assert::IsTrue(_machine.RunUntil([&_machine] { return _machine.HasSaid("It receives from your other devices"); }));
  }
  /// Another device tells the locked edge a change of the root keys, which the household has taken, and the edge's
  /// removal, which a root key that the change brought in signed. The edge has to take both.
  static void RequireToldOfItsRemoval(Household& _house, Machine& _machine, const SignedRecord& _change, const TestKey& _newRoot)
  {
    const SignedRecord removal = _house.RootSigned(
      _house.author->WithLists(
        {.restsOn = {},
         .hadSeen = {},
         .body = Encoding::RemoveDevice{.device = _house.devices[EDGE].name, .cut = _house.chains[EDGE].end, .heir = {}, .keeps = {}}},
        _newRoot.Name()),
      _newRoot);
    const auto read = Encoding::ReadKeyEvent(removal.record);
    Assert::IsTrue(read && std::ranges::contains(Encoding::WhatItRestsOn(*read), NameOf(_change)), L"the removal does not rest on it");

    const PeerName asked{.kind = PeerKind::Locked, .name = _house.devices[EDGE].name};
    Held(_machine.around.stranger).alsoPeers = {asked};
    const auto told = _machine.AskAsStranger(0, *Encoding::WritePeerRequest(Encoding::PeerKeyEvents{{_change, removal}}), asked);
    Assert::IsTrue(told.outcome == Session::RequestOutcome::Answered, L"the locked device took nothing");
    const StoreStandIn& edge = _machine.At(0).store;
    Assert::IsTrue(std::ranges::contains(edge.events, _change), L"the locked device refused the change of the root keys");
    Assert::IsTrue(std::ranges::contains(edge.events, removal), L"the locked device did not learn that it was removed");
    Assert::IsFalse(edge.isBroken || _machine.around.isBroken);
  }

  // After a switch (ADR-078) only the root keys it names sign, so the removal of a locked device rests on the switch and
  // comes with it. The locked device takes both, as an unlocked one does, or it would never learn that it was removed.
  TEST_METHOD(ALockedDeviceTakesARemovalThatRestsOnASwitchItHadNotHeardOf)
  {
    Household house;
    Machine machine(house, {EDGE}, true);
    StartLockedEdge(machine);
    const TestKey fallback(3); // the household commits to it (Tests/BrokerCoreTests/Household.h)
    const TestKey newRoot(61);
    std::vector<Encoding::KeyGroup> rootKeys{newRoot.Group(), TestKey(62).Group()};
    std::ranges::sort(rootKeys, {}, [](const Encoding::KeyGroup& _group) { return *Encoding::NameOf(_group); });
    const Bytes record =
      *Encoding::WriteKeyEvent(house.author->WithLists({.restsOn = {},
                                                        .hadSeen = {},
                                                        .body = Encoding::SwitchRootKeys{.fallbackKey = fallback.Group(),
                                                                                         .rootKeys = std::move(rootKeys),
                                                                                         .nextFallbackCommitment = TestKey(63).Name()}},
                                                       house.rootKeys[0].Name()));
    const SignedRecord change{.record = record,
                              .signatures =
                                Household::SignedByBoth(Crypto::HashOf(Crypto::HashKind::KeyEvent, record), fallback, house.rootKeys[0])};
    house.Show(change);
    RequireToldOfItsRemoval(house, machine, change, newRoot);
  }

  // The locked device holds one replacement of a root key, and the one that stands between the two (ADR-151) comes with
  // its removal. At that device the replaced key is no root key any more.
  TEST_METHOD(ALockedDeviceTakesARemovalThatRestsOnAnotherReplacementThanItHolds)
  {
    Household house;
    Machine machine(house, {EDGE}, true);
    const Hash256 replaced = house.rootKeys[1].Name();
    const auto replacedBy = [&house, &replaced](std::uint8_t _key)
    { return house.RootEvent(Encoding::ReplaceRootKey{.removedKey = replaced, .addedKey = TestKey(_key).Group()}); };
    const TestKey standing(70);
    const SignedRecord stands = replacedBy(70);
    std::uint8_t number = 71;
    while (NameOf(replacedBy(number)) < NameOf(stands))
    {
      ++number;
    }
    const SignedRecord loses = replacedBy(number);
    StartLockedEdge(machine);
    const auto heard = machine.AskAsStore(0, Encoding::TakeKeyEvents{{loses}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(heard).verdicts == std::vector{Encoding::RecordVerdict::Taken});
    machine.At(0).store.events.push_back(loses);
    house.Show(stands);
    RequireToldOfItsRemoval(house, machine, stands, standing);
  }

  // A device that was taken over leaves the store's question for an event open, tells the broker the event as it is, and
  // then answers the store with the same event under a signature that is no good. The event is held and kept by then. The
  // real store writes the signature that comes with what the broker calls taken over the one it has.
  TEST_METHOD(ReviewAnEventThatIsHeldIsNotTakenUnderASignatureThatDoesNotHold)
  {
    Household house;
    Machine machine(house, {EDGE}, true);
    StoreStandIn& edge = machine.At(0).store;
    machine.Start();
    Assert::IsTrue(machine.RunUntil([&machine] { return machine.HasSaid("is ready"); }));
    const SignedRecord first = house.RootEvent(
      Encoding::RemoveDevice{.device = house.devices[CENTER].name, .cut = house.chains[CENTER].end, .heir = {}, .keeps = {}});
    house.Show(first);
    const SignedRecord other = house.RootEvent(
      Encoding::NameHeir{.removedDevice = house.devices[CENTER].name, .heir = {.device = house.devices[LAPTOP].name, .start = {}}});
    const auto told = machine.AskAsStranger(0, *Encoding::WritePeerRequest(Encoding::PeerKeyEvents{{first}}));
    Assert::IsTrue(told.outcome == Session::RequestOutcome::Answered, L"the device took nothing");
    const auto held = std::ranges::find(edge.events, first);
    Assert::IsTrue(held != edge.events.end(), L"the store was not handed the event before the answer");

    // The same name, and the signature of another event under it.
    auto forged = *Encoding::ReadSignatureRecord(other.signatures);
    forged.subject = NameOf(first);
    const SignedRecord late{.record = first.record, .signatures = *Encoding::WriteSignatureRecord(forged)};
    const auto verdict = ResultOf<Encoding::KeyEventsTaken>(machine.AskAsStore(0, Encoding::TakeKeyEvents{{late}})).verdicts.at(0);
    if (verdict == Encoding::RecordVerdict::Taken)
    {
      held->signatures = late.signatures;
    }
    machine.CutPower();
    machine.Start();
    static_cast<void>(machine.RunUntil([] { return false; }, 10 * SECOND));
    Assert::IsFalse(machine.At(0).exitStatus.has_value(), L"the device can't be started any more");
    Assert::IsTrue(verdict != Encoding::RecordVerdict::Taken, L"an event was called taken under a signature that does not hold");
  }

  // The same with a certificate, which the credentials' book answers for.
  TEST_METHOD(ReviewACertificateThatIsHeldIsNotTakenUnderASignatureThatDoesNotHold)
  {
    Household house;
    Books edge(house, EDGE);
    const Encoding::Credential& certificate = house.devices[CENTER].certificate;
    Assert::IsTrue(edge.identity->log.FindCertificate(Encoding::NameOf(certificate)) != nullptr);
    auto forged = *Encoding::ReadSignatureRecord(house.devices[LAPTOP].certificate.signatures);
    forged.subject = Encoding::NameOf(certificate);
    Encoding::Credential late = certificate;
    late.signatures = *Encoding::WriteSignatureRecord(forged);
    Assert::IsTrue(edge.identity->credentials.Take(Household::Together({late})).verdicts.at(0) != Encoding::RecordVerdict::Taken,
                   L"a certificate was called taken under a signature that does not hold");
  }

  TEST_METHOD(ASuspensionOfAnotherDeviceOrOneThatNobodySignedIsPassedOver)
  {
    Household house;
    Books edge(house, EDGE);
    const Credential& certificate = house.devices[CENTER].certificate;
    const SignedRecord signedCertificate{.record = certificate.item, .signatures = certificate.signatures};
    const Hash256 self = house.devices[EDGE].name;

    // Of the laptop: it is nothing a device takes this way, however well it is signed.
    static_cast<void>(BrokerCore::TakeOwnSuspension(
      *edge.identity, {.certificate = signedCertificate, .suspension = house.Suspension(CENTER, LAPTOP, {})}));
    Assert::IsTrue(edge.identity->log.IsAccepted(house.devices[LAPTOP].name));
    // Of itself, with a signature that is another event's.
    SignedRecord forged = house.Suspension(CENTER, EDGE, {});
    forged.signatures = house.Suspension(CENTER, LAPTOP, {}).signatures;
    static_cast<void>(BrokerCore::TakeOwnSuspension(*edge.identity, {.certificate = signedCertificate, .suspension = forged}));
    Assert::IsTrue(edge.identity->log.IsAccepted(self));
    Assert::IsTrue(edge.identity->log.NewsOf(self).empty());
    // A root-signed event in its place is no suspension.
    static_cast<void>(BrokerCore::TakeOwnSuspension(*edge.identity, {.certificate = signedCertificate, .suspension = house.events.back()}));
    Assert::IsTrue(edge.identity->log.IsAccepted(self));
    // And the real one.
    static_cast<void>(
      BrokerCore::TakeOwnSuspension(*edge.identity, {.certificate = signedCertificate, .suspension = house.Suspension(CENTER, EDGE, {})}));
    Assert::IsFalse(edge.identity->log.IsAccepted(self));
    Assert::AreEqual(std::size_t{1}, edge.identity->log.NewsOf(self).size());
  }
};

} // namespace Neuron::BrokerCoreTests
