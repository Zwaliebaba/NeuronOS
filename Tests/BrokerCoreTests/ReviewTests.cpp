// Tests/BrokerCoreTests/ReviewTests.cpp
//
// What an attacker's view of the device lifecycle found (P22). Each of these failed when it was written.
#include "pch.h"
#include "BrokerCore/Broker.h"
#include "BrokerCore/ChainBook.h"
#include "BrokerCore/KeyLog.h"
#include "BrokerCore/Orders.h"
#include "BrokerCore/Pairing.h"
#include "BrokerCore/TrustedClock.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/PeerMessages.h"
#include "Encoding/WorkingKeyCertificate.h"
#include "Tests/BrokerCoreTests/Books.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/Machine.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using BrokerCore::KeyLog;
using Encoding::RecordVerdict;
using PCode::Outcome;

void AreEqual(RecordVerdict _expected, RecordVerdict _verdict)
{
  Assert::AreEqual(static_cast<int>(_expected), static_cast<int>(_verdict));
}

[[nodiscard]] Hash256 NameOfEvent(const Encoding::SignedRecord& _event)
{
  return Crypto::HashOf(Crypto::HashKind::KeyEvent, _event.record);
}

[[nodiscard]] Credential CertificateFor(const Household::Device& _device, const TestKey& _workingKey,
                                        const Encoding::LogPosition& _position, std::uint64_t _issuedAtNanoseconds = WALL_START - HOUR)
{
  return Household::Signed(Encoding::CredentialKind::WorkingKeyCertificate,
                           *Encoding::WriteWorkingKeyCertificate({.device = _device.name,
                                                                  .position = _position,
                                                                  .workingKeys = _workingKey.Group(),
                                                                  .issuedAtNanoseconds = _issuedAtNanoseconds,
                                                                  .expiresAtNanoseconds = WALL_START + 365 * DAY}),
                           _device.deviceKey);
}

/// A log that holds the household's events.
[[nodiscard]] std::unique_ptr<KeyLog> LogOf(const Household& _house)
{
  auto log = std::make_unique<KeyLog>(_house.identity);
  static_cast<void>(log->TakeEvents(_house.events));
  return log;
}

/// One device's broker, whose store hands it events as sync brings them.
struct Seat
{
  Seat(const Household& _house, std::size_t _self)
    : house(_house),
      machine(_house, {_self})
  {
  }

  [[nodiscard]] bool Starts()
  {
    machine.Start();
    return machine.RunUntil([this] { return machine.HasSaid("is ready"); });
  }

  [[nodiscard]] RecordVerdict Offer(const Encoding::SignedRecord& _event)
  {
    const auto answer = machine.AskAsStore(0, Encoding::TakeKeyEvents{{_event}});
    const RecordVerdict verdict = ResultOf<Encoding::KeyEventsTaken>(answer).verdicts.front();
    if (verdict == RecordVerdict::Taken)
    {
      Store().events.push_back(_event);
    }
    return verdict;
  }

  [[nodiscard]] Encoding::OwnerAnswer Ask(const Encoding::IdentityRequest& _request)
  {
    const auto answer = machine.Ask(0, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest(
                                         {.desk = Encoding::OwnerDesk::Identity, .body = *Encoding::WriteIdentityRequest(_request)})});
    return *Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer);
  }

  [[nodiscard]] Encoding::KnownDevice Known(std::size_t _device)
  {
    const auto known = std::get<Encoding::DevicesKnown>(*Encoding::ReadIdentityResult(Ask(Encoding::AskDevices{}).body));
    const auto found = std::ranges::find(known.devices, house.devices[_device].name, &Encoding::KnownDevice::device);
    Assert::IsTrue(found != known.devices.end(), L"the device is not known");
    return found != known.devices.end() ? *found : Encoding::KnownDevice{};
  }

  [[nodiscard]] StoreStandIn& Store() const
  {
    return machine.At(0).store;
  }

  const Household& house;
  Machine machine;
};

/// The laptop is suspended and the second root key lifts it. The first root key, on a device that has not heard of the
/// lift, replaces the second, which makes the lift void.
struct VoidLift
{
  VoidLift()
  {
    suspension = house.Suspension(CENTER, LAPTOP, house.chains[LAPTOP].end);
    house.Show(suspension);
    replacement = house.RootEvent(Encoding::ReplaceRootKey{.removedKey = house.rootKeys[1].Name(), .addedKey = TestKey(5).Group()});
    lift = house.RootEvent(
      Encoding::LiftSuspension{.device = house.devices[LAPTOP].name, .accepted = Encoding::AcceptNothing{}, .reaches = {}}, 1);
  }

  Household house;
  Encoding::SignedRecord suspension;
  Encoding::SignedRecord replacement;
  Encoding::SignedRecord lift;
};

/// A write to the ledger as the next link of a device's chain, whoever decides the ledger.
[[nodiscard]] Bytes WriteLedger(Household& _house, std::size_t _device, const Hash256& _follows)
{
  const Household::Chain& chain = _house.chains[_device];
  Bytes change =
    *Encoding::WriteChange({.signer = _house.devices[_device].Signer(),
                            .place = {.number = chain.end.number + 1, .previous = chain.end.hash},
                            .position = _house.position,
                            .delegation = {},
                            .intent = {},
                            .body = Encoding::WriteObject{.object = _house.ledger, .follows = {_follows}, .manifest = Filled(0x61)}});
  _house.Extend(_device, Crypto::HashOf(Crypto::HashKind::Change, change), Encoding::LinkKind::Change);
  return change;
}

} // namespace

