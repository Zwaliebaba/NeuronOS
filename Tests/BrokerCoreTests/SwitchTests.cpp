// Tests/BrokerCoreTests/SwitchTests.cpp
//
// The switch to new root keys with the fallback key, and the list of accepted algorithms, as the person at the screen
// asks for them (Design/Identity.md, "The fallback key", "Keys, signatures and algorithms"; ADR-078, ADR-079). A root
// key's forged signature is, in these tests, a signature of that root key: nothing in the log tells the two apart, which
// is what the switch is for.
#include "pch.h"
#include "BrokerCore/Broker.h"
#include "BrokerCore/ServingParts.h"
#include "Encoding/EpochRecord.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/LockDesk.h"
#include "Encoding/DeviceKeys.h"
#include "Tests/BrokerCoreTests/UnderLock.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/Machine.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <set>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using BrokerCore::DetailOf;
using Encoding::OwnerAnswer;
using Encoding::RecordVerdict;
using Encoding::ServiceDetail;
using PCode::Detail;
using PCode::Outcome;

/// The household commits to this key as its fallback key (Tests/BrokerCoreTests/Household.h).
constexpr std::uint8_t FALLBACK = 3;
/// The root keys a switch of these tests names, and the fallback key it commits to next.
constexpr std::uint8_t NEW_ROOT_ONE = 7;
constexpr std::uint8_t NEW_ROOT_TWO = 8;
constexpr std::uint8_t NEXT_FALLBACK = 9;
/// A device nobody of the household added.
constexpr std::uint8_t FORGED_DEVICE = 70;

[[nodiscard]] Hash256 NameOfEvent(const Bytes& _event)
{
  return Crypto::HashOf(Crypto::HashKind::KeyEvent, _event);
}

/// One record with the signatures of several keys over one thing, as a switch has them.
[[nodiscard]] Bytes SignedByAll(const Hash256& _subject, std::initializer_list<TestKey> _keys)
{
  Encoding::SignatureRecord record{.subject = _subject, .groups = {}};
  for (const TestKey& key : _keys)
  {
    record.groups.push_back(Encoding::ReadSignatureRecord(key.Sign(_subject))->groups.front());
  }
  std::ranges::sort(record.groups, {}, &Encoding::GroupSignature::keyGroup);
  return *Encoding::WriteSignatureRecord(record);
}

[[nodiscard]] std::vector<Encoding::KeyGroup> ByName(std::vector<Encoding::KeyGroup> _groups)
{
  std::ranges::sort(_groups, {}, [](const Encoding::KeyGroup& _group) { return *Encoding::NameOf(_group); });
  return _groups;
}

[[nodiscard]] std::vector<Hash256> Sorted(std::vector<Hash256> _names)
{
  std::ranges::sort(_names);
  return _names;
}

[[nodiscard]] Encoding::AddDevice ForgedDevice()
{
  return {.role = Encoding::DeviceRole::Home,
          .nodePlace = {},
          .isInteractive = true,
          .signingKeys = TestKey(FORGED_DEVICE).Group(),
          .unwrappingKeys = Household::Wrapping(FORGED_DEVICE)};
}

/// The switch these tests ask for: to two new root keys, leaving the given events unnamed.
[[nodiscard]] Encoding::SwitchWish WishFor(std::vector<Hash256> _notYours, std::uint8_t _fallback = FALLBACK)
{
  return {.fallbackKey = TestKey(_fallback).Group(),
          .rootKeys = ByName({TestKey(NEW_ROOT_ONE).Group(), TestKey(NEW_ROOT_TWO).Group()}),
          .nextFallbackCommitment = TestKey(NEXT_FALLBACK).Name(),
          .notYours = Sorted(std::move(_notYours))};
}

/// One broker with nothing else on the network.
struct Seat
{
  explicit Seat(std::size_t _self, const std::function<void(Household&)>& _prepare = {})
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

  [[nodiscard]] OwnerAnswer Ask(const Encoding::IdentityRequest& _request)
  {
    const auto answer = machine.Ask(0, Encoding::OwnerAsks{Request(_request)});
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(answer.outcome));
    return *Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer);
  }
  template <class Result> [[nodiscard]] Result Done(const Encoding::IdentityRequest& _request)
  {
    const OwnerAnswer answer = Ask(_request);
    Assert::AreEqual(std::uint32_t{0}, answer.detail, L"the desk refused");
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(answer.outcome));
    return std::get<Result>(*Encoding::ReadIdentityResult(answer.body));
  }
  void Refuses(const Encoding::IdentityRequest& _request, std::uint32_t _detail)
  {
    const OwnerAnswer answer = Ask(_request);
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Rejected), static_cast<std::uint32_t>(answer.outcome));
    Assert::AreEqual(_detail, answer.detail);
  }

  [[nodiscard]] Encoding::DevicesKnown Devices()
  {
    return Done<Encoding::DevicesKnown>(Encoding::AskDevices{});
  }
  [[nodiscard]] bool Knows(const Hash256& _device)
  {
    return std::ranges::contains(Devices().devices, _device, &Encoding::KnownDevice::device);
  }
  [[nodiscard]] bool IsRemoved(const Hash256& _device)
  {
    const auto devices = Devices().devices;
    const auto found = std::ranges::find(devices, _device, &Encoding::KnownDevice::device);
    return found != devices.end() && found->isRemoved;
  }

  [[nodiscard]] Encoding::SwitchPrepared Prepare(const Encoding::SwitchWish& _wish, std::size_t _rootKey = 0)
  {
    return Done<Encoding::SwitchPrepared>(Encoding::AskPrepare{.rootKey = house.rootKeys[_rootKey].Name(), .wish = _wish});
  }

  /// The switch as the fallback key and a root key of the household signed it, with its new root keys shown.
  [[nodiscard]] Encoding::AskSubmitSwitch Signed(const Encoding::SwitchPrepared& _prepared, std::size_t _rootKey = 0,
                                                 std::uint8_t _fallback = FALLBACK) const
  {
    const Hash256 name = NameOfEvent(_prepared.event);
    return {.event = {.record = _prepared.event, .signatures = SignedByAll(name, {TestKey(_fallback), house.rootKeys[_rootKey]})},
            .shown = SignedByAll(name, {TestKey(NEW_ROOT_ONE), TestKey(NEW_ROOT_TWO)})};
  }

  /// Prepares, signs and hands in a switch, and waits until the store has dropped what the switch made void.
  Encoding::SwitchPrepared Switch(const Encoding::SwitchWish& _wish, std::size_t _rootKey = 0)
  {
    const Encoding::SwitchPrepared prepared = Prepare(_wish, _rootKey);
    const auto submitted = Done<Encoding::EventSubmitted>(Signed(prepared, _rootKey));
    Assert::IsTrue(submitted.verdict == RecordVerdict::Taken && submitted.counts, L"the switch does not count");
    static_cast<void>(machine.RunUntil([] { return false; }, SECOND));
    return prepared;
  }

  /// An event that a new root key signs, prepared and handed in through the door.
  [[nodiscard]] Encoding::EventSubmitted WithNewRootKey(const Encoding::KeyEventWish& _wish)
  {
    const TestKey rootKey(NEW_ROOT_ONE);
    const auto prepared = Done<Encoding::EventPrepared>(Encoding::AskPrepare{.rootKey = rootKey.Name(), .wish = _wish});
    return Done<Encoding::EventSubmitted>(
      Encoding::AskSubmit{{.record = prepared.event, .signatures = rootKey.Sign(NameOfEvent(prepared.event))}});
  }

  [[nodiscard]] bool StoreHolds(const Hash256& _event) const
  {
    return std::ranges::any_of(Store().events,
                               [&_event](const Encoding::SignedRecord& _held) { return NameOfEvent(_held.record) == _event; });
  }

  [[nodiscard]] StoreStandIn& Store() const
  {
    return machine.At(0).store;
  }

  Household house;
  Machine machine;
};

