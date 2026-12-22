// Tests/RulesTests/DecidedOrderTests.cpp
//
// Known answers for the status of a write to an object that one device decides (Design/Objects.md, "The deciding
// device is fixed"; ADR-032). The laptop decides the object; the phone is the heir where there is one.
#include "pch.h"
#include "Tests/RulesTests/LogWorld.h"
#include "Rules/DecidedOrder.h"

#include <cstdint>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RulesTests
{

namespace
{

using Rules::EntryStanding;

// What a test judges an order from. The frontiers are kept here because the entries only point at them.
struct OrderWorld
{
  std::vector<Rules::ChainItem> laptopChain = ChainOf(LAPTOP_TAG, 4);
  std::vector<Rules::ChainItem> phoneChain = ChainOf(PHONE_TAG, 4);
  std::vector<Rules::ChainItem> nodeChain = ChainOf(NODE_TAG, 4);
  std::vector<std::vector<Crypto::Hash256>> frontiers;
  std::vector<Rules::OrderEntry> entries;

  OrderWorld()
  {
    frontiers.reserve(64);
  }

  // An entry with this id that follows `_follows`, put in order by the device with this tag as its item `_number`.
  void Put(std::uint32_t _id, std::uint32_t _follows, const Crypto::Hash256& _device, std::uint32_t _deviceTag, std::uint64_t _number,
           const std::vector<Crypto::Hash256>& _cites, std::uint32_t _branch = 0)
  {
    frontiers.push_back(_cites);
    Rules::OrderEntry entry;
    entry.id = Id(_id);
    entry.follows = _follows == 0 ? Crypto::Hash256{} : Id(_follows);
    entry.item.device = _device;
    entry.item.link = LinkAt(_deviceTag, _number, _branch);
    entry.item.cites = frontiers.back();
    entry.item.keyCertifiedAt = frontiers.back();
    entries.push_back(entry);
  }

  [[nodiscard]] Rules::OrderJudgment Judge(const Rules::JudgedLog& _log) const
  {
    const std::vector<Rules::DeviceChain> chains{{LAPTOP, laptopChain}, {PHONE, phoneChain}, {NODE, nodeChain}};
    return Rules::JudgeOrder(_log, LAPTOP, chains, entries);
  }
};

// The laptop's entries 501, 502 and 503, which are its items 1, 2 and 3.
[[nodiscard]] OrderWorld ThreeByTheLaptop()
{
  OrderWorld order;
  const std::vector<Crypto::Hash256> household = HouseholdFrontier();
  order.Put(501, 0, LAPTOP, LAPTOP_TAG, 1, household);
  order.Put(502, 501, LAPTOP, LAPTOP_TAG, 2, household);
  order.Put(503, 502, LAPTOP, LAPTOP_TAG, 3, household);
  return order;
}

void Expect(const Rules::OrderJudgment& _judgment, std::size_t _entry, EntryStanding _expected)
{
  Assert::IsTrue(_judgment.standings[_entry] == _expected);
}

} // namespace

TEST_CLASS(DecidedOrderTests)
{
public:
  TEST_METHOD(TheDecidingDevicePutsEveryWriteInOrder)
  {
    OrderWorld order = ThreeByTheLaptop();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    // The phone does not decide this object, whatever it signs.
    order.Put(504, 503, PHONE, PHONE_TAG, 1, household);
    // And an entry whose predecessor is not held is not decided yet.
    order.Put(506, 505, LAPTOP, LAPTOP_TAG, 4, household);
    const Rules::JudgedLog judged = Household().Judge();
    const Rules::OrderJudgment judgment = order.Judge(judged);
    Expect(judgment, 0, EntryStanding::InOrder);
    Expect(judgment, 1, EntryStanding::InOrder);
    Expect(judgment, 2, EntryStanding::InOrder);
    Expect(judgment, 3, EntryStanding::Refused);
    Expect(judgment, 4, EntryStanding::Undecided);
    Assert::IsTrue(judgment.hasHead && judgment.head == Id(503));
    Assert::IsFalse(judgment.isForked);
    bool isFrozen = true;
    Assert::IsTrue(Rules::DecidingDevice(judged, LAPTOP, isFrozen) == LAPTOP && !isFrozen);
  }

  TEST_METHOD(WhatWasPutInOrderAfterAHeldWriteIsHeldWithIt)
  {
    World world = Household();
    world.AddAfterAll(MakeSuspend(Id(20), PHONE, LAPTOP, LinkAt(LAPTOP_TAG, 1)));
    const Rules::OrderJudgment judgment = ThreeByTheLaptop().Judge(world.Judge());
    Expect(judgment, 0, EntryStanding::InOrder);
    Expect(judgment, 1, EntryStanding::Held);
    Expect(judgment, 2, EntryStanding::Held);
    Assert::IsTrue(judgment.hasHead && judgment.head == Id(501));
  }

  TEST_METHOD(ALostDecidingDeviceLeavesItsObjectsFrozenUntilAnHeirIsNamed)
  {
    World world = Household();
    world.AddAfterAll(MakeRemove(Id(20), FIRST_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 2)));
    Rules::JudgedLog judged = world.Judge();
    bool isFrozen = false;
    Assert::IsTrue(Rules::DecidingDevice(judged, LAPTOP, isFrozen) == LAPTOP && isFrozen);
    const Rules::OrderJudgment judgment = ThreeByTheLaptop().Judge(judged);
    Expect(judgment, 1, EntryStanding::InOrder);
    Expect(judgment, 2, EntryStanding::Held);

    world.AddAfterAll(MakeNameHeir(Id(21), FIRST_KEY, LAPTOP, PHONE, LinkAt(LAPTOP_TAG, 1)));
    judged = world.Judge();
    Assert::IsTrue(Rules::DecidingDevice(judged, LAPTOP, isFrozen) == PHONE && !isFrozen);
  }

  TEST_METHOD(TheSameObjectCarriesOnUnderTheHeirFromItsStart)
  {
    World world = Household();
    world.AddAfterAll(MakeRemoveWithHeir(Id(20), FIRST_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 3), PHONE, LinkAt(LAPTOP_TAG, 1)));
    const Rules::JudgedLog judged = world.Judge();
    OrderWorld order = ThreeByTheLaptop();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    const std::vector<Crypto::Hash256> afterRemoval{Id(20)};
    // The heir carries on after the laptop's first entry, knowing that it is the heir.
    order.Put(511, 501, PHONE, PHONE_TAG, 1, afterRemoval);
    order.Put(512, 511, PHONE, PHONE_TAG, 2, afterRemoval);
    // An entry the phone signed before it could know: not a decision.
    order.Put(513, 501, PHONE, PHONE_TAG, 3, household);
    const Rules::OrderJudgment judgment = order.Judge(judged);
    Expect(judgment, 0, EntryStanding::InOrder);
    // Above the heir's start: held for review, even though it is below the cut.
    Expect(judgment, 1, EntryStanding::Held);
    Expect(judgment, 2, EntryStanding::Held);
    Expect(judgment, 3, EntryStanding::InOrder);
    Expect(judgment, 4, EntryStanding::InOrder);
    Expect(judgment, 5, EntryStanding::Refused);
    Assert::IsTrue(judgment.hasHead && judgment.head == Id(512));
    Assert::IsFalse(judgment.isForked);
  }

  TEST_METHOD(AcceptingADecisionAboveTheStartDoesNotPutItBackIntoTheOrder)
  {
    World world = Household();
    world.AddAfterAll(MakeRemoveWithHeir(Id(20), FIRST_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 1), PHONE, LinkAt(LAPTOP_TAG, 1)));
    world.AddAfterAll(MakeAcceptHeld(Id(21), FIRST_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 3)));
    const Rules::OrderJudgment judgment = ThreeByTheLaptop().Judge(world.Judge());
    Expect(judgment, 0, EntryStanding::InOrder);
    // Raising the cut alone would admit the old decision at a position the heir has already used.
    Expect(judgment, 1, EntryStanding::Held);
    Expect(judgment, 2, EntryStanding::Held);
  }

  TEST_METHOD(WhatTheOtherHeirDecidedAsHeirIsHeld)
  {
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    world.Add(MakeRemoveWithHeir(Id(20), FIRST_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 2), PHONE, LinkAt(LAPTOP_TAG, 2)), household);
    world.Add(MakeRemoveWithHeir(Id(21), SECOND_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 2), NODE, LinkAt(LAPTOP_TAG, 1)), household);
    OrderWorld order = ThreeByTheLaptop();
    const std::vector<Crypto::Hash256> afterFirst{Id(20)};
    const std::vector<Crypto::Hash256> afterSecond{Id(21)};
    order.Put(511, 502, PHONE, PHONE_TAG, 1, afterFirst);
    order.Put(521, 501, NODE, NODE_TAG, 1, afterSecond);

    // Each heir alone, on a device that has seen only its removal, is in order: this is the time before they meet.
    World onlyFirst = Household();
    onlyFirst.Add(world.drafts[4].event, household);
    Expect(order.Judge(onlyFirst.Judge()), 3, EntryStanding::InOrder);

    const Rules::JudgedLog judged = world.Judge();
    const Rules::OrderJudgment judgment = order.Judge(judged);
    Expect(judgment, 0, EntryStanding::InOrder);
    Expect(judgment, 1, EntryStanding::Held);
    Expect(judgment, 3, EntryStanding::Held);
    Expect(judgment, 4, EntryStanding::InOrder);
    Assert::IsTrue(judgment.hasHead && judgment.head == Id(521));
    bool isFrozen = true;
    Assert::IsTrue(Rules::DecidingDevice(judged, LAPTOP, isFrozen) == NODE && !isFrozen);
  }

  TEST_METHOD(AnHeirThatIsRemovedHandsOnToItsOwnHeir)
  {
    World world = Household();
    world.AddAfterAll(MakeRemoveWithHeir(Id(20), FIRST_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 1), PHONE, LinkAt(LAPTOP_TAG, 1)));
    world.AddAfterAll(MakeRemoveWithHeir(Id(21), FIRST_KEY, PHONE, LinkAt(PHONE_TAG, 1), NODE, LinkAt(PHONE_TAG, 1)));
    const Rules::JudgedLog judged = world.Judge();
    bool isFrozen = true;
    Assert::IsTrue(Rules::DecidingDevice(judged, LAPTOP, isFrozen) == NODE && !isFrozen);
    OrderWorld order = ThreeByTheLaptop();
    const std::vector<Crypto::Hash256> afterFirst{Id(20)};
    const std::vector<Crypto::Hash256> afterSecond{Id(21)};
    order.Put(511, 501, PHONE, PHONE_TAG, 1, afterFirst);
    order.Put(512, 511, PHONE, PHONE_TAG, 2, afterFirst);
    order.Put(521, 511, NODE, NODE_TAG, 1, afterSecond);
    // A device earlier in the line does not decide after a later one has.
    order.Put(531, 521, PHONE, PHONE_TAG, 1, afterFirst, 1);
    const Rules::OrderJudgment judgment = order.Judge(judged);
    Expect(judgment, 3, EntryStanding::InOrder);
    Expect(judgment, 4, EntryStanding::Held);
    Expect(judgment, 5, EntryStanding::InOrder);
    Expect(judgment, 6, EntryStanding::Held);
    Assert::IsTrue(judgment.head == Id(521));
  }

  TEST_METHOD(TwoRemovalsThatNameEachOthersDeviceAreUnstuckByANewHeir)
  {
    // ADR-032, finding 2. The laptop is removed on the road with the phone as its heir, and the phone at home with the
    // laptop as its heir. Each removal is in order by its own past. Together, every object either device decided has
    // no device that decides it. A root key may then name another heir for a removed device whose line of heirs has
    // come to a stop, and only for such a device: an heir whose line still works is not replaced.
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    world.Add(MakeRemoveWithHeir(Id(20), FIRST_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 1), PHONE, LinkAt(LAPTOP_TAG, 1)), household);
    world.Add(MakeRemoveWithHeir(Id(21), SECOND_KEY, PHONE, LinkAt(PHONE_TAG, 1), LAPTOP, LinkAt(PHONE_TAG, 1)), household);
    Rules::JudgedLog judged = world.Judge();
    Assert::IsTrue(StandingOfEvent(judged, Id(20)) == Rules::EventStanding::Counts);
    Assert::IsTrue(StandingOfEvent(judged, Id(21)) == Rules::EventStanding::Counts);
    bool isFrozen = false;
    Assert::IsTrue(Rules::DecidingDevice(judged, LAPTOP, isFrozen) == PHONE && isFrozen);
    Assert::IsTrue(Rules::DecidingDevice(judged, PHONE, isFrozen) == LAPTOP && isFrozen);

    world.AddAfterAll(MakeNameHeir(Id(22), FIRST_KEY, PHONE, NODE, LinkAt(PHONE_TAG, 1)));
    world.AddAfterAll(MakeNameHeir(Id(23), FIRST_KEY, LAPTOP, NODE, LinkAt(LAPTOP_TAG, 1)));
    judged = world.Judge();
    Assert::IsTrue(StandingOfEvent(judged, Id(22)) == Rules::EventStanding::Counts);
    Assert::IsTrue(Rules::DecidingDevice(judged, PHONE, isFrozen) == NODE && !isFrozen);
    // What the laptop decided went to the phone, and goes on to the phone's new heir.
    Assert::IsTrue(Rules::DecidingDevice(judged, LAPTOP, isFrozen) == NODE && !isFrozen);
    Assert::IsTrue(StandingOfEvent(judged, Id(23)) == Rules::EventStanding::NotAuthorized);
  }

  TEST_METHOD(FindingADecidingDeviceWhoseStoreWasPutBackDecidesOnePlaceTwice)
  {
    // ADR-032. Objects.md: "A done from a removed deciding device, above its heir's start, is the one done that can
    // be taken back." Here is another. The laptop puts 502 after 501 and answers done. Its store is put back to an
    // earlier state, by the platform's backup or from a copied disk (Objects.md, "What the algorithms must give"), and
    // it numbers its next item 2 again: 502b after 501, done again. Nothing was removed and nothing was suspended.
    // A device that holds one branch sees a single order. A device that holds both has two entries in one place, and
    // the rules hold both, so one of the two answers is taken back whichever branch a cut names later.
    OrderWorld order = ThreeByTheLaptop();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    AddBranch(order.laptopChain, LAPTOP_TAG, 2, 2);
    order.Put(522, 501, LAPTOP, LAPTOP_TAG, 2, household, 1);
    World world = Household();
    Rules::OrderJudgment judgment = order.Judge(world.Judge());
    Assert::IsTrue(judgment.isForked);
    Expect(judgment, 0, EntryStanding::InOrder);
    Expect(judgment, 1, EntryStanding::Held);
    Expect(judgment, 2, EntryStanding::Held);
    Expect(judgment, 3, EntryStanding::Held);
    Assert::IsTrue(judgment.head == Id(501));

    // A cut names one link, and what is not on the chain behind that link is above the cut.
    world.AddAfterAll(MakeSuspend(Id(20), PHONE, LAPTOP, LinkAt(LAPTOP_TAG, 3)));
    judgment = order.Judge(world.Judge());
    Assert::IsFalse(judgment.isForked);
    Expect(judgment, 1, EntryStanding::InOrder);
    Expect(judgment, 2, EntryStanding::InOrder);
    Expect(judgment, 3, EntryStanding::Held);
  }
};

} // namespace Neuron::RulesTests