TEST_CLASS(ReviewTests)
{
public:
  TEST_METHOD(ReviewACertificateThatNamesALiftNotHeldIsTaken)
  {
    const VoidLift of;
    const auto log = LogOf(of.house);
    const Credential renewed = CertificateFor(of.house.devices[LAPTOP], TestKey(77), {NameOfEvent(of.lift)});
    AreEqual(RecordVerdict::Taken, log->TakeCertificate(renewed.item, renewed.signatures));
  }

  TEST_METHOD(ReviewADeviceStartsAgainAfterItsLiftBecameVoid)
  {
    const VoidLift of;
    Seat first(of.house, LAPTOP);
    Assert::IsTrue(first.Starts());
    AreEqual(RecordVerdict::Taken, first.Offer(of.suspension));
    static_cast<void>(first.Offer(of.lift));
    if (std::ranges::find(first.Store().events, of.lift.record, &Encoding::SignedRecord::record) == first.Store().events.end())
    {
      first.Store().events.push_back(of.lift);
    }
    Assert::IsTrue(first.machine.RunUntil([&first] { return first.machine.At(0).exitStatus.has_value(); }), L"it made no new key");
    Assert::AreEqual(BrokerCore::EXIT_RENEWED, Held(first.machine.At(0).exitStatus));

    Seat second(of.house, LAPTOP);
    second.Store() = first.Store();
    Assert::IsTrue(second.Starts(), L"the lifted device does not start under its new key");
    AreEqual(RecordVerdict::Taken, second.Offer(of.replacement));
    static_cast<void>(second.machine.RunUntil([] { return false; }, 5 * SECOND));
    Assert::IsTrue(second.Known(LAPTOP).isSuspended, L"the lift still counts");

    Seat third(of.house, LAPTOP);
    third.Store() = second.Store();
    Assert::IsTrue(third.Starts(), L"the broker does not start any more");
  }

  TEST_METHOD(ReviewNoDeviceBarsAnothersWorkingKey)
  {
    // The laptop is taken over. It certifies the center's new public key as its own, and is heard first.
    const Household house;
    const TestKey renewed(77);
    const Credential forged = CertificateFor(house.devices[LAPTOP], renewed, {});
    const Credential honest = CertificateFor(house.devices[CENTER], renewed, {});
    const auto before = LogOf(house);
    AreEqual(RecordVerdict::Taken, before->TakeCertificate(honest.item, honest.signatures));
    const auto after = LogOf(house);
    static_cast<void>(after->TakeCertificate(forged.item, forged.signatures));
    AreEqual(RecordVerdict::Taken, after->TakeCertificate(honest.item, honest.signatures));
  }

  TEST_METHOD(ReviewARemovedDeviceBarsNoWorkingKeyEither)
  {
    Household house;
    house.AddRootEvent(Encoding::RemoveDevice{.device = house.devices[LAPTOP].name, .cut = {}, .heir = {}, .keeps = {}});
    const auto log = LogOf(house);
    const Credential forged = CertificateFor(house.devices[LAPTOP], TestKey(77), {});
    const Credential honest = CertificateFor(house.devices[CENTER], TestKey(77), {});
    static_cast<void>(log->TakeCertificate(forged.item, forged.signatures));
    AreEqual(RecordVerdict::Taken, log->TakeCertificate(honest.item, honest.signatures));
  }

  TEST_METHOD(ReviewOneDevicesCertificatesLeaveRoomForAnothers)
  {
    const Household house;
    const auto log = LogOf(house);
    for (std::size_t count = 0; count <= BrokerCore::CERTIFICATES_PER_DEVICE_MAX; ++count)
    {
      const Credential one = CertificateFor(house.devices[LAPTOP], house.devices[LAPTOP].workingKey, {}, WALL_START - DAY + count);
      static_cast<void>(log->TakeCertificate(one.item, one.signatures));
    }
    AreEqual(RecordVerdict::Taken,
             log->TakeCertificate(house.devices[CENTER].certificate.item, house.devices[CENTER].certificate.signatures));
  }

  TEST_METHOD(ReviewASuspensionWhoseCertificateWasNotKeptStopsNoStart)
  {
    // The store had no room for the center's new certificate, and had some for the smaller suspension after it.
    Household house;
    Seat seat(house, EDGE);
    Assert::IsTrue(seat.Starts());
    house.devices[CENTER].workingKey = TestKey(77);
    house.Certify(house.devices[CENTER], WALL_START - HOUR, WALL_START + 365 * DAY);
    const auto taken =
      seat.machine.AskAsStore(0, Encoding::TakeCredentials{*Encoding::WriteCredentials({.items = {house.devices[CENTER].certificate}})});
    Assert::IsTrue(ResultOf<Encoding::CredentialsTaken>(taken).verdicts == std::vector{RecordVerdict::Taken});
    static_cast<void>(seat.Offer(house.Suspension(CENTER, LAPTOP, house.chains[LAPTOP].end)));
    Seat again(house, EDGE);
    again.Store() = seat.Store();
    Assert::IsTrue(again.Starts(), L"the broker does not start any more");
  }

  TEST_METHOD(ReviewTheTimeFloorIsLoweredASecondTime)
  {
    // The clock runs ahead, and a root key lowers the floor. Much later it runs ahead again.
    Household house;
    Books books(house);
    BrokerCore::TrustedClock& clock = books.identity->clock;
    for (const std::uint64_t right : {WALL_START + DAY, WALL_START + 300 * DAY})
    {
      books.SetWallClock(right + 30 * DAY);
      Assert::IsTrue(clock.TakeSignedTime(right + 30 * DAY));
      books.SetWallClock(right);
      const Encoding::SignedRecord lowering = house.RootEvent(Encoding::LowerTimeFloor{right});
      house.Show(lowering);
      books.TakeEvent(lowering);
      clock.TakeLowering(books.identity->log.Judged());
      Assert::IsTrue(clock.NowNanoseconds() == right, L"a root key lowered the floor, and it did not move");
    }
  }

  TEST_METHOD(ReviewADeviceThatDoesNotDecideTakesNothingFromTheOrder)
  {
    // The node is taken over and writes to the ledger, which the center decides. The store keeps that write, and it is
    // then the object's only head, so the center's next write follows it. Later the laptop takes over from the center.
    Household house;
    const Bytes first = WriteLedger(house, CENTER, house.ledger);
    const Bytes stray = WriteLedger(house, EDGE, Crypto::HashOf(Crypto::HashKind::Change, first));
    const Bytes second = WriteLedger(house, CENTER, Crypto::HashOf(Crypto::HashKind::Change, stray));
    Seat seat(house, LAPTOP);
    seat.Store().writes[house.ledger] = {first, stray, second};
    Assert::IsTrue(seat.Starts());
    const auto judge = [&]
    { return ResultOf<Encoding::ChangesJudged>(seat.machine.Ask(0, Encoding::JudgeChanges{{first, second}})).verdicts; };
    const std::vector both{Encoding::ChangeVerdict::Admitted, Encoding::ChangeVerdict::Admitted};
    Assert::IsTrue(judge() == both, L"the center's own writes do not count before anything happened");
    AreEqual(RecordVerdict::Taken, seat.Offer(house.RootEvent(Encoding::RemoveDevice{
                                     .device = house.devices[CENTER].name,
                                     .cut = house.chains[CENTER].end,
                                     .heir = Encoding::Heir{.device = house.devices[LAPTOP].name, .start = house.chains[CENTER].end},
                                     .keeps = {}})));
    Assert::IsTrue(judge() == both, L"what the center wrote after the stray write is lost");
    // The store is told who the heir is, so that it counts the heir's writes and not the stray one as heads.
    const std::vector heirs{Encoding::DeviceHeir{
      .device = house.devices[CENTER].name, .heir = house.devices[LAPTOP].name, .start = house.chains[CENTER].end.number}};
    Assert::IsTrue(seat.Store().statedHeirs == heirs, L"the store was not told of the heir");
    // A store that started again has forgotten it, and is told before anything else.
    Seat again(house, LAPTOP);
    again.Store().events = seat.Store().events;
    Assert::IsTrue(again.Starts());
    // The broker says that it is ready in the turn in which it states the heirs: the store has them a moment later.
    Assert::IsTrue(again.machine.RunUntil([&] { return again.Store().statedHeirs == heirs; }, 5 * SECOND),
                   L"a broker that starts does not tell the store of the heir");
  }

  TEST_METHOD(TheStoreIsToldWhichDeviceItIsOn)
  {
    const Household house;
    Seat seat(house, LAPTOP);
    Assert::IsTrue(seat.Starts());
    Assert::IsTrue(seat.machine.RunUntil([&] { return seat.Store().statedSelf == house.devices[LAPTOP].name; }),
                   L"the store does not know its own device");
    Assert::IsTrue(seat.Store().statedHeirs.empty());
  }

  TEST_METHOD(ReviewADeviceThatDoesNotDecideFreezesNoObject)
  {
    const Household house;
    BrokerCore::Orders orders;
    // The order learns who decides from the broker's authority; here the center does, as the ledger's creation says.
    orders.SetLine([&house](const Crypto::Hash256&)
                   { return std::vector{BrokerCore::LineMember{.device = house.devices[CENTER].name, .countsThrough = UINT64_MAX}}; });
    Encoding::Change change{.signer = house.devices[EDGE].Signer(),
                            .place = {.number = 1, .previous = Filled(0x33)},
                            .position = {},
                            .delegation = {},
                            .intent = {},
                            .body = Encoding::WriteObject{.object = house.ledger, .follows = {house.ledger}, .manifest = Filled(0x61)}};
    Encoding::WritesRead read;
    for (std::size_t count = 0; count < Rules::ORDER_ENTRY_CEILING; ++count)
    {
      ++change.place.number;
      read.changes.push_back(*Encoding::WriteChange(change));
    }
    change.signer = house.devices[CENTER].Signer();
    read.changes.push_back(*Encoding::WriteChange(change));
    read.count = read.changes.size();
    read.isLast = true;
    static_cast<void>(orders.Take(house.ledger, 0, read));
    const BrokerCore::HeldOrder* order = orders.Find(house.ledger);
    Assert::IsTrue(order != nullptr && !order->isTooLong, L"nothing is ever written to it again");
  }

  TEST_METHOD(ReviewACrashAtAnyStepOfARenewalLeavesADeviceThatServes)
  {
    // This one held when it was written.
    Household house;
    const Encoding::SignedRecord suspension = house.Suspension(CENTER, LAPTOP, house.chains[LAPTOP].end);
    house.Show(suspension);
    const Encoding::SignedRecord lift =
      house.RootEvent(Encoding::LiftSuspension{.device = house.devices[LAPTOP].name, .accepted = Encoding::AcceptNothing{}, .reaches = {}});
    for (std::size_t commitCount = 0; commitCount < 3; ++commitCount)
    {
      StoreStandIn store(house, LAPTOP);
      store.events.push_back(suspension);
      store.events.push_back(lift);
      std::size_t startCount = 0;
      bool isServing = false;
      for (; startCount < 4 && !isServing; ++startCount)
      {
        Seat seat(house, LAPTOP);
        seat.Store() = store;
        const std::size_t before = seat.Store().commitCount;
        seat.machine.Start();
        static_cast<void>(seat.machine.RunUntil(
          [&]
          {
            const bool isCut = startCount == 0 && seat.Store().commitCount >= before + commitCount;
            return isCut || seat.machine.At(0).exitStatus.has_value();
          },
          5 * SECOND));
        isServing = startCount != 0 && !seat.machine.At(0).exitStatus.has_value();
        if (isServing)
        {
          Assert::IsFalse(seat.Known(LAPTOP).isSuspended);
        }
        seat.machine.CutPower();
        store = seat.Store();
        Assert::IsFalse(store.isBroken);
      }
      Assert::IsTrue(isServing && startCount <= 3, L"it renews its key again and again");
    }
  }

  TEST_METHOD(ReviewASuspensionAfterALiftIsAnotherOne)
  {
    // The laptop suspended the edge, and that was lifted. Then the center suspends it, and so does the laptop, whose
    // word has to stand when the center turns out to be the stolen one.
    Household house;
    Seat seat(house, LAPTOP);
    Assert::IsTrue(seat.Starts());
    const Encoding::AskSuspend ask{house.devices[EDGE].name};
    Assert::IsTrue(seat.Ask(ask).outcome == Outcome::Done);
    house.Show(seat.Store().events.back());
    const Encoding::SignedRecord lift = house.RootEvent(
      Encoding::LiftSuspension{.device = house.devices[EDGE].name, .accepted = Encoding::AcceptEverything{}, .reaches = {}});
    AreEqual(RecordVerdict::Taken, seat.Offer(lift));
    house.Show(lift);
    Assert::IsFalse(seat.Known(EDGE).isSuspended);

    const Encoding::SignedRecord centers = house.Suspension(CENTER, EDGE, house.chains[EDGE].end);
    AreEqual(RecordVerdict::Taken, seat.Offer(centers));
    Assert::IsTrue(seat.Known(EDGE).isSuspended);
    Assert::IsTrue(seat.Ask(ask).outcome == Outcome::Done);
    const Encoding::SignedRecord removal =
      house.RootEvent(Encoding::RemoveDevice{.device = house.devices[CENTER].name, .cut = {}, .heir = {}, .keeps = {}});
    AreEqual(RecordVerdict::Taken, seat.Offer(removal));
    Assert::IsTrue(seat.Known(EDGE).isSuspended, L"the person suspended it here, was told so, and it is accepted again");
  }

  TEST_METHOD(ReviewACutThatNamesTheOtherBranchDecidesWhichOneStays)
  {
    // A thief with a copy of the center's working key signs another branch, and this device hears that one first. The
    // center is removed with a cut on its own branch.
    Household house;
    const std::size_t held = house.chains[CENTER].items.size();
    Household::Chain honest = house.chains[CENTER];
    const auto extend = [&house](Household::Chain& _chain, const Hash256& _item)
    {
      const Encoding::ChainPlace place{.number = _chain.end.number + 1, .previous = _chain.end.hash};
      _chain.items.push_back({.kind = Encoding::LinkKind::Change, .name = _item});
      _chain.end = {.number = place.number, .hash = Encoding::LinkOf(house.devices[CENTER].name, place, Encoding::LinkKind::Change, _item)};
      _chain.signatures = house.devices[CENTER].workingKey.Sign(_chain.end.hash);
    };
    Household::Chain thiefs = honest;
    extend(honest, Filled(0x31));
    extend(thiefs, Filled(0x32));
    Books books(house, LAPTOP);
    BrokerCore::ChainBook& chains = books.identity->chains;
    const Hash256 center = house.devices[CENTER].name;
    static_cast<void>(chains.Take(center, {.start = {}, .items = thiefs.items}, Only(thiefs.signatures)));
    Assert::AreEqual(std::uint64_t{held + 1}, chains.EndOf(center).number);
    books.TakeEvent(house.RootEvent(Encoding::RemoveDevice{.device = center, .cut = honest.end, .heir = {}, .keeps = {}}));
    static_cast<void>(chains.Take(center, {.start = {}, .items = honest.items}, Only(honest.signatures)));
    Assert::IsTrue(chains.EndOf(center) == honest.end, L"what lies below the cut is never held here");
  }

  TEST_METHOD(ReviewADeviceAddedAgainWithItsKeysIsWrappedFor)
  {
    // Whichever of its two names is the lower, the device that is yours now has to be the one its key group finds.
    Household house;
    const Encoding::AddDevice* before = house.author->FindDevice(house.devices[EDGE].name);
    Encoding::AddDevice again = *before;
    const Hash256 group = Household::UnwrappingGroup(EDGE);
    house.AddRootEvent(Encoding::RemoveDevice{.device = house.devices[EDGE].name, .cut = {}, .heir = {}, .keeps = {}});
    for (int count = 0; count < 4; ++count)
    {
      Household one = house;
      again.nodePlace = Encoding::NodePlace::OnPremises;
      one.author = LogOf(house);
      one.AddRootEvent(Encoding::LowerTimeFloor{WALL_START + static_cast<std::uint64_t>(count) * SECOND});
      const Hash256 added = one.AddRootEvent(again);
      const auto log = LogOf(one);
      const Hash256* found = log->FindUnwrappingDevice(group);
      Assert::IsTrue(found != nullptr && *found == added, L"the removed device has the key group");
    }
  }

  // ── The second look, at the fixes ──

  // Fails: which 64 certificates of a device are held depends on the order they came in, so two honest devices can hold
  // others, and what was signed under one that the other has no room for waits there for good.
  TEST_METHOD(ReviewTwoDevicesWithTheSameRecordsTakeTheSameSuspension)
  {
    Household house;
    const Household::Device edge = house.devices[EDGE];
    std::vector<Credential> certificates;
    for (std::size_t count = 0; count <= BrokerCore::CERTIFICATES_PER_DEVICE_MAX; ++count)
    {
      certificates.push_back(CertificateFor(edge, edge.workingKey, {}, WALL_START - DAY + count));
    }
    house.devices[EDGE].certificate = certificates.back();
    const Encoding::SignedRecord suspension = house.Suspension(EDGE, LAPTOP, house.chains[LAPTOP].end);
    const auto one = LogOf(house);
    const auto other = LogOf(house);
    for (const Credential& each : certificates)
    {
      static_cast<void>(one->TakeCertificate(each.item, each.signatures));
    }
    std::ranges::reverse(certificates);
    for (const Credential& each : certificates)
    {
      static_cast<void>(other->TakeCertificate(each.item, each.signatures));
    }
    // Changed after the third look: the first 64 taken stay, so the two may differ about a device that issued more,
    // and that is a device to remove. What matters is that neither waits: the one without the certificate sets the
    // suspension aside.
    const RecordVerdict first = one->TakeEvent(suspension);
    const RecordVerdict second = other->TakeEvent(suspension);
    Assert::IsTrue(first != RecordVerdict::NotYet && second != RecordVerdict::NotYet,
                   L"a suspension waits for a certificate that can't come");
  }

  // A device that was taken over signs more certificates than a room holds, and a suspension under one that finds no
  // place. Whoever is shown it answers for good, so that no round waits for it and every view can be fresh.
  TEST_METHOD(ReviewASuspensionUnderACertificateWithoutAPlaceWaitsNowhere)
  {
    Household house;
    const Household::Device edge = house.devices[EDGE];
    const auto log = LogOf(house);
    Credential last;
    for (std::size_t count = 0; count <= BrokerCore::CERTIFICATES_PER_DEVICE_MAX; ++count)
    {
      last = CertificateFor(edge, edge.workingKey, {}, WALL_START - DAY + count);
      const bool hasPlace = count < BrokerCore::CERTIFICATES_PER_DEVICE_MAX;
      AreEqual(hasPlace ? RecordVerdict::Taken : RecordVerdict::Spent, log->TakeCertificate(last.item, last.signatures));
    }
    house.devices[EDGE].certificate = last;
    house.devices[EDGE].certificateName = Encoding::NameOf(last);
    AreEqual(RecordVerdict::Spent, log->TakeEvent(house.Suspension(EDGE, LAPTOP, house.chains[LAPTOP].end)));
  }

  // Fails: a device that was taken over shows one of your devices 64 certificates and another one 64 others. The first
  // takes a token signed under one of its own and hands it on in good faith; the second answers "not yet" for good, so
  // no round between the two honest devices counts as a sync, and removing the device changes nothing.
  TEST_METHOD(ReviewATokenUnderACertificateWithoutAPlaceWaitsNowhere)
  {
    Household house;
    const Household::Device edge = house.devices[EDGE];
    const auto laptopLog = LogOf(house);
    const auto centerLog = LogOf(house);
    const Credential shown = CertificateFor(edge, edge.workingKey, {}, WALL_START - DAY);
    AreEqual(RecordVerdict::Taken, laptopLog->TakeCertificate(shown.item, shown.signatures));
    for (std::size_t count = 1; count <= BrokerCore::CERTIFICATES_PER_DEVICE_MAX; ++count)
    {
      const Credential other = CertificateFor(edge, edge.workingKey, {}, WALL_START - DAY + count);
      AreEqual(RecordVerdict::Taken, centerLog->TakeCertificate(other.item, other.signatures));
    }
    AreEqual(RecordVerdict::Spent, centerLog->TakeCertificate(shown.item, shown.signatures));
    house.devices[EDGE].certificate = shown;
    house.devices[EDGE].certificateName = Encoding::NameOf(shown);
    const Encoding::Credentials token =
      Household::Together({house.Token(EDGE, ObjectPrincipal(house.starter), house.counter, Encoding::RIGHT_INVOKE)});
    BrokerCore::CredentialBook laptop(*laptopLog);
    BrokerCore::CredentialBook center(*centerLog);
    AreEqual(RecordVerdict::Taken, laptop.Take(token).verdicts.front());
    const RecordVerdict before = center.Take(token).verdicts.front();
    AreEqual(RecordVerdict::Taken,
             centerLog->TakeEvent(house.RootEvent(Encoding::RemoveDevice{.device = edge.name, .cut = {}, .heir = {}, .keeps = {}})));
    const RecordVerdict after = center.Take(token).verdicts.front();
    Assert::IsTrue(after != RecordVerdict::NotYet, L"a removed device's token waits for a certificate that can't come");
    Assert::IsTrue(before != RecordVerdict::NotYet, L"a token waits for a certificate that can't come");
  }

  // Whoever stole a root key adds a device with it and shows its certificate and a token to the laptop. The key is
  // replaced, and that addition is spent everywhere. The laptop's store still has both credentials, and offers them.
  TEST_METHOD(ReviewWhatADeviceOfAReplacedRootKeySignedWaitsNowhere)
  {
    Household house;
    Household stolen = house;
    Household::Device& thief = stolen.devices[EDGE];
    thief.deviceKey = TestKey(91);
    thief.workingKey = TestKey(92);
    const Encoding::SignedRecord addition = house.RootEvent(Encoding::AddDevice{.role = Encoding::DeviceRole::Home,
                                                                                .nodePlace = {},
                                                                                .isInteractive = true,
                                                                                .signingKeys = thief.deviceKey.Group(),
                                                                                .unwrappingKeys = Household::Wrapping(91)},
                                                            1);
    thief.name = NameOfEvent(addition);
    thief.certificate = CertificateFor(thief, thief.workingKey, {});
    thief.certificateName = Encoding::NameOf(thief.certificate);
    const Credential token = stolen.Token(EDGE, ObjectPrincipal(house.starter), house.counter, Encoding::RIGHT_INVOKE);
    const Encoding::SignedRecord replacement =
      house.RootEvent(Encoding::ReplaceRootKey{.removedKey = house.rootKeys[1].Name(), .addedKey = TestKey(6).Group()});

    const auto laptopLog = LogOf(house);
    BrokerCore::CredentialBook laptop(*laptopLog);
    Assert::IsTrue(laptopLog->TakeEvents({&addition, 1}) == std::vector{RecordVerdict::Taken});
    AreEqual(RecordVerdict::Taken, laptop.Take(Household::Together({thief.certificate})).verdicts.front());
    AreEqual(RecordVerdict::Taken, laptop.Take(Household::Together({token})).verdicts.front());
    Assert::IsTrue(laptopLog->TakeEvents({&replacement, 1}) == std::vector{RecordVerdict::Taken});
    const std::vector<Hash256> dropped = laptopLog->TakeSpentEvents(1024).names;
    Assert::IsTrue(std::ranges::find(dropped, thief.name) != dropped.end(), L"the laptop still holds the addition");

    // The center was off meanwhile. It is offered the replacement, and then what the laptop has.
    const auto centerLog = LogOf(house);
    BrokerCore::CredentialBook center(*centerLog);
    Assert::IsTrue(centerLog->TakeEvents({&replacement, 1}) == std::vector{RecordVerdict::Taken});
    Assert::IsTrue(centerLog->TakeEvents({&addition, 1}) == std::vector{RecordVerdict::Spent});
    const auto certificate = center.Take(Household::Together({thief.certificate})).verdicts.front();
    const auto taken = center.Take(Household::Together({token})).verdicts.front();
    Assert::IsTrue(certificate != RecordVerdict::NotYet, L"the certificate waits for a device that can't come");
    Assert::IsTrue(taken != RecordVerdict::NotYet, L"the token waits for a device that can't come");
  }

  // The two signatures of an approval stand in the order of their keys' names. A root key that the log does not hold is
  // no reason to wait, whichever of the two comes first.
  TEST_METHOD(ReviewAnApprovalUnderAnUnknownRootKeyWaitsNowhere)
  {
    Household house;
    const auto log = LogOf(house);
    BrokerCore::CredentialBook book(*log);
    AreEqual(RecordVerdict::Taken, book.Take(Household::Together({house.devices[CENTER].certificate})).verdicts.front());
    const Hash256 working = house.devices[CENTER].workingKey.Name();
    bool hasBefore = false;
    bool hasAfter = false;
    for (std::uint8_t seed = 100; seed < 180; ++seed)
    {
      house.rootKeys[1] = TestKey(seed);
      const bool isBefore = house.rootKeys[1].Name() < working;
      hasBefore = hasBefore || isBefore;
      hasAfter = hasAfter || !isBefore;
      const Credential approval = house.Approved(house.otherTask, Encoding::MarkNotSensitive{}, 1);
      const RecordVerdict verdict = book.Take(Household::Together({approval})).verdicts.front();
      Assert::IsTrue(verdict != RecordVerdict::NotYet,
                     isBefore ? L"it waits, with the root key's signature first" : L"it waits, with the root key's signature second");
    }
    Assert::IsTrue(hasBefore && hasAfter);
  }

  // Fails: the clock was still wrong when the first lowering was signed, and no right one is carried out after it.
  TEST_METHOD(ReviewALoweringToAWrongTimeIsPutRight)
  {
    Household house;
    Books books(house);
    BrokerCore::TrustedClock& clock = books.identity->clock;
    books.SetWallClock(WALL_START + 4000 * DAY);
    Assert::IsTrue(clock.TakeSignedTime(WALL_START + 4000 * DAY));
    for (const std::uint64_t stated : {WALL_START + 3999 * DAY, WALL_START + DAY})
    {
      const Encoding::SignedRecord lowering = house.RootEvent(Encoding::LowerTimeFloor{stated});
      house.Show(lowering);
      books.SetWallClock(stated);
      books.TakeEvent(lowering);
      clock.TakeLowering(books.identity->log.Judged());
    }
    Assert::IsTrue(clock.NowNanoseconds() == WALL_START + DAY, L"the second lowering did nothing");
  }

  // Fails: the store had no room to drop a suspension that was given up at the start. Then it came again with its
  // certificate and counts, and the next drop takes it from the store.
  TEST_METHOD(ReviewASuspensionThatCameBackIsNotDropped)
  {
    const Household house;
    const auto log = LogOf(house);
    const Encoding::SignedRecord suspension = house.Suspension(CENTER, LAPTOP, house.chains[LAPTOP].end);
    log->GiveUp(NameOfEvent(suspension));
    log->ReturnSpentEvents(log->TakeSpentEvents(16)); // as after a commit that was refused
    static_cast<void>(log->TakeCertificate(house.devices[CENTER].certificate.item, house.devices[CENTER].certificate.signatures));
    Assert::IsTrue(log->TakeEvents(std::array{suspension}) == std::vector{RecordVerdict::Taken});
    log->Judge();
    Assert::IsFalse(std::ranges::contains(log->TakeSpentEvents(16).names, NameOfEvent(suspension)), L"a suspension in force is dropped");
  }

  // ── The third look ──

  // Fails: the laptop suspended the node. Whoever holds a copy of the laptop's device key issues 64 later certificates.
  // The one that the suspension was signed under makes way, and the next start gives the suspension up: no root key was
  // asked, and the node is accepted again.
  TEST_METHOD(ReviewLaterCertificatesUndoNoSuspension)
  {
    Household house;
    Seat seat(house, CENTER);
    Assert::IsTrue(seat.Starts());
    AreEqual(RecordVerdict::Taken, seat.Offer(house.Suspension(LAPTOP, EDGE, house.chains[EDGE].end)));
    Assert::IsTrue(seat.Known(EDGE).isSuspended);
    std::vector<Credential> later;
    later.reserve(BrokerCore::CERTIFICATES_PER_DEVICE_MAX);
    for (std::size_t count = 0; count < BrokerCore::CERTIFICATES_PER_DEVICE_MAX; ++count)
    {
      later.push_back(CertificateFor(house.devices[LAPTOP], TestKey(78), {}, WALL_START - HOUR + count));
    }
    const auto taken = seat.machine.AskAsStore(0, Encoding::TakeCredentials{*Encoding::WriteCredentials(Household::Together(later))});
    // The laptop's own certificate has one of its 64 places, so one of these finds none and is set aside.
    const auto verdicts = ResultOf<Encoding::CredentialsTaken>(taken).verdicts;
    Assert::IsTrue(std::ranges::count(verdicts, RecordVerdict::Taken) == 63 && std::ranges::count(verdicts, RecordVerdict::Spent) == 1);
    seat.Store().credentials.insert(seat.Store().credentials.end(), later.begin(), later.end());
    Seat again(house, CENTER);
    again.Store() = seat.Store();
    Assert::IsTrue(again.Starts());
    Assert::IsTrue(again.Known(EDGE).isSuspended, L"nobody lifted the suspension");
  }

  // What is held is taken again only under signatures that hold for it, since whoever asks may keep it as it is shown.
  TEST_METHOD(ReviewAnEventThatIsHeldIsTakenAgainOnlyAsItIsSigned)
  {
    Household house;
    const Encoding::SignedRecord first = house.RootEvent(
      Encoding::RemoveDevice{.device = house.devices[CENTER].name, .cut = house.chains[CENTER].end, .heir = {}, .keeps = {}});
    const Encoding::SignedRecord suspension = house.Suspension(LAPTOP, EDGE, house.chains[EDGE].end);
    Books center(house, CENTER);
    KeyLog& log = center.identity->log;
    const auto verdictOn = [&log](const Encoding::SignedRecord& _event) { return log.TakeEvents({&_event, 1}).front(); };
    AreEqual(RecordVerdict::Taken, verdictOn(suspension));
    AreEqual(RecordVerdict::Taken, verdictOn(first));
    AreEqual(RecordVerdict::Taken, verdictOn(first));
    AreEqual(RecordVerdict::Taken, verdictOn(suspension));
    AreEqual(RecordVerdict::Taken, verdictOn(house.events.front()));

    // The signature of another event, said to be about this one.
    house.Show(first);
    const Encoding::SignedRecord other = house.RootEvent(
      Encoding::NameHeir{.removedDevice = house.devices[CENTER].name, .heir = {.device = house.devices[LAPTOP].name, .start = {}}});
    auto moved = *Encoding::ReadSignatureRecord(other.signatures);
    moved.subject = NameOfEvent(first);
    Assert::IsTrue(verdictOn({.record = first.record, .signatures = *Encoding::WriteSignatureRecord(moved)}) != RecordVerdict::Taken,
                   L"an event was taken under a signature that does not hold");
    // One that holds, by a root key that the event is not held under.
    Assert::IsTrue(verdictOn({.record = first.record, .signatures = house.rootKeys[1].Sign(NameOfEvent(first))}) != RecordVerdict::Taken,
                   L"an event was taken under another root key than it is held under");
    Assert::IsTrue(verdictOn({.record = first.record, .signatures = {}}) != RecordVerdict::Taken, L"an event was taken unsigned");
    Assert::IsTrue(verdictOn({.record = house.events.front().record, .signatures = first.signatures}) != RecordVerdict::Taken,
                   L"the inception was taken under the signature of another event");
    // A suspension: the right link, signed by a device that is not its signer.
    const auto link = Encoding::ReadSignatureRecord(suspension.signatures)->subject;
    Assert::IsTrue(verdictOn({.record = suspension.record, .signatures = house.devices[EDGE].workingKey.Sign(link)}) !=
                     RecordVerdict::Taken,
                   L"a suspension was taken under another device's signature");
    Assert::IsTrue(verdictOn({.record = suspension.record, .signatures = first.signatures}) != RecordVerdict::Taken,
                   L"a suspension was taken under the signature of another event");
    AreEqual(RecordVerdict::Taken, verdictOn(first));
  }

  // The same of a whole broker: it is handed an event by another device, and then shown it by its store under a signature
  // that does not hold. A store keeps what is called taken as it is shown, and the broker reads that at its next start.
  TEST_METHOD(ReviewABrokerStartsAgainAfterAHeldEventIsShownUnderAnotherSignature)
  {
    Household house;
    Machine machine(house, {EDGE}, true);
    StoreStandIn& edge = machine.At(0).store;
    machine.Start();
    Assert::IsTrue(machine.RunUntil([&machine] { return machine.HasSaid("is ready"); }));
    const Encoding::SignedRecord first = house.RootEvent(
      Encoding::RemoveDevice{.device = house.devices[CENTER].name, .cut = house.chains[CENTER].end, .heir = {}, .keeps = {}});
    house.Show(first);
    const Encoding::SignedRecord other = house.RootEvent(
      Encoding::NameHeir{.removedDevice = house.devices[CENTER].name, .heir = {.device = house.devices[LAPTOP].name, .start = {}}});
    const auto told = machine.AskAsStranger(0, *Encoding::WritePeerRequest(Encoding::PeerKeyEvents{{first}}));
    Assert::IsTrue(told.outcome == Session::RequestOutcome::Answered, L"the device took nothing");
    const auto held = std::ranges::find(edge.events, first);
    Assert::IsTrue(held != edge.events.end(), L"the store was not handed the event before the answer");

    auto moved = *Encoding::ReadSignatureRecord(other.signatures);
    moved.subject = NameOfEvent(first);
    const Encoding::SignedRecord late{.record = first.record, .signatures = *Encoding::WriteSignatureRecord(moved)};
    const RecordVerdict verdict = ResultOf<Encoding::KeyEventsTaken>(machine.AskAsStore(0, Encoding::TakeKeyEvents{{late}})).verdicts.at(0);
    if (verdict == RecordVerdict::Taken)
    {
      held->signatures = late.signatures;
    }
    machine.CutPower();
    machine.Start();
    static_cast<void>(machine.RunUntil([] { return false; }, 10 * SECOND));
    Assert::IsFalse(machine.At(0).exitStatus.has_value(), L"the broker did not start again");
    Assert::IsTrue(verdict != RecordVerdict::Taken, L"an event was called taken under a signature that does not hold");
  }

  // The same of what the credentials' book holds.
  TEST_METHOD(ReviewACredentialThatIsHeldIsTakenAgainOnlyAsItIsSigned)
  {
    Household house;
    Books edge(house, EDGE);
    const auto verdictOn = [&edge](const Credential& _item)
    { return edge.identity->credentials.Take(Household::Together({_item})).verdicts.at(0); };
    const auto resigned = [](Credential _item, Bytes _signatures)
    {
      _item.signatures = std::move(_signatures);
      return _item;
    };
    const Credential& certificate = house.devices[CENTER].certificate;
    const Hash256 certificateName = Encoding::NameOf(certificate);
    Assert::IsTrue(edge.identity->log.FindCertificate(certificateName) != nullptr);
    AreEqual(RecordVerdict::Taken, verdictOn(certificate));
    auto moved = *Encoding::ReadSignatureRecord(house.devices[LAPTOP].certificate.signatures);
    moved.subject = certificateName;
    Assert::IsTrue(verdictOn(resigned(certificate, *Encoding::WriteSignatureRecord(moved))) != RecordVerdict::Taken,
                   L"a certificate was taken under a signature that does not hold");
    // One that holds, by a device that the certificate does not name.
    Assert::IsTrue(verdictOn(resigned(certificate, house.devices[LAPTOP].deviceKey.Sign(certificateName))) != RecordVerdict::Taken,
                   L"a certificate was taken under another device's signature");

    const Credential withdrawal = house.Withdrawn(LAPTOP, Encoding::TaskIsSensitive{house.otherTask});
    const Hash256 withdrawalName = edge.Hold(withdrawal);
    AreEqual(RecordVerdict::Taken, verdictOn(withdrawal));
    Assert::IsTrue(verdictOn(resigned(withdrawal, house.devices[CENTER].workingKey.Sign(withdrawalName))) != RecordVerdict::Taken,
                   L"a withdrawal was taken under another device's signature");
    Assert::IsTrue(verdictOn(resigned(withdrawal, certificate.signatures)) != RecordVerdict::Taken,
                   L"a withdrawal was taken under a signature that does not hold");

    AreEqual(RecordVerdict::Taken, verdictOn(house.released));
    Assert::IsTrue(verdictOn(resigned(house.released, certificate.signatures)) != RecordVerdict::Taken,
                   L"an approval was taken under a signature that does not hold");
  }

  // The same of a chain that is known: it is said to be signed as far as the signature shown holds.
  TEST_METHOD(ReviewAChainThatIsKnownIsVouchedForOnlyAsItIsSigned)
  {
    Household house;
    Seat seat(house, CENTER);
    Assert::IsTrue(seat.Starts());
    const Encoding::SignedRecord suspension = house.Suspension(LAPTOP, EDGE, house.chains[EDGE].end);
    AreEqual(RecordVerdict::Taken, seat.Offer(suspension));
    Assert::IsTrue(seat.Known(EDGE).isSuspended);
    house.Extend(LAPTOP, NameOfEvent(suspension), Encoding::LinkKind::KeyEvent);
    const Household::Chain chain = house.chains[LAPTOP];
    const auto show = [&seat, &house, &chain](const Bytes& _signatures)
    {
      return ResultOf<Encoding::ChainTaken>(seat.machine.AskAsStore(0, Encoding::TakeChain{.device = house.devices[LAPTOP].name,
                                                                                           .stretch = {.start = {}, .items = chain.items},
                                                                                           .signatures = {_signatures}}))
        .signedUpTo;
    };
    Assert::AreEqual(chain.end.number, show(chain.signatures));
    auto forged = *Encoding::ReadSignatureRecord(house.devices[LAPTOP].certificate.signatures);
    forged.subject = chain.end.hash;
    const Bytes bad = *Encoding::WriteSignatureRecord(forged);
    const std::uint64_t vouched = show(bad);
    Household::Chain kept = chain;
    if (vouched == chain.end.number)
    {
      kept.signatures = bad;
      std::ranges::find(seat.Store().events, suspension.record, &Encoding::SignedRecord::record)->signatures = bad;
    }
    seat.Store().chains[house.devices[LAPTOP].name] = kept;
    Seat again(house, CENTER);
    again.Store() = seat.Store();
    Assert::IsTrue(again.Starts(), L"the broker does not start any more");
    Assert::IsTrue(again.Known(EDGE).isSuspended, L"nobody lifted the suspension");
    Assert::IsTrue(vouched < chain.end.number, L"a chain was vouched for under a signature that does not hold");
  }
};

} // namespace Neuron::BrokerCoreTests
