// Tests/BrokerCoreTests/OwnerDoorTests.cpp
//
// What the person at the screen asks of the broker about their devices (ADR-076): the runtime carries the request, the
// broker believes nothing in it, and a development tool's inbox stands in for the screen.
#include "pch.h"
#include "BrokerCore/ServingParts.h"
#include "Encoding/DeviceLock.h"
#include "Encoding/LockDesk.h"
#include "Encoding/OwnerRequest.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/Machine.h"
#include "Tests/BrokerCoreTests/UnderLock.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using BrokerCore::DetailOf;
using Encoding::OwnerAnswer;
using Encoding::ServiceDetail;
using PCode::Detail;
using PCode::Outcome;

/// One broker with nothing else on the network.
struct Desk
{
  explicit Desk(std::size_t _self, const std::function<void(Household&)>& _prepare = {})
    : house(Prepared(_prepare)),
      machine(house, {_self})
  {
  }

  [[nodiscard]] static Household Prepared(const std::function<void(Household&)>& _prepare)
  {
    Household prepared;
    if (_prepare)
    {
      _prepare(prepared);
    }
    return prepared;
  }

  void Start()
  {
    machine.Start();
    Assert::IsTrue(machine.RunUntil([this] { return machine.HasSaid("is ready"); }), L"the broker did not start");
  }

  [[nodiscard]] static Bytes Request(const Encoding::IdentityRequest& _request)
  {
    return *Encoding::WriteOwnerRequest({.desk = Encoding::OwnerDesk::Identity, .body = *Encoding::WriteIdentityRequest(_request)});
  }

  /// Asks as the runtime does, which carries the bytes unread.
  [[nodiscard]] OwnerAnswer AskBytes(Bytes _request)
  {
    const auto answer = machine.Ask(0, Encoding::OwnerAsks{std::move(_request)});
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(answer.outcome));
    return *Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer);
  }
  [[nodiscard]] OwnerAnswer Ask(const Encoding::IdentityRequest& _request)
  {
    return AskBytes(Request(_request));
  }
  template <class Result> [[nodiscard]] Result Done(const Encoding::IdentityRequest& _request)
  {
    const OwnerAnswer answer = Ask(_request);
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(answer.outcome));
    return std::get<Result>(*Encoding::ReadIdentityResult(answer.body));
  }
  void Refuses(const Encoding::IdentityRequest& _request, std::uint32_t _detail)
  {
    const OwnerAnswer answer = Ask(_request);
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Rejected), static_cast<std::uint32_t>(answer.outcome));
    Assert::AreEqual(_detail, answer.detail);
  }

  [[nodiscard]] Encoding::KnownDevice Known(std::size_t _device)
  {
    const std::vector<Encoding::KnownDevice> devices = Done<Encoding::DevicesKnown>(Encoding::AskDevices{}).devices;
    const auto found = std::ranges::find(devices, house.devices[_device].name, &Encoding::KnownDevice::device);
    Assert::IsTrue(found != devices.end(), L"the device is not known");
    return found != devices.end() ? *found : Encoding::KnownDevice{};
  }

  /// What a root key's holder does with a prepared event.
  [[nodiscard]] Encoding::SignedRecord Sign(const Encoding::EventPrepared& _prepared, std::size_t _rootKey = 0) const
  {
    return {.record = _prepared.event,
            .signatures = house.rootKeys[_rootKey].Sign(Crypto::HashOf(Crypto::HashKind::KeyEvent, _prepared.event))};
  }

  [[nodiscard]] StoreStandIn& Store() const
  {
    return machine.At(0).store;
  }

  Household house;
  Machine machine;
};

} // namespace

