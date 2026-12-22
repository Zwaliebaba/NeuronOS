// Tests/RulesTests/FreshnessTests.cpp
//
// Known answers for a device's time and for how fresh its view of the key-event log is (Design/Identity.md, "When a
// suspension bites"; ADR-032), and every case of the time floor over a small range.
#include "pch.h"
#include "Tests/RulesTests/LogWorld.h"
#include "Rules/Freshness.h"

#include <cstdint>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RulesTests
{

namespace
{

constexpr std::uint64_t PERIOD = 100;

} // namespace

TEST_CLASS(FreshnessTests)
{
public:
  TEST_METHOD(ADevicesTimeIsItsClockOrItsFloorWhicheverIsLater)
  {
    Assert::IsTrue(Rules::TimeNow(50, 70) == 70);
    Assert::IsTrue(Rules::TimeNow(90, 70) == 90);
    Assert::IsTrue(Rules::FloorAfterOwnReading(50, 70) == 70);
    Assert::IsTrue(Rules::FloorAfterOwnReading(90, 70) == 90);
  }

  TEST_METHOD(ASignedTimeTooFarAheadOfTheClockIsRefused)
  {
    Rules::FloorStep step = Rules::FloorAfterSignedTime(50, 170, 70, PERIOD);
    Assert::IsTrue(step.isAccepted && step.floorSeconds == 170);
    step = Rules::FloorAfterSignedTime(50, 171, 70, PERIOD);
    Assert::IsTrue(!step.isAccepted && step.floorSeconds == 50);
    // A time behind the floor is accepted and moves nothing.
    step = Rules::FloorAfterSignedTime(50, 20, 70, PERIOD);
    Assert::IsTrue(step.isAccepted && step.floorSeconds == 50);
  }

  TEST_METHOD(OnlyALoweringMovesTheFloorBack)
  {
    Assert::IsTrue(Rules::FloorAfterLowering(500, 80) == 80);
    Assert::IsTrue(Rules::FloorAfterLowering(50, 80) == 50);
  }

  TEST_METHOD(EveryCaseOfTheFloorOverASmallRange)
  {
    // Every floor, clock, signed time and period from 0 to 11. The floor never moves back by a reading or a signed
    // time, time now is never behind the clock or the floor, one signed time cannot move the floor further ahead of the
    // clock than the period, and a lowering never raises.
    constexpr std::uint64_t RANGE = 12;
    std::uint64_t cases = 0;
    for (std::uint64_t floorNow = 0; floorNow < RANGE; ++floorNow)
    {
      for (std::uint64_t clockNow = 0; clockNow < RANGE; ++clockNow)
      {
        const std::uint64_t now = Rules::TimeNow(floorNow, clockNow);
        Assert::IsTrue(now >= floorNow && now >= clockNow && (now == floorNow || now == clockNow));
        Assert::IsTrue(Rules::FloorAfterOwnReading(floorNow, clockNow) >= floorNow);
        for (std::uint64_t other = 0; other < RANGE; ++other)
        {
          const std::uint64_t lowered = Rules::FloorAfterLowering(floorNow, other);
          Assert::IsTrue(lowered <= floorNow && lowered <= other);
          for (std::uint64_t period = 0; period < RANGE; ++period)
          {
            const Rules::FloorStep step = Rules::FloorAfterSignedTime(floorNow, other, clockNow, period);
            Assert::IsTrue(step.floorSeconds >= floorNow);
            Assert::IsTrue(step.floorSeconds == floorNow || (step.isAccepted && step.floorSeconds == other && other <= clockNow + period));
            Assert::IsTrue(step.isAccepted == (other <= clockNow + period));
            ++cases;
          }
        }
      }
    }
    Assert::IsTrue(cases == RANGE * RANGE * RANGE * RANGE);
  }

  TEST_METHOD(SomethingExpiresAtItsExpiryTime)
  {
    Assert::IsFalse(Rules::IsExpired(100, 99));
    Assert::IsTrue(Rules::IsExpired(100, 100));
  }

  TEST_METHOD(AViewIsFreshWhenADeviceOtherThanTheCallerSyncedWithinThePeriod)
  {
    const Rules::JudgedLog judged = Household().Judge();
    // The phone judges a call from the laptop at time 1000.
    std::vector<Rules::LogSync> syncs{{LAPTOP, 990}, {PHONE, 1000}};
    Assert::IsFalse(Rules::IsViewFresh(judged, PHONE, LAPTOP, syncs, 1000, PERIOD));
    syncs.push_back({NODE, 899});
    Assert::IsFalse(Rules::IsViewFresh(judged, PHONE, LAPTOP, syncs, 1000, PERIOD));
    syncs.push_back({NODE, 900});
    Assert::IsTrue(Rules::IsViewFresh(judged, PHONE, LAPTOP, syncs, 1000, PERIOD));
    // A sync dated after now is no evidence, and neither is one with a device that is not yours.
    const std::vector<Rules::LogSync> ahead{{NODE, 1001}, {Id(77), 1000}, {INCEPTION, 1000}};
    Assert::IsFalse(Rules::IsViewFresh(judged, PHONE, LAPTOP, ahead, 1000, PERIOD));
  }

  TEST_METHOD(ASuspendedOrRemovedDeviceIsNoWitness)
  {
    World world = Household();
    world.AddAfterAll(MakeSuspend(Id(20), PHONE, NODE, LinkAt(NODE_TAG, 1)));
    const std::vector<Rules::LogSync> syncs{{NODE, 1000}};
    Assert::IsFalse(Rules::IsViewFresh(world.Judge(), PHONE, LAPTOP, syncs, 1000, PERIOD));
  }

  TEST_METHOD(WithTwoDevicesTheCallerIsTheOnlyWitnessThereIs)
  {
    World world = Household();
    world.AddAfterAll(MakeRemove(Id(20), FIRST_KEY, NODE, LinkAt(NODE_TAG, 1)));
    const std::vector<Rules::LogSync> syncs{{LAPTOP, 990}};
    Assert::IsTrue(Rules::IsViewFresh(world.Judge(), PHONE, LAPTOP, syncs, 1000, PERIOD));
  }

  TEST_METHOD(APrivilegedCallNeedsAFreshView)
  {
    World world = Household();
    world.AddAfterAll(MakeSuspend(Id(20), PHONE, NODE, LinkAt(NODE_TAG, 1)));
    const Rules::JudgedLog judged = world.Judge();
    using Rules::CallKind;
    Assert::IsTrue(Rules::IsCallerAccepted(judged, LAPTOP, CallKind::Ordinary, false));
    Assert::IsFalse(Rules::IsCallerAccepted(judged, LAPTOP, CallKind::Privileged, false));
    Assert::IsTrue(Rules::IsCallerAccepted(judged, LAPTOP, CallKind::Privileged, true));
    // A suspended device, or one that is not yours, is refused whatever the view.
    Assert::IsFalse(Rules::IsCallerAccepted(judged, NODE, CallKind::Ordinary, true));
    Assert::IsFalse(Rules::IsCallerAccepted(judged, Id(77), CallKind::Ordinary, true));
  }
};

} // namespace Neuron::RulesTests
