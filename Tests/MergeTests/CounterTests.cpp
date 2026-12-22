// Tests/MergeTests/CounterTests.cpp
#include "pch.h"
#include "Merge/Counter.h"
#include "Tests/MergeTests/History.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::MergeTests
{

namespace
{
constexpr std::int64_t MAX_I64 = std::numeric_limits<std::int64_t>::max();
constexpr std::int64_t MIN_I64 = std::numeric_limits<std::int64_t>::min();

[[nodiscard]] std::int64_t ValueAfter(const std::vector<Merge::CounterAdd>& _operations, const std::vector<std::size_t>& _order,
                                      const Merge::HeldChanges& _held)
{
  Merge::Counter counter;
  for (const std::size_t index : _order)
  {
    const Merge::ApplyResult result = counter.Apply(_operations[index]);
    Assert::IsTrue(result == Merge::ApplyResult::Applied || result == Merge::ApplyResult::AlreadyApplied);
  }
  return counter.Value(_held);
}
} // namespace

TEST_CLASS(CounterTests)
{
public:
  TEST_METHOD(AnEmptyCounterIsZero)
  {
    const Merge::Counter counter;
    Assert::AreEqual<std::int64_t>(0, counter.Value(Merge::HeldChanges{}));
    Assert::AreEqual<std::size_t>(0u, counter.OperationCount());
  }

  TEST_METHOD(IncrementsAndDecrementsAddUp)
  {
    Merge::Counter counter;
    Assert::IsTrue(counter.Apply({MakeId(1, 1), 5}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(counter.Apply({MakeId(1, 2), -8}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(counter.Apply({MakeId(2, 1, 1), 1}) == Merge::ApplyResult::Applied);
    Assert::AreEqual<std::int64_t>(-2, counter.Value(Merge::HeldChanges{}));
    Assert::AreEqual<std::size_t>(3u, counter.OperationCount());
  }

  TEST_METHOD(TwoOperationsOfOneChangeBothCount)
  {
    Merge::Counter counter;
    Assert::IsTrue(counter.Apply({MakeId(1, 1, 0, 0), 2}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(counter.Apply({MakeId(1, 1, 0, 1), 3}) == Merge::ApplyResult::Applied);
    Assert::AreEqual<std::int64_t>(5, counter.Value(Merge::HeldChanges{}));
  }

  TEST_METHOD(AnOperationThatComesTwiceCountsOnce)
  {
    Merge::Counter counter;
    Assert::IsTrue(counter.Apply({MakeId(1, 1), 7}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(counter.Apply({MakeId(1, 1), 7}) == Merge::ApplyResult::AlreadyApplied);
    Assert::AreEqual<std::int64_t>(7, counter.Value(Merge::HeldChanges{}));
    Assert::AreEqual<std::size_t>(1u, counter.OperationCount());
  }

  TEST_METHOD(AnIdWithOtherContentIsAMismatchAndTheFirstStays)
  {
    Merge::Counter counter;
    Assert::IsTrue(counter.Apply({MakeId(1, 1), 7}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(counter.Apply({MakeId(1, 1), 8}) == Merge::ApplyResult::Mismatch);
    Assert::AreEqual<std::int64_t>(7, counter.Value(Merge::HeldChanges{}));
  }

  TEST_METHOD(AnIdOfHeightZeroIsRefused)
  {
    Merge::Counter counter;
    Assert::IsTrue(counter.Apply({MakeId(0, 1), 7}) == Merge::ApplyResult::Refused);
    Assert::AreEqual<std::int64_t>(0, counter.Value(Merge::HeldChanges{}));
    Assert::AreEqual<std::size_t>(0u, counter.OperationCount());
  }

  TEST_METHOD(AHeldAdditionIsNotCountedUntilItIsAccepted)
  {
    Merge::Counter counter;
    Assert::IsTrue(counter.Apply({MakeId(1, 1), 10}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(counter.Apply({MakeId(2, 2), -3}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(counter.Apply({MakeId(3, 1, 1), 100}) == Merge::ApplyResult::Applied);

    Merge::HeldChanges held;
    held.Hold(MakeChange(2, 0));
    Assert::AreEqual<std::int64_t>(110, counter.Value(held));
    // A change that followed the held one is counted as usual.
    held.Hold(MakeChange(1, 0));
    Assert::AreEqual<std::int64_t>(100, counter.Value(held));
    held.Accept(MakeChange(2, 0));
    Assert::AreEqual<std::int64_t>(97, counter.Value(held));
    held.Accept(MakeChange(1, 0));
    Assert::AreEqual<std::int64_t>(107, counter.Value(held));
  }

  TEST_METHOD(ASumOutsideSixtyFourBitsReadsAsTheNearestEnd)
  {
    Merge::Counter counter;
    Assert::IsTrue(counter.Apply({MakeId(1, 1), MAX_I64}) == Merge::ApplyResult::Applied);
    Assert::AreEqual<std::int64_t>(MAX_I64, counter.Value(Merge::HeldChanges{}));
    Assert::IsTrue(counter.Apply({MakeId(1, 2), 1}) == Merge::ApplyResult::Applied);
    Assert::AreEqual<std::int64_t>(MAX_I64, counter.Value(Merge::HeldChanges{}));
    Assert::IsTrue(counter.Apply({MakeId(1, 3), MAX_I64}) == Merge::ApplyResult::Applied);
    Assert::AreEqual<std::int64_t>(MAX_I64, counter.Value(Merge::HeldChanges{}));

    Merge::Counter low;
    Assert::IsTrue(low.Apply({MakeId(1, 1), MIN_I64}) == Merge::ApplyResult::Applied);
    Assert::AreEqual<std::int64_t>(MIN_I64, low.Value(Merge::HeldChanges{}));
    Assert::IsTrue(low.Apply({MakeId(1, 2), -1}) == Merge::ApplyResult::Applied);
    Assert::AreEqual<std::int64_t>(MIN_I64, low.Value(Merge::HeldChanges{}));
    Assert::IsTrue(low.Apply({MakeId(1, 3), MIN_I64}) == Merge::ApplyResult::Applied);
    Assert::AreEqual<std::int64_t>(MIN_I64, low.Value(Merge::HeldChanges{}));
  }

  TEST_METHOD(TheSumIsExactAfterItHasBeenOutside)
  {
    // The sum leaves 64 bits on the way and comes back. A counter that clamped as it went would be wrong at the end.
    const std::vector<Merge::CounterAdd> operations = {
      {MakeId(1, 1), MAX_I64}, {MakeId(1, 2), MAX_I64}, {MakeId(1, 3), MAX_I64}, {MakeId(1, 4), MIN_I64},
      {MakeId(1, 5), MIN_I64}, {MakeId(1, 6), MIN_I64}, {MakeId(1, 7), 45},
    };
    ForEachOrdering(operations.size(), [&](const std::vector<std::size_t>& _order)
                    { Assert::AreEqual<std::int64_t>(42, ValueAfter(operations, _order, Merge::HeldChanges{})); });
  }

  TEST_METHOD(EveryOrderOfSevenOperationsGivesOneValueUnderEachHeldDevice)
  {
    const std::vector<Merge::CounterAdd> operations = {
      {MakeId(1, 1), 3},      {MakeId(1, 2), -5},         {MakeId(2, 1, 1), 11},   {MakeId(2, 3), MAX_I64},
      {MakeId(3, 2, 1), -17}, {MakeId(3, 3, 1), MIN_I64}, {MakeId(4, 1, 2), 1000},
    };
    // Nothing held, then each device's changes held in turn.
    for (std::uint8_t heldDevice = 0; heldDevice <= 3; ++heldDevice)
    {
      Merge::HeldChanges held;
      std::int64_t expected = 0;
      bool expectedIsSet = false;
      for (const Merge::CounterAdd& operation : operations)
      {
        if (operation.id.change[0] == heldDevice)
        {
          held.Hold(operation.id.change);
        }
      }
      ForEachOrdering(operations.size(),
                      [&](const std::vector<std::size_t>& _order)
                      {
                        const std::int64_t value = ValueAfter(operations, _order, held);
                        if (!expectedIsSet)
                        {
                          expected = value;
                          expectedIsSet = true;
                        }
                        Assert::AreEqual<std::int64_t>(expected, value);
                      });
    }
  }

  TEST_METHOD(GeneratedHistoriesGiveOneValueInAnyOrderWithRepeats)
  {
    Generator generator(0x436F756E746572u);
    for (std::uint32_t history = 0; history < 50; ++history)
    {
      const std::size_t operationCount = 1 + static_cast<std::size_t>(generator.Below(60));
      std::vector<Merge::CounterAdd> operations;
      Merge::HeldChanges held;
      std::int64_t expected = 0;
      for (std::uint32_t number = 0; number < operationCount; ++number)
      {
        const std::uint8_t device = static_cast<std::uint8_t>(1 + generator.Below(4));
        // Small amounts, so that the expected sum can be kept in 64 bits here.
        const std::int64_t amount = static_cast<std::int64_t>(generator.Below(2001)) - 1000;
        const Merge::CounterAdd operation{MakeId(1 + generator.Below(8), device, number), amount};
        const bool isHeld = generator.Below(5) == 0;
        if (isHeld)
        {
          held.Hold(operation.id.change);
        }
        else
        {
          expected += amount;
        }
        operations.push_back(operation);
      }
      for (std::uint32_t delivery = 0; delivery < 20; ++delivery)
      {
        const std::vector<std::size_t> order = ShuffledDelivery(operations.size(), operations.size() / 2, generator);
        Assert::AreEqual<std::int64_t>(expected, ValueAfter(operations, order, held));
      }
    }
  }
};

} // namespace Neuron::MergeTests