TEST_CLASS(OwnerDoorTests)
{
public:
  TEST_METHOD(WhatADeviceKnowsOfYourDevices)
  {
    Desk desk(LAPTOP);
    desk.Start();
    const auto known = desk.Done<Encoding::DevicesKnown>(Encoding::AskDevices{});
    Assert::AreEqual(DEVICE_COUNT, known.devices.size());
    Assert::AreEqual(std::size_t{2}, known.rootKeys.size());
    Assert::IsFalse(known.isContested);
    Assert::IsTrue(std::ranges::is_sorted(known.devices, {}, &Encoding::KnownDevice::device));
    const Encoding::KnownDevice self = desk.Known(LAPTOP);
    Assert::IsTrue(self.isThisDevice && self.isInteractive && !self.isRemoved && !self.isSuspended);
    const Encoding::KnownDevice edge = desk.Known(EDGE);
    Assert::IsTrue(edge.role == Encoding::DeviceRole::Node && !edge.isInteractive && !edge.isThisDevice);
    Assert::IsTrue(edge.chainEnd == desk.house.chains[EDGE].end);
  }

  TEST_METHOD(WhatDoesNotReadIsRejected)
  {
    Desk desk(LAPTOP);
    desk.Start();
    const std::uint64_t commits = desk.Store().Number() + desk.Store().events.size();
    Assert::IsTrue(desk.AskBytes({1, 0, 9}).outcome == Outcome::Rejected);
    Assert::IsTrue(desk.AskBytes({7, 7, 7}).outcome == Outcome::UnsupportedVersion);
    Assert::IsTrue(desk.AskBytes(*Encoding::WriteOwnerRequest({.desk = Encoding::OwnerDesk::Identity, .body = {1, 0, 99}})).outcome ==
                   Outcome::Rejected);
    // The desk for tasks reads its own body.
    Assert::IsTrue(desk.AskBytes(*Encoding::WriteOwnerRequest({.desk = Encoding::OwnerDesk::Tasks, .body = {1}})).outcome ==
                   Outcome::Rejected);
    Assert::AreEqual(commits, desk.Store().Number() + desk.Store().events.size());
  }

  TEST_METHOD(ADeviceYouSitAtSuspendsAnother)
  {
    Desk desk(LAPTOP);
    desk.Start();
    const std::uint64_t before = desk.Store().Number();
    const std::size_t eventsBefore = desk.Store().events.size();
    const auto suspended = desk.Done<Encoding::DeviceSuspended>(Encoding::AskSuspend{desk.house.devices[CENTER].name});

    // It is the last link of this device's chain, signed, and the store holds it.
    Assert::AreEqual(before + 1, desk.Store().Number());
    Assert::AreEqual(eventsBefore + 1, desk.Store().events.size());
    Assert::IsTrue(Crypto::HashOf(Crypto::HashKind::KeyEvent, desk.Store().events.back().record) == suspended.event);
    const auto event = Encoding::ReadKeyEvent(desk.Store().events.back().record);
    const auto& body = std::get<Encoding::SuspendDevice>(event->body);
    Assert::IsTrue(body.cut == desk.house.chains[CENTER].end);
    Assert::IsFalse(desk.Store().isBroken);
    Assert::IsTrue(desk.Known(CENTER).isSuspended);

    // Asked again, it answers with the one that stands and takes no number.
    Assert::IsTrue(desk.Done<Encoding::DeviceSuspended>(Encoding::AskSuspend{desk.house.devices[CENTER].name}) == suspended);
    Assert::AreEqual(before + 1, desk.Store().Number());

    // And so after the power went.
    desk.machine.CutPower();
    desk.machine.At(0).runtimeAsked.clear();
    desk.machine.Start();
    Assert::IsTrue(desk.Known(CENTER).isSuspended);
    Assert::IsTrue(desk.Done<Encoding::DeviceSuspended>(Encoding::AskSuspend{desk.house.devices[CENTER].name}) == suspended);
    Assert::AreEqual(before + 1, desk.Store().Number());
    Assert::IsFalse(desk.Store().isBroken);
  }

  TEST_METHOD(ADeviceNobodySitsAtSuspendsNone)
  {
    Desk desk(EDGE);
    desk.Start();
    const std::uint64_t commits = desk.Store().Number() + desk.Store().events.size();
    desk.Refuses(Encoding::AskSuspend{desk.house.devices[CENTER].name}, DetailOf(ServiceDetail::NobodySitsHere));
    Assert::AreEqual(commits, desk.Store().Number() + desk.Store().events.size());
  }

  TEST_METHOD(NoDeviceSuspendsItselfOrAStranger)
  {
    Desk desk(LAPTOP);
    desk.Start();
    const std::uint64_t commits = desk.Store().Number() + desk.Store().events.size();
    desk.Refuses(Encoding::AskSuspend{desk.house.devices[LAPTOP].name}, DetailOf(ServiceDetail::DeviceUnknown));
    desk.Refuses(Encoding::AskSuspend{Filled(0x77)}, DetailOf(ServiceDetail::DeviceUnknown));
    Assert::AreEqual(commits, desk.Store().Number() + desk.Store().events.size());
  }

  TEST_METHOD(ARootKeySignsWhatTheBrokerPrepared)
  {
    Desk desk(EDGE);
    desk.Start();
    const Hash256 laptop = desk.house.devices[LAPTOP].name;
    const std::uint64_t commits = desk.Store().Number() + desk.Store().events.size();
    const auto prepared = desk.Done<Encoding::EventPrepared>(Encoding::AskPrepare{
      .rootKey = desk.house.rootKeys[0].Name(), .wish = Encoding::RemoveWish{.device = laptop, .isInherited = false, .keeps = {}}});
    // Preparing changes nothing.
    Assert::AreEqual(commits, desk.Store().Number() + desk.Store().events.size());
    Assert::IsFalse(desk.Known(LAPTOP).isRemoved);
    // The broker wrote what the wish does not say: the cut, and the lists that the store and every other device check.
    const auto event = Encoding::ReadKeyEvent(prepared.event);
    const auto& removal = std::get<Encoding::RemoveDevice>(event->body);
    Assert::IsTrue(removal.cut == desk.house.chains[LAPTOP].end);
    Assert::IsFalse(event->restsOn.empty());

    const std::size_t eventsBefore = desk.Store().events.size();
    const auto submitted = desk.Done<Encoding::EventSubmitted>(Encoding::AskSubmit{desk.Sign(prepared)});
    Assert::IsTrue(submitted.verdict == Encoding::RecordVerdict::Taken && submitted.counts);
    Assert::AreEqual(eventsBefore + 1, desk.Store().events.size());
    Assert::IsTrue(desk.Store().events.back().record == prepared.event);
    Assert::IsTrue(desk.Known(LAPTOP).isRemoved);
    Assert::IsFalse(desk.Store().isBroken);

    // Submitted again, nothing more is kept.
    Assert::IsTrue(desk.Done<Encoding::EventSubmitted>(Encoding::AskSubmit{desk.Sign(prepared)}).counts);
    Assert::AreEqual(eventsBefore + 1, desk.Store().events.size());
  }

  TEST_METHOD(ARootKeyLowersTheTimeFloorThroughTheDoor)
  {
    // The clock ran a day ahead for a while, and the device made that durable as its floor.
    Desk desk(CENTER);
    desk.machine.SetWallClock(WALL_START + 30 * HOUR);
    desk.Start();
    const auto kept = [&desk]
    {
      const auto value = desk.Store().brokerValues.find(Encoding::KEPT_TIME_FLOOR);
      return value != desk.Store().brokerValues.end() ? Encoding::ReadTimeFloor(value->second).value_or(Encoding::TimeFloor{})
                                                      : Encoding::TimeFloor{};
    };
    Assert::IsTrue(desk.machine.RunUntil([&kept] { return kept().timeNanoseconds >= WALL_START + 30 * HOUR; }, 600 * SECOND));
    desk.machine.SetWallClock(WALL_START + HOUR);
    desk.machine.ReadLogOf(0, desk.house.devices[LAPTOP].name);
    Assert::IsFalse(desk.machine.At(0).store.isBroken);

    constexpr std::uint64_t LOWERED_TO_NANOSECONDS = WALL_START + 2 * HOUR;
    const auto prepared = desk.Done<Encoding::EventPrepared>(
      Encoding::AskPrepare{.rootKey = desk.house.rootKeys[0].Name(), .wish = Encoding::LowerTimeFloor{LOWERED_TO_NANOSECONDS}});
    Assert::IsTrue(desk.Done<Encoding::EventSubmitted>(Encoding::AskSubmit{desk.Sign(prepared)}).counts);
    // A floor that was kept within the last minute waits for the next maintenance, which comes every ten minutes.
    Assert::IsTrue(desk.machine.RunUntil([&kept] { return kept().loweredToNanoseconds == LOWERED_TO_NANOSECONDS; }, 660 * SECOND),
                   L"the lowered floor was not made durable");
    Assert::IsTrue(kept().timeNanoseconds <= LOWERED_TO_NANOSECONDS);
    // It comes back lowered, and lowers nothing a second time.
    desk.machine.CutPower();
    desk.Start();
    desk.machine.SetWallClock(WALL_START + 5 * HOUR);
    Assert::IsTrue(desk.machine.RunUntil([&kept] { return kept().timeNanoseconds >= WALL_START + 5 * HOUR; }, 600 * SECOND));
    Assert::IsTrue(kept().loweredToNanoseconds == LOWERED_TO_NANOSECONDS);
  }

  TEST_METHOD(WhileTheIdentityIsContestedNoRootKeyIsAskedToSign)
  {
    // Each root key replaces the other, neither knowing of the other's event.
    Encoding::SignedRecord rival;
    Desk desk(CENTER,
              [&rival](Household& _house)
              {
                rival =
                  _house.RootEvent(Encoding::ReplaceRootKey{.removedKey = _house.rootKeys[0].Name(), .addedKey = TestKey(6).Group()}, 1);
                _house.AddRootEvent(Encoding::ReplaceRootKey{.removedKey = _house.rootKeys[1].Name(), .addedKey = TestKey(5).Group()});
              });
    desk.Start();
    const auto taken = desk.machine.AskAsStore(0, Encoding::TakeKeyEvents{{rival}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(taken).verdicts == std::vector{Encoding::RecordVerdict::Taken});
    Assert::IsTrue(desk.Done<Encoding::DevicesKnown>(Encoding::AskDevices{}).isContested);

    const Hash256 rootKey = desk.house.rootKeys[0].Name();
    const Hash256 laptop = desk.house.devices[LAPTOP].name;
    desk.Refuses(Encoding::AskPrepare{.rootKey = rootKey, .wish = Encoding::LowerTimeFloor{WALL_START}},
                 DetailOf(ServiceDetail::IdentityContested));
    desk.Refuses(
      Encoding::AskPrepare{.rootKey = rootKey, .wish = Encoding::LiftWish{.device = laptop, .accepted = Encoding::AcceptNothing{}}},
      DetailOf(ServiceDetail::IdentityContested));
    // A removal is still prepared and taken, and it is in force: contesting the identity brings nothing back.
    const auto prepared = desk.Done<Encoding::EventPrepared>(
      Encoding::AskPrepare{.rootKey = rootKey, .wish = Encoding::RemoveWish{.device = laptop, .isInherited = false, .keeps = {}}});
    Assert::IsTrue(desk.Done<Encoding::EventSubmitted>(Encoding::AskSubmit{desk.Sign(prepared)}).verdict == Encoding::RecordVerdict::Taken);
    Assert::IsTrue(desk.Known(LAPTOP).isRemoved);
    // What needs no root key carries on: the person at this device still suspends another.
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done),
                     static_cast<std::uint32_t>(desk.Ask(Encoding::AskSuspend{desk.house.devices[EDGE].name}).outcome));
    Assert::IsFalse(desk.Store().isBroken);
  }

  TEST_METHOD(AnEventNoRootKeySignedIsNotTaken)
  {
    Desk desk(EDGE);
    desk.Start();
    const Hash256 laptop = desk.house.devices[LAPTOP].name;
    const Encoding::AskPrepare wish{.rootKey = desk.house.rootKeys[0].Name(),
                                    .wish = Encoding::RemoveWish{.device = laptop, .isInherited = false, .keeps = {}}};
    const auto prepared = desk.Done<Encoding::EventPrepared>(wish);
    const std::uint64_t commits = desk.Store().Number() + desk.Store().events.size();

    // Signed by a key that is no root key of yours, and by a root key over something else.
    const TestKey stranger(99);
    Encoding::SignedRecord forged{.record = prepared.event,
                                  .signatures = stranger.Sign(Crypto::HashOf(Crypto::HashKind::KeyEvent, prepared.event))};
    Assert::IsTrue(desk.Ask(Encoding::AskSubmit{forged}).outcome == Outcome::Rejected);
    forged.signatures = desk.house.rootKeys[0].Sign(Filled(0x31));
    Assert::IsTrue(desk.Ask(Encoding::AskSubmit{forged}).outcome == Outcome::Rejected);
    // A suspension is never taken here: it is its signer's own.
    Assert::IsTrue(desk.Ask(Encoding::AskSubmit{desk.house.Suspension(LAPTOP, CENTER, {})}).outcome == Outcome::Rejected);
    Assert::AreEqual(commits, desk.Store().Number() + desk.Store().events.size());
    Assert::IsFalse(desk.Known(LAPTOP).isRemoved);
    Assert::IsFalse(desk.Known(CENTER).isSuspended);

    // Nor is an event prepared for a key that is no root key.
    Encoding::AskPrepare other = wish;
    other.rootKey = stranger.Name();
    desk.Refuses(other, DetailOf(Detail::CapabilityInvalid));
  }

  TEST_METHOD(AStoreThatWillNotKeepAnEventEndsTheBroker)
  {
    Desk desk(EDGE);
    desk.Start();
    const auto prepared = desk.Done<Encoding::EventPrepared>(
      Encoding::AskPrepare{.rootKey = desk.house.rootKeys[0].Name(),
                           .wish = Encoding::RemoveWish{.device = desk.house.devices[LAPTOP].name, .isInherited = false, .keeps = {}}});
    desk.Store().refusalOfKeyEvents = Encoding::BrokerToStoreAnswer{
      .outcome = Outcome::NotCommitted, .detail = static_cast<std::uint32_t>(ServiceDetail::NoRoom), .results = {}};
    // The log acted on the event already, so the broker starts again from what the store holds. Whoever asked hears
    // that it needs checking, or nothing.
    desk.machine.At(0).runtimeAsked.emplace_back(RuntimeAsked{
      .request = Encoding::OwnerAsks{Desk::Request(Encoding::AskSubmit{desk.Sign(prepared)})}, .timeLeftNanoseconds = 20 * SECOND});
    Assert::IsTrue(desk.machine.RunUntil([&desk] { return desk.machine.At(0).exitStatus.has_value(); }), L"the broker went on");
    Assert::AreEqual(BrokerCore::EXIT_LOST, Held(desk.machine.At(0).exitStatus));
  }

  TEST_METHOD(ADevelopmentToolsRequestsAreCarriedOutOnce)
  {
    Desk desk(LAPTOP);
    const Hash256 center = desk.house.devices[CENTER].name;
    desk.Store().brokerValues[Encoding::KEPT_OWNER_INBOX] =
      *Encoding::WriteOwnerInbox({.requests = {{.number = 1, .record = Desk::Request(Encoding::AskDevices{})},
                                               {.number = 2, .record = Desk::Request(Encoding::AskSuspend{center})}}});
    desk.Start();
    const auto outbox = [&desk]() -> std::optional<Encoding::OwnerOutbox>
    {
      const auto kept = desk.Store().brokerValues.find(Encoding::KEPT_OWNER_OUTBOX);
      if (kept == desk.Store().brokerValues.end())
      {
        return std::nullopt;
      }
      return *Encoding::ReadOwnerOutbox(kept->second);
    };
    Assert::IsTrue(desk.machine.RunUntil([&outbox] { return outbox() && outbox()->doneThrough == 2; }),
                   L"the requests were not carried out");
    const Encoding::OwnerOutbox done = Held(outbox());
    Assert::AreEqual(std::size_t{2}, done.answers.size());
    const auto first = *Encoding::ReadOwnerAnswer(done.answers[0].record);
    Assert::IsTrue(std::holds_alternative<Encoding::DevicesKnown>(*Encoding::ReadIdentityResult(first.body)));
    const auto second = *Encoding::ReadOwnerAnswer(done.answers[1].record);
    Assert::IsTrue(second.outcome == Outcome::Done);
    Assert::IsTrue(desk.Known(CENTER).isSuspended);

    // At the next start nothing is carried out again.
    const std::uint64_t number = desk.Store().Number();
    const Bytes kept = desk.Store().brokerValues[Encoding::KEPT_OWNER_OUTBOX];
    desk.machine.CutPower();
    desk.machine.At(0).runtimeAsked.clear();
    desk.machine.Start();
    Assert::IsTrue(desk.Known(CENTER).isSuspended);
    Assert::IsFalse(desk.machine.RunUntil([&desk, number] { return desk.Store().Number() != number; }, 10 * SECOND));
    Assert::IsTrue(kept == desk.Store().brokerValues[Encoding::KEPT_OWNER_OUTBOX]);
    Assert::IsFalse(desk.Store().isBroken);
  }

  /// Whoever has the disk for a minute can add a lock to a record that doesn't cover its locks. It opens nothing. But one of
  /// kind 4 makes the device one of a test, and then what lies in the inbox is done in the owner's name. The desk opens
  /// only a stand-in's lock in this build, so the lock that is there is one too here: what the test holds is that a record
  /// whose locks somebody changed is not served. That no lock of kind 4 stands beside another is the encoding's to hold.
  TEST_METHOD(ReviewALockThatSomebodyAddedMakesNoDeviceOneOfATest)
  {
    Desk desk(LAPTOP);
    const Hash256 center = desk.house.devices[CENTER].name;
    Bytes& kept = desk.Store().brokerValues.at(Encoding::KEPT_DEVICE_KEYS);
    const auto keys = Encoding::ReadDeviceKeys(kept);
    const Hash256 machine = Held(BrokerCore::MachineNameOf(Held(keys).deviceKeys));
    std::vector<Encoding::DeviceLock> locks;
    locks.push_back(std::move(Held(Encoding::MakeDeviceLock(machine, Encoding::DeviceLockKind::StandIn, Filled(0x4C), {},
                                                            LockSecretOfTheTests(), RecordKeyOfTheTests()))));
    auto record = std::move(Held(Encoding::SealDeviceKeys(machine, Held(keys), RecordKeyOfTheTests(), std::move(locks))));

    // From here on without a secret: a lock that opens for nobody, and a wish. The record's seal covers the list of
    // locks (finding 17), so the record no longer opens.
    record.locks.insert(record.locks.begin(), {.kind = Encoding::DeviceLockKind::StandIn,
                                               .salt = Filled(1),
                                               .detail = {},
                                               .sealedKey = Bytes(Encoding::DEVICE_LOCK_SEALED_KEY_BYTES)});
    kept = Held(Encoding::WriteDeviceLockRecord(record));
    desk.Store().brokerValues[Encoding::KEPT_OWNER_INBOX] =
      *Encoding::WriteOwnerInbox({.requests = {{.number = 1, .record = Desk::Request(Encoding::AskSuspend{center})}}});

    desk.machine.Start();
    Assert::IsTrue(desk.machine.RunUntil([&desk] { return desk.machine.HasSaid("this machine is locked"); }));
    const Encoding::AskUnlock unlock{.kind = Encoding::DeviceLockKind::StandIn, .typed = TypedOfTheTests()};
    const Bytes request = *Encoding::WriteOwnerRequest({.desk = Encoding::OwnerDesk::Lock, .body = *Encoding::WriteLockRequest(unlock)});
    // Whether this unlocks the device or refuses the record that somebody changed is the build's to choose. So is
    // whether an answer still arrives: this build ends in the turn in which it answers, and nobody waits for it here.
    desk.machine.At(0).runtimeAsked.emplace_back(RuntimeAsked{.request = Encoding::OwnerAsks{request}, .timeLeftNanoseconds = 20 * SECOND});
    static_cast<void>(desk.machine.RunUntil([&desk] { return desk.machine.At(0).exitStatus.has_value(); }, 10 * SECOND));
    Assert::IsTrue(desk.machine.At(0).exitStatus == BrokerCore::EXIT_NOT_STARTED, L"a record that somebody changed was served");
    static_cast<void>(
      desk.machine.RunUntil([&desk] { return desk.Store().brokerValues.contains(Encoding::KEPT_OWNER_OUTBOX); }, 10 * SECOND));
    Assert::IsFalse(desk.Store().brokerValues.contains(Encoding::KEPT_OWNER_OUTBOX),
                    L"a wish that nobody at this device had was carried out in the owner's name");
  }
};

} // namespace Neuron::BrokerCoreTests
