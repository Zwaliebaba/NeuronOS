// Tests/RulesTests/KeyEventLogTests.cpp
//
// Known answers for the rules that judge a key-event log, each written from a sentence of Design/Identity.md,
// "Concurrent identity events" and "Device lifecycle", or from a decision of ADR-032. The tests whose names begin with
// Finding are checked counterexamples: orderings in which the design does not do what it says (ADR-032).
#include "pch.h"
#include "Tests/RulesTests/LogWorld.h"
#include "Rules/KeyEventLists.h"
#include "Rules/KeyEventLog.h"

#include <algorithm>
#include <cstdint>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RulesTests
{

namespace
{

using Rules::EventStanding;
using Rules::KeyEventKind;

[[nodiscard]] std::size_t Count(const Rules::JudgedLog& _log, EventStanding _standing, KeyEventKind _kind) noexcept
{
  std::size_t count = 0;
  for (std::size_t index = 0; index < _log.events.size(); ++index)
  {
    count += _log.standings[index] == _standing && _log.events[index].kind == _kind ? 1u : 0u;
  }
  return count;
}

[[nodiscard]] std::size_t SpentCount(const Rules::JudgedLog& _log) noexcept
{
  return static_cast<std::size_t>(std::count(_log.isSpent.begin(), _log.isSpent.end(), std::uint8_t{1}));
}

void Expect(const Rules::JudgedLog& _log, const Crypto::Hash256& _id, EventStanding _expected)
{
  Assert::IsTrue(StandingOfEvent(_log, _id) == _expected);
}

} // namespace

TEST_CLASS(KeyEventLogTests)
{
public:
  TEST_METHOD(TheHouseholdCounts)
  {
    const Rules::JudgedLog judged = Household().Judge();
    Assert::IsTrue(judged.fault == Rules::LogFault::None);
    for (const EventStanding standing : judged.standings)
    {
      Assert::IsTrue(standing == EventStanding::Counts);
    }
    Assert::IsTrue(judged.hasInception);
    Assert::IsFalse(judged.isContested);
    Assert::IsTrue(judged.rootKeys[0] == FIRST_KEY && judged.rootKeys[1] == SECOND_KEY);
    Assert::IsTrue(judged.fallbackCommitment == FALLBACK_KEY);
    Assert::IsTrue(Rules::MemberCount(judged) == 3);
    const Rules::DeviceStanding node = Rules::StandingOf(judged, NODE);
    Assert::IsTrue(node.isYours && !node.isRemoved && !node.isSuspended && !node.isInteractive && node.role == Rules::DeviceRole::Node);
  }

  TEST_METHOD(AnIdentityIsTheHashOfItsFirstEvent)
  {
    // A second inception is not this identity's, and an event that rests on it alone rests on nothing.
    World world = Household();
    world.Add(MakeInception(Id(20), THIRD_KEY, FOURTH_KEY, FALLBACK_KEY), {});
    world.Add(MakeAddDevice(Id(21), THIRD_KEY, Rules::DeviceRole::Home, true), {Id(20)});
    const Rules::JudgedLog judged = world.Judge();
    Expect(judged, Id(20), EventStanding::NotAuthorized);
    Expect(judged, Id(21), EventStanding::NotAuthorized);
    Assert::IsFalse(Rules::StandingOf(judged, Id(21)).isYours);
  }

  TEST_METHOD(OnlyARootKeyAddsADevice)
  {
    World world = Household();
    world.AddAfterAll(MakeAddDevice(Id(20), LAPTOP, Rules::DeviceRole::Home, true));
    world.AddAfterAll(MakeAddDevice(Id(21), THIRD_KEY, Rules::DeviceRole::Home, true));
    const Rules::JudgedLog judged = world.Judge();
    Expect(judged, Id(20), EventStanding::NotAuthorized);
    Expect(judged, Id(21), EventStanding::NotAuthorized);
    Assert::IsTrue(Rules::MemberCount(judged) == 3);
  }

  TEST_METHOD(AnyOneInteractiveDeviceSuspends)
  {
    World world = Household();
    world.AddAfterAll(MakeSuspend(Id(20), PHONE, LAPTOP, LinkAt(LAPTOP_TAG, 2)));
    const Rules::JudgedLog judged = world.Judge();
    Expect(judged, Id(20), EventStanding::Counts);
    Assert::IsTrue(Rules::StandingOf(judged, LAPTOP).isSuspended);
    Assert::IsFalse(Rules::StandingOf(judged, PHONE).isSuspended);
  }

  TEST_METHOD(AHeadlessDeviceNeverSuspendsAnother)
  {
    World world = Household();
    world.AddAfterAll(MakeSuspend(Id(20), NODE, LAPTOP, LinkAt(LAPTOP_TAG, 2)));
    const Rules::JudgedLog judged = world.Judge();
    Expect(judged, Id(20), EventStanding::NotAuthorized);
    Assert::IsFalse(Rules::StandingOf(judged, LAPTOP).isSuspended);
  }

  TEST_METHOD(ASuspensionTakesNothingFromTheSuspendedDevicesOwnKeyEvents)
  {
    // The laptop is suspended, has seen that, and suspends the phone all the same: the stolen bag.
    World world = Household();
    world.AddAfterAll(MakeSuspend(Id(20), PHONE, LAPTOP, LinkAt(LAPTOP_TAG, 2)));
    world.AddAfterAll(MakeSuspend(Id(21), LAPTOP, PHONE, LinkAt(PHONE_TAG, 0)));
    const Rules::JudgedLog judged = world.Judge();
    Expect(judged, Id(21), EventStanding::Counts);
    Assert::IsTrue(Rules::StandingOf(judged, PHONE).isSuspended);
  }

  TEST_METHOD(ALiftEndsOnlyTheSuspensionsItHadSeen)
  {
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    world.Add(MakeSuspend(Id(20), PHONE, LAPTOP, LinkAt(LAPTOP_TAG, 2)), household);
    world.Add(MakeLift(Id(21), FIRST_KEY, LAPTOP, Rules::LiftAccepts::Nothing), {Id(20)});
    Assert::IsFalse(Rules::StandingOf(world.Judge(), LAPTOP).isSuspended);
    // A suspension signed on another branch, which the root key had not seen when it lifted, still stands.
    world.Add(MakeSuspend(Id(22), PHONE, LAPTOP, LinkAt(LAPTOP_TAG, 1)), household);
    const Rules::JudgedLog judged = world.Judge();
    Expect(judged, Id(21), EventStanding::Counts);
    Expect(judged, Id(22), EventStanding::Counts);
    Assert::IsTrue(Rules::StandingOf(judged, LAPTOP).isSuspended);
  }

  TEST_METHOD(ARemovalVoidsWhatTheDeviceSignedThatItHadNotSeen)
  {
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    world.Add(MakeSuspend(Id(20), LAPTOP, PHONE, LinkAt(PHONE_TAG, 1)), household);
    world.Add(MakeRemove(Id(21), FIRST_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 2)), {Id(20)});
    world.Add(MakeSuspend(Id(22), LAPTOP, NODE, LinkAt(NODE_TAG, 0)), household);
    world.Add(MakeSuspend(Id(23), LAPTOP, NODE, LinkAt(NODE_TAG, 0)), {Id(21)});
    const Rules::JudgedLog judged = world.Judge();
    Expect(judged, Id(20), EventStanding::Counts);
    Expect(judged, Id(21), EventStanding::Counts);
    // A suspension does not say what its signer had seen (ADR-033): what the removal does not keep is void, whenever
    // it was signed.
    Expect(judged, Id(22), EventStanding::Void);
    Expect(judged, Id(23), EventStanding::Void);
    Assert::IsTrue(Rules::StandingOf(judged, LAPTOP).isRemoved);
    Assert::IsTrue(Rules::StandingOf(judged, PHONE).isSuspended);
    Assert::IsFalse(Rules::StandingOf(judged, NODE).isSuspended);
    Assert::IsTrue(Rules::MemberCount(judged) == 2);
  }

  TEST_METHOD(RemovingARootKeyVoidsWhatItSignedUnseenAndVoidSpreads)
  {
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    // The second key adds a tablet while apart; the tablet suspends the node. The first key, which has not seen
    // either, replaces the second key.
    world.Add(MakeAddDevice(Id(20), SECOND_KEY, Rules::DeviceRole::Cache, true), household);
    world.Add(MakeSuspend(Id(21), Id(20), NODE, LinkAt(NODE_TAG, 0)), {Id(20)});
    world.Add(MakeReplaceRootKey(Id(22), FIRST_KEY, SECOND_KEY, THIRD_KEY), household);
    // An event that merely saw a void event is unaffected.
    world.AddAfterAll(MakeAddDevice(Id(23), THIRD_KEY, Rules::DeviceRole::Home, true));
    const Rules::JudgedLog judged = world.Judge();
    Expect(judged, Id(22), EventStanding::Counts);
    Expect(judged, Id(20), EventStanding::Void);
    Expect(judged, Id(21), EventStanding::Void);
    Expect(judged, Id(23), EventStanding::Counts);
    Assert::IsFalse(Rules::StandingOf(judged, Id(20)).isYours);
    Assert::IsFalse(Rules::StandingOf(judged, NODE).isSuspended);
    Assert::IsTrue(judged.rootKeys[0] == FIRST_KEY && judged.rootKeys[1] == THIRD_KEY);
    Assert::IsFalse(judged.isContested);
    // The phone, which the second key added before, was seen by the removal and stays.
    Assert::IsTrue(Rules::StandingOf(judged, PHONE).isYours);
  }

  TEST_METHOD(TwoRootKeysThatRemoveEachOtherLeaveTheIdentityContested)
  {
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    world.Add(MakeReplaceRootKey(Id(20), FIRST_KEY, SECOND_KEY, THIRD_KEY), household);
    world.Add(MakeReplaceRootKey(Id(21), SECOND_KEY, FIRST_KEY, FOURTH_KEY), household);
    // Nothing that needs root authority proceeds while it is contested; a suspension is not such a thing. The new
    // device's addition rests on the inception, which gives its signer the authority, and is void because neither
    // side of the contest had seen it.
    world.AddAfterAll(MakeAddDevice(Id(22), FIRST_KEY, Rules::DeviceRole::Home, true));
    world.AddAfterAll(MakeSuspend(Id(23), PHONE, LAPTOP, LinkAt(LAPTOP_TAG, 1)));
    const Rules::JudgedLog judged = world.Judge();
    Expect(judged, Id(20), EventStanding::Void);
    Expect(judged, Id(21), EventStanding::Void);
    Expect(judged, Id(22), EventStanding::Void);
    Expect(judged, Id(23), EventStanding::Counts);
    Assert::IsTrue(judged.isContested);
    Assert::IsTrue(judged.rootKeys[0] == FIRST_KEY && judged.rootKeys[1] == SECOND_KEY);
    Assert::IsTrue(Rules::MemberCount(judged) == 3);
  }

  TEST_METHOD(FindingARemovedRootKeyStillContests)
  {
    // Identity.md, rule 6: "A root key that has been removed can't cause it afterwards: by rule 3, whatever it signs
    // that its removal had not seen is void." The log can't tell afterwards from while apart. The second key was
    // removed long ago, and the removal was seen by everything since. Whoever holds that security key and its PIN signs
    // a removal of the first key and says it had seen only the inception. Each removal had not seen the other, which
    // is rule 6's own case, and no function of the log tells the two apart.
    World world = Household();
    world.AddAfterAll(MakeReplaceRootKey(Id(20), FIRST_KEY, SECOND_KEY, THIRD_KEY));
    world.AddAfterAll(MakeAddDevice(Id(21), THIRD_KEY, Rules::DeviceRole::Home, true));
    Assert::IsFalse(world.Judge().isContested);

    world.Add(MakeReplaceRootKey(Id(22), SECOND_KEY, FIRST_KEY, FOURTH_KEY), {INCEPTION});
    const Rules::JudgedLog judged = world.Judge();
    Assert::IsTrue(judged.isContested);
    Expect(judged, Id(20), EventStanding::Void);
    Expect(judged, Id(22), EventStanding::Void);
    // The removed key is a root key again, and the device its replacement added is no longer yours.
    Assert::IsTrue(judged.rootKeys[1] == SECOND_KEY);
    Expect(judged, Id(21), EventStanding::Void);
  }

  TEST_METHOD(WhileContestedARemovedDeviceStaysRemoved)
  {
    // ADR-032, finding 1. A laptop was stolen together with the old security key. The second key was replaced, and
    // the laptop was removed afterwards. The thief back-dates a removal of the first key to the household as it was.
    // Both replacements are void, and the removal of the laptop would be void with them, because the back-dated event
    // had not seen it. It is kept: the laptop stays removed and its cut holds while the identity is contested.
    World world = Household();
    world.AddAfterAll(MakeReplaceRootKey(Id(20), FIRST_KEY, SECOND_KEY, THIRD_KEY));
    world.AddAfterAll(MakeRemoveWithHeir(Id(21), THIRD_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 1), PHONE, LinkAt(LAPTOP_TAG, 1)));
    Assert::IsTrue(Rules::StandingOf(world.Judge(), LAPTOP).isRemoved);

    world.Add(MakeReplaceRootKey(Id(22), SECOND_KEY, FIRST_KEY, FOURTH_KEY), HouseholdFrontier());
    // The same holds for the thief: with the old key it removes the phone from the old past, and that is kept too.
    world.Add(MakeRemove(Id(23), SECOND_KEY, PHONE, LinkAt(PHONE_TAG, 1)), HouseholdFrontier());
    Rules::JudgedLog judged = world.Judge();
    Assert::IsTrue(judged.isContested);
    Expect(judged, Id(21), EventStanding::Kept);
    Expect(judged, Id(23), EventStanding::Kept);
    Assert::IsTrue(Rules::StandingOf(judged, LAPTOP).isRemoved && Rules::StandingOf(judged, PHONE).isRemoved);
    // A kept removal names no heir: nothing gains authority while contested.
    Assert::IsFalse(Rules::HeirOf(judged, LAPTOP).isNamed);

    // The switch ends the contest and what was only kept: the owner removes again what is to stay removed.
    world.AddAfterAll(MakeSwitch(Id(24), FIRST_KEY, FALLBACK_KEY, FIRST_KEY, FIFTH_KEY, NEXT_FALLBACK_KEY));
    judged = world.Judge();
    Assert::IsFalse(judged.isContested);
    Expect(judged, Id(21), EventStanding::Void);
    Expect(judged, Id(23), EventStanding::Void);
    Assert::IsFalse(Rules::StandingOf(judged, PHONE).isRemoved);
    world.AddAfterAll(MakeRemove(Id(25), FIFTH_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 1)));
    Assert::IsTrue(Rules::StandingOf(world.Judge(), LAPTOP).isRemoved);
  }

  TEST_METHOD(WhileContestedNothingRestsOnRootAuthorityThatAContestingEventHadNotSeen)
  {
    // ADR-032. After the conflict above, whoever holds the removed key signs a device in from an old past. Without
    // this rule nothing would void it: the removal that would have is void itself.
    World world = Household();
    world.AddAfterAll(MakeReplaceRootKey(Id(20), FIRST_KEY, SECOND_KEY, THIRD_KEY));
    world.Add(MakeReplaceRootKey(Id(21), SECOND_KEY, FIRST_KEY, FOURTH_KEY), {INCEPTION});
    world.Add(MakeAddDevice(Id(22), SECOND_KEY, Rules::DeviceRole::Home, true), {INCEPTION});
    const Rules::JudgedLog judged = world.Judge();
    Assert::IsTrue(judged.isContested);
    Expect(judged, Id(22), EventStanding::Void);
    Assert::IsFalse(Rules::StandingOf(judged, Id(22)).isYours);
    // It costs what the removed key's holder chose not to have seen: the three devices were added after the inception.
    Assert::IsTrue(Rules::MemberCount(judged) == 0);
  }

  TEST_METHOD(OfTwoReplacementsOfOneRootKeyTheLowerHashStands)
  {
    // ADR-032: replaced on the road and again at home. One key signed both, so nothing is contested.
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    world.Add(MakeReplaceRootKey(Id(21), FIRST_KEY, SECOND_KEY, FOURTH_KEY), household);
    world.Add(MakeReplaceRootKey(Id(20), FIRST_KEY, SECOND_KEY, THIRD_KEY), household);
    world.Add(MakeAddDevice(Id(22), FOURTH_KEY, Rules::DeviceRole::Home, true), {Id(21)});
    const Rules::JudgedLog judged = world.Judge();
    Expect(judged, Id(20), EventStanding::Counts);
    Expect(judged, Id(21), EventStanding::Void);
    Expect(judged, Id(22), EventStanding::Void);
    Assert::IsFalse(judged.isContested);
    Assert::IsTrue(judged.rootKeys[0] == FIRST_KEY && judged.rootKeys[1] == THIRD_KEY);
  }

  TEST_METHOD(OfTwoReplacementsOfOneRootKeyTheLowerHashStandsAlsoWhenItNamesTheOther)
  {
    // ADR-151: what a replacement says it had seen of another does not decide between them. If it did, a third could
    // be void beside the first and stand against the second, which stands against the first.
    World world = Household();
    const std::vector<Crypto::Hash256> household{INCEPTION, LAPTOP, PHONE, NODE};
    world.AddNaming(MakeReplaceRootKey(Id(21), FIRST_KEY, SECOND_KEY, FOURTH_KEY), household);
    world.AddNaming(MakeReplaceRootKey(Id(20), FIRST_KEY, SECOND_KEY, THIRD_KEY), {INCEPTION, LAPTOP, PHONE, NODE, Id(21)});
    const Rules::JudgedLog judged = world.Judge();
    Expect(judged, Id(20), EventStanding::Counts);
    Expect(judged, Id(21), EventStanding::Void);
    Assert::IsFalse(judged.isContested);
    Assert::IsTrue(judged.rootKeys[0] == FIRST_KEY && judged.rootKeys[1] == THIRD_KEY);
  }

  TEST_METHOD(ThreeReplacementsOfOneRootKeyGiveOneAnswerHoweverTheyArrive)
  {
    // ADR-151. The second is lower than the first, and the third is lower than both and names the first. Before, each
    // was void beside one of the others, and a holder dropped the loser of any two, so that it ended with whichever
    // came last. Now the lowest that is held stands, and no replacement is left out because of another.
    World world = Household();
    const std::vector<Crypto::Hash256> household{INCEPTION, LAPTOP, PHONE, NODE};
    world.AddNaming(MakeReplaceRootKey(Id(30), FIRST_KEY, SECOND_KEY, THIRD_KEY), household);
    world.AddNaming(MakeReplaceRootKey(Id(25), FIRST_KEY, SECOND_KEY, FOURTH_KEY), household);
    world.AddNaming(MakeReplaceRootKey(Id(20), FIRST_KEY, SECOND_KEY, FIFTH_KEY), {INCEPTION, LAPTOP, PHONE, NODE, Id(30)});
    const std::vector<Rules::KeyEvent> all = world.Events();
    const std::size_t householdCount = all.size() - 3;
    for (std::uint32_t held = 1; held < 8; ++held)
    {
      std::vector<Rules::KeyEvent> events(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(householdCount));
      std::size_t lowest = 3;
      for (std::size_t place = 0; place < 3; ++place)
      {
        if ((held >> place & 1u) != 0)
        {
          events.push_back(all[householdCount + place]);
          lowest = place; // they were added from the highest hash down
        }
      }
      const Rules::JudgedLog judged = Rules::JudgeLog(events, INCEPTION);
      Assert::IsFalse(judged.isContested);
      Assert::IsTrue(SpentCount(judged) == 0);
      Assert::IsTrue(Count(judged, EventStanding::Counts, KeyEventKind::ReplaceRootKey) == 1);
      Expect(judged, all[householdCount + lowest].id, EventStanding::Counts);
      Assert::IsTrue(judged.rootKeys[0] == FIRST_KEY && judged.rootKeys[1] == all[householdCount + lowest].addedKey);
    }
  }

  TEST_METHOD(WhatTheKeyOfALosingReplacementSignedCanBeLeftOutAndTheReplacementCannot)
  {
    // ADR-151: the losing replacement stays, so that every holder works out which one stands from the same events. What
    // its key signed is of the layer below and is left out as before, or that key could fill the layer.
    World world = Household();
    const std::vector<Crypto::Hash256> household{INCEPTION, LAPTOP, PHONE, NODE};
    world.AddNaming(MakeReplaceRootKey(Id(21), FIRST_KEY, SECOND_KEY, FOURTH_KEY), household);
    world.AddNaming(MakeReplaceRootKey(Id(20), FIRST_KEY, SECOND_KEY, THIRD_KEY), household);
    world.Add(MakeAddDevice(Id(22), FOURTH_KEY, Rules::DeviceRole::Home, true), {Id(21)});
    const Rules::JudgedLog judged = world.Judge();
    Expect(judged, Id(21), EventStanding::Void);
    Expect(judged, Id(22), EventStanding::Void);
    Assert::IsTrue(judged.isSpent[Rules::FindEvent(judged, Id(21))] == 0);
    Assert::IsTrue(judged.isSpent[Rules::FindEvent(judged, Id(22))] == 1);
    Assert::IsTrue(SpentCount(judged) == 1);

    // Without it the holder judges the same.
    const Rules::JudgedLog kept = WithoutSpent(world, judged).Judge();
    Expect(kept, Id(20), EventStanding::Counts);
    Expect(kept, Id(21), EventStanding::Void);
    Assert::IsTrue(SpentCount(kept) == 0);
  }

  TEST_METHOD(AnEventThatRestsOnAnEventNobodyCouldSignHasNoAuthority)
  {
    // ADR-151. A root key replaces itself, which nobody may. Then it adds a device and writes that the addition rests on
    // that event beside the inception. Alone the first is refused for good, so a holder that was given the two apart
    // would wait for ever, and one that was given both at once would not.
    World world = Household();
    world.AddAfterAll(MakeReplaceRootKey(Id(20), FIRST_KEY, FIRST_KEY, THIRD_KEY));
    world.AddAfterAll(MakeAddDevice(Id(21), FIRST_KEY, Rules::DeviceRole::Home, true));
    world.drafts.back().restsOn.push_back(Id(20));
    world.AddAfterAll(MakeAddDevice(Id(22), FIRST_KEY, Rules::DeviceRole::Home, true));
    const Rules::JudgedLog judged = world.Judge();
    Expect(judged, Id(20), EventStanding::NotAuthorized);
    Expect(judged, Id(21), EventStanding::NotAuthorized);
    Expect(judged, Id(22), EventStanding::Counts);
    Assert::IsFalse(Rules::StandingOf(judged, Id(21)).isYours);
    Assert::IsTrue(SpentCount(judged) == 2);
  }

  TEST_METHOD(ARootKeyDoesNotReplaceItselfOrBringAKeyBack)
  {
    World world = Household();
    world.AddAfterAll(MakeReplaceRootKey(Id(20), FIRST_KEY, FIRST_KEY, THIRD_KEY));
    world.AddAfterAll(MakeReplaceRootKey(Id(21), FIRST_KEY, SECOND_KEY, THIRD_KEY));
    world.AddAfterAll(MakeReplaceRootKey(Id(22), FIRST_KEY, THIRD_KEY, SECOND_KEY));
    const Rules::JudgedLog judged = world.Judge();
    Expect(judged, Id(20), EventStanding::NotAuthorized);
    Expect(judged, Id(21), EventStanding::Counts);
    Expect(judged, Id(22), EventStanding::NotAuthorized);
  }

  TEST_METHOD(RemovingADeviceTwiceIsNotAConflict)
  {
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    world.Add(MakeRemoveWithHeir(Id(20), FIRST_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 3), PHONE, LinkAt(LAPTOP_TAG, 2)), household);
    world.Add(MakeRemoveWithHeir(Id(21), SECOND_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 2), NODE, LinkAt(LAPTOP_TAG, 1)), household);
    Rules::JudgedLog judged = world.Judge();
    Expect(judged, Id(20), EventStanding::Counts);
    Expect(judged, Id(21), EventStanding::Counts);
    Assert::IsFalse(judged.isContested);
    // The heir with the lower start stands.
    Rules::Heir heir = Rules::HeirOf(judged, LAPTOP);
    Assert::IsTrue(heir.isNamed && heir.device == NODE && heir.start.number == 1);
    Assert::IsTrue(Rules::IsLosingHeir(judged, LAPTOP, PHONE));
    Assert::IsFalse(Rules::IsLosingHeir(judged, LAPTOP, NODE));

    // Of two equal starts, the one whose event has the lower hash.
    world.Add(MakeRemoveWithHeir(Id(19), SECOND_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 2), PHONE, LinkAt(LAPTOP_TAG, 1)), household);
    judged = world.Judge();
    heir = Rules::HeirOf(judged, LAPTOP);
    Assert::IsTrue(heir.isNamed && heir.device == PHONE && heir.namedBy == Rules::FindEvent(judged, Id(19)));
  }

  TEST_METHOD(AnHeirIsADeviceOfYoursAndItsStartIsNeverAboveTheCut)
  {
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    world.Add(MakeRemoveWithHeir(Id(20), FIRST_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 2), LAPTOP, LinkAt(LAPTOP_TAG, 1)), household);
    world.Add(MakeRemoveWithHeir(Id(21), FIRST_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 2), Id(99), LinkAt(LAPTOP_TAG, 1)), household);
    world.Add(MakeRemoveWithHeir(Id(22), FIRST_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 2), PHONE, LinkAt(LAPTOP_TAG, 3)), household);
    const Rules::JudgedLog judged = world.Judge();
    Expect(judged, Id(20), EventStanding::NotAuthorized);
    // It rests on the addition of a device that is not held, and waits for it.
    Expect(judged, Id(21), EventStanding::Incomplete);
    Expect(judged, Id(22), EventStanding::NotAuthorized);
    Assert::IsFalse(Rules::StandingOf(judged, LAPTOP).isRemoved);
  }

  TEST_METHOD(AnHeirIsNamedLaterOnlyForADeviceRemovedWithoutOne)
  {
    World world = Household();
    world.AddAfterAll(MakeNameHeir(Id(19), FIRST_KEY, LAPTOP, PHONE, LinkAt(LAPTOP_TAG, 1)));
    world.AddAfterAll(MakeRemove(Id(20), FIRST_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 2)));
    Assert::IsFalse(Rules::HeirOf(world.Judge(), LAPTOP).isNamed);
    world.AddAfterAll(MakeNameHeir(Id(21), SECOND_KEY, LAPTOP, PHONE, LinkAt(LAPTOP_TAG, 3)));
    world.AddAfterAll(MakeNameHeir(Id(22), SECOND_KEY, LAPTOP, PHONE, LinkAt(LAPTOP_TAG, 1)));
    world.AddAfterAll(MakeNameHeir(Id(23), SECOND_KEY, LAPTOP, NODE, LinkAt(LAPTOP_TAG, 0)));
    const Rules::JudgedLog judged = world.Judge();
    Expect(judged, Id(19), EventStanding::NotAuthorized);
    Expect(judged, Id(21), EventStanding::NotAuthorized);
    Expect(judged, Id(22), EventStanding::Counts);
    // Nothing changes hands again by naming: there is no failover.
    Expect(judged, Id(23), EventStanding::NotAuthorized);
    const Rules::Heir heir = Rules::HeirOf(judged, LAPTOP);
    Assert::IsTrue(heir.isNamed && heir.device == PHONE && heir.start.number == 1);
  }

  TEST_METHOD(ASwitchVoidsWhatItHadNotSeen)
  {
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    // Forged: a root signature nobody of yours made adds a device and removes the node. You switch from the last
    // state you know to be yours.
    world.Add(MakeAddDevice(Id(20), FIRST_KEY, Rules::DeviceRole::Home, true), household);
    world.Add(MakeRemove(Id(21), FIRST_KEY, NODE, LinkAt(NODE_TAG, 0)), household);
    world.Add(MakeSuspend(Id(22), PHONE, LAPTOP, LinkAt(LAPTOP_TAG, 1)), household);
    world.Add(MakeSwitch(Id(23), SECOND_KEY, FALLBACK_KEY, THIRD_KEY, FOURTH_KEY, NEXT_FALLBACK_KEY), household);
    world.AddAfterAll(MakeAddDevice(Id(24), THIRD_KEY, Rules::DeviceRole::Home, true));
    world.AddAfterAll(MakeAddDevice(Id(25), FIRST_KEY, Rules::DeviceRole::Home, true));
    const Rules::JudgedLog judged = world.Judge();
    Expect(judged, Id(23), EventStanding::Counts);
    Expect(judged, Id(20), EventStanding::Void);
    Expect(judged, Id(21), EventStanding::Void);
    // A suspension does not rest on root authority.
    Expect(judged, Id(22), EventStanding::Counts);
    Expect(judged, Id(24), EventStanding::Counts);
    // The first key signs on after the switch. Naming the switch is not resting on it (ADR-033): void.
    Expect(judged, Id(25), EventStanding::Void);
    Assert::IsFalse(judged.isContested);
    Assert::IsTrue(judged.rootKeys[0] == THIRD_KEY && judged.rootKeys[1] == FOURTH_KEY);
    Assert::IsTrue(judged.fallbackCommitment == NEXT_FALLBACK_KEY);
    Assert::IsFalse(Rules::StandingOf(judged, NODE).isRemoved);
  }

  TEST_METHOD(ASwitchThatLeavesOutAForgedReplacementUndoesItAndWhatRestsOnIt)
  {
    // The way a device writes a switch (ADR-078): from everything it holds but the events you say are not yours and
    // what rests on them. Forged: the first key replaces the second with the forger's own, and that key adds a device.
    // Meanwhile the phone, which has not heard of either, suspends the laptop.
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    const Crypto::Hash256 replacement = world.Add(MakeReplaceRootKey(Id(20), FIRST_KEY, SECOND_KEY, THIRD_KEY), household);
    const Crypto::Hash256 forged = world.AddAfterAll(MakeAddDevice(Id(21), THIRD_KEY, Rules::DeviceRole::Home, true));
    const Crypto::Hash256 suspension = world.Add(MakeSuspend(Id(22), PHONE, LAPTOP, LinkAt(LAPTOP_TAG, 1)), household);
    Assert::IsTrue(Rules::StandingOf(world.Judge(), forged).isYours);
    // The second key is no root key as the log stands. It is one in the past the switch names.
    std::vector<Crypto::Hash256> yours = household;
    yours.push_back(suspension);
    const Crypto::Hash256 change = world.Add(MakeSwitch(Id(23), SECOND_KEY, FALLBACK_KEY, FOURTH_KEY, FIFTH_KEY, NEXT_FALLBACK_KEY), yours);
    world.AddAfterAll(MakeAddDevice(Id(24), FOURTH_KEY, Rules::DeviceRole::Home, true));
    // The forger's key signs on, having seen the switch.
    world.AddAfterAll(MakeAddDevice(Id(25), THIRD_KEY, Rules::DeviceRole::Home, true));
    const Rules::JudgedLog judged = world.Judge();
    Expect(judged, change, EventStanding::Counts);
    Expect(judged, replacement, EventStanding::Void);
    Expect(judged, forged, EventStanding::Void);
    Expect(judged, suspension, EventStanding::Counts);
    Expect(judged, Id(24), EventStanding::Counts);
    Expect(judged, Id(25), EventStanding::Void);
    Assert::IsFalse(judged.isContested);
    Assert::IsFalse(Rules::StandingOf(judged, forged).isYours);
    Assert::IsTrue(judged.rootKeys[0] == FOURTH_KEY && judged.rootKeys[1] == FIFTH_KEY);
    for (const Crypto::Hash256& device : {PHONE, LAPTOP, NODE})
    {
      Assert::IsTrue(Rules::StandingOf(judged, device).isYours);
    }
  }

  TEST_METHOD(ASwitchTakesTheFallbackKeyAndARootKeyTogether)
  {
    World world = Household();
    world.AddAfterAll(MakeSwitch(Id(20), SECOND_KEY, NEXT_FALLBACK_KEY, THIRD_KEY, FOURTH_KEY, NEXT_FALLBACK_KEY));
    world.AddAfterAll(MakeSwitch(Id(21), THIRD_KEY, FALLBACK_KEY, THIRD_KEY, FOURTH_KEY, NEXT_FALLBACK_KEY));
    world.AddAfterAll(MakeSwitch(Id(22), FIRST_KEY, FALLBACK_KEY, FIRST_KEY, SECOND_KEY, NEXT_FALLBACK_KEY));
    // The fallback key that signed the switch is spent.
    world.AddAfterAll(MakeSwitch(Id(23), FIRST_KEY, FALLBACK_KEY, THIRD_KEY, FOURTH_KEY, FALLBACK_KEY));
    const Rules::JudgedLog judged = world.Judge();
    Expect(judged, Id(20), EventStanding::NotAuthorized);
    Expect(judged, Id(21), EventStanding::NotAuthorized);
    Expect(judged, Id(22), EventStanding::Counts);
    Expect(judged, Id(23), EventStanding::NotAuthorized);
    Assert::IsTrue(judged.rootKeys[0] == FIRST_KEY && judged.rootKeys[1] == SECOND_KEY);
  }

  TEST_METHOD(ASwitchEndsAContest)
  {
    // Rule 6: contested "until the fallback key is used". The switch had seen both sides, names the root keys and
    // everything after it proceeds again.
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    world.Add(MakeReplaceRootKey(Id(20), FIRST_KEY, SECOND_KEY, THIRD_KEY), household);
    world.Add(MakeReplaceRootKey(Id(21), SECOND_KEY, FIRST_KEY, FOURTH_KEY), household);
    Assert::IsTrue(world.Judge().isContested);
    world.AddAfterAll(MakeSwitch(Id(22), FIRST_KEY, FALLBACK_KEY, FIRST_KEY, FIFTH_KEY, NEXT_FALLBACK_KEY));
    world.AddAfterAll(MakeAddDevice(Id(23), FIFTH_KEY, Rules::DeviceRole::Home, true));
    world.AddAfterAll(MakeRemove(Id(24), FIRST_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 1)));
    const Rules::JudgedLog judged = world.Judge();
    Expect(judged, Id(22), EventStanding::Counts);
    Assert::IsFalse(judged.isContested);
    Assert::IsTrue(judged.rootKeys[0] == FIRST_KEY && judged.rootKeys[1] == FIFTH_KEY);
    Expect(judged, Id(23), EventStanding::Counts);
    Expect(judged, Id(24), EventStanding::Counts);
    Assert::IsTrue(Rules::MemberCount(judged) == 3);
  }

  TEST_METHOD(ASwitchThatNamesARemovedKeyGivesItBack)
  {
    // The first key is removed, and a later switch names it as a root key again. What it signs after the switch
    // counts: rule 3 voids what the removal had not seen, and the switch, which had seen the removal, answers it.
    World world = Household();
    world.AddAfterAll(MakeReplaceRootKey(Id(20), SECOND_KEY, FIRST_KEY, FOURTH_KEY));
    world.AddAfterAll(MakeSwitch(Id(21), SECOND_KEY, FALLBACK_KEY, FIRST_KEY, FIFTH_KEY, NEXT_FALLBACK_KEY));
    world.AddAfterAll(MakeAddDevice(Id(22), FIRST_KEY, Rules::DeviceRole::Home, true));
    // From a past before the switch the removal still holds.
    world.Add(MakeAddDevice(Id(23), FIRST_KEY, Rules::DeviceRole::Home, true), HouseholdFrontier());
    const Rules::JudgedLog judged = world.Judge();
    Expect(judged, Id(22), EventStanding::Counts);
    Expect(judged, Id(23), EventStanding::Void);
  }

  TEST_METHOD(TwoSwitchesThatHadNotSeenEachOtherAreContradictory)
  {
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    world.Add(MakeSwitch(Id(20), FIRST_KEY, FALLBACK_KEY, THIRD_KEY, FOURTH_KEY, NEXT_FALLBACK_KEY), household);
    world.Add(MakeSwitch(Id(21), SECOND_KEY, FALLBACK_KEY, FIRST_KEY, FIFTH_KEY, NEXT_FALLBACK_KEY), {INCEPTION});
    const Rules::JudgedLog judged = world.Judge();
    Expect(judged, Id(20), EventStanding::Void);
    Expect(judged, Id(21), EventStanding::Void);
    Assert::IsTrue(judged.isContested);
    Assert::IsTrue(judged.rootKeys[0] == FIRST_KEY && judged.rootKeys[1] == SECOND_KEY);
  }

  TEST_METHOD(AcceptedLimitTheFallbackKeyAndARemovedRootKeySwitchFromAnOlderPast)
  {
    // Identity.md, "The fallback key", accepted limits: from a past in which that security key still counted.
    World world = Household();
    world.AddAfterAll(MakeReplaceRootKey(Id(20), FIRST_KEY, SECOND_KEY, THIRD_KEY));
    world.Add(MakeSwitch(Id(21), SECOND_KEY, FALLBACK_KEY, SECOND_KEY, FOURTH_KEY, NEXT_FALLBACK_KEY), {INCEPTION});
    const Rules::JudgedLog judged = world.Judge();
    Expect(judged, Id(21), EventStanding::Counts);
    Expect(judged, Id(20), EventStanding::Void);
    Assert::IsTrue(judged.rootKeys[0] == SECOND_KEY && judged.rootKeys[1] == FOURTH_KEY);
    Assert::IsTrue(Rules::MemberCount(judged) == 0);
  }

  TEST_METHOD(AnEventWaitsOnlyForWhatItRestsOn)
  {
    // ADR-033. The device Id(20) is not held: what rests on its addition is not judged and has no effect, and neither
    // is what rests on that.
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    world.Add(MakeRemove(Id(21), FIRST_KEY, Id(20), LinkAt(LAPTOP_TAG, 0)), household);
    world.Add(MakeNameHeir(Id(22), FIRST_KEY, Id(20), PHONE, LinkAt(LAPTOP_TAG, 0)), {Id(21)});
    world.Add(MakeSuspend(Id(23), Id(20), PHONE, LinkAt(PHONE_TAG, 0)), household);
    // What an event only says it had seen may be missing, and is then not there.
    world.Add(MakeRemove(Id(24), FIRST_KEY, NODE, LinkAt(NODE_TAG, 0)), {NODE, Id(77)});
    const Rules::JudgedLog judged = world.Judge();
    Expect(judged, Id(21), EventStanding::Incomplete);
    Expect(judged, Id(22), EventStanding::Incomplete);
    Expect(judged, Id(23), EventStanding::Incomplete);
    Expect(judged, Id(24), EventStanding::Counts);
    Assert::IsFalse(Rules::StandingOf(judged, PHONE).isSuspended);
    Assert::IsTrue(Rules::MemberCount(judged) == 2);
  }

  TEST_METHOD(TheOrderTheEventsAreGivenInChangesNothing)
  {
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    world.Add(MakeReplaceRootKey(Id(20), FIRST_KEY, SECOND_KEY, THIRD_KEY), household);
    world.Add(MakeAddDevice(Id(21), SECOND_KEY, Rules::DeviceRole::Cache, true), household);
    world.Add(MakeSuspend(Id(22), PHONE, LAPTOP, LinkAt(LAPTOP_TAG, 1)), {Id(21)});
    const Rules::JudgedLog expected = world.Judge();
    std::vector<Rules::KeyEvent> events = world.Events();
    std::vector<std::size_t> places(events.size());
    for (std::size_t index = 0; index < places.size(); ++index)
    {
      places[index] = index;
    }
    std::size_t orderCount = 0;
    do
    {
      std::vector<Rules::KeyEvent> shuffled;
      shuffled.reserve(places.size());
      for (const std::size_t place : places)
      {
        shuffled.push_back(events[place]);
      }
      const Rules::JudgedLog judged = Rules::JudgeLog(shuffled, INCEPTION);
      Assert::IsTrue(judged.standings == expected.standings && judged.rootKeys == expected.rootKeys &&
                     judged.isContested == expected.isContested);
      ++orderCount;
    } while (std::next_permutation(places.begin(), places.end()));
    Assert::IsTrue(orderCount == 5040);
  }

  TEST_METHOD(ADeviceWritesWhatAnEventRestsOnAndNamesTheRest)
  {
    // Rules::ListsFor, which every maker of key events uses (ADR-033).
    World world = Household();
    world.AddAfterAll(MakeReplaceRootKey(Id(20), FIRST_KEY, SECOND_KEY, THIRD_KEY));
    world.AddAfterAll(MakeSuspend(Id(21), LAPTOP, PHONE, LinkAt(PHONE_TAG, 1)));
    world.AddAfterAll(MakeSuspend(Id(22), LAPTOP, PHONE, LinkAt(PHONE_TAG, 2)));
    const Rules::JudgedLog view = world.Judge();

    // A removal by the new key rests on the replacement that made it a root key and on the device's addition, names
    // everything else but the suspensions, and keeps no suspension unless it is told to.
    const Rules::KeyEvent removal = MakeRemove(Id(23), THIRD_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 1));
    Rules::KeyEventLists lists = Rules::ListsFor(view, removal);
    Assert::IsTrue(lists.restsOn == std::vector<Crypto::Hash256>{LAPTOP, Id(20)});
    Assert::IsTrue(lists.hadSeen == std::vector<Crypto::Hash256>{INCEPTION, PHONE, NODE});
    Assert::IsTrue(lists.keeps.empty() && lists.reaches.empty());
    const std::vector<Crypto::Hash256> kept{Id(22), Id(99)};
    lists = Rules::ListsFor(view, removal, kept);
    Assert::IsTrue(lists.keeps == std::vector<Crypto::Hash256>{Id(22)});

    // A lift reaches the suspensions of its subject, for each signer up to the highest number held.
    lists = Rules::ListsFor(view, MakeLift(Id(24), FIRST_KEY, PHONE, Rules::LiftAccepts::Nothing));
    Assert::IsTrue(lists.restsOn == std::vector<Crypto::Hash256>{PHONE, INCEPTION});
    Assert::IsTrue(lists.reaches.size() == 1 && lists.reaches[0].signer == LAPTOP && lists.reaches[0].number == 2);

    // A suspension and the inception have no lists.
    lists = Rules::ListsFor(view, MakeSuspend(Id(25), PHONE, LAPTOP, LinkAt(LAPTOP_TAG, 1)));
    Assert::IsTrue(lists.restsOn.empty() && lists.hadSeen.empty());
  }

  TEST_METHOD(ALogHasACeilingAndNoEventTwice)
  {
    World world = Household();
    std::vector<Rules::KeyEvent> events = world.Events();
    events.push_back(events.back());
    Assert::IsTrue(Rules::JudgeLog(events, INCEPTION).fault == Rules::LogFault::DuplicateEvent);
    events.pop_back();
    for (std::uint32_t number = 0; events.size() <= Rules::KEY_EVENT_CEILING; ++number)
    {
      events.push_back(MakeAddDevice(Id(1000 + number), FIRST_KEY, Rules::DeviceRole::Home, true));
    }
    const Rules::JudgedLog judged = Rules::JudgeLog(events, INCEPTION);
    Assert::IsTrue(judged.fault == Rules::LogFault::TooManyEvents && judged.events.empty());
  }

  TEST_METHOD(AStolenDeviceCannotFillTheLogWithSuspensions)
  {
    // ADR-033, and ADR-032's finding 7 before it. The laptop is stolen unlocked and signs suspensions of the phone
    // without end. One device has only so many in force: the rest have no effect and can be left out.
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    const std::size_t flood = Rules::KEY_EVENT_LAYER_CEILINGS[3] - 1;
    for (std::uint32_t count = 0; count < flood; ++count)
    {
      world.Add(MakeSuspend(Id(1000 + count), LAPTOP, PHONE, LinkAt(PHONE_TAG, 1)), household);
    }
    // The phone still suspends the laptop, which is the first answer to a theft and needs no root key.
    world.Add(MakeSuspend(Id(20), PHONE, LAPTOP, LinkAt(LAPTOP_TAG, 1)), household);
    Rules::JudgedLog judged = world.Judge();
    Assert::IsTrue(judged.fault == Rules::LogFault::None);
    Expect(judged, Id(20), EventStanding::Counts);
    Assert::IsTrue(Rules::StandingOf(judged, LAPTOP).isSuspended && Rules::StandingOf(judged, PHONE).isSuspended);
    Assert::IsTrue(Count(judged, EventStanding::Counts, KeyEventKind::Suspend) == Rules::SUSPENSIONS_PER_DEVICE_CEILING + 1);
    Assert::IsTrue(Count(judged, EventStanding::Surplus, KeyEventKind::Suspend) == flood - Rules::SUSPENSIONS_PER_DEVICE_CEILING);
    Assert::IsTrue(SpentCount(judged) == flood - Rules::SUSPENSIONS_PER_DEVICE_CEILING);

    // The removal of the laptop keeps none of them, and all of them can be left out.
    world.Add(MakeRemove(Id(21), FIRST_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 1)), household);
    judged = world.Judge();
    Expect(judged, Id(21), EventStanding::Counts);
    Assert::IsTrue(Rules::StandingOf(judged, LAPTOP).isRemoved && !Rules::StandingOf(judged, PHONE).isSuspended);
    Assert::IsTrue(SpentCount(judged) == flood);
  }

  TEST_METHOD(OneDevicesFloodInOneBatchLeavesItsLayerJudged)
  {
    // More suspensions by the laptop than their whole layer holds, given at once. All but what one device may have in
    // force are surplus before anything is judged, so the layer is not over its ceiling and the phone's suspension of
    // the laptop is judged.
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    for (std::uint32_t count = 0; count < Rules::KEY_EVENT_LAYER_CEILINGS[3] + 100; ++count)
    {
      world.Add(MakeSuspend(Id(1000 + count), LAPTOP, PHONE, LinkAt(PHONE_TAG, 1)), household);
    }
    world.Add(MakeSuspend(Id(20), PHONE, LAPTOP, LinkAt(LAPTOP_TAG, 1)), household);
    const Rules::JudgedLog judged = world.Judge();
    Assert::IsTrue(judged.fault == Rules::LogFault::None);
    Expect(judged, Id(20), EventStanding::Counts);
    Assert::IsTrue(Count(judged, EventStanding::Counts, KeyEventKind::Suspend) == Rules::SUSPENSIONS_PER_DEVICE_CEILING + 1);
    Assert::IsTrue(SpentCount(judged) == Rules::KEY_EVENT_LAYER_CEILINGS[3] + 100 - Rules::SUSPENSIONS_PER_DEVICE_CEILING);
  }

  TEST_METHOD(AFullLayerOfSuspensionsLeavesTheLayersAboveJudged)
  {
    // It takes many devices to put the layer of suspensions over its ceiling: here made-up ones, each signing one.
    // The suspensions are then not judged at all. The removal is in the layer above, and is judged.
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    for (std::uint32_t count = 0; count <= Rules::KEY_EVENT_LAYER_CEILINGS[3]; ++count)
    {
      world.Add(MakeSuspend(Id(1000 + count), count == 0 ? LAPTOP : Id(3000 + count), PHONE, LinkAt(PHONE_TAG, 1)), household);
    }
    world.Add(MakeRemove(Id(21), FIRST_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 1)), household);
    const Rules::JudgedLog judged = world.Judge();
    Assert::IsTrue(judged.fault == Rules::LogFault::LayerOverCeiling && judged.isLayerOverCeiling[3] && !judged.isLayerOverCeiling[2]);
    Expect(judged, Id(21), EventStanding::Counts);
    Expect(judged, Id(1000), EventStanding::Incomplete);
    Assert::IsTrue(Rules::StandingOf(judged, LAPTOP).isRemoved && !Rules::StandingOf(judged, PHONE).isSuspended);
  }

  TEST_METHOD(ALeakedRootKeyCannotBlockItsOwnReplacement)
  {
    // The second root key has leaked, and whoever holds it adds devices until the layer of ordinary root-key events
    // is full. Its replacement is in the layer above. It names what its signer chooses to keep, here nothing, and
    // everything else the key signed is void and can be left out.
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    while (world.drafts.size() < Rules::KEY_EVENT_LAYER_CEILINGS[2])
    {
      world.Add(MakeAddDevice(Id(1000 + static_cast<std::uint32_t>(world.drafts.size())), SECOND_KEY, Rules::DeviceRole::Cache, true),
                household);
    }
    const std::size_t flood = Rules::KEY_EVENT_LAYER_CEILINGS[2] - 4;
    Rules::JudgedLog judged = world.Judge();
    Assert::IsTrue(judged.fault == Rules::LogFault::None && Rules::MemberCount(judged) == 3 + flood);
    world.AddNaming(MakeReplaceRootKey(Id(20), FIRST_KEY, SECOND_KEY, THIRD_KEY), {INCEPTION, LAPTOP, PHONE, NODE});
    judged = world.Judge();
    Expect(judged, Id(20), EventStanding::Counts);
    Assert::IsTrue(Rules::MemberCount(judged) == 3 && SpentCount(judged) == flood);

    // A holder that leaves them out has room again, and judges the same.
    World kept = WithoutSpent(world, judged);
    Assert::IsTrue(kept.drafts.size() == 5);
    kept.AddAfterAll(MakeAddDevice(Id(21), THIRD_KEY, Rules::DeviceRole::Home, true));
    judged = kept.Judge();
    Expect(judged, Id(21), EventStanding::Counts);
    Assert::IsTrue(Rules::MemberCount(judged) == 4 && SpentCount(judged) == 0);
  }

  TEST_METHOD(AFullLayerOfReplacementsLeavesTheSwitchJudged)
  {
    // A removed root key that has leaked signs replacements from the old past until their layer is over its ceiling.
    // The switch to the fallback key is in the layer above and is judged.
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    world.Add(MakeReplaceRootKey(Id(20), FIRST_KEY, SECOND_KEY, THIRD_KEY), household);
    for (std::uint32_t count = 0; count <= Rules::KEY_EVENT_LAYER_CEILINGS[1]; ++count)
    {
      world.Add(MakeReplaceRootKey(Id(1000 + count), SECOND_KEY, FIRST_KEY, Id(5000 + count)), household);
    }
    world.AddNaming(MakeSwitch(Id(21), FIRST_KEY, FALLBACK_KEY, FIRST_KEY, FIFTH_KEY, NEXT_FALLBACK_KEY), {INCEPTION, LAPTOP, PHONE, NODE});
    const Rules::JudgedLog judged = world.Judge();
    Assert::IsTrue(judged.fault == Rules::LogFault::LayerOverCeiling && judged.isLayerOverCeiling[1]);
    Expect(judged, Id(21), EventStanding::Counts);
    Assert::IsTrue(!judged.isContested && judged.rootKeys[0] == FIRST_KEY && judged.rootKeys[1] == FIFTH_KEY);
    Assert::IsTrue(Rules::MemberCount(judged) == 3);
  }

  TEST_METHOD(ARemovalThatASwitchVoidsBringsBackOnlyWhatOneDeviceMayHaveInForce)
  {
    // The stolen laptop floods, is removed, and every holder leaves the flood out. Then a switch that did not name the
    // removal voids it: the laptop is back, and whoever holds the flood offers it again. It counts again, up to what
    // one device may have in force, and a second removal ends it again.
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    World flood;
    for (std::uint32_t count = 0; count < 200; ++count)
    {
      flood.Add(MakeSuspend(Id(1000 + count), LAPTOP, PHONE, LinkAt(PHONE_TAG, 1)), {});
    }
    world.drafts.insert(world.drafts.end(), flood.drafts.begin(), flood.drafts.end());
    world.Add(MakeRemove(Id(20), FIRST_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 1)), household);
    Rules::JudgedLog judged = world.Judge();
    Assert::IsTrue(SpentCount(judged) == 200);
    world = WithoutSpent(world, judged);

    world.AddNaming(MakeSwitch(Id(21), SECOND_KEY, FALLBACK_KEY, SECOND_KEY, FIFTH_KEY, NEXT_FALLBACK_KEY),
                    {INCEPTION, LAPTOP, PHONE, NODE});
    judged = world.Judge();
    Expect(judged, Id(20), EventStanding::Void);
    Assert::IsTrue(!Rules::StandingOf(judged, LAPTOP).isRemoved && !Rules::StandingOf(judged, PHONE).isSuspended);
    world = WithoutSpent(world, judged);

    world.drafts.insert(world.drafts.end(), flood.drafts.begin(), flood.drafts.end());
    judged = world.Judge();
    Assert::IsTrue(Rules::StandingOf(judged, PHONE).isSuspended);
    Assert::IsTrue(Count(judged, EventStanding::Counts, KeyEventKind::Suspend) == Rules::SUSPENSIONS_PER_DEVICE_CEILING);
    world = WithoutSpent(world, judged);
    Assert::IsTrue(world.drafts.size() == 5 + Rules::SUSPENSIONS_PER_DEVICE_CEILING);

    world.AddNaming(MakeRemove(Id(22), FIFTH_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 1)), {INCEPTION, LAPTOP, PHONE, NODE, Id(21)});
    judged = world.Judge();
    Expect(judged, Id(22), EventStanding::Counts);
    Assert::IsTrue(Rules::StandingOf(judged, LAPTOP).isRemoved && !Rules::StandingOf(judged, PHONE).isSuspended);
    Assert::IsTrue(WithoutSpent(world, judged).drafts.size() == 6);
  }

  TEST_METHOD(ARootKeyLowersTheTimeFloorAndTheLowestStands)
  {
    World world = Household();
    Assert::IsTrue(Rules::LoweredTimeFloor(world.Judge()) == UINT64_MAX);
    world.AddAfterAll(MakeLowerTimeFloor(Id(20), FIRST_KEY, 700));
    world.AddAfterAll(MakeLowerTimeFloor(Id(21), SECOND_KEY, 900));
    world.AddAfterAll(MakeLowerTimeFloor(Id(22), LAPTOP, 5));
    Assert::IsTrue(Rules::LoweredTimeFloor(world.Judge()) == 700);
  }
  // ── ADR-149: a switch stands on the fallback key. ──

  TEST_METHOD(ASwitchByAKeyThatAReplacementBroughtInStandsAgainstALaterRival)
  {
    // The second key replaced the first by the third, long ago, and the third added a device. The owner switches with
    // the third key, which ends the second. Whoever holds the second key then signs another replacement of the first
    // key, from the inception alone and with the lower hash: by ADR-032, choice 2, it stands against the owner's.
    World world = Household();
    const Crypto::Hash256 replacement = world.AddAfterAll(MakeReplaceRootKey(Id(20), SECOND_KEY, FIRST_KEY, THIRD_KEY));
    const Crypto::Hash256 added = world.AddAfterAll(MakeAddDevice(Id(21), THIRD_KEY, Rules::DeviceRole::Home, true));
    const Crypto::Hash256 change = world.AddAfterAll(MakeSwitch(Id(22), THIRD_KEY, FALLBACK_KEY, THIRD_KEY, FOURTH_KEY, NEXT_FALLBACK_KEY));
    const Crypto::Hash256 later = world.AddAfterAll(MakeAddDevice(Id(23), FOURTH_KEY, Rules::DeviceRole::Home, true));
    Expect(world.Judge(), change, EventStanding::Counts);
    const Crypto::Hash256 rival = world.Add(MakeReplaceRootKey(Id(15), SECOND_KEY, FIRST_KEY, FIFTH_KEY), {INCEPTION});
    const Crypto::Hash256 theirs = world.Add(MakeAddDevice(Id(16), FIFTH_KEY, Rules::DeviceRole::Home, true), {INCEPTION, rival});
    const Rules::JudgedLog judged = world.Judge();
    Assert::IsFalse(judged.isContested);
    Expect(judged, change, EventStanding::Counts);
    Expect(judged, rival, EventStanding::Void);
    Expect(judged, theirs, EventStanding::Void);
    Expect(judged, replacement, EventStanding::Counts);
    Expect(judged, added, EventStanding::Counts);
    Expect(judged, later, EventStanding::Counts);
    Assert::IsTrue(judged.rootKeys[0] == THIRD_KEY && judged.rootKeys[1] == FOURTH_KEY);
    Assert::IsTrue(Rules::MemberCount(judged) == 5);
  }

  TEST_METHOD(ASwitchThatLeavesOutTheRivalOfItsOwnKeysReplacementUndoesIt)
  {
    // The same, with the rival known first: the owner's replacement is void, the third key never was a root key, and
    // what it signed is void. The switch names what is yours and leaves the rival out. In the past it rests on, the
    // third key is a root key.
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    const Crypto::Hash256 replacement = world.Add(MakeReplaceRootKey(Id(20), SECOND_KEY, FIRST_KEY, THIRD_KEY), household);
    const Crypto::Hash256 added = world.Add(MakeAddDevice(Id(21), THIRD_KEY, Rules::DeviceRole::Home, true), {replacement});
    const Crypto::Hash256 rival = world.Add(MakeReplaceRootKey(Id(15), SECOND_KEY, FIRST_KEY, FIFTH_KEY), {INCEPTION});
    const Rules::JudgedLog usurped = world.Judge();
    Expect(usurped, replacement, EventStanding::Void);
    Assert::IsFalse(Rules::StandingOf(usurped, added).isYours);
    Assert::IsTrue(usurped.rootKeys[0] == FIFTH_KEY || usurped.rootKeys[1] == FIFTH_KEY);

    const Crypto::Hash256 change =
      world.Add(MakeSwitch(Id(22), THIRD_KEY, FALLBACK_KEY, THIRD_KEY, FOURTH_KEY, NEXT_FALLBACK_KEY), {added});
    const Rules::JudgedLog judged = world.Judge();
    Assert::IsFalse(judged.isContested);
    Expect(judged, change, EventStanding::Counts);
    Expect(judged, rival, EventStanding::Void);
    Expect(judged, replacement, EventStanding::Counts);
    Assert::IsTrue(Rules::StandingOf(judged, added).isYours);
    Assert::IsTrue(judged.rootKeys[0] == THIRD_KEY && judged.rootKeys[1] == FOURTH_KEY);
  }

  TEST_METHOD(ASwitchByAKeyThatAReplacementBroughtInEndsTheContestOfTheKeyItReplaced)
  {
    // ADR-032, finding 1, with the other key in hand: the first key was replaced by the third, and whoever finds the
    // first key removes the second from the inception. The two replacements remove each other's signer. The owner
    // holds the third key and the fallback key.
    World world = Household();
    const Crypto::Hash256 replacement = world.AddAfterAll(MakeReplaceRootKey(Id(20), SECOND_KEY, FIRST_KEY, THIRD_KEY));
    const Crypto::Hash256 added = world.AddAfterAll(MakeAddDevice(Id(21), THIRD_KEY, Rules::DeviceRole::Home, true));
    const std::vector<Crypto::Hash256> yours{added};
    const Crypto::Hash256 contesting = world.Add(MakeReplaceRootKey(Id(30), FIRST_KEY, SECOND_KEY, FIFTH_KEY), {INCEPTION});
    Assert::IsTrue(world.Judge().isContested);
    const Crypto::Hash256 change = world.Add(MakeSwitch(Id(22), THIRD_KEY, FALLBACK_KEY, THIRD_KEY, FOURTH_KEY, NEXT_FALLBACK_KEY), yours);
    const Rules::JudgedLog judged = world.Judge();
    Assert::IsFalse(judged.isContested);
    Expect(judged, change, EventStanding::Counts);
    Expect(judged, contesting, EventStanding::Void);
    Expect(judged, replacement, EventStanding::Counts);
    Expect(judged, added, EventStanding::Counts);
  }

  TEST_METHOD(AfterBothRootKeysWereReplacedASwitchStillStandsAgainstEitherOldKey)
  {
    // Both keys of the inception are gone: the second replaced the first by the third, and the third replaced the
    // second by the fourth. Neither key the owner holds was a root key at the inception, so every switch they can sign
    // rests on a replacement. Whoever finds the second key signs a rival of the first replacement.
    World world = Household();
    world.AddAfterAll(MakeReplaceRootKey(Id(20), SECOND_KEY, FIRST_KEY, THIRD_KEY));
    world.AddAfterAll(MakeReplaceRootKey(Id(21), THIRD_KEY, SECOND_KEY, FOURTH_KEY));
    const Crypto::Hash256 added = world.AddAfterAll(MakeAddDevice(Id(22), FOURTH_KEY, Rules::DeviceRole::Home, true));
    const std::vector<Crypto::Hash256> yours{added};
    const Crypto::Hash256 rival = world.Add(MakeReplaceRootKey(Id(15), SECOND_KEY, FIRST_KEY, FIFTH_KEY), {INCEPTION});
    Assert::IsTrue(world.Judge().isContested);
    for (const Crypto::Hash256& signer : {THIRD_KEY, FOURTH_KEY})
    {
      World switched = world;
      const Crypto::Hash256 change =
        switched.Add(MakeSwitch(Id(23), signer, FALLBACK_KEY, THIRD_KEY, FOURTH_KEY, NEXT_FALLBACK_KEY), yours);
      const Rules::JudgedLog judged = switched.Judge();
      Assert::IsFalse(judged.isContested);
      Expect(judged, change, EventStanding::Counts);
      Expect(judged, rival, EventStanding::Void);
      Expect(judged, added, EventStanding::Counts);
      Assert::IsTrue(Rules::MemberCount(judged) == 4);
    }
  }

  TEST_METHOD(ASwitchOnTheNextFallbackKeyStandsAgainstARivalToo)
  {
    // After a first switch its authority comes from a switch, not from the inception. The third key replaces the
    // fourth by the fifth, the fifth switches with the next fallback key, and the third key's holder signs a rival of
    // that replacement with the lower hash.
    World world = Household();
    const Crypto::Hash256 first = world.AddAfterAll(MakeSwitch(Id(20), FIRST_KEY, FALLBACK_KEY, THIRD_KEY, FOURTH_KEY, NEXT_FALLBACK_KEY));
    const Crypto::Hash256 replacement = world.AddAfterAll(MakeReplaceRootKey(Id(25), THIRD_KEY, FOURTH_KEY, FIFTH_KEY));
    const Crypto::Hash256 added = world.AddAfterAll(MakeAddDevice(Id(26), FIFTH_KEY, Rules::DeviceRole::Home, true));
    const std::vector<Crypto::Hash256> yours{added};
    const Crypto::Hash256 rival = world.Add(MakeReplaceRootKey(Id(21), THIRD_KEY, FOURTH_KEY, Id(6)), {first});
    Expect(world.Judge(), replacement, EventStanding::Void);
    const Crypto::Hash256 second = world.Add(MakeSwitch(Id(27), FIFTH_KEY, NEXT_FALLBACK_KEY, THIRD_KEY, FIFTH_KEY, Id(7)), yours);
    const Rules::JudgedLog judged = world.Judge();
    Assert::IsFalse(judged.isContested);
    Expect(judged, first, EventStanding::Counts);
    Expect(judged, second, EventStanding::Counts);
    Expect(judged, rival, EventStanding::Void);
    Expect(judged, replacement, EventStanding::Counts);
    Expect(judged, added, EventStanding::Counts);
    Assert::IsTrue(judged.rootKeys[0] == THIRD_KEY && judged.rootKeys[1] == FIFTH_KEY);
    Assert::IsTrue(judged.fallbackCommitment == Id(7));
  }

  TEST_METHOD(ASwitchThatNamesTheRivalStandsAndTakesTheRivalWithIt)
  {
    // Only a made-up event does this: a device rests a switch on a key that is a root key as it judges what it names.
    // The switch names the rival and rests on the replacement that the rival voids. It stands, because it has the
    // fallback key and a key that was a root key in what it rests on, and what it named it accepted: the rival counts
    // up to the switch, the owner's replacement is void, and so is what the third key signed before.
    World world = Household();
    world.restsOnEveryMaker = true;
    const Crypto::Hash256 replacement = world.AddAfterAll(MakeReplaceRootKey(Id(20), SECOND_KEY, FIRST_KEY, THIRD_KEY));
    const Crypto::Hash256 added = world.AddAfterAll(MakeAddDevice(Id(21), THIRD_KEY, Rules::DeviceRole::Home, true));
    const Crypto::Hash256 rival = world.Add(MakeReplaceRootKey(Id(15), SECOND_KEY, FIRST_KEY, FIFTH_KEY), {INCEPTION});
    const Crypto::Hash256 change = world.AddAfterAll(MakeSwitch(Id(22), THIRD_KEY, FALLBACK_KEY, THIRD_KEY, FOURTH_KEY, NEXT_FALLBACK_KEY));
    const Rules::JudgedLog judged = world.Judge();
    Expect(judged, change, EventStanding::Counts);
    Expect(judged, rival, EventStanding::Counts);
    Expect(judged, replacement, EventStanding::Void);
    Expect(judged, added, EventStanding::Void);
    Assert::IsFalse(judged.isContested);
    Assert::IsTrue(judged.rootKeys[0] == THIRD_KEY && judged.rootKeys[1] == FOURTH_KEY);
  }

  TEST_METHOD(ASwitchFallsWithTheSwitchThatCommittedToItsFallbackKey)
  {
    // Rule 4 still holds between switches. Two switches with the same fallback key are contradictory. A further switch
    // with the fallback key that one of them committed to does not end the contest for its side, though it names the
    // other: its authority is that commitment, and the commitment is void.
    World world = Household();
    world.restsOnEveryMaker = true;
    const Crypto::Hash256 theirCommitment = Id(7);
    const Crypto::Hash256 one = world.AddAfterAll(MakeSwitch(Id(20), FIRST_KEY, FALLBACK_KEY, THIRD_KEY, FOURTH_KEY, NEXT_FALLBACK_KEY));
    const Crypto::Hash256 other =
      world.Add(MakeSwitch(Id(21), SECOND_KEY, FALLBACK_KEY, SECOND_KEY, FIFTH_KEY, theirCommitment), {INCEPTION});
    const Crypto::Hash256 further = world.AddAfterAll(MakeSwitch(Id(22), FIFTH_KEY, theirCommitment, SECOND_KEY, FIFTH_KEY, Id(6)));
    const Rules::JudgedLog judged = world.Judge();
    Expect(judged, one, EventStanding::Void);
    Expect(judged, other, EventStanding::Void);
    Expect(judged, further, EventStanding::Void);
    Assert::IsTrue(judged.isContested);
    Assert::IsTrue(judged.rootKeys[0] == FIRST_KEY && judged.rootKeys[1] == SECOND_KEY);
  }
};

} // namespace Neuron::RulesTests
