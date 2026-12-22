// Tests/RulesTests/AdmissionTests.cpp
//
// Known answers for what is admitted and what is held (Design/Identity.md, "Device lifecycle", "When a suspension
// bites" and "Held for review"; ADR-032).
#include "pch.h"
#include "Tests/RulesTests/LogWorld.h"
#include "Rules/Admission.h"

#include <algorithm>
#include <cstdint>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RulesTests
{

namespace
{

using Rules::Admission;

// The laptop's item with this number, citing `_cites` and made under a working key certified at `_certifiedAt`.
[[nodiscard]] Rules::SignedItem LaptopItem(std::uint64_t _number, const std::vector<Crypto::Hash256>& _cites,
                                           const std::vector<Crypto::Hash256>& _certifiedAt, std::uint32_t _branch = 0)
{
  Rules::SignedItem item;
  item.device = LAPTOP;
  item.link = LinkAt(LAPTOP_TAG, _number, _branch);
  item.cites = _cites;
  item.keyCertifiedAt = _certifiedAt;
  return item;
}

} // namespace

TEST_CLASS(AdmissionTests)
{
public:
  TEST_METHOD(ADevicesOwnWorkRestsOnMembershipAlone)
  {
    const Rules::JudgedLog judged = Household().Judge();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    // No cut: nothing of the chain needs to be held, and a fork holds nothing by itself.
    Assert::IsTrue(Rules::Admit(judged, {}, LaptopItem(7, household, household)) == Admission::Admitted);
    Assert::IsTrue(Rules::Admit(judged, {}, LaptopItem(2, household, household, 1)) == Admission::Admitted);
  }

  TEST_METHOD(TheSignerIsADeviceOfYours)
  {
    World world = Household();
    world.AddAfterAll(MakeAddDevice(Id(20), LAPTOP, Rules::DeviceRole::Home, true));
    const Rules::JudgedLog judged = world.Judge();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    const std::vector<Crypto::Hash256> inception{INCEPTION};
    const std::vector<Crypto::Hash256> unknown{Id(77)};
    // An item names its signer by the event that added it, so it need not name that event again (ADR-033), and a
    // name of something that is not held is not there.
    Assert::IsTrue(Rules::Admit(judged, {}, LaptopItem(1, inception, inception)) == Admission::Admitted);
    Assert::IsTrue(Rules::Admit(judged, {}, LaptopItem(1, unknown, household)) == Admission::Admitted);
    Rules::SignedItem item = LaptopItem(1, household, household);
    item.device = Id(20);
    Assert::IsTrue(Rules::Admit(judged, {}, item) == Admission::Refused);
    item.device = Id(78);
    Assert::IsTrue(Rules::Admit(judged, {}, item) == Admission::Undecided);
    item.device = INCEPTION;
    Assert::IsTrue(Rules::Admit(judged, {}, item) == Admission::Refused);
  }

  TEST_METHOD(AnItemThatNamesItsOwnRemovalStopsCountingWhenTheRemovalArrives)
  {
    // ADR-033: a name that is not held is not there. An item below every cut that names its signer's removal is
    // admitted by a holder that does not have the removal yet, and refused once it has. Admission is judged again
    // when the log changes, so every holder ends with the same answer, and only a device that signed after its own
    // removal loses by it.
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    const std::vector<Rules::ChainItem> chain = ChainOf(LAPTOP_TAG, 3);
    const std::vector<Crypto::Hash256> namesRemoval{Id(20)};
    Assert::IsTrue(Rules::Admit(world.Judge(), chain, LaptopItem(1, namesRemoval, household)) == Admission::Admitted);
    world.Add(MakeRemove(Id(20), FIRST_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 2)), household);
    const Rules::JudgedLog judged = world.Judge();
    Assert::IsTrue(Rules::Admit(judged, chain, LaptopItem(1, namesRemoval, household)) == Admission::Refused);
    Assert::IsTrue(Rules::Admit(judged, chain, LaptopItem(1, household, household)) == Admission::Admitted);
  }

  TEST_METHOD(ACutNamesALinkAndWhatIsNotBehindItIsHeld)
  {
    World world = Household();
    world.AddAfterAll(MakeSuspend(Id(20), PHONE, LAPTOP, LinkAt(LAPTOP_TAG, 2)));
    const Rules::JudgedLog judged = world.Judge();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    std::vector<Rules::ChainItem> chain = ChainOf(LAPTOP_TAG, 4);
    AddBranch(chain, LAPTOP_TAG, 2, 3);
    Assert::IsTrue(Rules::Admit(judged, chain, LaptopItem(1, household, household)) == Admission::Admitted);
    Assert::IsTrue(Rules::Admit(judged, chain, LaptopItem(2, household, household)) == Admission::Admitted);
    Assert::IsTrue(Rules::Admit(judged, chain, LaptopItem(3, household, household)) == Admission::Held);
    // A number alone would be written by the very device the cut is aimed at: the other item numbered 2 is above.
    Assert::IsTrue(Rules::Admit(judged, chain, LaptopItem(2, household, household, 1)) == Admission::Held);
    // The phone's own work is untouched.
    Rules::SignedItem phoneItem = LaptopItem(9, household, household);
    phoneItem.device = PHONE;
    Assert::IsTrue(Rules::Admit(judged, {}, phoneItem) == Admission::Admitted);
  }

  TEST_METHOD(WithoutTheChainBetweenAnItemAndTheCutNothingIsDecided)
  {
    World world = Household();
    world.AddAfterAll(MakeSuspend(Id(20), PHONE, LAPTOP, LinkAt(LAPTOP_TAG, 4)));
    const Rules::JudgedLog judged = world.Judge();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    std::vector<Rules::ChainItem> chain = ChainOf(LAPTOP_TAG, 4);
    Assert::IsTrue(Rules::Admit(judged, chain, LaptopItem(2, household, household)) == Admission::Admitted);
    chain.erase(chain.begin() + 2);
    Assert::IsTrue(Rules::Admit(judged, chain, LaptopItem(2, household, household)) == Admission::Undecided);
    // The cut's own item and anything numbered above it need no chain.
    Assert::IsTrue(Rules::Admit(judged, {}, LaptopItem(4, household, household)) == Admission::Admitted);
    Assert::IsTrue(Rules::Admit(judged, {}, LaptopItem(5, household, household)) == Admission::Held);
  }

  TEST_METHOD(WhereTwoCutsExistTheLowerApplies)
  {
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    world.Add(MakeSuspend(Id(20), PHONE, LAPTOP, LinkAt(LAPTOP_TAG, 3)), household);
    world.Add(MakeRemove(Id(21), FIRST_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 1)), household);
    const Rules::JudgedLog judged = world.Judge();
    const std::vector<Rules::ChainItem> chain = ChainOf(LAPTOP_TAG, 4);
    Assert::IsTrue(Rules::Admit(judged, chain, LaptopItem(1, household, household)) == Admission::Admitted);
    Assert::IsTrue(Rules::Admit(judged, chain, LaptopItem(2, household, household)) == Admission::Held);
    // An item that cites its signer's own removal was signed by a device that knew it was no longer yours.
    const std::vector<Crypto::Hash256> afterRemoval{Id(21)};
    Assert::IsTrue(Rules::Admit(judged, chain, LaptopItem(1, afterRemoval, afterRemoval)) == Admission::Refused);
  }

  TEST_METHOD(ALiftSaysWhatItAccepts)
  {
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    const std::vector<Rules::ChainItem> chain = ChainOf(LAPTOP_TAG, 6);
    const std::vector<Crypto::Hash256> afterLift{Id(21)};

    // Nothing, which is what not choosing gives.
    World nothing = Household();
    nothing.AddAfterAll(MakeSuspend(Id(20), PHONE, LAPTOP, LinkAt(LAPTOP_TAG, 2)));
    nothing.AddAfterAll(MakeLift(Id(21), FIRST_KEY, LAPTOP, Rules::LiftAccepts::Nothing));
    Rules::JudgedLog judged = nothing.Judge();
    Assert::IsTrue(Rules::Admit(judged, chain, LaptopItem(2, household, household)) == Admission::Admitted);
    Assert::IsTrue(Rules::Admit(judged, chain, LaptopItem(3, household, household)) == Admission::Held);
    // Its work counts again under a working key whose certificate names the lift (ADR-033). A working key copied
    // while the device was away signs nothing that counts, whatever the item itself names.
    Assert::IsTrue(Rules::Admit(judged, chain, LaptopItem(5, afterLift, afterLift)) == Admission::Admitted);
    Assert::IsTrue(Rules::Admit(judged, chain, LaptopItem(5, afterLift, household)) == Admission::Held);
    Assert::IsTrue(Rules::Admit(judged, chain, LaptopItem(5, household, afterLift)) == Admission::Admitted);

    // Everything the device signed while it was suspended, for a device that never left your hands.
    World everything = Household();
    everything.AddAfterAll(MakeSuspend(Id(20), PHONE, LAPTOP, LinkAt(LAPTOP_TAG, 2)));
    everything.AddAfterAll(MakeLift(Id(21), FIRST_KEY, LAPTOP, Rules::LiftAccepts::Everything));
    judged = everything.Judge();
    Assert::IsTrue(Rules::Admit(judged, chain, LaptopItem(6, household, household)) == Admission::Admitted);

    // Or its work up to a link.
    World upTo = Household();
    upTo.AddAfterAll(MakeSuspend(Id(20), PHONE, LAPTOP, LinkAt(LAPTOP_TAG, 2)));
    upTo.AddAfterAll(MakeLift(Id(21), FIRST_KEY, LAPTOP, Rules::LiftAccepts::UpToLink, LinkAt(LAPTOP_TAG, 4)));
    judged = upTo.Judge();
    Assert::IsTrue(Rules::Admit(judged, chain, LaptopItem(4, household, household)) == Admission::Admitted);
    Assert::IsTrue(Rules::Admit(judged, chain, LaptopItem(5, household, household)) == Admission::Held);
  }

  TEST_METHOD(ALiftLeavesASuspensionItHadNotSeenInForce)
  {
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    world.Add(MakeSuspend(Id(20), PHONE, LAPTOP, LinkAt(LAPTOP_TAG, 2)), household);
    world.Add(MakeLift(Id(21), FIRST_KEY, LAPTOP, Rules::LiftAccepts::Everything), {Id(20)});
    world.Add(MakeSuspend(Id(22), PHONE, LAPTOP, LinkAt(LAPTOP_TAG, 1)), household);
    const Rules::JudgedLog judged = world.Judge();
    const std::vector<Rules::ChainItem> chain = ChainOf(LAPTOP_TAG, 4);
    const std::vector<Crypto::Hash256> afterLift{Id(21)};
    Assert::IsTrue(Rules::Admit(judged, chain, LaptopItem(1, household, household)) == Admission::Admitted);
    Assert::IsTrue(Rules::Admit(judged, chain, LaptopItem(2, household, household)) == Admission::Held);
    Assert::IsTrue(Rules::Admit(judged, chain, LaptopItem(4, afterLift, afterLift)) == Admission::Held);
  }

  TEST_METHOD(AcceptingHeldWorkRaisesTheCutsItHadSeen)
  {
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    world.Add(MakeRemove(Id(20), FIRST_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 1)), household);
    const std::vector<Rules::ChainItem> chain = ChainOf(LAPTOP_TAG, 4);
    Assert::IsTrue(Rules::Admit(world.Judge(), chain, LaptopItem(3, household, household)) == Admission::Held);
    world.Add(MakeAcceptHeld(Id(21), SECOND_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 3)), {Id(20)});
    Rules::JudgedLog judged = world.Judge();
    Assert::IsTrue(Rules::Admit(judged, chain, LaptopItem(3, household, household)) == Admission::Admitted);
    Assert::IsTrue(Rules::Admit(judged, chain, LaptopItem(4, household, household)) == Admission::Held);
    // A second removal, made while apart, that the acceptance had not seen: its cut is not raised.
    world.Add(MakeRemove(Id(22), SECOND_KEY, LAPTOP, LinkAt(LAPTOP_TAG, 2)), household);
    judged = world.Judge();
    Assert::IsTrue(Rules::Admit(judged, chain, LaptopItem(2, household, household)) == Admission::Admitted);
    Assert::IsTrue(Rules::Admit(judged, chain, LaptopItem(3, household, household)) == Admission::Held);
    // Only a root key gives back what a cut took.
    world.AddAfterAll(MakeAcceptHeld(Id(23), PHONE, LAPTOP, LinkAt(LAPTOP_TAG, 4)));
    Assert::IsTrue(Rules::Admit(world.Judge(), chain, LaptopItem(3, household, household)) == Admission::Held);
  }

  TEST_METHOD(ADeviceAddedByAVoidEventSignsNothing)
  {
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    world.Add(MakeAddDevice(Id(20), SECOND_KEY, Rules::DeviceRole::Cache, true), household);
    world.Add(MakeReplaceRootKey(Id(21), FIRST_KEY, SECOND_KEY, THIRD_KEY), household);
    const Rules::JudgedLog judged = world.Judge();
    const std::vector<Crypto::Hash256> cites{Id(20)};
    Rules::SignedItem item = LaptopItem(1, cites, cites);
    item.device = Id(20);
    Assert::IsTrue(Rules::Admit(judged, {}, item) == Admission::Refused);
  }

  TEST_METHOD(AChainEntryThatWasNotCheckedAdmitsHeldWork)
  {
    // ADR-032, what the rules take for granted. The laptop's chain forks at 2, and the cut names the first branch at 3.
    // The other item numbered 2 is held. A relay that passes the chain on without the items says that the cut's link
    // follows that other one. The rules cannot see the lie: they believe an entry. The caller can, because a link is a
    // hash over the link before it (ADR-043), and it hands over only entries it has derived that way.
    World world = Household();
    world.AddAfterAll(MakeSuspend(Id(20), PHONE, LAPTOP, LinkAt(LAPTOP_TAG, 3)));
    const Rules::JudgedLog judged = world.Judge();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    std::vector<Rules::ChainItem> chain = ChainOf(LAPTOP_TAG, 3);
    AddBranch(chain, LAPTOP_TAG, 2, 2);
    const Rules::SignedItem held = LaptopItem(2, household, household, 1);
    Assert::IsTrue(Rules::Admit(judged, chain, held) == Admission::Held);

    for (Rules::ChainItem& entry : chain)
    {
      if (entry.hash == ItemHash(LAPTOP_TAG, 3))
      {
        entry.previous = ItemHash(LAPTOP_TAG, 2, 1);
      }
    }
    Assert::IsTrue(Rules::Admit(judged, chain, held) == Admission::Admitted);
  }

  TEST_METHOD(ALongChainIsWalkedWithoutAPassForEveryStep)
  {
    // A chain with a cut is handed over whole. 20,000 entries in the wrong order take a moment, not minutes.
    constexpr std::uint64_t LENGTH = 20000;
    std::vector<Rules::ChainItem> chain = ChainOf(LAPTOP_TAG, LENGTH);
    std::reverse(chain.begin(), chain.end());
    using Rules::Below;
    Assert::IsTrue(Rules::IsAtOrBelow(chain, LinkAt(LAPTOP_TAG, 1), LinkAt(LAPTOP_TAG, LENGTH)) == Below::Yes);
    Assert::IsTrue(Rules::IsAtOrBelow(chain, LinkAt(LAPTOP_TAG, 2, 1), LinkAt(LAPTOP_TAG, LENGTH)) == Below::No);
    chain.erase(chain.begin() + 7);
    Assert::IsTrue(Rules::IsAtOrBelow(chain, LinkAt(LAPTOP_TAG, 1), LinkAt(LAPTOP_TAG, LENGTH)) == Below::NotHeld);
  }

  TEST_METHOD(AtOrBelowFollowsTheChainAndNotTheNumbers)
  {
    std::vector<Rules::ChainItem> chain = ChainOf(LAPTOP_TAG, 3);
    AddBranch(chain, LAPTOP_TAG, 2, 3);
    using Rules::Below;
    Assert::IsTrue(Rules::IsAtOrBelow(chain, LinkAt(LAPTOP_TAG, 1), LinkAt(LAPTOP_TAG, 3)) == Below::Yes);
    Assert::IsTrue(Rules::IsAtOrBelow(chain, LinkAt(LAPTOP_TAG, 1), LinkAt(LAPTOP_TAG, 3, 1)) == Below::Yes);
    Assert::IsTrue(Rules::IsAtOrBelow(chain, LinkAt(LAPTOP_TAG, 2), LinkAt(LAPTOP_TAG, 3, 1)) == Below::No);
    Assert::IsTrue(Rules::IsAtOrBelow(chain, LinkAt(LAPTOP_TAG, 2, 1), LinkAt(LAPTOP_TAG, 3, 1)) == Below::Yes);
    Assert::IsTrue(Rules::IsAtOrBelow(chain, LinkAt(LAPTOP_TAG, 3), LinkAt(LAPTOP_TAG, 2)) == Below::No);
    // Number 0 is nothing: nothing is at or below it, and it is below nothing.
    Assert::IsTrue(Rules::IsAtOrBelow(chain, LinkAt(LAPTOP_TAG, 1), LinkAt(LAPTOP_TAG, 0)) == Below::No);
    Assert::IsTrue(Rules::IsAtOrBelow(chain, LinkAt(LAPTOP_TAG, 0), LinkAt(LAPTOP_TAG, 2)) == Below::No);
    Assert::IsTrue(Rules::IsAtOrBelow({}, LinkAt(LAPTOP_TAG, 1), LinkAt(LAPTOP_TAG, 3)) == Below::NotHeld);
  }
};

} // namespace Neuron::RulesTests
