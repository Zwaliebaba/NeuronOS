// Tests/BrokerCoreTests/VersionJudgingTests.cpp
//
// What the broker answers when the object store asks whether every version from one of them up to the head is
// admitted (ADR-130, BrokerCore/VersionJudging.h).
#include "pch.h"
#include "BrokerCore/Broker.h"
#include "BrokerCore/VersionJudging.h"
#include "Tests/BrokerCoreTests/Books.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/Machine.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{

namespace
{

using Encoding::RecordVerdict;
using Encoding::VersionsVerdict;

[[nodiscard]] Hash256 NameOf(const Bytes& _change)
{
  return Crypto::HashOf(Crypto::HashKind::Change, _change);
}

/// A write to the ledger, which the center decides, as the next link of a device's chain.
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
  _house.Extend(_device, NameOf(change), Encoding::LinkKind::Change);
  return change;
}

/// The laptop's broker, whose store holds what the center wrote to the ledger.
struct Seat
{
  explicit Seat(Household& _house, std::vector<Bytes> _writes)
    : house(_house),
      machine(_house, {LAPTOP})
  {
    machine.At(0).store.writes[house.ledger] = std::move(_writes);
    machine.Start();
    Assert::IsTrue(machine.RunUntil([this] { return machine.HasSaid("is ready"); }));
  }

  [[nodiscard]] Encoding::VersionsJudged Judge(const Bytes& _version, const Bytes& _head)
  {
    return ResultOf<Encoding::VersionsJudged>(
      machine.AskAsStore(0, Encoding::JudgeVersions{.object = house.ledger, .version = NameOf(_version), .head = NameOf(_head)}));
  }

  [[nodiscard]] RecordVerdict Offer(const Encoding::SignedRecord& _event)
  {
    const auto answer = machine.AskAsStore(0, Encoding::TakeKeyEvents{{_event}});
    const RecordVerdict verdict = ResultOf<Encoding::KeyEventsTaken>(answer).verdicts.front();
    if (verdict == RecordVerdict::Taken)
    {
      machine.At(0).store.events.push_back(_event);
    }
    return verdict;
  }

  /// A round with that device has read its key events to their end.
  void Hear(std::size_t _device)
  {
    machine.ReadLogOf(0, house.devices[_device].name);
  }

  Household& house;
  Machine machine;
};

void AreEqual(VersionsVerdict _expected, const Encoding::VersionsJudged& _judged, const wchar_t* _message = L"")
{
  Assert::AreEqual(static_cast<int>(_expected), static_cast<int>(_judged.verdict), _message);
}

} // namespace

