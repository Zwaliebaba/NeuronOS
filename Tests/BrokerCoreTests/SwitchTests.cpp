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
#include "Encoding/KeyEventShelf.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/LockDesk.h"
#include "Encoding/DeviceKeys.h"
#include "Tests/BrokerCoreTests/UnderLock.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/Machine.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <initializer_list>
#include <memory>
#include <set>
#include <string>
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

  /// Two brokers of the household on one network. The desk's questions go to the first.
  Seat(std::size_t _self, std::size_t _other)
    : house(Prepared({})),
      machine(house, {_self, _other})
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
  TEST_METHOD(ReviewASwitchCanStillBePreparedAfterAForgeryAndALock)
  {
    // The forgery of ASwitchIsPreparedOnADeviceThatAForgeryMadeVoid reaches a device that a person unlocked. Nobody is at
    // it for a quarter of an hour, or it is locked when the forgery comes. Its person unlocks it to make the switch.
    const auto seat = UnlockedLaptop();
    const TestKey forgers(66);
    Encoding::KeyEvent event = seat->house.author->WithLists(
      {.restsOn = {},
       .hadSeen = {},
       .body = Encoding::ReplaceRootKey{.removedKey = seat->house.rootKeys[0].Name(), .addedKey = forgers.Group()}},
      seat->house.rootKeys[1].Name());
    event.hadSeen.clear();
    const Encoding::SignedRecord forged = seat->house.RootSigned(event, seat->house.rootKeys[1]);
    static_cast<void>(seat->machine.AskAsStore(0, Encoding::TakeKeyEvents{{forged}}));
    seat->Store().events.push_back(forged);
    // The broker keeps the additions that the forgery made void before it says so (ADR-148), which takes a turn.
    Assert::IsTrue(seat->machine.RunUntil([&seat] { return seat->machine.HasSaid("no longer a device of yours"); }));
    Assert::IsTrue(seat->Prepare(WishFor({NameOfEvent(forged.record)})).rootKeysEnded.size() == 2,
                   L"until it locks, it prepares the switch");

    Assert::IsTrue(seat->machine.RunUntil([&seat] { return seat->machine.At(0).exitStatus.has_value(); }, 16 * Machine::MINUTE));
    Assert::IsTrue(seat->machine.At(0).exitStatus == BrokerCore::EXIT_LOCKED);
    seat->machine.Start();
    seat->machine.Wait(Machine::MINUTE);
    Unlock(*seat);
    seat->machine.Wait(Machine::MINUTE);
    Assert::IsFalse(seat->machine.HasSaid("can't start"), L"the right secret opens it, and it can't start: no switch can be made here");
    Assert::IsTrue(seat->Prepare(WishFor({NameOfEvent(forged.record)})).rootKeysEnded.size() == 2);
  }

  /// The forgery that leaves no device of yours, while this one is locked and hears of it from its store. It may be
  /// started again before its person comes. They unlock it, and the switch they make there has to bring everything back.
  static void SwitchAfterAForgeryWhileLocked(bool _isStartedAgain)
  {
    const auto seat = UnlockedLaptop();
    seat->machine.CutPower();
    seat->Start();
    Assert::IsTrue(seat->machine.RunUntil([&seat] { return seat->machine.HasSaid("It receives from your other devices meanwhile"); }),
                   L"it did not start as a locked device that receives");
    const TestKey forgers(66);
    const Forgery forgery = Forge(*seat, forgers);
    Take(*seat, forgery.record);
    seat->machine.Wait(Machine::MINUTE);
    Assert::IsFalse(seat->machine.At(0).exitStatus.has_value(), L"a locked device ended on a forgery");
    if (_isStartedAgain)
    {
      seat->machine.CutPower();
      seat->machine.Start();
      seat->machine.Wait(Machine::MINUTE);
      Assert::IsFalse(seat->machine.At(0).exitStatus.has_value(), L"it did not start locked after the forgery");
    }
    Unlock(*seat);
    seat->machine.Wait(Machine::MINUTE);
    Assert::IsFalse(seat->machine.HasSaid("can't start"), L"the right secret opens it, and it can't start");
    const Encoding::SwitchPrepared prepared = seat->Switch(WishFor({forgery.name}));
    Assert::IsTrue(prepared.devicesLost.empty());
    Assert::IsTrue(prepared.devicesBack == forgery.devices, L"the switch does not bring every device back");
    for (const Hash256& device : forgery.devices)
    {
      Assert::IsTrue(seat->Knows(device));
    }
    // It locks as before, and opens again as a device of yours.
    Assert::IsTrue(seat->machine.RunUntil([&seat] { return seat->machine.At(0).exitStatus.has_value(); }, 16 * Machine::MINUTE),
                   L"after the switch it locks no more");
    Assert::IsTrue(seat->machine.At(0).exitStatus == BrokerCore::EXIT_LOCKED);
    seat->machine.At(0).exitStatus.reset();
    seat->machine.Start();
    seat->machine.Wait(Machine::MINUTE);
    Unlock(*seat);
    seat->machine.Wait(Machine::MINUTE);
    Assert::IsFalse(seat->machine.At(0).exitStatus.has_value(), L"it ended after it was unlocked again");
    Assert::IsTrue(seat->Knows(seat->house.devices[LAPTOP].name), L"it is no device of yours after it was unlocked again");
    Assert::IsFalse(seat->Store().isBroken, L"the store was asked something that a real one refuses");
  }
  TEST_METHOD(ReviewAForgeryThatComesWhileLockedStillLeavesASwitch)
  {
    SwitchAfterAForgeryWhileLocked(false);
  }
  TEST_METHOD(ReviewAForgeryThatComesWhileLockedStillLeavesASwitchAfterAStart)
  {
    SwitchAfterAForgeryWhileLocked(true);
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
    // ends the forger's key. The additions are no longer in the log, and the broker kept them: the switch names them,
    // and every device is the device it was (ADR-148).
    std::vector<Hash256> devices;
    for (const auto& device : seat.house.devices)
    {
      devices.push_back(device.name);
      Assert::IsFalse(seat.StoreHolds(device.name));
    }
    const Encoding::SwitchPrepared prepared = seat.Switch(WishFor({replacement}), 0);
    Assert::IsTrue(prepared.rootKeysEnded == Sorted({forgers.Name(), seat.house.rootKeys[1].Name()}));
    Assert::IsTrue(prepared.eventsVoided == std::vector{replacement});
    Assert::IsTrue(prepared.devicesLost.empty());
    Assert::IsTrue(prepared.devicesBack == Sorted(devices));
    Assert::IsTrue(seat.Devices().rootKeys == prepared.rootKeys);
    Assert::IsFalse(seat.StoreHolds(replacement));
    Assert::IsTrue(seat.StoreHolds(NameOfEvent(prepared.event)));
    for (const Hash256& device : devices)
    {
      Assert::IsTrue(seat.Knows(device));
      Assert::IsTrue(seat.StoreHolds(device), L"the store holds the addition again, so that a start finds it");
    }
    // Nothing is left on the shelf, and the store was told so.
    Assert::IsFalse(seat.Store().brokerValues.contains(Encoding::KeptShelfName(seat.house.rootKeys[0].Name())));
    Assert::IsFalse(seat.Store().isBroken);
  }

  /// The devices' additions as a forged replacement of the root key that signed them leaves them: out of the log.
  struct Forgery
  {
    Encoding::SignedRecord record;
    Hash256 name{};
    std::vector<Hash256> devices;
  };
  [[nodiscard]] static Forgery Forge(Seat& _seat, const TestKey& _forgers)
  {
    Encoding::KeyEvent event = _seat.house.author->WithLists(
      {.restsOn = {},
       .hadSeen = {},
       .body = Encoding::ReplaceRootKey{.removedKey = _seat.house.rootKeys[0].Name(), .addedKey = _forgers.Group()}},
      _seat.house.rootKeys[1].Name());
    event.hadSeen.clear();
    Forgery forgery{.record = _seat.house.RootSigned(event, _seat.house.rootKeys[1]), .name = {}, .devices = {}};
    forgery.name = NameOfEvent(forgery.record.record);
    for (const auto& device : _seat.house.devices)
    {
      forgery.devices.push_back(device.name);
    }
    forgery.devices = Sorted(std::move(forgery.devices));
    return forgery;
  }
  static void Take(Seat& _seat, const Encoding::SignedRecord& _event)
  {
    const auto taken = _seat.machine.AskAsStore(0, Encoding::TakeKeyEvents{{_event}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(taken).verdicts == std::vector{RecordVerdict::Taken});
    _seat.Store().events.push_back(_event);
    static_cast<void>(_seat.machine.RunUntil([] { return false; }, SECOND));
  }
  [[nodiscard]] static std::size_t ShelvedCount(Seat& _seat, std::size_t _rootKey)
  {
    const auto kept = _seat.Store().brokerValues.find(Encoding::KeptShelfName(_seat.house.rootKeys[_rootKey].Name()));
    if (kept == _seat.Store().brokerValues.end())
    {
      return 0;
    }
    const auto shelf = Encoding::ReadKeyEventShelf(kept->second);
    Assert::IsTrue(shelf.has_value(), L"what the store keeps of the shelf can't be read");
    return shelf->events.size();
  }

  TEST_METHOD(WhatAForgeryTookAwayIsKeptBeforeTheStoreDropsItAndOutlivesAStart)
  {
    Seat seat(CENTER);
    const Forgery forgery = Forge(seat, TestKey(66));
    seat.Start();
    Take(seat, forgery.record);
    // The store no longer holds the additions, and holds what the broker kept of them, under the name of the key that
    // signed them. The forger's key signed none of it and has nothing kept.
    for (const Hash256& device : forgery.devices)
    {
      Assert::IsFalse(seat.StoreHolds(device));
    }
    Assert::AreEqual(forgery.devices.size(), ShelvedCount(seat, 0));
    Assert::AreEqual(std::size_t{0}, ShelvedCount(seat, 1));
    Assert::IsFalse(seat.Store().brokerValues.contains(Encoding::KeptShelfName(TestKey(66).Name())));

    // A start reads it again, and the switch brings every device back.
    seat.machine.At(0).isStopAsked = true;
    Assert::IsTrue(seat.machine.RunUntil([&seat] { return seat.machine.At(0).exitStatus.has_value(); }));
    seat.machine.At(0).isStopAsked = false;
    seat.machine.At(0).isRestartAsked = true;
    Assert::IsTrue(seat.machine.RunUntil([&seat] { return !seat.machine.At(0).isRestartAsked; }));
    static_cast<void>(seat.machine.RunUntil([] { return false; }, 5 * SECOND));
    Assert::IsFalse(seat.Knows(seat.house.devices[CENTER].name));
    Assert::AreEqual(forgery.devices.size(), ShelvedCount(seat, 0));
    const Encoding::SwitchPrepared prepared = seat.Switch(WishFor({forgery.name}), 0);
    Assert::IsTrue(prepared.devicesBack == forgery.devices);
    for (const Hash256& device : forgery.devices)
    {
      Assert::IsTrue(seat.Knows(device) && seat.StoreHolds(device));
    }
    Assert::AreEqual(std::size_t{0}, ShelvedCount(seat, 0));
    Assert::IsFalse(seat.Store().isBroken);
  }

  TEST_METHOD(WhatTheForgerSignsNextEmptiesNothingThatWasKept)
  {
    // The forger's key is a root key now. It replaces the other root key too, and that event counts. Nothing it signs
    // takes from what is kept under the key that signed the additions.
    const TestKey forgers(66);
    Seat seat(CENTER);
    const Forgery forgery = Forge(seat, forgers);
    Encoding::KeyEvent next = *Encoding::ReadKeyEvent(forgery.record.record);
    next.restsOn.push_back(forgery.name);
    next.restsOn = Sorted(std::move(next.restsOn));
    next.body = Encoding::ReplaceRootKey{.removedKey = seat.house.rootKeys[1].Name(), .addedKey = TestKey(67).Group()};
    const Encoding::SignedRecord second = seat.house.RootSigned(next, forgers);
    seat.Start();
    Take(seat, forgery.record);
    Take(seat, second);
    Assert::IsTrue(std::ranges::contains(seat.Devices().rootKeys, TestKey(67).Name()), L"the forger's second event does not count");
    Assert::AreEqual(forgery.devices.size(), ShelvedCount(seat, 0));

    const Encoding::SwitchPrepared prepared = seat.Switch(WishFor({forgery.name, NameOfEvent(second.record)}), 0);
    Assert::IsTrue(prepared.devicesBack == forgery.devices);
    Assert::IsTrue(seat.Knows(seat.house.devices[CENTER].name));
    Assert::IsFalse(std::ranges::contains(seat.Devices().rootKeys, forgers.Name()));
    Assert::IsFalse(std::ranges::contains(seat.Devices().rootKeys, TestKey(67).Name()));
    Assert::IsFalse(seat.Store().isBroken);
  }

  TEST_METHOD(ASwitchThatLeavesAnAdditionOutOnPurposeDoesNotBringItBackLater)
  {
    // What the person said is not theirs stays out: a later switch does not name it from what was kept.
    Seat seat(CENTER);
    seat.Start();
    const Hash256 edge = seat.house.devices[EDGE].name;
    const Encoding::SwitchPrepared first = seat.Switch(WishFor({edge}), 0);
    Assert::IsTrue(first.devicesLost == std::vector{edge});
    Assert::IsFalse(seat.Knows(edge));
    const Encoding::SwitchPrepared preview = seat.Done<Encoding::SwitchPrepared>(
      Encoding::AskPrepare{.rootKey = TestKey(NEW_ROOT_ONE).Name(),
                           .wish = Encoding::SwitchWish{.fallbackKey = TestKey(NEXT_FALLBACK).Group(),
                                                        .rootKeys = ByName({TestKey(NEW_ROOT_ONE).Group(), TestKey(NEW_ROOT_TWO).Group()}),
                                                        .nextFallbackCommitment = TestKey(FALLBACK).Name(),
                                                        .notYours = {}}});
    Assert::IsTrue(preview.devicesBack.empty(), L"a device that was left out on purpose would come back");
  }

  TEST_METHOD(TheSwitchIsHandedToADeviceThatTheForgeryMadeVoidToo)
  {
    // Both devices hear the forgery, and each is void in its own log: neither dials the other, nor answers.
    Seat seat(CENTER, EDGE);
    const Forgery forgery = Forge(seat, TestKey(66));
    seat.machine.Start();
    const auto readyCount = [&seat]
    {
      return std::ranges::count_if(seat.machine.Simulation().ConsoleLines(),
                                   [](const SimulatedPlatform::ConsoleLine& _line) { return _line.text.contains("is ready"); });
    };
    Assert::IsTrue(seat.machine.RunUntil([&readyCount] { return readyCount() == 2; }), L"the brokers did not start");
    for (const std::size_t place : {std::size_t{0}, std::size_t{1}})
    {
      const auto taken = seat.machine.AskAsStore(place, Encoding::TakeKeyEvents{{forgery.record}});
      Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(taken).verdicts == std::vector{RecordVerdict::Taken});
      seat.machine.At(place).store.events.push_back(forgery.record);
    }
    static_cast<void>(seat.machine.RunUntil([] { return false; }, 5 * SECOND));
    StoreStandIn& edge = seat.machine.At(1).store;
    const auto edgeHolds = [&edge](const Hash256& _event)
    {
      return std::ranges::any_of(edge.events,
                                 [&_event](const Encoding::SignedRecord& _held) { return NameOfEvent(_held.record) == _event; });
    };
    const Hash256 edgeName = seat.house.devices[EDGE].name;
    Assert::IsFalse(edgeHolds(edgeName));

    // The switch is made at the center. It brings the edge back there, and the center hands the switch to the edge,
    // which takes it from a machine that it kept the addition of. Its own addition comes back from its own shelf.
    const Encoding::SwitchPrepared prepared = seat.Switch(WishFor({forgery.name}), 0);
    const Hash256 change = NameOfEvent(prepared.event);
    Assert::IsTrue(seat.Knows(edgeName));
    Assert::IsTrue(seat.machine.RunUntil([&] { return edgeHolds(change) && edgeHolds(edgeName); }, 5 * Machine::MINUTE),
                   L"the switch did not reach the device that it brought back");
    Assert::IsFalse(edge.isBroken || seat.Store().isBroken);
    Assert::IsFalse(seat.machine.At(0).exitStatus.has_value() || seat.machine.At(1).exitStatus.has_value());
  }

  TEST_METHOD(ADeviceOfYoursLetsNobodyInAsTheKindThatHandsOverASwitch)
  {
    // The kind is for a device that is void. A device of yours has no peer of it, whatever is on its shelf: here the
    // edge's addition, which a switch left out on purpose.
    Seat seat(CENTER, EDGE);
    seat.machine.Start();
    static_cast<void>(seat.machine.RunUntil([] { return false; }, 5 * SECOND));
    const Hash256 edge = seat.house.devices[EDGE].name;
    const Encoding::SwitchPrepared prepared = seat.Switch(WishFor({edge}), 0);
    Assert::IsTrue(prepared.devicesLost == std::vector{edge});
    static_cast<void>(seat.machine.RunUntil([] { return false; }, 3 * Machine::MINUTE));
    // The edge, which is void in the center's log, reached nothing at the center, and holds nothing of the switch.
    Assert::IsFalse(seat.Knows(edge));
    Assert::IsTrue(seat.machine.At(0).store.syncsServed.empty() || !seat.Knows(edge));
    const StoreStandIn& edgeStore = seat.machine.At(1).store;
    Assert::IsFalse(std::ranges::any_of(edgeStore.events, [&prepared](const Encoding::SignedRecord& _held)
                                        { return NameOfEvent(_held.record) == NameOfEvent(prepared.event); }),
                    L"a device that a switch left out on purpose was handed the switch");
    Assert::IsFalse(seat.Store().isBroken || edgeStore.isBroken);
  }

  // ── Review of ADR-148 (2026-12-26). Each test says what should hold. ──

  [[nodiscard]] static Encoding::SignedRecord RecordOf(const Seat& _seat, const Hash256& _event)
  {
    const auto found = std::ranges::find_if(_seat.house.events,
                                            [&_event](const Encoding::SignedRecord& _held) { return NameOfEvent(_held.record) == _event; });
    Assert::IsTrue(found != _seat.house.events.end());
    return *found;
  }
  /// Hands events to the broker as its store does after a round, whatever it makes of them.
  static std::vector<RecordVerdict> Offer(Seat& _seat, const std::vector<Encoding::SignedRecord>& _events)
  {
    const auto taken = _seat.machine.AskAsStore(0, Encoding::TakeKeyEvents{_events});
    const std::vector<RecordVerdict> verdicts = ResultOf<Encoding::KeyEventsTaken>(taken).verdicts;
    for (std::size_t index = 0; index < _events.size(); ++index)
    {
      if (verdicts[index] == RecordVerdict::Taken)
      {
        _seat.Store().events.push_back(_events[index]);
      }
    }
    static_cast<void>(_seat.machine.RunUntil([] { return false; }, SECOND));
    return verdicts;
  }

  TEST_METHOD(ReviewADeviceTheForgerAddedAndVoidedDoesNotComeBackWithTheSwitch)
  {
    // The forger holds the second root key. They add a device with it, which rests on the inception alone. Then they
    // replace the first root key, and with the key they gained replace the second without naming their own device: it
    // is void, it counted here, and so it is kept. The owner leaves both replacements unnamed. Nothing they can say
    // keeps the forger's device out, because it is not in the log to be pointed at.
    const TestKey forgers(66);
    Hash256 forged{};
    Seat seat(CENTER, [&forged](Household& _house) { forged = _house.AddRootEvent(ForgedDevice(), 1); });
    const Forgery forgery = Forge(seat, forgers);
    Encoding::KeyEvent next = *Encoding::ReadKeyEvent(forgery.record.record);
    next.restsOn.push_back(forgery.name);
    next.restsOn = Sorted(std::move(next.restsOn));
    next.body = Encoding::ReplaceRootKey{.removedKey = seat.house.rootKeys[1].Name(), .addedKey = TestKey(67).Group()};
    const Encoding::SignedRecord second = seat.house.RootSigned(next, forgers);
    seat.Start();
    Assert::IsTrue(seat.Knows(forged));
    Take(seat, forgery.record);
    Take(seat, second);
    Assert::IsFalse(seat.Knows(forged));
    Assert::AreEqual(std::size_t{1}, ShelvedCount(seat, 1), L"the forger's device is not kept: the test is wrong");
    // It is among the events that the person is shown to choose from, as one that counts for nothing. Nothing in the
    // log tells it from an addition of the owner's with the same key, so a switch that does not say otherwise would
    // bring it back, and its preview says so.
    const Encoding::EventsKnown listed = seat.Done<Encoding::EventsKnown>(Encoding::AskEvents{});
    const auto shown = std::ranges::find(listed.events, forged, &Encoding::KnownEvent::event);
    Assert::IsTrue(shown != listed.events.end() && !shown->counts, L"what was kept is not shown to choose from");
    Assert::IsTrue(std::ranges::is_sorted(listed.events, {}, &Encoding::KnownEvent::event));
    const Encoding::SwitchPrepared unsaid = seat.Prepare(WishFor({forgery.name, NameOfEvent(second.record)}), 0);
    Assert::IsTrue(std::ranges::contains(unsaid.devicesBack, forged), L"the preview hides a device that would come back");

    // The person says that it is not theirs, and it stays out. The owner's devices come back.
    const Encoding::SwitchPrepared prepared = seat.Switch(WishFor({forgery.name, NameOfEvent(second.record), forged}), 0);
    Assert::IsFalse(std::ranges::contains(prepared.devicesBack, forged), L"the switch names the forger's device");
    Assert::IsTrue(prepared.devicesBack == forgery.devices);
    Assert::IsFalse(seat.Knows(forged), L"the forger's device is a device of yours again");
    Assert::IsTrue(seat.Knows(seat.house.devices[CENTER].name));
  }

  TEST_METHOD(ReviewAnAdditionThatIsOfferedAgainBesideANewReplacementStaysKept)
  {
    // After the forgery the additions are kept. Whoever syncs with this device offers one of them again, as the owner
    // signed it, together with any new replacement of a root key. The addition is void as before.
    Seat seat(CENTER);
    const Forgery forgery = Forge(seat, TestKey(66));
    Encoding::KeyEvent other = *Encoding::ReadKeyEvent(forgery.record.record);
    other.body = Encoding::ReplaceRootKey{.removedKey = seat.house.rootKeys[0].Name(), .addedKey = TestKey(68).Group()};
    const Encoding::SignedRecord rival = seat.house.RootSigned(other, seat.house.rootKeys[1]);
    seat.Start();
    Take(seat, forgery.record);
    Assert::AreEqual(forgery.devices.size(), ShelvedCount(seat, 0));

    const Hash256 laptop = seat.house.devices[LAPTOP].name;
    static_cast<void>(Offer(seat, {RecordOf(seat, laptop), rival}));
    Assert::IsFalse(seat.Knows(laptop));
    Assert::AreEqual(forgery.devices.size(), ShelvedCount(seat, 0), L"an addition is neither in the log nor kept");
  }

  TEST_METHOD(ReviewAnAdditionIsNotMovedToTheRoomOfTheForgersKey)
  {
    // An event does not say who signed it: its signatures lie beside it. The forger signs the owner's addition with
    // the root key they hold, and the log takes it as that key's. When it is void again it is kept in the forger's
    // room, where the forger decides what makes way.
    const TestKey forgers(66);
    Seat seat(CENTER);
    const Forgery forgery = Forge(seat, forgers);
    Encoding::KeyEvent next = *Encoding::ReadKeyEvent(forgery.record.record);
    next.restsOn.push_back(forgery.name);
    next.restsOn = Sorted(std::move(next.restsOn));
    next.body = Encoding::ReplaceRootKey{.removedKey = seat.house.rootKeys[1].Name(), .addedKey = TestKey(67).Group()};
    const Encoding::SignedRecord second = seat.house.RootSigned(next, forgers);
    seat.Start();
    Take(seat, forgery.record);
    const Hash256 laptop = seat.house.devices[LAPTOP].name;
    Encoding::SignedRecord resigned = RecordOf(seat, laptop);
    resigned.signatures = seat.house.rootKeys[1].Sign(laptop);
    const std::vector<RecordVerdict> verdicts = Offer(seat, {resigned});
    Logger::WriteMessage(verdicts.front() == RecordVerdict::Taken ? L"the addition is taken under the other root key's signature"
                                                                  : L"the addition is not taken under the other root key's signature");
    Logger::WriteMessage(seat.Knows(laptop) ? L"and it counts" : L"and it does not count");
    static_cast<void>(Offer(seat, {second}));
    const std::size_t owners = ShelvedCount(seat, 0);
    const std::size_t theirs = ShelvedCount(seat, 1);
    Logger::WriteMessage(theirs == 1 ? L"it is kept under the key that the forger holds" : L"it is not kept under the forger's key");
    Assert::AreEqual(forgery.devices.size(), owners, L"the room of the key that signed the additions lost one");
    Assert::AreEqual(std::size_t{0}, theirs, L"the room of the key that the forger holds gained one");
  }

  /// A household whose first root key was replaced by the second, years ago, and the new key added a device. The forger
  /// holds the second root key, and signs another replacement of the old first key that does not name the owner's and
  /// has the lower hash: the owner's replacement is void, and with it all that the new key signed.
  struct Usurped
  {
    TestKey newKey{40};
    Hash256 replacement{};
    Hash256 added{};
    Encoding::SignedRecord rival;
  };
  [[nodiscard]] static std::function<void(Household&)> Usurp(Usurped& _outUsurped)
  {
    return [&_outUsurped](Household& _house)
    {
      _outUsurped.replacement =
        _house.AddRootEvent(Encoding::ReplaceRootKey{.removedKey = _house.rootKeys[0].Name(), .addedKey = _outUsurped.newKey.Group()}, 1);
      const Encoding::SignedRecord owners = _house.events.back();
      _outUsurped.added = AddSignedBy(_house, _outUsurped.newKey, ForgedDevice());
      Encoding::KeyEvent rival = *Encoding::ReadKeyEvent(owners.record);
      for (std::uint8_t key = 100; key < 250; ++key)
      {
        rival.body = Encoding::ReplaceRootKey{.removedKey = _house.rootKeys[0].Name(), .addedKey = TestKey(key).Group()};
        _outUsurped.rival = _house.RootSigned(rival, _house.rootKeys[1]);
        if (NameOfEvent(_outUsurped.rival.record) < _outUsurped.replacement)
        {
          return;
        }
      }
      Assert::Fail(L"no rival with a lower hash");
    };
  }

  TEST_METHOD(AReplacementOfAKeyThatIsNoRootKeyAnyMoreIsNotPrepared)
  {
    // The second root key was replaced. Another replacement of it would take the first one's place whenever its hash
    // is lower, and what the new key signed would go with it (ADR-151). So this device writes none.
    Seat seat(CENTER);
    const TestKey newKey(66);
    const Hash256 replaced = seat.house.rootKeys[1].Name();
    const Hash256 other = seat.house.rootKeys[0].Name();
    const Encoding::KeyEvent event = seat.house.author->WithLists(
      {.restsOn = {}, .hadSeen = {}, .body = Encoding::ReplaceRootKey{.removedKey = replaced, .addedKey = newKey.Group()}}, other);
    const Encoding::SignedRecord first = seat.house.RootSigned(event, seat.house.rootKeys[0]);
    seat.Start();
    Take(seat, first);
    seat.Refuses(
      Encoding::AskPrepare{.rootKey = other, .wish = Encoding::ReplaceRootKey{.removedKey = replaced, .addedKey = TestKey(67).Group()}},
      DetailOf(ServiceDetail::KeyIsNoRootKey));
    // Nor one of a key that never was a root key.
    seat.Refuses(Encoding::AskPrepare{.rootKey = other,
                                      .wish = Encoding::ReplaceRootKey{.removedKey = TestKey(99).Name(), .addedKey = TestKey(67).Group()}},
                 DetailOf(ServiceDetail::KeyIsNoRootKey));
    // The keys that are root keys now are replaced as before: the other one, and the one that the replacement brought in.
    const auto prepares = [&seat](const Hash256& _signer, const Hash256& _removed)
    {
      return seat
        .Ask(Encoding::AskPrepare{.rootKey = _signer,
                                  .wish = Encoding::ReplaceRootKey{.removedKey = _removed, .addedKey = TestKey(67).Group()}})
        .detail;
    };
    Assert::AreEqual(std::uint32_t{0}, prepares(newKey.Name(), other));
    Assert::AreEqual(std::uint32_t{0}, prepares(other, newKey.Name()));
  }

  TEST_METHOD(AReplacementThatWasPreparedBeforeItsKeyWasReplacedIsNotTakenAtTheDesk)
  {
    // The desk prepared a replacement of the second root key, and before it is signed and handed in another
    // replacement of that key arrives. The prepared one would stand against it, so the desk does not take it.
    Seat seat(CENTER);
    const Hash256 replaced = seat.house.rootKeys[1].Name();
    const Hash256 other = seat.house.rootKeys[0].Name();
    const Encoding::KeyEvent event = seat.house.author->WithLists(
      {.restsOn = {}, .hadSeen = {}, .body = Encoding::ReplaceRootKey{.removedKey = replaced, .addedKey = TestKey(66).Group()}}, other);
    const Encoding::SignedRecord first = seat.house.RootSigned(event, seat.house.rootKeys[0]);
    seat.Start();
    const auto prepared = seat.Done<Encoding::EventPrepared>(
      Encoding::AskPrepare{.rootKey = other, .wish = Encoding::ReplaceRootKey{.removedKey = replaced, .addedKey = TestKey(67).Group()}});
    Take(seat, first);
    seat.Refuses(Encoding::AskSubmit{{.record = prepared.event, .signatures = seat.house.rootKeys[0].Sign(NameOfEvent(prepared.event))}},
                 DetailOf(ServiceDetail::KeyIsNoRootKey));
    Assert::IsFalse(seat.StoreHolds(NameOfEvent(prepared.event)), L"the late replacement is in the log");
    // The one that replaced the key is taken when it is handed in again.
    Assert::AreEqual(std::uint32_t{0}, seat.Ask(Encoding::AskSubmit{first}).detail);
  }

  TEST_METHOD(ReviewWhatAKeySignedIsKeptWhenTheEventThatNamedTheKeyIsTakenAway)
  {
    Usurped usurped;
    Seat seat(CENTER, Usurp(usurped));
    seat.Start();
    Assert::IsTrue(seat.Knows(usurped.added));
    Take(seat, usurped.rival);
    Assert::IsFalse(seat.Knows(usurped.added), L"the rival did not void the owner's replacement: the test is wrong");
    // The owner's replacement lost to another replacement, and such a one stays in the log (ADR-151). What its key
    // signed is left out, and kept.
    Assert::IsTrue(seat.StoreHolds(usurped.replacement), L"the owner's replacement was dropped");
    Assert::AreEqual(std::size_t{0}, ShelvedCount(seat, 1), L"the owner's replacement is on the shelf as well");
    Assert::IsFalse(seat.StoreHolds(usurped.added), L"what the owner's new root key signed is still in the log");
    Assert::IsTrue(seat.Store().brokerValues.contains(Encoding::KeptShelfName(usurped.newKey.Name())),
                   L"what the owner's new root key signed is not kept");
  }

  TEST_METHOD(ReviewTheRootKeysOfASwitchAreAskedOfThePastWithWhatWasKept)
  {
    // No broker: every household of these tests has fixture keys, which may name any key. The owner's replacement is
    // made void by the rival. In the past without the rival it counts again, so the key it named stood there and the
    // rival's did not. Since ADR-151 the replacement stays in the log, so the log alone says the same; before, it was
    // kept on the shelf and only the past with what was kept said so.
    Usurped usurped;
    Household house;
    Usurp(usurped)(house);
    BrokerCore::KeyLog log(house.identity);
    log.KeepShelf();
    static_cast<void>(log.TakeEvents(house.events));
    Assert::IsTrue(log.TakeEvents({&usurped.rival, 1}).front() == RecordVerdict::Taken);
    const Hash256 rival = NameOfEvent(usurped.rival.record);
    const Hash256 rivalsKey =
      *Encoding::NameOf(std::get<Encoding::ReplaceRootKey>(Encoding::ReadKeyEvent(usurped.rival.record)->body).addedKey);
    Assert::IsFalse(log.IsShelved(usurped.replacement), L"the owner's replacement is on the shelf: the test is wrong");
    const auto has = [](const std::vector<Hash256>& _keys, const Hash256& _key) { return std::ranges::binary_search(_keys, _key); };

    const BrokerCore::KeyLog::PastRootKeys now = log.RootKeysOfPast({}, {}, {});
    Assert::IsTrue(has(now.stood, rivalsKey) && !has(now.stood, usurped.newKey.Name()));

    const std::vector<Hash256> notYours{rival};
    const Rules::JudgedLog alone = log.JudgedWithout(notYours);
    Assert::IsTrue(std::ranges::contains(alone.rootKeys, usurped.newKey.Name()), L"the log alone no longer has the key");
    const BrokerCore::KeyLog::PastRootKeys past = log.RootKeysOfPast(notYours, {}, {});
    Assert::IsTrue(has(past.stood, usurped.newKey.Name()), L"a key that a kept replacement named did not stand in the past");
    Assert::IsTrue(has(past.stood, house.rootKeys[1].Name()));
    Assert::IsFalse(has(past.stood, house.rootKeys[0].Name()), L"the key that the kept replacement put out stood");
    Assert::IsFalse(has(past.stood, rivalsKey));
    // What made a key a root key there is told too: a key of the book that was one already is not new.
    Assert::IsTrue(has(past.named, usurped.newKey.Name()) && has(past.named, house.rootKeys[0].Name()) && !has(past.named, rivalsKey));
  }

  TEST_METHOD(TheRootKeysOfASwitchAreAskedOfThePastWithAReplacementThatASwitchMadeVoid)
  {
    // No broker. Since ADR-151 a replacement is on the shelf only when a switch made it void, so this is that case: a
    // thief with the second root key and the fallback key switches from a past that knows nothing of the owner's
    // replacement. The log then holds neither the replacement nor the key it named. The past without the thief's
    // switch has both, and only because of what was kept. (Whether a switch can still be made from that past is
    // another matter: one that leaves a switch out contradicts it.)
    Usurped usurped;
    Household house;
    Usurp(usurped)(house);
    BrokerCore::KeyLog log(house.identity);
    log.KeepShelf();
    static_cast<void>(log.TakeEvents(house.events));
    Encoding::KeyEvent event = *Encoding::ReadKeyEvent(usurped.rival.record); // it rests on what the rival rests on
    event.body = Encoding::SwitchRootKeys{.fallbackKey = TestKey(FALLBACK).Group(),
                                          .rootKeys = ByName({TestKey(NEW_ROOT_ONE).Group(), TestKey(NEW_ROOT_TWO).Group()}),
                                          .nextFallbackCommitment = TestKey(NEXT_FALLBACK).Name()};
    const Bytes bytes = *Encoding::WriteKeyEvent(event);
    const Hash256 thiefs = NameOfEvent(bytes);
    const Encoding::SignedRecord change{.record = bytes, .signatures = SignedByAll(thiefs, {TestKey(FALLBACK), house.rootKeys[1]})};
    Assert::IsTrue(log.TakeEvents({&change, 1}).front() == RecordVerdict::Taken, L"the thief's switch was not taken: the test is wrong");
    Assert::IsTrue(log.IsShelved(usurped.replacement), L"the owner's replacement is not kept: the test is wrong");
    const auto has = [](const std::vector<Hash256>& _keys, const Hash256& _key) { return std::ranges::binary_search(_keys, _key); };

    const BrokerCore::KeyLog::PastRootKeys now = log.RootKeysOfPast({}, {}, {});
    Assert::IsFalse(has(now.stood, usurped.newKey.Name()));

    const std::vector<Hash256> notYours{thiefs};
    const Rules::JudgedLog alone = log.JudgedWithout(notYours);
    Assert::IsFalse(std::ranges::contains(alone.rootKeys, usurped.newKey.Name()),
                    L"the log alone has the key: this no longer shows that the past needs what was kept");
    const BrokerCore::KeyLog::PastRootKeys past = log.RootKeysOfPast(notYours, {}, {});
    Assert::IsTrue(has(past.stood, usurped.newKey.Name()), L"a key that a kept replacement named did not stand in the past");
    Assert::IsTrue(has(past.stood, house.rootKeys[1].Name()));
    Assert::IsFalse(has(past.stood, house.rootKeys[0].Name()), L"the key that the kept replacement put out stood");
    Assert::IsFalse(has(past.stood, TestKey(NEW_ROOT_ONE).Name()), L"a key of the thief's switch stood");
    Assert::IsTrue(has(past.named, usurped.newKey.Name()));
  }

  TEST_METHOD(ReviewASwitchOfAReplacedInKeyStandsAgainstALaterRivalOfTheKeyThatBroughtItIn)
  {
    // No broker: the log alone, which holds everything. The owner's switch is made before the rival is known, is signed
    // by the new root key and the fallback key, names all, and counts. It ends the second root key. Whoever holds that
    // ended key then signs the rival replacement, which rests on the inception alone.
    Usurped usurped;
    Household house;
    Usurp(usurped)(house);
    BrokerCore::KeyLog& log = *house.author;
    const Encoding::KeyEvent event =
      log.WithLists({.restsOn = {},
                     .hadSeen = {},
                     .body = Encoding::SwitchRootKeys{.fallbackKey = TestKey(FALLBACK).Group(),
                                                      .rootKeys = ByName({TestKey(NEW_ROOT_ONE).Group(), TestKey(NEW_ROOT_TWO).Group()}),
                                                      .nextFallbackCommitment = TestKey(NEXT_FALLBACK).Name()}},
                    usurped.newKey.Name());
    const Bytes bytes = *Encoding::WriteKeyEvent(event);
    const Hash256 name = NameOfEvent(bytes);
    const Encoding::SignedRecord change{.record = bytes, .signatures = SignedByAll(name, {TestKey(FALLBACK), usurped.newKey})};
    const auto counts = [&log](const Hash256& _event)
    {
      const std::size_t index = Rules::FindEvent(log.Judged(), _event);
      return index != Rules::NO_EVENT && log.Judged().standings[index] == Rules::EventStanding::Counts;
    };
    Assert::IsTrue(log.TakeEvents({&change, 1}).front() == RecordVerdict::Taken && counts(name), L"the switch does not count");
    static_cast<void>(log.TakeEvents({&usurped.rival, 1}));
    Assert::IsFalse(log.Judged().isContested, L"a key that the switch ended contests the identity");
    Assert::IsTrue(counts(name), L"the switch no longer counts");
    Assert::IsTrue(counts(usurped.added), L"the device of the new key is void");
  }

  TEST_METHOD(ReviewASuspendedDeviceComesBackSuspended)
  {
    // The laptop was stolen, and the center suspended it. Then the forgery, and the switch that undoes it.
    Seat seat(CENTER,
              [](Household& _house)
              {
                _house.events.push_back(_house.Suspension(CENTER, LAPTOP, {}));
                _house.Show(_house.events.back());
              });
    const Forgery forgery = Forge(seat, TestKey(66));
    seat.Start();
    const Hash256 laptop = seat.house.devices[LAPTOP].name;
    const auto isSuspended = [&seat, &laptop]
    {
      const auto devices = seat.Devices().devices;
      const auto found = std::ranges::find(devices, laptop, &Encoding::KnownDevice::device);
      return found != devices.end() && found->isSuspended;
    };
    Assert::IsTrue(isSuspended(), L"the laptop is not suspended to begin with: the test is wrong");
    Take(seat, forgery.record);
    // Since the owner's choice of 2026-12-26 the suspension itself is not kept: a mark is, and the laptop stays away
    // until the person says that it is to come back. The review's test asked that it come back suspended.
    const Encoding::SwitchPrepared prepared = seat.Switch(WishFor({forgery.name}), 0);
    Assert::IsFalse(std::ranges::contains(prepared.devicesBack, laptop), L"the stolen laptop comes back without being asked for");
    Assert::IsTrue(prepared.devicesHeld == std::vector{laptop});
    Assert::IsFalse(seat.Knows(laptop));
    Assert::IsTrue(seat.Knows(seat.house.devices[EDGE].name));
  }

  TEST_METHOD(FourthLookADeviceWhoseSuspensionWasMadeVoidStaysHeldAlthoughItsAdditionNeverLeftTheLog)
  {
    // The edge machine was stolen, and the laptop suspended it. Whoever holds the second root key removes the laptop
    // and keeps none of its suspensions: by rule 3 the suspension is void, and it is dropped. No addition is made void.
    Seat seat(CENTER,
              [](Household& _house)
              {
                _house.events.push_back(_house.Suspension(LAPTOP, EDGE, {}));
                _house.Show(_house.events.back());
              });
    seat.Start();
    const Hash256 edge = seat.house.devices[EDGE].name;
    const Hash256 laptop = seat.house.devices[LAPTOP].name;
    const auto isSuspended = [&seat, &edge]
    {
      const auto devices = seat.Devices().devices;
      const auto found = std::ranges::find(devices, edge, &Encoding::KnownDevice::device);
      return found != devices.end() && found->isSuspended;
    };
    Assert::IsTrue(isSuspended(), L"the edge machine is not suspended to begin with: the test is wrong");
    const TestKey& stolen = seat.house.rootKeys[1];
    const auto removal = seat.Done<Encoding::EventPrepared>(
      Encoding::AskPrepare{.rootKey = stolen.Name(), .wish = Encoding::RemoveWish{.device = laptop, .isInherited = false, .keeps = {}}});
    const auto submitted = seat.Done<Encoding::EventSubmitted>(
      Encoding::AskSubmit{{.record = removal.event, .signatures = stolen.Sign(NameOfEvent(removal.event))}});
    Assert::IsTrue(submitted.verdict == RecordVerdict::Taken);
    static_cast<void>(seat.machine.RunUntil([] { return false; }, SECOND));
    Assert::IsTrue(seat.IsRemoved(laptop));
    Assert::IsFalse(isSuspended(), L"the removal did not void the suspension: the test is wrong");

    // The switch leaves the forged removal out. The laptop is back. The stolen machine is either suspended as it was,
    // or held until the person says that it is to come back.
    const Encoding::SwitchPrepared prepared = seat.Switch(WishFor({NameOfEvent(removal.event)}), 0);
    Assert::IsFalse(seat.IsRemoved(laptop));
    const bool isHeld = std::ranges::contains(prepared.devicesHeld, edge);
    Assert::IsTrue(isHeld || isSuspended(), L"the stolen machine is a device of yours again, and neither suspended nor held");
  }

  TEST_METHOD(FifthLookAHoldByTheForgerDoesNotLiftTheMark)
  {
    // As the fourth look's test, but the forger first removes the stolen machine itself. The mark goes, because the
    // machine is "removed again". The person then says of both removals that they were not theirs.
    Seat seat(CENTER,
              [](Household& _house)
              {
                _house.events.push_back(_house.Suspension(LAPTOP, EDGE, {}));
                _house.Show(_house.events.back());
              });
    seat.Start();
    const Hash256 edge = seat.house.devices[EDGE].name;
    const Hash256 laptop = seat.house.devices[LAPTOP].name;
    const auto isSuspended = [&seat, &edge]
    {
      const auto devices = seat.Devices().devices;
      const auto found = std::ranges::find(devices, edge, &Encoding::KnownDevice::device);
      return found != devices.end() && found->isSuspended;
    };
    const TestKey& stolen = seat.house.rootKeys[1];
    const auto remove = [&](const Hash256& _device)
    {
      const auto removal = seat.Done<Encoding::EventPrepared>(
        Encoding::AskPrepare{.rootKey = stolen.Name(), .wish = Encoding::RemoveWish{.device = _device, .isInherited = false, .keeps = {}}});
      const auto submitted = seat.Done<Encoding::EventSubmitted>(
        Encoding::AskSubmit{{.record = removal.event, .signatures = stolen.Sign(NameOfEvent(removal.event))}});
      Assert::IsTrue(submitted.verdict == RecordVerdict::Taken);
      static_cast<void>(seat.machine.RunUntil([] { return false; }, SECOND));
      return NameOfEvent(removal.event);
    };
    const Hash256 first = remove(edge);
    const Hash256 second = remove(laptop);
    const Encoding::SwitchPrepared prepared = seat.Switch(WishFor({first, second}), 0);
    Assert::IsFalse(seat.IsRemoved(laptop));
    const bool isHeld = std::ranges::contains(prepared.devicesHeld, edge);
    Assert::IsTrue(isHeld || isSuspended() || !seat.Knows(edge),
                   L"the stolen machine is a device of yours again, and neither suspended nor held");
  }

  TEST_METHOD(AHoldByTheForgersOwnDeviceDoesNotLiftTheMark)
  {
    // As the fifth look's test, but the forger's hold is a silent one: a device that the stolen root key added suspends
    // the stolen machine. Then that key removes the laptop, whose suspension of the machine is void with it. The person
    // says of the forger's device and of the removal that they were not theirs. The forger's suspension then waits for
    // an addition that is no part of the past, so it holds nothing there.
    Household::Device forgers;
    forgers.deviceKey = TestKey(70);
    forgers.workingKey = TestKey(71);
    Seat seat(
      CENTER,
      [&forgers](Household& _house)
      {
        _house.events.push_back(_house.Suspension(LAPTOP, EDGE, {}));
        _house.Show(_house.events.back());
        forgers.name = _house.AddRootEvent(Encoding::AddDevice{.role = Encoding::DeviceRole::Home,
                                                               .nodePlace = {},
                                                               .isInteractive = true,
                                                               .signingKeys = forgers.deviceKey.Group(),
                                                               .unwrappingKeys = Household::Wrapping(77)},
                                           1);
        _house.Certify(forgers, WALL_START - DAY, WALL_START + 365 * DAY);
        const Encoding::ChainPlace place{.number = 1, .previous = {}};
        Bytes record = *Encoding::WriteKeyEvent(
          {.restsOn = {},
           .hadSeen = {},
           .body = Encoding::SuspendDevice{.signer = forgers.Signer(), .place = place, .device = _house.devices[EDGE].name, .cut = {}}});
        Bytes signatures = forgers.workingKey.Sign(
          Encoding::LinkOf(forgers.name, place, Encoding::LinkKind::KeyEvent, Crypto::HashOf(Crypto::HashKind::KeyEvent, record)));
        _house.events.push_back({.record = std::move(record), .signatures = std::move(signatures)});
        _house.Show(_house.events.back());
      });
    seat.Store().credentials.push_back(forgers.certificate);
    seat.Start();
    const Hash256 edge = seat.house.devices[EDGE].name;
    const Hash256 laptop = seat.house.devices[LAPTOP].name;
    const auto isSuspended = [&seat, &edge]
    {
      const auto devices = seat.Devices().devices;
      const auto found = std::ranges::find(devices, edge, &Encoding::KnownDevice::device);
      return found != devices.end() && found->isSuspended;
    };
    Assert::IsTrue(seat.Knows(forgers.name), L"the forger's device is no device to begin with: the test is wrong");
    Assert::IsTrue(isSuspended(), L"the stolen machine is not suspended to begin with: the test is wrong");
    const TestKey& stolen = seat.house.rootKeys[1];
    const auto removal = seat.Done<Encoding::EventPrepared>(
      Encoding::AskPrepare{.rootKey = stolen.Name(), .wish = Encoding::RemoveWish{.device = laptop, .isInherited = false, .keeps = {}}});
    const auto submitted = seat.Done<Encoding::EventSubmitted>(
      Encoding::AskSubmit{{.record = removal.event, .signatures = stolen.Sign(NameOfEvent(removal.event))}});
    Assert::IsTrue(submitted.verdict == RecordVerdict::Taken);
    static_cast<void>(seat.machine.RunUntil([] { return false; }, SECOND));
    Assert::IsTrue(seat.IsRemoved(laptop));
    Assert::IsTrue(isSuspended(), L"the forger's own suspension does not hold the machine: the test is wrong");

    const Encoding::SwitchPrepared prepared = seat.Switch(WishFor({forgers.name, NameOfEvent(removal.event)}), 0);
    Assert::IsFalse(seat.IsRemoved(laptop));
    Assert::IsFalse(seat.Knows(forgers.name), L"the forger's device is a device of yours after the switch");
    // The machine is held, and listed for the person to bring back or not: its own suspension was the owner's.
    Assert::IsTrue(std::ranges::contains(prepared.devicesHeld, edge), L"the stolen machine is not held after the switch");
    Assert::IsFalse(std::ranges::contains(prepared.devicesBack, edge));
  }

  TEST_METHOD(LeavingADeviceOutLeavesOutTheDeviceThatOnlyItHeld)
  {
    // The edge machine was stolen, and the laptop suspended it. Later the owner removed the laptop with the second
    // root key and kept that suspension. Whoever holds the first root key replaces the second without naming the
    // removal: the laptop is a device again, and the edge machine is still suspended, by the laptop. The person
    // leaves the forgery out, and the removal too. Then the laptop has a mark and is left out, and with it goes the
    // only thing that held the edge machine, which has no mark: it is left out as well.
    Hash256 removal{};
    Seat seat(CENTER,
              [&removal](Household& _house)
              {
                _house.events.push_back(_house.Suspension(LAPTOP, EDGE, {}));
                _house.Show(_house.events.back());
                const Encoding::SignedRecord removed =
                  _house.RootEvent(Encoding::RemoveDevice{.device = _house.devices[LAPTOP].name,
                                                          .cut = {.number = 1, .hash = Filled(1)},
                                                          .heir = {},
                                                          .keeps = {NameOfEvent(_house.events.back().record)}},
                                   1);
                removal = NameOfEvent(removed.record);
                _house.events.push_back(removed);
                _house.Show(removed);
              });
    Encoding::KeyEvent event = seat.house.author->WithLists(
      {.restsOn = {},
       .hadSeen = {},
       .body = Encoding::ReplaceRootKey{.removedKey = seat.house.rootKeys[1].Name(), .addedKey = TestKey(66).Group()}},
      seat.house.rootKeys[0].Name());
    std::erase(event.hadSeen, removal);
    const Encoding::SignedRecord forged = seat.house.RootSigned(event, seat.house.rootKeys[0]);
    const Hash256 edge = seat.house.devices[EDGE].name;
    const Hash256 laptop = seat.house.devices[LAPTOP].name;
    const auto isSuspended = [&seat, &edge]
    {
      const auto devices = seat.Devices().devices;
      const auto found = std::ranges::find(devices, edge, &Encoding::KnownDevice::device);
      return found != devices.end() && found->isSuspended;
    };
    seat.Start();
    Assert::IsTrue(seat.IsRemoved(laptop) && isSuspended(), L"the test is wrong: the laptop is not removed, or its suspension is not kept");
    Take(seat, forged);
    Assert::IsFalse(seat.IsRemoved(laptop), L"the test is wrong: the forgery did not make the removal void");
    Assert::IsTrue(isSuspended(), L"the test is wrong: the edge machine is no longer suspended by the laptop");

    const Encoding::SwitchPrepared prepared = seat.Switch(WishFor({NameOfEvent(forged.record), removal}), 0);
    Assert::IsTrue(std::ranges::contains(prepared.devicesHeld, laptop));
    Assert::IsTrue(std::ranges::contains(prepared.devicesHeld, edge), L"the stolen machine is not held, and nothing suspends it");
    Assert::IsFalse(seat.Knows(edge) && !isSuspended(), L"the stolen machine is a device of yours again, and not suspended");
  }

  TEST_METHOD(ADeviceThatWasHeldComesBackOnlyWhenThePersonNamesIt)
  {
    Seat seat(CENTER,
              [](Household& _house)
              {
                _house.events.push_back(_house.Suspension(CENTER, LAPTOP, {}));
                _house.Show(_house.events.back());
              });
    const Forgery forgery = Forge(seat, TestKey(66));
    seat.Start();
    const Hash256 laptop = seat.house.devices[LAPTOP].name;
    Take(seat, forgery.record);
    // Naming a device that is not held is a mistake in the wish.
    Encoding::SwitchWish wish = WishFor({forgery.name});
    wish.broughtBack = {seat.house.devices[EDGE].name};
    Assert::AreEqual(DetailOf(ServiceDetail::NotHere),
                     seat.Ask(Encoding::AskPrepare{.rootKey = seat.house.rootKeys[0].Name(), .wish = wish}).detail);
    wish.broughtBack = {laptop};
    const Encoding::SwitchPrepared prepared = seat.Switch(wish, 0);
    Assert::IsTrue(std::ranges::contains(prepared.devicesBack, laptop) && prepared.devicesHeld.empty());
    Assert::IsTrue(seat.Knows(laptop));
    // The mark has said what it had to say: the store's shelf of that key names the laptop no more.
    const auto kept = seat.Store().brokerValues.find(Encoding::KeptShelfName(seat.house.rootKeys[0].Name()));
    const bool isMarked = kept != seat.Store().brokerValues.end() && Encoding::ReadKeyEventShelf(kept->second) &&
                          std::ranges::contains(Encoding::ReadKeyEventShelf(kept->second)->marks, laptop, &Encoding::ShelfMark::device);
    Assert::IsFalse(isMarked);
  }

  TEST_METHOD(NothingComesBackThatARootKeySignedWhichWasNotYours)
  {
    // The forgery replaced the first root key and so made void what that key had signed. The person says that the
    // first key itself was not theirs any more: then nothing that is kept of it is listed or comes back, and the
    // devices are added anew.
    Seat seat(CENTER);
    const Forgery forgery = Forge(seat, TestKey(66));
    seat.Start();
    Take(seat, forgery.record);
    Assert::IsTrue(ShelvedCount(seat, 0) != 0);
    const auto keptListed = [&seat](std::vector<Hash256> _notYourKeys)
    {
      const Encoding::EventsKnown listed = seat.Done<Encoding::EventsKnown>(Encoding::AskEvents{.notYourKeys = std::move(_notYourKeys)});
      return std::ranges::count_if(listed.events, [&seat](const Encoding::KnownEvent& _event)
                                   { return !_event.counts && _event.signer == seat.house.rootKeys[0].Name(); });
    };
    Assert::AreEqual(static_cast<std::ptrdiff_t>(ShelvedCount(seat, 0)), keptListed({}));
    Assert::AreEqual(std::ptrdiff_t{0}, keptListed({seat.house.rootKeys[0].Name()}));

    Encoding::SwitchWish wish = WishFor({forgery.name});
    wish.notYourKeys = {Filled(0x77)};
    Assert::AreEqual(DetailOf(ServiceDetail::NotHere),
                     seat.Ask(Encoding::AskPrepare{.rootKey = seat.house.rootKeys[1].Name(), .wish = wish}).detail,
                     L"a key that this log does not know is named as not yours");
    wish.notYourKeys = {seat.house.rootKeys[0].Name()};
    const Encoding::SwitchPrepared without = seat.Prepare(wish, 1);
    Assert::IsTrue(without.devicesBack.empty() && without.devicesHeld.empty());
    wish.notYourKeys.clear();
    Assert::IsTrue(seat.Prepare(wish, 1).devicesBack == forgery.devices);
  }

  TEST_METHOD(EveryRootKeyIsToldWithTheKeyThatBroughtItIn)
  {
    // The screen has to show the forger's key beside yours, and say who brought it in, for a person to say which were
    // not theirs. And it needs the whole of a key that stays, to name it in the switch.
    Seat seat(CENTER);
    const TestKey forgers(66);
    const Forgery forgery = Forge(seat, forgers);
    seat.Start();
    const auto told = [&seat] { return seat.Done<Encoding::EventsKnown>(Encoding::AskEvents{}).rootKeys; };
    const auto find = [](const std::vector<Encoding::KnownRootKey>& _keys, const TestKey& _key)
    { return std::ranges::find(_keys, _key.Group(), &Encoding::KnownRootKey::group); };
    std::vector<Encoding::KnownRootKey> keys = told();
    Assert::AreEqual(std::size_t{2}, keys.size());
    Assert::IsTrue(
      std::ranges::all_of(keys, [](const Encoding::KnownRootKey& _key) { return _key.counts && _key.broughtInBy == Hash256{}; }));

    Take(seat, forgery.record);
    keys = told();
    Assert::AreEqual(std::size_t{3}, keys.size());
    Assert::IsTrue(std::ranges::is_sorted(keys, {}, [](const Encoding::KnownRootKey& _key) { return *Encoding::NameOf(_key.group); }));
    const auto replaced = find(keys, seat.house.rootKeys[0]);
    const auto signer = find(keys, seat.house.rootKeys[1]);
    const auto added = find(keys, forgers);
    Assert::IsTrue(replaced != keys.end() && signer != keys.end() && added != keys.end());
    Assert::IsFalse(replaced->counts, L"the key that was replaced is told as one that counts");
    Assert::IsTrue(signer->counts && signer->broughtInBy == Hash256{});
    Assert::IsTrue(added->counts);
    Assert::IsTrue(added->broughtInBy == seat.house.rootKeys[1].Name(), L"the forger's key is not told with the key that brought it in");
    Assert::IsTrue(added->namedBy == forgery.name);
  }

  TEST_METHOD(WhatTheIdentityCommittedToForAFallbackKeyIsTold)
  {
    // The screen holds a key that is typed against these, so that a wrong paper is told before the person writes a
    // next key down for nothing (ADR-158). A root key adds none: only the inception and a switch commit to one.
    Seat seat(CENTER);
    const TestKey forgers(66);
    const Forgery forgery = Forge(seat, forgers);
    seat.Start();
    const auto told = [&seat] { return seat.Done<Encoding::EventsKnown>(Encoding::AskEvents{}).fallbackCommitments; };
    Assert::IsTrue(told() == std::vector{TestKey(FALLBACK).Name()});
    Take(seat, forgery.record);
    Assert::IsTrue(told() == std::vector{TestKey(FALLBACK).Name()});
    // After a switch the key that signed it is still told, beside the next one: a switch from the past before rests on it.
    static_cast<void>(seat.Switch(WishFor({forgery.name})));
    Assert::IsTrue(told() == Sorted({TestKey(FALLBACK).Name(), TestKey(NEXT_FALLBACK).Name()}));
  }

  // ── From the review of the switch's page ──
  [[nodiscard]] static Encoding::SignedRecord ReviewReplace(Seat& _seat, const TestKey& _signer, const Hash256& _removed,
                                                            const TestKey& _added)
  {
    Encoding::KeyEvent event = _seat.house.author->WithLists(
      {.restsOn = {}, .hadSeen = {}, .body = Encoding::ReplaceRootKey{.removedKey = _removed, .addedKey = _added.Group()}}, _signer.Name());
    event.hadSeen.clear();
    return _seat.house.RootSigned(event, _signer);
  }
  static RecordVerdict ReviewTake(Seat& _seat, const Encoding::SignedRecord& _event)
  {
    const auto taken = _seat.machine.AskAsStore(0, Encoding::TakeKeyEvents{{_event}});
    const auto verdicts = ResultOf<Encoding::KeyEventsTaken>(taken).verdicts;
    _seat.Store().events.push_back(_event);
    static_cast<void>(_seat.machine.RunUntil([] { return false; }, SECOND));
    _seat.house.Show(_event);
    return verdicts.empty() ? RecordVerdict::Refused : verdicts.front();
  }

  TEST_METHOD(ReviewAForgedReplacementThatNamesTheOwnersKeyMakesItTheForgers)
  {
    Seat seat(CENTER);
    const TestKey forgers(66);
    const Forgery forgery = Forge(seat, forgers);
    seat.Start();
    Take(seat, forgery.record);
    seat.house.Show(forgery.record);
    // The forger's key puts the owner's first key back, in place of the stolen one.
    const Encoding::SignedRecord back = ReviewReplace(seat, forgers, seat.house.rootKeys[1].Name(), seat.house.rootKeys[0]);
    const RecordVerdict verdict = ReviewTake(seat, back);
    Logger::WriteMessage((L"verdict of the second replacement: " + std::to_wstring(static_cast<int>(verdict))).c_str());
    const auto keys = seat.Done<Encoding::EventsKnown>(Encoding::AskEvents{}).rootKeys;
    const auto first = std::ranges::find(keys, seat.house.rootKeys[0].Group(), &Encoding::KnownRootKey::group);
    Assert::IsTrue(first != keys.end());
    Logger::WriteMessage(first->counts ? L"the first key counts" : L"the first key does not count");
    Assert::IsTrue(first->broughtInBy == Hash256{}, L"the owner's inception key is told as brought in by the forger's key");
  }

  TEST_METHOD(ReviewAForgerFillsTheListOfRootKeys)
  {
    Seat seat(CENTER);
    seat.Start();
    // The stolen key replaces the first key by one of the forger's, and that one by the next, and so on.
    Hash256 removed = seat.house.rootKeys[0].Name();
    std::size_t taken = 0;
    for (std::uint8_t number = 100; number < 180; ++number)
    {
      const TestKey next(number);
      const Encoding::SignedRecord event = ReviewReplace(seat, seat.house.rootKeys[1], removed, next);
      taken += ReviewTake(seat, event) == RecordVerdict::Taken ? 1 : 0;
      removed = next.Name();
    }
    Logger::WriteMessage((L"replacements taken: " + std::to_wstring(taken)).c_str());
    Assert::AreEqual(std::size_t{80}, taken);
    const Encoding::EventsKnown known = seat.Done<Encoding::EventsKnown>(Encoding::AskEvents{});
    const auto& keys = known.rootKeys;
    Assert::AreEqual(Encoding::KNOWN_ROOT_KEYS_MAX, keys.size());
    // 82 keys in all, and the answer says how many it has no room for.
    Assert::AreEqual(std::uint32_t{82 - Encoding::KNOWN_ROOT_KEYS_MAX}, known.rootKeysLeftOut);
    const auto first = std::ranges::find(keys, seat.house.rootKeys[0].Group(), &Encoding::KnownRootKey::group);
    Assert::IsTrue(first != keys.end(), L"the owner's first key is not in the list, so it can't be chosen again");
    Assert::IsFalse(first->counts);
    // Each replacement is told with the key it brought in.
    Assert::AreEqual(std::ptrdiff_t{80},
                     std::ranges::count_if(known.events, [](const Encoding::KnownEvent& _event) { return _event.added != Hash256{}; }));
    // A key that is at hand where the person sits is told of, whatever its name. Here: the last that was left out.
    const auto isTold = [](const Encoding::EventsKnown& _known, const TestKey& _key)
    { return std::ranges::contains(_known.rootKeys, _key.Group(), &Encoding::KnownRootKey::group); };
    std::optional<TestKey> leftOut;
    for (std::uint8_t number = 100; number < 179; ++number) // but the last, which counts
    {
      if (!isTold(known, TestKey(number)))
      {
        leftOut.emplace(number);
      }
    }
    if (!leftOut)
    {
      Assert::Fail(L"no key was left out: the test is wrong");
      return;
    }
    const TestKey& atHand = *leftOut;
    const Encoding::EventsKnown withIt =
      seat.Done<Encoding::EventsKnown>(Encoding::AskEvents{.notYourKeys = {}, .keysHere = {atHand.Name()}});
    Assert::IsTrue(isTold(withIt, atHand), L"a key that is at hand is not told of");
    Assert::IsTrue(isTold(withIt, seat.house.rootKeys[0]));
    Assert::AreEqual(known.rootKeysLeftOut, withIt.rootKeysLeftOut);
  }

  TEST_METHOD(ReviewAReplacementThatNamesItsOwnSignerDoesNotStopTheList)
  {
    Seat seat(CENTER);
    seat.Start();
    // The stolen key replaces the first key by itself.
    const Encoding::SignedRecord event = ReviewReplace(seat, seat.house.rootKeys[1], seat.house.rootKeys[0].Name(), seat.house.rootKeys[1]);
    const RecordVerdict verdict = ReviewTake(seat, event);
    Logger::WriteMessage((L"verdict: " + std::to_wstring(static_cast<int>(verdict))).c_str());
    const auto keys = seat.Done<Encoding::EventsKnown>(Encoding::AskEvents{}).rootKeys;
    Assert::IsFalse(keys.empty());
  }

  TEST_METHOD(ReviewAForgersKeyThatNamesItselfDoesNotStopTheList)
  {
    Seat seat(CENTER);
    const TestKey forgers(66);
    const Forgery forgery = Forge(seat, forgers);
    seat.Start();
    Take(seat, forgery.record);
    seat.house.Show(forgery.record);
    const Encoding::SignedRecord event = ReviewReplace(seat, forgers, seat.house.rootKeys[1].Name(), forgers);
    const RecordVerdict verdict = ReviewTake(seat, event);
    Logger::WriteMessage((L"verdict: " + std::to_wstring(static_cast<int>(verdict))).c_str());
    const auto keys = seat.Done<Encoding::EventsKnown>(Encoding::AskEvents{}).rootKeys;
    Assert::IsFalse(keys.empty());
  }

  TEST_METHOD(AMarkOutlivesAStartAndHoldsWhoeverSignedWhatHeldTheDevice)
  {
    // The owner removed the laptop with the second root key. That key is stolen later, and the person names it as not
    // theirs. The removal was theirs all the same, and nothing tells it from the thief's: the laptop stays away.
    Hash256 removal{};
    Seat seat(
      CENTER,
      [&removal](Household& _house)
      {
        const Encoding::SignedRecord removed = _house.RootEvent(
          Encoding::RemoveDevice{.device = _house.devices[LAPTOP].name, .cut = {.number = 1, .hash = Filled(1)}, .heir = {}, .keeps = {}},
          1);
        removal = NameOfEvent(removed.record);
        _house.events.push_back(removed);
        _house.Show(removed);
      });
    const TestKey forgers(66);
    const Forgery forgery = Forge(seat, forgers);
    Encoding::KeyEvent next = *Encoding::ReadKeyEvent(forgery.record.record);
    next.restsOn.push_back(forgery.name);
    next.restsOn = Sorted(std::move(next.restsOn));
    next.body = Encoding::ReplaceRootKey{.removedKey = seat.house.rootKeys[1].Name(), .addedKey = TestKey(67).Group()};
    const Encoding::SignedRecord second = seat.house.RootSigned(next, forgers);
    const Hash256 laptop = seat.house.devices[LAPTOP].name;
    seat.Start();
    Take(seat, forgery.record);
    Take(seat, second);
    static_cast<void>(seat.machine.RunUntil([] { return false; }, SECOND));
    seat.machine.At(0).isStopAsked = true;
    Assert::IsTrue(seat.machine.RunUntil([&seat] { return seat.machine.At(0).exitStatus.has_value(); }));
    seat.machine.At(0).isStopAsked = false;
    seat.machine.At(0).isRestartAsked = true;
    Assert::IsTrue(seat.machine.RunUntil([&seat] { return !seat.machine.At(0).isRestartAsked; }));
    static_cast<void>(seat.machine.RunUntil([] { return false; }, 5 * SECOND));
    Encoding::SwitchWish wish = WishFor({forgery.name, NameOfEvent(second.record), removal});
    wish.notYourKeys = Sorted({seat.house.rootKeys[1].Name()});
    const Encoding::SwitchPrepared prepared = seat.Prepare(wish);
    Assert::IsFalse(std::ranges::contains(prepared.devicesBack, laptop), L"a device that the owner removed comes back");
    Assert::IsTrue(prepared.devicesHeld == std::vector{laptop});
  }

  TEST_METHOD(ReviewARivalSwitchThatRestsOnAKeptReplacementContestsWhateverTheOrder)
  {
    // A thief holds the second root key and the paper of the fallback key. They forge a replacement that names their
    // key, and write a switch by their key and the fallback key that rests on it. The owner switches first, leaving
    // the forgery out, so the forgery is kept and not held. Then the thief's switch arrives, alone.
    Seat seat(CENTER);
    const TestKey forgers(66);
    const Forgery forgery = Forge(seat, forgers);
    seat.Start();
    Take(seat, forgery.record);
    const OwnerAnswer asked = seat.Ask(Encoding::AskPrepare{.rootKey = forgers.Name(), .wish = WishFor({})});
    Assert::AreEqual(std::uint32_t{0}, asked.detail, L"the thief's switch was not prepared");
    const Encoding::SwitchPrepared thiefs = std::get<Encoding::SwitchPrepared>(*Encoding::ReadIdentityResult(asked.body));
    const Hash256 thiefsName = NameOfEvent(thiefs.event);
    const Encoding::SignedRecord rival{.record = thiefs.event, .signatures = SignedByAll(thiefsName, {TestKey(FALLBACK), forgers})};

    static_cast<void>(seat.Switch(WishFor({forgery.name}), 0));
    Assert::IsFalse(seat.Devices().isContested);
    const auto taken = seat.machine.AskAsStore(0, Encoding::TakeKeyEvents{{rival}});
    const auto verdicts = ResultOf<Encoding::KeyEventsTaken>(taken).verdicts;
    static_cast<void>(seat.machine.RunUntil([] { return false; }, SECOND));
    Logger::WriteMessage((L"verdict of the rival switch: " + std::to_wstring(static_cast<int>(verdicts.front()))).c_str());
    Logger::WriteMessage(seat.Devices().isContested ? L"contested" : L"not contested");
    Assert::IsTrue(seat.Devices().isContested, L"a device that took the owner's switch first does not see the contest");
  }

  TEST_METHOD(ReviewASwitchOfAKeyWhoseReplacementLostToARivalIsTaken)
  {
    // Before ADR-151 the owner's replacement was kept on the shelf here, and the switch rested on a kept event. It
    // stays in the log now. A switch that rests on a kept event is the rival switch of the test before this one.
    Usurped usurped;
    Seat seat(CENTER, Usurp(usurped));
    seat.Start();
    Take(seat, usurped.rival);
    // The owner holds the new key and the fallback key. In the past the switch names, the new key is a root key.
    const Hash256 rival = NameOfEvent(usurped.rival.record);
    const OwnerAnswer asked = seat.Ask(Encoding::AskPrepare{.rootKey = usurped.newKey.Name(), .wish = WishFor({rival})});
    Assert::AreEqual(std::uint32_t{0}, asked.detail,
                     asked.detail == DetailOf(ServiceDetail::SwitchWouldNotCount) ? L"the switch would not count" : L"the desk refused");
    const Encoding::SwitchPrepared prepared = std::get<Encoding::SwitchPrepared>(*Encoding::ReadIdentityResult(asked.body));
    const Hash256 name = NameOfEvent(prepared.event);
    const OwnerAnswer answer = seat.Ask(
      Encoding::AskSubmitSwitch{.event = {.record = prepared.event, .signatures = SignedByAll(name, {TestKey(FALLBACK), usurped.newKey})},
                                .shown = SignedByAll(name, {TestKey(NEW_ROOT_ONE), TestKey(NEW_ROOT_TWO)})});
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(answer.outcome),
                     L"the switch that was prepared is not taken");
    Assert::IsTrue(seat.Devices().rootKeys == prepared.rootKeys);
    Assert::IsTrue(std::ranges::contains(prepared.devicesBack, usurped.added), L"the device of the new key does not come back");
  }

  // ── Second look (2026-12-26) ──

  [[nodiscard]] static bool IsKept(Seat& _seat, std::size_t _rootKey, const Hash256& _event)
  {
    const auto kept = _seat.Store().brokerValues.find(Encoding::KeptShelfName(_seat.house.rootKeys[_rootKey].Name()));
    const auto shelf =
      kept == _seat.Store().brokerValues.end()
        ? std::expected<Encoding::KeyEventShelf, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated))
        : Encoding::ReadKeyEventShelf(kept->second);
    return shelf && std::ranges::any_of(shelf->events,
                                        [&_event](const Encoding::SignedRecord& _held) { return NameOfEvent(_held.record) == _event; });
  }

  TEST_METHOD(SecondLookARoomThatOverflowsNeitherReachesIntoAnotherRoomNorLosesARemovalAlone)
  {
    // The second root key removed the laptop: the owner did, before the key was stolen. Whoever holds that key now
    // signs eighteen large events with it. Then the forgery: the first root key is replaced, and then the second,
    // without naming anything. The removal and the large events are kept in the room of the second key, which
    // overflows: the removal was kept first and makes way.
    const TestKey forgers(66);
    Hash256 removal{};
    Seat seat(CENTER,
              [&removal](Household& _house)
              {
                std::vector<Encoding::SignedRecord> large;
                Hash256 lowest = Filled(0xFF);
                for (std::uint8_t number = 0; number < 18; ++number)
                {
                  Encoding::KeyEvent event = _house.author->WithLists(
                    {.restsOn = {}, .hadSeen = {}, .body = Encoding::LowerTimeFloor{WALL_START + number}}, _house.rootKeys[1].Name());
                  event.hadSeen.clear();
                  for (std::size_t name = 0; name < Encoding::HAD_SEEN_EVENTS_MAX; ++name)
                  {
                    Hash256 unknown = Filled(0xEE);
                    unknown[0] = static_cast<std::uint8_t>(name >> 8u);
                    unknown[1] = static_cast<std::uint8_t>(name);
                    event.hadSeen.push_back(unknown);
                  }
                  large.push_back(_house.RootSigned(event, _house.rootKeys[1]));
                  lowest = std::min(lowest, NameOfEvent(large.back().record));
                }
                // A removal whose name comes before theirs, so that it is kept first. One in nineteen is.
                for (std::uint64_t cut = 1; cut < 4000; ++cut)
                {
                  const Encoding::SignedRecord tried = _house.RootEvent(
                    Encoding::RemoveDevice{
                      .device = _house.devices[LAPTOP].name, .cut = {.number = cut, .hash = Filled(1)}, .heir = {}, .keeps = {}},
                    1);
                  if (NameOfEvent(tried.record) < lowest)
                  {
                    removal = NameOfEvent(tried.record);
                    _house.events.push_back(tried);
                    _house.Show(tried);
                    break;
                  }
                }
                Assert::IsTrue(removal != Hash256{}, L"no removal with a low name");
                for (const Encoding::SignedRecord& event : large)
                {
                  _house.events.push_back(event);
                  _house.Show(event);
                }
              });
    const Forgery forgery = Forge(seat, forgers);
    Encoding::KeyEvent next = *Encoding::ReadKeyEvent(forgery.record.record);
    next.restsOn.push_back(forgery.name);
    next.restsOn = Sorted(std::move(next.restsOn));
    next.body = Encoding::ReplaceRootKey{.removedKey = seat.house.rootKeys[1].Name(), .addedKey = TestKey(67).Group()};
    const Encoding::SignedRecord second = seat.house.RootSigned(next, forgers);
    const Hash256 laptop = seat.house.devices[LAPTOP].name;
    seat.Start();
    Assert::IsTrue(seat.IsRemoved(laptop), L"the laptop is not removed to begin with: the test is wrong");
    Take(seat, forgery.record);
    Take(seat, second);
    const bool isAdditionKept = IsKept(seat, 0, laptop);
    // Wherever it is: the builder keeps a removal with the device it removes, which is the first key's here.
    const bool isRemovalKept = IsKept(seat, 1, removal) || IsKept(seat, 0, removal);
    Logger::WriteMessage((std::to_string(ShelvedCount(seat, 0)) + " in the first key's room, " + std::to_string(ShelvedCount(seat, 1)) +
                          " in the second's; the laptop's addition is " + (isAdditionKept ? "kept" : "gone") + ", its removal is " +
                          (isRemovalKept ? "kept" : "gone"))
                           .c_str());
    // Since the owner's choice of 2026-12-26 a removal is kept in its own key's room alone and may make way there.
    // What holds the laptop is a mark in the room of its addition, which no other room's overflow reaches.
    static_cast<void>(isRemovalKept);
    Assert::IsTrue(isAdditionKept, L"the first key's room lost an addition to the overflow of the second key's room");
    const Encoding::SwitchPrepared prepared = seat.Prepare(WishFor({forgery.name, NameOfEvent(second.record)}));
    Assert::IsFalse(std::ranges::contains(prepared.devicesBack, laptop), L"the removal is gone and the device it removed comes back");
    Assert::IsTrue(std::ranges::contains(prepared.devicesHeld, laptop));
  }

  TEST_METHOD(AShelfThatCanNotBeReadStopsNoStartAndIsForgotten)
  {
    Seat seat(CENTER);
    const Hash256 name = Encoding::KeptShelfName(seat.house.rootKeys[0].Name());
    seat.Store().brokerValues[name] = Bytes{1, 2, 3};
    seat.Start();
    Assert::IsTrue(seat.Knows(seat.house.devices[CENTER].name));
    Assert::IsTrue(seat.machine.RunUntil([&seat, &name] { return !seat.Store().brokerValues.contains(name); }),
                   L"what can't be read stayed in the store");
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