/// Adds an event to the household that a key other than its two root keys signed, as a forger's own root key does.
Hash256 AddSignedBy(Household& _house, const TestKey& _key, const Encoding::KeyEventBody& _body)
{
  _house.events.push_back(_house.RootSigned(_house.author->WithLists({.restsOn = {}, .hadSeen = {}, .body = _body}, _key.Name()), _key));
  _house.Show(_house.events.back());
  return NameOfEvent(_house.events.back().record);
}

} // namespace

TEST_CLASS(SwitchTests)
{
public:
  TEST_METHOD(AForgedDeviceIsUndoneByASwitch)
  {
    Hash256 forged{};
    Seat seat(CENTER, [&forged](Household& _house) { forged = _house.AddRootEvent(ForgedDevice()); });
    seat.Start();
    Assert::IsTrue(seat.Knows(forged), L"until the switch, a forged root event counts");
    // The events are listed for whoever has to say which are not theirs: the forged one is there, and it counts.
    const Encoding::EventsKnown listed = seat.Done<Encoding::EventsKnown>(Encoding::AskEvents{});
    Assert::AreEqual(seat.Store().events.size(), listed.events.size());
    Assert::IsTrue(std::ranges::is_sorted(listed.events, {}, &Encoding::KnownEvent::event) && !listed.isContested);
    const auto entry = std::ranges::find(listed.events, forged, &Encoding::KnownEvent::event);
    Assert::IsTrue(entry != listed.events.end());
    Assert::IsTrue(entry->counts && !entry->isKept && entry->signer == seat.house.rootKeys[0].Name() && entry->subject == forged);
    Assert::AreEqual(std::size_t{entry->kind}, Encoding::KeyEventBody{ForgedDevice()}.index() + 1);
    const std::uint64_t commits = seat.Store().Number() + seat.Store().events.size();

    // What the switch would void is shown before anything is signed, and showing it changes nothing.
    const Encoding::SwitchPrepared prepared = seat.Prepare(WishFor({forged}));
    Assert::AreEqual(commits, seat.Store().Number() + seat.Store().events.size());
    Assert::IsTrue(prepared.devicesLost == std::vector{forged});
    Assert::IsTrue(prepared.devicesBack.empty() && !prepared.endsContest);
    Assert::IsTrue(prepared.rootKeys == Sorted({TestKey(NEW_ROOT_ONE).Name(), TestKey(NEW_ROOT_TWO).Name()}));
    Assert::IsTrue(prepared.rootKeysEnded == Sorted({seat.house.rootKeys[0].Name(), seat.house.rootKeys[1].Name()}));
    Assert::IsTrue(prepared.eventsVoided == std::vector{forged});
    const auto event = Encoding::ReadKeyEvent(prepared.event);
    Assert::IsFalse(std::ranges::contains(event->hadSeen, forged) || std::ranges::contains(event->restsOn, forged));
    Assert::IsTrue(std::ranges::contains(event->hadSeen, seat.house.devices[LAPTOP].name));
    Assert::IsTrue(seat.Knows(forged));

    const auto submitted = seat.Done<Encoding::EventSubmitted>(seat.Signed(prepared));
    Assert::IsTrue(submitted.verdict == RecordVerdict::Taken && submitted.counts);
    Assert::IsFalse(seat.Knows(forged), L"the forged device is still a device of yours");
    for (const std::size_t device : {CENTER, EDGE, LAPTOP})
    {
      Assert::IsTrue(seat.Knows(seat.house.devices[device].name), L"a device of yours was lost");
    }
    Assert::IsTrue(seat.Devices().rootKeys == prepared.rootKeys);
    // The store holds the switch, and is told to drop the forged event once it does.
    static_cast<void>(seat.machine.RunUntil([] { return false; }, SECOND));
    Assert::IsTrue(seat.StoreHolds(NameOfEvent(prepared.event)));
    Assert::IsFalse(seat.StoreHolds(forged));
    Assert::IsFalse(seat.Store().isBroken);

    // The new root keys act from here on, and the old ones no more.
    Assert::IsTrue(seat.WithNewRootKey(Encoding::LowerTimeFloor{WALL_START}).counts);
    seat.Refuses(Encoding::AskPrepare{.rootKey = seat.house.rootKeys[0].Name(), .wish = Encoding::LowerTimeFloor{WALL_START}},
                 DetailOf(Detail::CapabilityInvalid));

    // Started again from what the store holds, it knows the same.
    seat.machine.CutPower();
    seat.Start();
    Assert::IsFalse(seat.Knows(forged));
    Assert::IsTrue(seat.Devices().rootKeys == prepared.rootKeys);
  }

  TEST_METHOD(AForgedReplacementOfARootKeyIsUndoneByTheKeyItRemoved)
  {
    // A forger signs as the first root key, replaces the second with a key of their own, and adds a device with that.
    const TestKey forgers(66);
    Hash256 replacement{};
    Hash256 forged{};
    Seat seat(CENTER,
              [&](Household& _house)
              {
                replacement =
                  _house.AddRootEvent(Encoding::ReplaceRootKey{.removedKey = _house.rootKeys[1].Name(), .addedKey = forgers.Group()});
                forged = AddSignedBy(_house, forgers, ForgedDevice());
              });
    seat.Start();
    Assert::IsTrue(seat.Knows(forged));
    Assert::IsTrue(std::ranges::contains(seat.Devices().rootKeys, forgers.Name()));

    // The second root key is none as the log stands. It is one in the past the switch names, and that is what counts.
    // Only the replacement is left unnamed: what rests on it goes with it.
    const Encoding::SwitchPrepared prepared = seat.Switch(WishFor({replacement}), 1);
    Assert::IsTrue(prepared.devicesLost == std::vector{forged});
    Assert::IsTrue(prepared.eventsVoided == Sorted({replacement, forged}));
    Assert::IsTrue(std::ranges::contains(prepared.rootKeysEnded, forgers.Name()));
    Assert::IsFalse(seat.Knows(forged));
    Assert::IsTrue(seat.Devices().rootKeys == prepared.rootKeys);
    Assert::IsFalse(seat.StoreHolds(replacement) || seat.StoreHolds(forged));
    Assert::IsFalse(seat.Store().isBroken);
  }

  TEST_METHOD(ASwitchThatWouldNotCountIsNotPrepared)
  {
    Hash256 forged{};
    Seat seat(CENTER, [&forged](Household& _house) { forged = _house.AddRootEvent(ForgedDevice()); });
    seat.Start();
    const Hash256 rootKey = seat.house.rootKeys[0].Name();
    // Another key than the one the identity committed to.
    seat.Refuses(Encoding::AskPrepare{.rootKey = rootKey, .wish = WishFor({forged}, NEXT_FALLBACK - 4)},
                 DetailOf(ServiceDetail::SwitchWouldNotCount));
    // A key that was never a root key.
    seat.Refuses(Encoding::AskPrepare{.rootKey = TestKey(99).Name(), .wish = WishFor({forged})},
                 DetailOf(ServiceDetail::SwitchWouldNotCount));
    // An event that is not held, the inception, and one root key where the rules judge two.
    seat.Refuses(Encoding::AskPrepare{.rootKey = rootKey, .wish = WishFor({Filled(0x77)})}, DetailOf(ServiceDetail::NotHere));
    seat.Refuses(Encoding::AskPrepare{.rootKey = rootKey, .wish = WishFor({seat.house.identity})}, DetailOf(ServiceDetail::NotHere));
    Encoding::SwitchWish single = WishFor({forged});
    single.rootKeys.pop_back();
    seat.Refuses(Encoding::AskPrepare{.rootKey = rootKey, .wish = single}, DetailOf(Detail::BadValue));
  }

  TEST_METHOD(ASwitchIsTakenOnlyWhenItsRootKeysWereShown)
  {
    Hash256 forged{};
    Seat seat(CENTER, [&forged](Household& _house) { forged = _house.AddRootEvent(ForgedDevice()); });
    seat.Start();
    const Encoding::SwitchPrepared prepared = seat.Prepare(WishFor({forged}));
    const Hash256 name = NameOfEvent(prepared.event);
    const std::uint64_t commits = seat.Store().Number() + seat.Store().events.size();

    // Nobody is known to hold a root key that has not signed the switch: neither none of them, nor one of two, nor a
    // signature over something else. Handed in like any other event, a switch is not taken at all.
    Encoding::AskSubmitSwitch asked = seat.Signed(prepared);
    asked.shown.clear();
    seat.Refuses(asked, DetailOf(ServiceDetail::RootKeyNotShown));
    asked.shown = TestKey(NEW_ROOT_ONE).Sign(name);
    seat.Refuses(asked, DetailOf(ServiceDetail::RootKeyNotShown));
    asked.shown = SignedByAll(Filled(0x31), {TestKey(NEW_ROOT_ONE), TestKey(NEW_ROOT_TWO)});
    Assert::IsTrue(seat.Ask(asked).outcome == Outcome::Rejected);
    asked.shown = SignedByAll(name, {TestKey(NEW_ROOT_ONE), TestKey(99)});
    seat.Refuses(asked, DetailOf(ServiceDetail::RootKeyNotShown));
    seat.Refuses(Encoding::AskSubmit{seat.Signed(prepared).event}, DetailOf(ServiceDetail::RootKeyNotShown));
    Assert::AreEqual(commits, seat.Store().Number() + seat.Store().events.size());
    Assert::IsTrue(seat.Knows(forged));

    // Shown, the switch still needs the fallback key and a root key of its past, as on every other device.
    asked = seat.Signed(prepared);
    asked.event.signatures = SignedByAll(name, {TestKey(NEXT_FALLBACK), seat.house.rootKeys[0]});
    Assert::IsTrue(seat.Ask(asked).outcome == Outcome::Rejected);
    asked.event.signatures = seat.house.rootKeys[0].Sign(name);
    Assert::IsTrue(seat.Ask(asked).outcome == Outcome::Rejected);
    Assert::IsTrue(seat.Knows(forged));
    Assert::IsTrue(seat.Done<Encoding::EventSubmitted>(seat.Signed(prepared)).counts);
    Assert::IsFalse(seat.Knows(forged));
    // Handed in again, nothing more is kept.
    static_cast<void>(seat.machine.RunUntil([] { return false; }, SECOND));
    const std::size_t events = seat.Store().events.size();
    Assert::IsTrue(seat.Done<Encoding::EventSubmitted>(seat.Signed(prepared)).counts);
    Assert::AreEqual(events, seat.Store().events.size());
    Assert::IsFalse(seat.Store().isBroken);
  }

  TEST_METHOD(ARootKeyThatStaysNeedsNoSecondSignature)
  {
    // The fallback key may have been copied: it is spent on purpose, and the root keys stay. The one that signs the
    // switch has shown itself by that.
    Seat seat(CENTER);
    seat.Start();
    Encoding::SwitchWish wish = WishFor({});
    wish.rootKeys = ByName({seat.house.rootKeys[0].Group(), seat.house.rootKeys[1].Group()});
    const Encoding::SwitchPrepared prepared = seat.Prepare(wish);
    Assert::IsTrue(prepared.rootKeysEnded.empty() && prepared.devicesLost.empty() && prepared.eventsVoided.empty());
    const Hash256 name = NameOfEvent(prepared.event);
    Encoding::AskSubmitSwitch asked{
      .event = {.record = prepared.event, .signatures = SignedByAll(name, {TestKey(FALLBACK), seat.house.rootKeys[0]})}, .shown = {}};
    seat.Refuses(asked, DetailOf(ServiceDetail::RootKeyNotShown));
    asked.shown = seat.house.rootKeys[1].Sign(name);
    Assert::IsTrue(seat.Done<Encoding::EventSubmitted>(asked).counts);
    // The same root keys go on, now resting on the switch, and the fallback key that signed is spent.
    const auto later = seat.Done<Encoding::EventPrepared>(
      Encoding::AskPrepare{.rootKey = seat.house.rootKeys[1].Name(), .wish = Encoding::LowerTimeFloor{WALL_START}});
    Assert::IsTrue(std::ranges::contains(Encoding::ReadKeyEvent(later.event)->restsOn, name));
    seat.Refuses(Encoding::AskPrepare{.rootKey = seat.house.rootKeys[0].Name(), .wish = wish},
                 DetailOf(ServiceDetail::SwitchWouldNotCount));
  }

  TEST_METHOD(ASwitchEndsAContestAndWhatWasOnlyKept)
  {
    // Each root key replaces the other, neither knowing of the other's event: the identity is contested.
    Encoding::SignedRecord rival;
    Hash256 replacement{};
    Seat seat(CENTER,
              [&](Household& _house)
              {
                rival =
                  _house.RootEvent(Encoding::ReplaceRootKey{.removedKey = _house.rootKeys[0].Name(), .addedKey = TestKey(6).Group()}, 1);
                replacement =
                  _house.AddRootEvent(Encoding::ReplaceRootKey{.removedKey = _house.rootKeys[1].Name(), .addedKey = TestKey(5).Group()});
              });
    seat.Start();
    const auto taken = seat.machine.AskAsStore(0, Encoding::TakeKeyEvents{{rival}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(taken).verdicts == std::vector{RecordVerdict::Taken});
    seat.Store().events.push_back(rival);
    Assert::IsTrue(seat.Devices().isContested);

    // While it is contested a removal is kept and nothing else is prepared. The first root key removes the laptop.
    const Hash256 laptop = seat.house.devices[LAPTOP].name;
    const auto removeWith = [&seat](const TestKey& _rootKey, const Hash256& _device)
    {
      const auto removal = seat.Done<Encoding::EventPrepared>(Encoding::AskPrepare{
        .rootKey = _rootKey.Name(), .wish = Encoding::RemoveWish{.device = _device, .isInherited = false, .keeps = {}}});
      const auto submitted = seat.Done<Encoding::EventSubmitted>(
        Encoding::AskSubmit{{.record = removal.event, .signatures = _rootKey.Sign(NameOfEvent(removal.event))}});
      Assert::IsTrue(submitted.verdict == RecordVerdict::Taken);
    };
    removeWith(seat.house.rootKeys[0], laptop);
    Assert::IsTrue(seat.IsRemoved(laptop));
    seat.Refuses(Encoding::AskPrepare{.rootKey = seat.house.rootKeys[0].Name(), .wish = Encoding::LowerTimeFloor{WALL_START}},
                 DetailOf(ServiceDetail::IdentityContested));

    // The switch is prepared all the same, because it is what ends the contest. Whoever switches says which side was
    // not theirs. Where the first root key's side is theirs, its removal counts from the switch on. Where the other
    // side is, the first root key was replaced before it removed the laptop: the removal is void with the switch, and
    // the answer says that the laptop comes back, so that whoever signs knows to remove it again.
    const Encoding::SwitchPrepared other = seat.Prepare(WishFor({NameOfEvent(rival.record)}));
    Assert::IsTrue(other.endsContest && other.devicesBack.empty() && other.devicesLost.empty());
    const Encoding::SwitchPrepared prepared = seat.Switch(WishFor({replacement}), 1);
    Assert::IsTrue(prepared.endsContest);
    Assert::IsTrue(prepared.devicesBack == std::vector{laptop});
    Assert::IsTrue(prepared.devicesLost.empty());
    const Encoding::DevicesKnown after = seat.Devices();
    Assert::IsFalse(after.isContested);
    Assert::IsTrue(after.rootKeys == prepared.rootKeys);
    Assert::IsFalse(seat.IsRemoved(laptop));

    // Removed again with a root key the switch named, it stays removed.
    Assert::IsTrue(seat.WithNewRootKey(Encoding::RemoveWish{.device = laptop, .isInherited = false, .keeps = {}}).counts);
    Assert::IsTrue(seat.IsRemoved(laptop));
    Assert::IsFalse(seat.Store().isBroken);
  }

  TEST_METHOD(ASwitchByAReplacedInKeyEndsTheContestOfTheKeyItReplacedThroughTheDoor)
  {
    // ADR-149's third case, through the broker and its door. The second root key replaced the first by a new key, and
    // the new key added a device. Whoever holds the removed first key replaces the second key from the inception
    // alone: the identity is contested. The owner holds the new key and the fallback key.
    const TestKey newKey(40);
    Encoding::SignedRecord contesting;
    Hash256 added{};
    Seat seat(CENTER,
              [&](Household& _house)
              {
                contesting =
                  _house.RootEvent(Encoding::ReplaceRootKey{.removedKey = _house.rootKeys[1].Name(), .addedKey = TestKey(6).Group()}, 0);
                static_cast<void>(
                  _house.AddRootEvent(Encoding::ReplaceRootKey{.removedKey = _house.rootKeys[0].Name(), .addedKey = newKey.Group()}, 1));
                added = AddSignedBy(_house, newKey, ForgedDevice());
              });
    seat.Start();
    const auto isYours = [&seat, &added]
    {
      const auto devices = seat.Devices().devices;
      const auto found = std::ranges::find(devices, added, &Encoding::KnownDevice::device);
      return found != devices.end() && !found->isRemoved;
    };
    Assert::IsTrue(isYours(), L"the new key's device is not yours to begin with: the test is wrong");
    const auto taken = seat.machine.AskAsStore(0, Encoding::TakeKeyEvents{{contesting}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(taken).verdicts == std::vector{RecordVerdict::Taken});
    seat.Store().events.push_back(contesting);
    Assert::IsTrue(seat.Devices().isContested, L"the removed key did not contest the identity: the test is wrong");

    const Encoding::SwitchPrepared prepared = seat.Done<Encoding::SwitchPrepared>(
      Encoding::AskPrepare{.rootKey = newKey.Name(), .wish = WishFor({NameOfEvent(contesting.record)})});
    Assert::IsTrue(prepared.endsContest, L"the prepared switch does not end the contest");
    const Hash256 name = NameOfEvent(prepared.event);
    const auto submitted = seat.Done<Encoding::EventSubmitted>(
      Encoding::AskSubmitSwitch{.event = {.record = prepared.event, .signatures = SignedByAll(name, {TestKey(FALLBACK), newKey})},
                                .shown = SignedByAll(name, {TestKey(NEW_ROOT_ONE), TestKey(NEW_ROOT_TWO)})});
    Assert::IsTrue(submitted.verdict == RecordVerdict::Taken && submitted.counts, L"the switch does not count");
    static_cast<void>(seat.machine.RunUntil([] { return false; }, SECOND));
    const Encoding::DevicesKnown after = seat.Devices();
    Assert::IsFalse(after.isContested, L"the identity is still contested");
    Assert::IsTrue(after.rootKeys == prepared.rootKeys);
    Assert::IsTrue(isYours(), L"the new key's device is lost");
    Assert::IsFalse(seat.Store().isBroken);

    // The removed key signs once more, from the inception alone: nothing changes.
    const Encoding::SignedRecord again =
      seat.house.RootEvent(Encoding::ReplaceRootKey{.removedKey = seat.house.rootKeys[1].Name(), .addedKey = TestKey(41).Group()}, 0);
    static_cast<void>(seat.machine.AskAsStore(0, Encoding::TakeKeyEvents{{again}}));
    static_cast<void>(seat.machine.RunUntil([] { return false; }, SECOND));
    Assert::IsFalse(seat.Devices().isContested, L"a key that the switch ended contests the identity again");
    Assert::IsTrue(seat.Devices().rootKeys == prepared.rootKeys && isYours());
  }

  TEST_METHOD(TwoSwitchesThatDidNotKnowEachOtherLeaveTheIdentityContested)
  {
    // Whoever holds the fallback key and a root key switches on a device that has not heard of your switch.
    Seat seat(CENTER);
    Encoding::KeyEvent theirs =
      seat.house.author->WithLists({.restsOn = {},
                                    .hadSeen = {},
                                    .body = Encoding::SwitchRootKeys{.fallbackKey = TestKey(FALLBACK).Group(),
                                                                     .rootKeys = ByName({TestKey(61).Group(), TestKey(62).Group()}),
                                                                     .nextFallbackCommitment = TestKey(63).Name()}},
                                   seat.house.rootKeys[1].Name());
    const Bytes record = *Encoding::WriteKeyEvent(theirs);
    const Encoding::SignedRecord rival{.record = record,
                                       .signatures = SignedByAll(NameOfEvent(record), {TestKey(FALLBACK), seat.house.rootKeys[1]})};
    seat.Start();
    const Encoding::SwitchPrepared prepared = seat.Switch(WishFor({}));
    Assert::IsTrue(seat.Devices().rootKeys == prepared.rootKeys);

    const auto taken = seat.machine.AskAsStore(0, Encoding::TakeKeyEvents{{rival}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(taken).verdicts == std::vector{RecordVerdict::Taken});
    seat.Store().events.push_back(rival);
    // Both are void, as the rules say: the root keys are the ones before either, and nothing a root key signs counts.
    const Encoding::DevicesKnown known = seat.Devices();
    Assert::IsTrue(known.isContested);
    Assert::IsTrue(known.rootKeys == Sorted({seat.house.rootKeys[0].Name(), seat.house.rootKeys[1].Name()}));
    for (const std::size_t device : {CENTER, EDGE, LAPTOP})
    {
      Assert::IsTrue(seat.Knows(seat.house.devices[device].name), L"a contest took a device away");
    }
    seat.Refuses(Encoding::AskPrepare{.rootKey = seat.house.rootKeys[0].Name(), .wish = Encoding::LowerTimeFloor{WALL_START}},
                 DetailOf(ServiceDetail::IdentityContested));
    // Both switches stay in the store: they are what the contest is known by.
    Assert::IsTrue(seat.StoreHolds(NameOfEvent(prepared.event)) && seat.StoreHolds(NameOfEvent(record)));
    Assert::IsFalse(seat.Store().isBroken);
  }

  TEST_METHOD(ADeviceThatASwitchLeavesOutIsGivenNothingMore)
  {
    // The laptop's addition is left unnamed, as a forged device's would be. It read the counter until then.
    Seat seat(CENTER);
    seat.Start();
    const Hash256 laptop = seat.house.devices[LAPTOP].name;
    const auto readersOf = [&seat](const Encoding::EpochFound& _found)
    {
      std::set<Hash256> groups;
      const auto record = Encoding::ReadEpochRecord(seat.Store().epochs.at(_found.epoch));
      for (const Encoding::WrappedKey& wrap : record->readers)
      {
        groups.insert(wrap.keyGroup);
      }
      return groups;
    };
    const auto find = [&seat]
    {
      const auto answer = seat.machine.Ask(0, Encoding::FindEpoch{.object = seat.house.counter, .epoch = {}});
      Assert::IsTrue(answer.outcome == Outcome::Done, L"no epoch was found");
      return ResultOf<Encoding::EpochFound>(answer);
    };
    const Encoding::EpochFound first = find();
    Assert::IsTrue(readersOf(first).contains(Household::UnwrappingGroup(LAPTOP)));

    const Encoding::SwitchPrepared prepared = seat.Switch(WishFor({laptop}));
    Assert::IsTrue(prepared.devicesLost == std::vector{laptop});
    // A new epoch begins at the next write, and its key is not wrapped for the device that is gone.
    const Encoding::EpochFound second = find();
    Assert::IsTrue(second.epoch != first.epoch && second.key != first.key);
    Assert::IsFalse(readersOf(second).contains(Household::UnwrappingGroup(LAPTOP)));
    Assert::IsTrue(readersOf(second).contains(Household::UnwrappingGroup(CENTER)));
    // What its working key signed is admitted no more: its changes wait for a device that the log does not name.
    const auto judged = seat.machine.Ask(0, Encoding::AwaitDevice{.device = laptop});
    Assert::IsTrue(judged.outcome != Outcome::Done);
    Assert::IsFalse(seat.Store().isBroken);
  }

  TEST_METHOD(ADeviceWhoseAdditionIsVoidSaysSo)
  {
    // The laptop hears of a switch that does not name the event that added it.
    Seat center(CENTER);
    center.Start();
    const Hash256 laptop = center.house.devices[LAPTOP].name;
    const Encoding::SwitchPrepared prepared = center.Prepare(WishFor({laptop}));
    const Encoding::AskSubmitSwitch signedSwitch = center.Signed(prepared);

    Seat seat(LAPTOP);
    seat.Start();
    Assert::IsFalse(seat.machine.HasSaid("no longer a device of yours"));
    const auto taken = seat.machine.AskAsStore(0, Encoding::TakeKeyEvents{{signedSwitch.event}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(taken).verdicts == std::vector{RecordVerdict::Taken});
    seat.Store().events.push_back(signedSwitch.event);
    Assert::IsTrue(seat.machine.HasSaid("no longer a device of yours"));
    // It prepares nothing more, and whoever asks is told why. What it knows of the log it still shows.
    seat.Refuses(Encoding::AskPrepare{.rootKey = TestKey(NEW_ROOT_ONE).Name(), .wish = Encoding::LowerTimeFloor{WALL_START}},
                 DetailOf(ServiceDetail::DeviceNotYours));
    seat.Refuses(Encoding::AskSuspend{seat.house.devices[CENTER].name}, DetailOf(ServiceDetail::NobodySitsHere));
    Assert::IsFalse(seat.Knows(laptop));
    Assert::IsTrue(seat.Knows(seat.house.devices[CENTER].name));
    Assert::IsFalse(seat.machine.At(0).exitStatus.has_value());
  }

  // Attacks on 218ae3c: a switch and a device that is locked, or that a person unlocked (ADR-144).
  static void Unlock(Seat& _seat)
  {
    const auto answer = _seat.machine.Ask(
      0, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest({.desk = Encoding::OwnerDesk::Lock,
                                                           .body = *Encoding::WriteLockRequest(Encoding::AskUnlock{
                                                             .kind = Encoding::DeviceLockKind::StandIn, .typed = TypedOfTheTests()})})});
    Assert::IsTrue(answer.outcome == Outcome::Done);
    Assert::IsTrue(Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer)->outcome == Outcome::Done,
                   L"it did not unlock");
  }
  [[nodiscard]] static std::unique_ptr<Seat> UnlockedLaptop()
  {
    auto seat = std::make_unique<Seat>(LAPTOP);
    PutUnderLock(seat->Store(), LockSecretOfTheTests());
    seat->Start();
    Unlock(*seat);
    Assert::IsTrue(seat->machine.RunUntil([&seat] { return seat->Store().brokerValues.contains(Encoding::KEPT_STANDING_KEYS); }));
    return seat;
  }
  [[nodiscard]] static Encoding::AskSubmitSwitch SwitchWithout(std::size_t _device)
  {
    Seat center(CENTER);
    center.Start();
    return center.Signed(
      center.Prepare(WishFor(_device == CENTER ? std::vector<Hash256>{} : std::vector{center.house.devices[_device].name})));
  }
  static void LockedTakes(const Encoding::AskSubmitSwitch& _switch, bool _isVoid)
  {
    const auto seat = UnlockedLaptop();
    seat->machine.CutPower();
    seat->Start();
    Assert::IsTrue(seat->machine.RunUntil([&seat] { return seat->machine.HasSaid("It receives from your other devices meanwhile"); }),
                   L"it did not start as a locked device that receives");
    // Handed in at the locked device's own screen it is refused, and nothing is kept.
    const std::size_t held = seat->Store().events.size();
    seat->Refuses(_switch, DetailOf(ServiceDetail::DeviceLocked));
    seat->Refuses(Encoding::AskEvents{}, DetailOf(ServiceDetail::DeviceLocked));
    seat->Refuses(Encoding::AskSubmit{_switch.event}, DetailOf(ServiceDetail::RootKeyNotShown));
    Assert::AreEqual(held, seat->Store().events.size());

    const auto taken = seat->machine.AskAsStore(0, Encoding::TakeKeyEvents{{_switch.event}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(taken).verdicts == std::vector{RecordVerdict::Taken});
    seat->Store().events.push_back(_switch.event);
    seat->machine.Wait(Machine::MINUTE);
    Assert::IsFalse(seat->machine.At(0).exitStatus.has_value(), L"a locked device ended on a switch");
    Assert::IsTrue(seat->machine.HasSaid("no longer a device of yours") == _isVoid, L"what it said of itself is wrong");

    // It starts again locked from what the store holds, and opens.
    seat->machine.CutPower();
    seat->machine.Start();
    seat->machine.Wait(Machine::MINUTE);
    Assert::IsFalse(seat->machine.At(0).exitStatus.has_value(), L"it did not start after the switch");
    if (!_isVoid)
    {
      Unlock(*seat);
      seat->machine.Wait(Machine::MINUTE);
      Assert::IsTrue(seat->Knows(seat->house.devices[LAPTOP].name));
      Assert::IsFalse(seat->machine.At(0).exitStatus.has_value());
    }
    Assert::IsFalse(seat->Store().isBroken);
  }
  TEST_METHOD(ReviewALockedDeviceTakesASwitchThatNamesIt)
  {
    LockedTakes(SwitchWithout(CENTER), false);
  }
  TEST_METHOD(ReviewALockedDeviceTakesASwitchThatLeavesItOut)
  {
    LockedTakes(SwitchWithout(LAPTOP), true);
  }

  TEST_METHOD(ASwitchIsPreparedOnADeviceThatAForgeryMadeVoid)
  {
    // Whoever holds the second root key replaces the first and names nothing the first signed. The first added every
    // device, so each addition is void for good and no device is a device of yours.
    const TestKey forgers(66);
    Seat seat(CENTER);
    Encoding::KeyEvent event = seat.house.author->WithLists(
      {.restsOn = {},
       .hadSeen = {},
       .body = Encoding::ReplaceRootKey{.removedKey = seat.house.rootKeys[0].Name(), .addedKey = forgers.Group()}},
      seat.house.rootKeys[1].Name());
    event.hadSeen.clear();
    const Encoding::SignedRecord forged = seat.house.RootSigned(event, seat.house.rootKeys[1]);
    const Hash256 replacement = NameOfEvent(forged.record);
    seat.Start();
    const auto taken = seat.machine.AskAsStore(0, Encoding::TakeKeyEvents{{forged}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(taken).verdicts == std::vector{RecordVerdict::Taken});
    seat.Store().events.push_back(forged);
    Assert::IsTrue(seat.machine.HasSaid("no longer a device of yours"));
    Assert::IsFalse(seat.Knows(seat.house.devices[CENTER].name));
    Assert::IsTrue(std::ranges::contains(seat.Devices().rootKeys, forgers.Name()));
    seat.Refuses(Encoding::AskPrepare{.rootKey = seat.house.rootKeys[1].Name(), .wish = Encoding::LowerTimeFloor{WALL_START}},
                 DetailOf(ServiceDetail::DeviceNotYours));

    // The switch is the one event such a device still prepares, signed by the root key that the forgery replaced. It
    // ends the forger's key. The devices do not come back: what was void for good is not held any more.
    const Encoding::SwitchPrepared prepared = seat.Switch(WishFor({replacement}), 0);
    Assert::IsTrue(prepared.rootKeysEnded == Sorted({forgers.Name(), seat.house.rootKeys[1].Name()}));
    Assert::IsTrue(prepared.eventsVoided == std::vector{replacement});
    Assert::IsTrue(prepared.devicesLost.empty() && prepared.devicesBack.empty());
    Assert::IsTrue(seat.Devices().rootKeys == prepared.rootKeys);
    Assert::IsFalse(seat.Knows(seat.house.devices[CENTER].name));
    Assert::IsFalse(seat.StoreHolds(replacement));
    Assert::IsTrue(seat.StoreHolds(NameOfEvent(prepared.event)));
    seat.Refuses(Encoding::AskPrepare{.rootKey = TestKey(NEW_ROOT_ONE).Name(), .wish = Encoding::LowerTimeFloor{WALL_START}},
                 DetailOf(ServiceDetail::DeviceNotYours));
    Assert::IsFalse(seat.Store().isBroken);
  }

  TEST_METHOD(ThePowerFailsWhileASwitchIsTaken)
  {
    // After every third step the power fails: each is a place where it may, and a run of all takes three times as
    // long. What the store then holds is the log before the switch or the log with it, and a broker that starts from
    // it ends with the same events as one that was never interrupted.
    bool isOver = false;
    bool wasSeenBefore = false;
    bool wasSeenAfter = false;
    for (std::size_t stepCount = 0; !isOver; stepCount += 3)
    {
      Hash256 forged{};
      Seat seat(CENTER, [&forged](Household& _house) { forged = _house.AddRootEvent(ForgedDevice()); });
      seat.Start();
      const Encoding::SwitchPrepared prepared = seat.Prepare(WishFor({forged}));
      const Hash256 name = NameOfEvent(prepared.event);
      auto& asked = seat.machine.At(0).runtimeAsked;
      asked.clear();
      asked.push_back({.request = Encoding::OwnerAsks{Seat::Request(seat.Signed(prepared))}, .timeLeftNanoseconds = 20 * SECOND});
      for (std::size_t step = 0; step < stepCount; ++step)
      {
        static_cast<void>(seat.machine.Simulation().Step());
      }
      // Run to the end, the switch is answered and the store has dropped the forged event.
      const bool wasAnswered = asked.front().end.index() != 0;
      isOver = wasAnswered && !seat.StoreHolds(forged);
      seat.machine.CutPower();
      asked.clear();
      const bool isKept = seat.StoreHolds(name);
      Assert::IsTrue(!wasAnswered || isKept, L"the switch was answered and is not in the store");
      Assert::IsTrue(isKept || seat.StoreHolds(forged), L"the forged event was dropped before the switch was kept");
      wasSeenBefore = wasSeenBefore || !isKept;
      wasSeenAfter = wasSeenAfter || isKept;

      seat.Start();
      static_cast<void>(seat.machine.RunUntil([] { return false; }, SECOND));
      const Encoding::DevicesKnown known = seat.Devices();
      if (isKept)
      {
        Assert::IsFalse(seat.Knows(forged), L"the switch is kept and the forged device is still yours");
        Assert::IsTrue(known.rootKeys == prepared.rootKeys);
        Assert::IsFalse(seat.StoreHolds(forged), L"the store still holds what the switch voided");
      }
      else
      {
        Assert::IsTrue(seat.Knows(forged));
        Assert::IsTrue(known.rootKeys == Sorted({seat.house.rootKeys[0].Name(), seat.house.rootKeys[1].Name()}));
        // The same switch is handed in again, and is taken.
        Assert::IsTrue(seat.Done<Encoding::EventSubmitted>(seat.Signed(prepared)).counts);
        Assert::IsFalse(seat.Knows(forged));
      }
      Assert::IsFalse(known.isContested);
      Assert::IsFalse(seat.Store().isBroken);
    }
    Assert::IsTrue(wasSeenBefore && wasSeenAfter, L"the power never failed on one side of the commit");
  }
};

TEST_CLASS(AcceptedAlgorithmsTests)
{
public:
  TEST_METHOD(ARootKeyStatesTheAlgorithmsThroughTheDoor)
  {
    Seat seat(CENTER);
    seat.Start();
    const Hash256 rootKey = seat.house.rootKeys[0].Name();
    const std::uint32_t signing = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519);
    const std::uint32_t hashBased = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::SlhDsaSha2Small128);
    const Encoding::SetAlgorithms wider{.algorithms = {.signing = {signing, hashBased}, .wrapping = {Household::WRAPPING}}};
    const auto prepared = seat.Done<Encoding::EventPrepared>(Encoding::AskPrepare{.rootKey = rootKey, .wish = wider});
    Assert::IsTrue(std::get<Encoding::SetAlgorithms>(Encoding::ReadKeyEvent(prepared.event)->body) == wider);
    const auto submitted = seat.Done<Encoding::EventSubmitted>(
      Encoding::AskSubmit{{.record = prepared.event, .signatures = seat.house.rootKeys[0].Sign(NameOfEvent(prepared.event))}});
    Assert::IsTrue(submitted.verdict == RecordVerdict::Taken && submitted.counts);
    // The device still signs: its working key's algorithm is in the list.
    Assert::IsTrue(seat.machine.Ask(0, Encoding::FindEpoch{.object = seat.house.counter, .epoch = {}}).outcome == Outcome::Done);
    Assert::IsFalse(seat.machine.HasSaid("no longer accept"));
    Assert::IsFalse(seat.Store().isBroken);
  }

  TEST_METHOD(AListThatLocksOutThisDeviceOrARootKeyIsNotPrepared)
  {
    Seat seat(CENTER);
    seat.Start();
    const Hash256 rootKey = seat.house.rootKeys[0].Name();
    const std::uint32_t signing = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519);
    const std::uint32_t hashBased = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::SlhDsaSha2Small128);
    // Without the algorithm of this device's working key, which is also that of both root keys.
    seat.Refuses(Encoding::AskPrepare{.rootKey = rootKey,
                                      .wish = Encoding::SetAlgorithms{{.signing = {hashBased}, .wrapping = {Household::WRAPPING}}}},
                 DetailOf(ServiceDetail::AlgorithmsLockOut));
    // Without the way keys are wrapped for this device.
    seat.Refuses(Encoding::AskPrepare{.rootKey = rootKey, .wish = Encoding::SetAlgorithms{{.signing = {signing}, .wrapping = {}}}},
                 DetailOf(ServiceDetail::AlgorithmsLockOut));
    seat.Refuses(Encoding::AskPrepare{.rootKey = rootKey, .wish = Encoding::SetAlgorithms{{.signing = {signing}, .wrapping = {7}}}},
                 DetailOf(ServiceDetail::AlgorithmsLockOut));
    // And no list is prepared for a key that is no root key.
    seat.Refuses(Encoding::AskPrepare{.rootKey = TestKey(99).Name(),
                                      .wish = Encoding::SetAlgorithms{{.signing = {signing}, .wrapping = {Household::WRAPPING}}}},
                 DetailOf(Detail::CapabilityInvalid));
  }

  /// The other order than ADR-079 has: the list stands already, and the root key that comes is of none of its algorithms.
  /// It would count as a root key, and nothing it approves would, nor would a storage node take its permit.
  TEST_METHOD(ReviewARootKeyThatTheListLeavesOutTakesNoPlace)
  {
    Seat seat(CENTER);
    seat.Start();
    const Encoding::KeyGroup hashBased{
      .keys = {{.algorithm = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::SlhDsaSha2Small128), .bytes = Bytes(32, 7)}}};
    seat.Refuses(Encoding::AskPrepare{.rootKey = seat.house.rootKeys[1].Name(),
                                      .wish = Encoding::ReplaceRootKey{.removedKey = seat.house.rootKeys[0].Name(), .addedKey = hashBased}},
                 DetailOf(ServiceDetail::AlgorithmsLockOut));
  }

  TEST_METHOD(ADeviceThatKnowsOnlyAWithdrawnAlgorithmSaysSoAndSignsNothingThatCounts)
  {
    // A list made elsewhere, by a device that has another algorithm, reaches a device that has only the old one.
    Seat seat(LAPTOP);
    const std::uint32_t hashBased = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::SlhDsaSha2Small128);
    const Encoding::SignedRecord list =
      seat.house.RootEvent(Encoding::SetAlgorithms{{.signing = {hashBased}, .wrapping = {Household::WRAPPING}}});
    seat.Start();
    const auto taken = seat.machine.AskAsStore(0, Encoding::TakeKeyEvents{{list}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(taken).verdicts == std::vector{RecordVerdict::Taken});
    seat.Store().events.push_back(list);
    Assert::IsTrue(seat.machine.HasSaid("no longer accept"));
    // It is still a device of yours, and a root key can put the algorithm back from another device.
    Assert::IsTrue(seat.Knows(seat.house.devices[LAPTOP].name));
    Assert::IsFalse(seat.machine.At(0).exitStatus.has_value());
  }
};

} // namespace Neuron::BrokerCoreTests