TEST_CLASS(VersionJudgingTests)
{
public:
  TEST_METHOD(VersionsAreAdmittedOnAViewThatADeviceWhichSignedNoneOfThemMadeFresh)
  {
    Household house;
    const Bytes first = WriteLedger(house, CENTER, house.ledger);
    const Bytes second = WriteLedger(house, CENTER, NameOf(first));
    const Bytes third = WriteLedger(house, CENTER, NameOf(second));
    Seat seat(house, {first, second, third});

    // Nobody was heard from: a suspension of the center could be on its way.
    AreEqual(VersionsVerdict::NotYet, seat.Judge(first, third), L"said on a view that nobody made fresh");
    // The center signed them, so it is no witness for its own work while there is a third device.
    seat.Hear(CENTER);
    AreEqual(VersionsVerdict::NotYet, seat.Judge(first, third), L"the device that signed them vouched for them");
    seat.Hear(EDGE);
    const Encoding::VersionsJudged judged = seat.Judge(first, third);
    AreEqual(VersionsVerdict::Admitted, judged);
    Assert::IsTrue(judged.value == NameOf(third));
    Assert::IsTrue(judged.identityTurn.has_value(), L"the log as it stands has a name");
    AreEqual(VersionsVerdict::Admitted, seat.Judge(second, third));
    AreEqual(VersionsVerdict::Admitted, seat.Judge(third, third));
  }

  TEST_METHOD(AnotherHeadThanTheStoreSawOrAVersionThatIsNotThereIsNoYes)
  {
    Household house;
    const Bytes first = WriteLedger(house, CENTER, house.ledger);
    const Bytes second = WriteLedger(house, CENTER, NameOf(first));
    Seat seat(house, {first, second});
    seat.Hear(EDGE);
    const Encoding::VersionsJudged judged = seat.Judge(first, first);
    AreEqual(VersionsVerdict::NotYet, judged, L"the store named a head that is none");
    Assert::IsFalse(judged.value.has_value(), L"a head was named as the value without being admitted");
    Household other;
    const Bytes unknown = WriteLedger(other, CENTER, Filled(0x5c));
    AreEqual(VersionsVerdict::NotYet, seat.Judge(unknown, second));
    // And an object that the store does not hold.
    const auto answer =
      seat.machine.AskAsStore(0, Encoding::JudgeVersions{.object = Filled(0x5d), .version = NameOf(first), .head = NameOf(second)});
    AreEqual(VersionsVerdict::NotYet, ResultOf<Encoding::VersionsJudged>(answer));
  }

  TEST_METHOD(TwoHeadsAreNotAdmitted)
  {
    Household house;
    const Bytes first = WriteLedger(house, CENTER, house.ledger);
    const Bytes second = WriteLedger(house, CENTER, NameOf(first));
    const Bytes beside = WriteLedger(house, CENTER, NameOf(first));
    Seat seat(house, {first, second, beside});
    seat.Hear(EDGE);
    AreEqual(VersionsVerdict::NotAdmitted, seat.Judge(first, beside));
  }

  TEST_METHOD(AWriteOfADeviceThatDoesNotDecideKeepsNothing)
  {
    // The node writes to the ledger, and the center's next write follows that. It is no part of the order.
    Household house;
    const Bytes first = WriteLedger(house, CENTER, house.ledger);
    const Bytes stray = WriteLedger(house, EDGE, NameOf(first));
    const Bytes second = WriteLedger(house, CENTER, NameOf(stray));
    const Bytes last = WriteLedger(house, EDGE, NameOf(second));
    Seat seat(house, {first, stray, second, last});
    seat.Hear(EDGE);
    const Encoding::VersionsJudged judged = seat.Judge(first, second);
    AreEqual(VersionsVerdict::Admitted, judged, L"one write that any device can make kept every version");
    Assert::IsTrue(judged.value == NameOf(second));
  }

  TEST_METHOD(AVersionAboveASuspensionsCutIsNotAdmitted)
  {
    Household house;
    const Bytes first = WriteLedger(house, CENTER, house.ledger);
    const Encoding::ItemLink cut = house.chains[CENTER].end;
    const Bytes second = WriteLedger(house, CENTER, NameOf(first));
    Seat seat(house, {first, second});
    seat.Hear(EDGE);
    AreEqual(VersionsVerdict::Admitted, seat.Judge(first, second));
    Assert::AreEqual(static_cast<int>(RecordVerdict::Taken), static_cast<int>(seat.Offer(house.Suspension(LAPTOP, CENTER, cut))));
    const Encoding::VersionsJudged held = seat.Judge(first, second);
    AreEqual(VersionsVerdict::NotAdmitted, held, L"a version that is held for review was said to be admitted");
    // The value is the first now, and the second is what nothing follows: no value is named rather than the wrong one.
    Assert::IsFalse(held.value.has_value(), L"a version above the cut was named as the value");
  }

  TEST_METHOD(WhereAnHeirDecidesTheValueIsWhereItsOrderEnds)
  {
    // The center wrote three versions and is removed, and the laptop takes over after the first. The other two are no
    // part of the order, though nothing follows the third: the value is the first, and that is what a device that gave
    // the first up has to fetch again.
    Household house;
    const Bytes first = WriteLedger(house, CENTER, house.ledger);
    const Encoding::ItemLink start = house.chains[CENTER].end;
    const Bytes second = WriteLedger(house, CENTER, NameOf(first));
    const Bytes third = WriteLedger(house, CENTER, NameOf(second));
    Seat seat(house, {first, second, third});
    seat.Hear(EDGE);
    AreEqual(VersionsVerdict::Admitted, seat.Judge(first, third));
    Assert::AreEqual(static_cast<int>(RecordVerdict::Taken), static_cast<int>(seat.Offer(house.RootEvent(Encoding::RemoveDevice{
                                                               .device = house.devices[CENTER].name,
                                                               .cut = house.chains[CENTER].end,
                                                               .heir = Encoding::Heir{.device = house.devices[LAPTOP].name, .start = start},
                                                               .keeps = {}}))));
    const Encoding::VersionsJudged judged = seat.Judge(first, third);
    AreEqual(VersionsVerdict::NotAdmitted, judged, L"versions above the heir's start are held, and were said to be admitted");
    Assert::IsTrue(judged.value == NameOf(first), L"the value is not where the heir's order ends");
    // They stay held, so nothing more of this object is admitted, also when the store asks with the right head.
    AreEqual(VersionsVerdict::NotAdmitted, seat.Judge(first, first));
  }

  TEST_METHOD(OnceTheHeirHasWrittenItsWriteIsTheValue)
  {
    // As before, and the laptop has written after the first version. Two writes have nothing that follows them, the
    // center's third and the heir's, and the heir's is the value.
    Household house;
    const Bytes first = WriteLedger(house, CENTER, house.ledger);
    const Encoding::ItemLink start = house.chains[CENTER].end;
    const Bytes second = WriteLedger(house, CENTER, NameOf(first));
    const Bytes third = WriteLedger(house, CENTER, NameOf(second));
    const Hash256 removal =
      house.AddRootEvent(Encoding::RemoveDevice{.device = house.devices[CENTER].name,
                                                .cut = house.chains[CENTER].end,
                                                .heir = Encoding::Heir{.device = house.devices[LAPTOP].name, .start = start},
                                                .keeps = {}});
    house.position = {removal}; // the heir writes as one that knows it is the heir
    const Bytes heirs = WriteLedger(house, LAPTOP, NameOf(first));
    Seat seat(house, {first, second, third, heirs});
    seat.Hear(EDGE);
    const Encoding::VersionsJudged judged = seat.Judge(first, heirs);
    Assert::IsTrue(judged.value == NameOf(heirs), L"two writes that nothing follows left the value unnamed");
    AreEqual(VersionsVerdict::NotAdmitted, judged);
    AreEqual(VersionsVerdict::Admitted, seat.Judge(heirs, heirs), L"the heir's own version, after which nothing is held");
  }

  TEST_METHOD(TheAnswerNamesTheBrokersViewAndAnotherViewWhileItReadsIsNoYes)
  {
    Household house;
    const Bytes first = WriteLedger(house, CENTER, house.ledger);
    const Bytes second = WriteLedger(house, CENTER, NameOf(first));
    Seat seat(house, {first, second});
    seat.Hear(EDGE);
    const Encoding::VersionsJudged before = seat.Judge(first, second);
    AreEqual(VersionsVerdict::Admitted, before);
    Assert::IsTrue(seat.Judge(first, second).view == before.view, L"nothing was taken, and the view has another number");
    Assert::AreEqual(static_cast<int>(RecordVerdict::Taken),
                     static_cast<int>(seat.Offer(house.Suspension(LAPTOP, EDGE, house.chains[EDGE].end))));
    Assert::IsTrue(seat.Judge(first, second).view > before.view, L"a suspension was taken, and the view has the same number");
  }

  TEST_METHOD(AViewThatMovesWhileTheWritesAreReadIsNoYes)
  {
    Household house;
    std::vector<Bytes> writes{WriteLedger(house, CENTER, house.ledger)};
    for (int count = 0; count != 7; ++count)
    {
      writes.push_back(WriteLedger(house, CENTER, NameOf(writes.back())));
    }
    Seat seat(house, writes);
    seat.Hear(EDGE);
    seat.Hear(CENTER);
    AreEqual(VersionsVerdict::Admitted, seat.Judge(writes.front(), writes.back()));
    // The question is asked, and the edge device is removed while the broker reads the writes page by page. The
    // removal takes nothing from these versions, and leaves two devices, of which the other one makes the view fresh.
    Installation& place = seat.machine.At(0);
    const Encoding::SignedRecord removal =
      house.RootEvent(Encoding::RemoveDevice{.device = house.devices[EDGE].name, .cut = {}, .heir = {}, .keeps = {}});
    StoreAsked& judging = place.storeAsked.emplace_back(StoreAsked{
      .request = Encoding::JudgeVersions{.object = house.ledger, .version = NameOf(writes.front()), .head = NameOf(writes.back())},
      .timeLeftNanoseconds = 20 * SECOND});
    StoreAsked& taking =
      place.storeAsked.emplace_back(StoreAsked{.request = Encoding::TakeKeyEvents{{removal}}, .timeLeftNanoseconds = 20 * SECOND});
    Assert::IsTrue(seat.machine.RunUntil([&judging, &taking] { return judging.end.index() != 0 && taking.end.index() != 0; }));
    Assert::AreEqual(
      static_cast<int>(RecordVerdict::Taken),
      static_cast<int>(ResultOf<Encoding::KeyEventsTaken>(std::get<Encoding::StoreToBrokerAnswer>(taking.end)).verdicts.front()));
    AreEqual(VersionsVerdict::NotYet, ResultOf<Encoding::VersionsJudged>(std::get<Encoding::StoreToBrokerAnswer>(judging.end)),
             L"said on a view that changed while the writes were read");
    place.store.events.push_back(removal);
    AreEqual(VersionsVerdict::Admitted, seat.Judge(writes.front(), writes.back()), L"asked again on the view as it is now");
  }

  TEST_METHOD(NothingIsAdmittedWhileTheIdentityIsContested)
  {
    Household house;
    const Bytes first = WriteLedger(house, CENTER, house.ledger);
    const Bytes second = WriteLedger(house, CENTER, NameOf(first));
    const Encoding::SignedRecord rival =
      house.RootEvent(Encoding::ReplaceRootKey{.removedKey = house.rootKeys[0].Name(), .addedKey = TestKey(6).Group()}, 1);
    const Encoding::SignedRecord own =
      house.RootEvent(Encoding::ReplaceRootKey{.removedKey = house.rootKeys[1].Name(), .addedKey = TestKey(5).Group()});
    Seat seat(house, {first, second});
    seat.Hear(EDGE);
    AreEqual(VersionsVerdict::Admitted, seat.Judge(first, second));
    Assert::IsTrue(seat.Offer(own) == RecordVerdict::Taken);
    Assert::IsTrue(seat.Offer(rival) == RecordVerdict::Taken);
    AreEqual(VersionsVerdict::NotYet, seat.Judge(first, second), L"nobody can suspend anything during a contest");
  }

  // The name of the log as it stands is what a store's counts hold on to (ADR-130): anything after which held work may
  // count again gives another one, and nothing else does.
  TEST_METHOD(ASuspensionALiftAndAcceptedHeldWorkEachGiveTheLogAnotherName)
  {
    Household house;
    const Bytes first = WriteLedger(house, CENTER, house.ledger);
    const Bytes second = WriteLedger(house, CENTER, NameOf(first));
    // The edge has signed something, so that its chain has a link to cut at and to accept up to.
    static_cast<void>(WriteLedger(house, EDGE, NameOf(second)));
    Seat seat(house, {first, second});
    seat.Hear(EDGE);
    std::set<Hash256> names;
    const auto name = [&]
    {
      const Encoding::VersionsJudged judged = seat.Judge(first, second);
      Assert::IsTrue(judged.identityTurn.has_value());
      return judged.identityTurn.value_or(Hash256{});
    };
    names.insert(name());
    Assert::IsTrue(name() == *names.begin(), L"the same log has two names");

    const Encoding::SignedRecord suspension = house.Suspension(CENTER, EDGE, house.chains[EDGE].end);
    house.Show(suspension);
    Assert::AreEqual(static_cast<int>(RecordVerdict::Taken), static_cast<int>(seat.Offer(suspension)));
    Assert::IsTrue(names.insert(name()).second, L"a suspension left the name as it was");

    const Hash256 lift = house.AddRootEvent(
      Encoding::LiftSuspension{.device = house.devices[EDGE].name, .accepted = Encoding::AcceptNothing{}, .reaches = {}});
    Assert::AreEqual(static_cast<int>(RecordVerdict::Taken), static_cast<int>(seat.Offer(house.events.back())));
    Assert::IsTrue(names.insert(name()).second, L"a lift left the name as it was");
    static_cast<void>(lift);

    static_cast<void>(
      house.AddRootEvent(Encoding::AcceptHeldWork{.device = house.devices[EDGE].name, .last = house.chains[EDGE].end, .reaches = {}}));
    Assert::AreEqual(static_cast<int>(RecordVerdict::Taken), static_cast<int>(seat.Offer(house.events.back())));
    Assert::IsTrue(names.insert(name()).second, L"held work was accepted and the name is as it was");
  }

  TEST_METHOD(TheLogHasTheSameNameAfterAStartAndInWhateverOrderItsEventsCame)
  {
    Household house;
    const Bytes first = WriteLedger(house, CENTER, house.ledger);
    const Bytes second = WriteLedger(house, CENTER, NameOf(first));
    const Encoding::SignedRecord suspension = house.Suspension(CENTER, EDGE, house.chains[EDGE].end);
    const Encoding::SignedRecord removal =
      house.RootEvent(Encoding::RemoveDevice{.device = house.devices[EDGE].name, .cut = {}, .heir = {}, .keeps = {}});
    const auto nameAfter = [&](const std::vector<Encoding::SignedRecord>& _offered, bool _isFromStart)
    {
      Household copy = house;
      if (_isFromStart)
      {
        // What a broker that starts finds in its store.
        copy.events.insert(copy.events.end(), _offered.begin(), _offered.end());
      }
      Seat seat(copy, {first, second});
      if (!_isFromStart)
      {
        for (const Encoding::SignedRecord& event : _offered)
        {
          Assert::AreEqual(static_cast<int>(RecordVerdict::Taken), static_cast<int>(seat.Offer(event)));
        }
      }
      return seat.Judge(first, second).identityTurn;
    };
    const auto one = nameAfter({suspension, removal}, false);
    Assert::IsTrue(one.has_value());
    Assert::IsTrue(one == nameAfter({removal, suspension}, false), L"the order of arrival gave another name");
    Assert::IsTrue(one == nameAfter({suspension, removal}, true), L"a start gave another name");
    Assert::IsTrue(one != nameAfter({suspension}, false), L"an event more gave the same name");
  }

  TEST_METHOD(AnEventThatCanBeLeftOutIsNotInTheLogsName)
  {
    const auto event = [](std::uint8_t _fill)
    {
      Rules::KeyEvent made;
      made.id = Filled(_fill);
      return made;
    };
    Rules::JudgedLog with;
    with.events = {event(1), event(2), event(3)};
    with.standings = {Rules::EventStanding::Counts, Rules::EventStanding::NotAuthorized, Rules::EventStanding::Counts};
    with.isSpent = {0, 1, 0};
    Rules::JudgedLog without;
    without.events = {event(1), event(3)};
    without.standings = {Rules::EventStanding::Counts, Rules::EventStanding::Counts};
    without.isSpent = {0, 0};
    Assert::IsTrue(BrokerCore::IdentityTurnOf(with) == BrokerCore::IdentityTurnOf(without), L"a spent event moved the name");

    Rules::JudgedLog kept = with;
    kept.isSpent = {0, 0, 0};
    Assert::IsTrue(BrokerCore::IdentityTurnOf(kept) != BrokerCore::IdentityTurnOf(without), L"an event that stays is not in the name");
    Rules::JudgedLog voided = without;
    voided.standings[1] = Rules::EventStanding::Void;
    Assert::IsTrue(BrokerCore::IdentityTurnOf(voided) != BrokerCore::IdentityTurnOf(without), L"a standing is not in the name");
    Rules::JudgedLog contested = without;
    contested.isContested = true;
    Assert::IsTrue(BrokerCore::IdentityTurnOf(contested) != BrokerCore::IdentityTurnOf(without), L"a contest is not in the name");
  }
};

} // namespace Neuron::BrokerCoreTests
