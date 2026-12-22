// Tests/RulesTests/KeyEpochTests.cpp
//
// Known answers for when a device may write under a key epoch (Design/Objects.md, "Encryption and keys"; ADR-032).
#include "pch.h"
#include "Tests/RulesTests/LogWorld.h"
#include "Rules/KeyEpoch.h"

#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RulesTests
{

TEST_CLASS(KeyEpochTests)
{
public:
  TEST_METHOD(AnEpochThatCitesEveryWithdrawalMayBeWrittenUnder)
  {
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    const std::vector<Crypto::Hash256> readers{LAPTOP, PHONE, NODE};
    Rules::EpochRecord epoch{household, readers, {}};
    Assert::IsTrue(Rules::MayWriteUnder(world.Judge(), epoch, {}));

    // The node is removed. The old epoch does not cite the removal, so a device that knows of it does not write
    // under the old epoch, even where the old epoch's readers are otherwise fine.
    world.AddAfterAll(MakeRemove(Id(20), FIRST_KEY, NODE, LinkAt(NODE_TAG, 1)));
    const Rules::JudgedLog judged = world.Judge();
    Assert::IsFalse(Rules::CitesEveryWithdrawal(judged, epoch, {}));
    Assert::IsFalse(Rules::EveryReaderStands(judged, epoch));
    const std::vector<Crypto::Hash256> afterRemoval{Id(20)};
    const std::vector<Crypto::Hash256> fewer{LAPTOP, PHONE};
    epoch = Rules::EpochRecord{afterRemoval, fewer, {}};
    Assert::IsTrue(Rules::MayWriteUnder(judged, epoch, {}));
    // That is the position a device writes: the withdrawals in force in its view, and nothing else.
    Assert::IsTrue(Rules::WithdrawalsSeen(judged) == afterRemoval);
    Assert::IsTrue(Rules::WithdrawalsSeen(Household().Judge()).empty());
    // An epoch that cites a position this device does not hold cannot be checked.
    const std::vector<Crypto::Hash256> unknown{Id(77)};
    epoch = Rules::EpochRecord{unknown, fewer, {}};
    Assert::IsFalse(Rules::MayWriteUnder(judged, epoch, {}));
  }

  TEST_METHOD(ARootKeyRemovalAndAHostingExitAreWithdrawalsToo)
  {
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    const std::vector<Crypto::Hash256> readers{LAPTOP, PHONE, NODE};
    world.AddAfterAll(MakeReplaceRootKey(Id(20), FIRST_KEY, SECOND_KEY, THIRD_KEY));
    const Rules::JudgedLog judged = world.Judge();
    Rules::EpochRecord epoch{household, readers, {}};
    Assert::IsFalse(Rules::CitesEveryWithdrawal(judged, epoch, {}));

    const std::vector<Crypto::Hash256> afterReplacement{Id(20)};
    const std::vector<Crypto::Hash256> knownExits{Id(60), Id(61)};
    const std::vector<Crypto::Hash256> oneExit{Id(60)};
    epoch = Rules::EpochRecord{afterReplacement, readers, oneExit};
    Assert::IsFalse(Rules::MayWriteUnder(judged, epoch, knownExits));
    epoch = Rules::EpochRecord{afterReplacement, readers, knownExits};
    Assert::IsTrue(Rules::MayWriteUnder(judged, epoch, knownExits));
  }

  TEST_METHOD(ASuspendedReaderStillReads)
  {
    // A suspension is reversible and one device can cause it: it takes no reading away (Identity.md).
    World world = Household();
    world.AddAfterAll(MakeSuspend(Id(20), PHONE, NODE, LinkAt(NODE_TAG, 1)));
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    const std::vector<Crypto::Hash256> readers{LAPTOP, PHONE, NODE};
    Assert::IsTrue(Rules::MayWriteUnder(world.Judge(), Rules::EpochRecord{household, readers, {}}, {}));
  }

  TEST_METHOD(FindingCitingEveryWithdrawalDoesNotCoverAReaderThatStoppedBeingYoursWithoutOne)
  {
    // ADR-032. Objects.md gives the rule as text: do not write under an epoch that does not cite every withdrawal you
    // know of. A device stops being yours in a second way, which is no withdrawal event at all: the event that added
    // it becomes void. Here the second root key adds a tablet while the first root key, apart from it, switches to
    // the fallback key. The switch voids what it had not seen, so the tablet was never yours. An epoch made by the
    // phone, which had seen only the addition, lists the tablet as a reader. Every device that also holds the switch
    // finds no withdrawal that the epoch fails to cite, so the text rule lets it keep writing under a key the tablet
    // holds. The rules here add the plain check: every reader of the epoch is a device of yours and not removed.
    World world = Household();
    const std::vector<Crypto::Hash256> household = HouseholdFrontier();
    const Crypto::Hash256 tablet = world.Add(MakeAddDevice(Id(20), SECOND_KEY, Rules::DeviceRole::Cache, true), household);
    const std::vector<Crypto::Hash256> afterTablet{tablet};
    const std::vector<Crypto::Hash256> readers{LAPTOP, PHONE, tablet};
    const Rules::EpochRecord epoch{afterTablet, readers, {}};
    Assert::IsTrue(Rules::MayWriteUnder(world.Judge(), epoch, {}));

    world.Add(MakeSwitch(Id(21), FIRST_KEY, FALLBACK_KEY, THIRD_KEY, FOURTH_KEY, NEXT_FALLBACK_KEY), household);
    const Rules::JudgedLog judged = world.Judge();
    Assert::IsTrue(StandingOfEvent(judged, tablet) == Rules::EventStanding::Void);
    Assert::IsTrue(Rules::CitesEveryWithdrawal(judged, epoch, {}));
    Assert::IsFalse(Rules::EveryReaderStands(judged, epoch));
    Assert::IsFalse(Rules::MayWriteUnder(judged, epoch, {}));
  }
};

} // namespace Neuron::RulesTests
