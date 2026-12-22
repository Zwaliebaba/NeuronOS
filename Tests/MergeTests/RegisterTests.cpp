// Tests/MergeTests/RegisterTests.cpp
#include "pch.h"
#include "Merge/Register.h"
#include "Tests/MergeTests/History.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::MergeTests
{

namespace
{
using Shown = std::vector<std::pair<Merge::OperationId, Merge::Value>>;

[[nodiscard]] Shown Read(const Merge::Register& _register, const Merge::HeldChanges& _held)
{
  Shown shown;
  for (const Merge::RegisterValue& value : _register.Values(_held))
  {
    shown.emplace_back(value.id, Merge::Value(value.value.begin(), value.value.end()));
  }
  return shown;
}

[[nodiscard]] Merge::Register Deliver(const std::vector<Merge::RegisterWrite>& _operations, const std::vector<std::size_t>& _order)
{
  Merge::Register target;
  for (const std::size_t index : _order)
  {
    const Merge::ApplyResult result = target.Apply(_operations[index]);
    Assert::IsTrue(result == Merge::ApplyResult::Applied || result == Merge::ApplyResult::AlreadyApplied);
  }
  return target;
}

[[nodiscard]] std::vector<Merge::OperationId> IdsOf(const std::vector<Merge::RegisterWrite>& _operations)
{
  std::vector<Merge::OperationId> ids;
  ids.reserve(_operations.size());
  for (const Merge::RegisterWrite& operation : _operations)
  {
    ids.push_back(operation.id);
  }
  return ids;
}

/// What a register must show, worked out another way than the register does: the relation "is in the past of" is
/// closed by trying every pair until nothing changes, and then read off.
[[nodiscard]] Shown Expected(const std::vector<Merge::RegisterWrite>& _operations, const Merge::HeldChanges& _held)
{
  const std::size_t count = _operations.size();
  std::vector<std::vector<bool>> isInPastOf(count, std::vector<bool>(count, false));
  for (std::size_t later = 0; later < count; ++later)
  {
    for (std::size_t earlier = 0; earlier < count; ++earlier)
    {
      const auto& names = _operations[later].replaces;
      isInPastOf[earlier][later] = std::find(names.begin(), names.end(), _operations[earlier].id) != names.end();
    }
  }
  for (bool changed = true; changed;)
  {
    changed = false;
    for (std::size_t first = 0; first < count; ++first)
    {
      for (std::size_t middle = 0; middle < count; ++middle)
      {
        for (std::size_t last = 0; last < count; ++last)
        {
          if (isInPastOf[first][middle] && isInPastOf[middle][last] && !isInPastOf[first][last])
          {
            isInPastOf[first][last] = true;
            changed = true;
          }
        }
      }
    }
  }
  Shown shown;
  for (std::size_t index = 0; index < count; ++index)
  {
    bool isShown = _held.Counts(_operations[index].id);
    for (std::size_t later = 0; later < count && isShown; ++later)
    {
      if (isInPastOf[index][later] && _held.Counts(_operations[later].id))
      {
        isShown = false;
      }
    }
    if (isShown)
    {
      shown.emplace_back(_operations[index].id, _operations[index].value);
    }
  }
  std::sort(shown.begin(), shown.end());
  return shown;
}

} // namespace

TEST_CLASS(RegisterTests)
{
public:
  TEST_METHOD(AnEmptyRegisterShowsNothing)
  {
    const Merge::Register target;
    Assert::IsTrue(target.Values(Merge::HeldChanges{}).empty());
    Assert::IsTrue(target.Unreplaced().empty());
  }

  TEST_METHOD(AWriteReplacesWhatItNames)
  {
    Merge::Register target;
    Assert::IsTrue(target.Apply({MakeId(1, 1), MakeValue("first"), {}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply({MakeId(2, 2), MakeValue("second"), {MakeId(1, 1)}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(Read(target, Merge::HeldChanges{}) == Shown{{MakeId(2, 2), MakeValue("second")}});
    Assert::IsTrue(target.Unreplaced() == std::vector<Merge::OperationId>{MakeId(2, 2)});
    Assert::AreEqual<std::size_t>(2u, target.OperationCount());
  }

  TEST_METHOD(WritesThatDidNotSeeEachOtherAreBothShownUntilOneIsChosen)
  {
    Merge::Register target;
    Assert::IsTrue(target.Apply({MakeId(1, 1), MakeValue("first"), {}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply({MakeId(2, 3), MakeValue("three"), {MakeId(1, 1)}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply({MakeId(2, 2), MakeValue("two"), {MakeId(1, 1)}}) == Merge::ApplyResult::Applied);
    // In the order of the ids, whatever order they came in.
    Assert::IsTrue(Read(target, Merge::HeldChanges{}) == Shown{{MakeId(2, 2), MakeValue("two")}, {MakeId(2, 3), MakeValue("three")}});
    Assert::IsTrue(target.Unreplaced() == std::vector<Merge::OperationId>{MakeId(2, 2), MakeId(2, 3)});

    Assert::IsTrue(target.Apply({MakeId(3, 1, 1), MakeValue("chosen"), target.Unreplaced()}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(Read(target, Merge::HeldChanges{}) == Shown{{MakeId(3, 1, 1), MakeValue("chosen")}});
  }

  TEST_METHOD(AWriteReplacesEverythingInItsPastHeldOrNot)
  {
    Merge::Register target;
    Assert::IsTrue(target.Apply({MakeId(1, 1), MakeValue("first"), {}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply({MakeId(2, 2), MakeValue("thief"), {MakeId(1, 1)}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply({MakeId(3, 3), MakeValue("last"), {MakeId(2, 2)}}) == Merge::ApplyResult::Applied);

    // The middle write is held. The last one named it, and through it replaces the first.
    Merge::HeldChanges held;
    held.Hold(MakeChange(2, 0));
    Assert::IsTrue(Read(target, held) == Shown{{MakeId(3, 3), MakeValue("last")}});
  }

  TEST_METHOD(AHeldWriteIsNotShownAndReplacesNothing)
  {
    Merge::Register target;
    Assert::IsTrue(target.Apply({MakeId(1, 1), MakeValue("first"), {}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply({MakeId(2, 2), MakeValue("thief"), {MakeId(1, 1)}}) == Merge::ApplyResult::Applied);

    Merge::HeldChanges held;
    held.Hold(MakeChange(2, 0));
    Assert::IsTrue(Read(target, held) == Shown{{MakeId(1, 1), MakeValue("first")}});
    // Accepting it makes it count.
    held.Accept(MakeChange(2, 0));
    Assert::IsTrue(Read(target, held) == Shown{{MakeId(2, 2), MakeValue("thief")}});
    // With every write held, nothing is shown.
    held.Hold(MakeChange(1, 0));
    held.Hold(MakeChange(2, 0));
    Assert::IsTrue(Read(target, held).empty());
  }

  TEST_METHOD(AWriteThatFollowedAHeldOneWithoutNamingItLeavesItToBeAccepted)
  {
    // Two devices wrote without seeing each other, and one of the writes is held and later accepted: both show.
    Merge::Register target;
    Assert::IsTrue(target.Apply({MakeId(1, 1), MakeValue("mine"), {}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply({MakeId(1, 2), MakeValue("thief"), {}}) == Merge::ApplyResult::Applied);
    Merge::HeldChanges held;
    held.Hold(MakeChange(2, 0));
    Assert::IsTrue(Read(target, held) == Shown{{MakeId(1, 1), MakeValue("mine")}});
    held.Accept(MakeChange(2, 0));
    Assert::AreEqual<std::size_t>(2u, Read(target, held).size());
  }

  TEST_METHOD(AWriteMayComeBeforeTheWritesItNames)
  {
    Merge::Register target;
    Assert::IsTrue(target.Apply({MakeId(3, 3), MakeValue("last"), {MakeId(2, 2)}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(Read(target, Merge::HeldChanges{}) == Shown{{MakeId(3, 3), MakeValue("last")}});
    Assert::IsTrue(target.Apply({MakeId(1, 1), MakeValue("first"), {}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply({MakeId(2, 2), MakeValue("middle"), {MakeId(1, 1)}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(Read(target, Merge::HeldChanges{}) == Shown{{MakeId(3, 3), MakeValue("last")}});
  }

  TEST_METHOD(AnOperationThatComesTwiceChangesNothing)
  {
    Merge::Register target;
    const Merge::RegisterWrite write{MakeId(1, 1), MakeValue("first"), {}};
    Assert::IsTrue(target.Apply(write) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(write) == Merge::ApplyResult::AlreadyApplied);
    Assert::AreEqual<std::size_t>(1u, target.OperationCount());
  }

  TEST_METHOD(AnIdWithOtherContentIsAMismatchAndTheFirstStays)
  {
    Merge::Register target;
    Assert::IsTrue(target.Apply({MakeId(1, 1), MakeValue("first"), {}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply({MakeId(2, 2), MakeValue("second"), {MakeId(1, 1)}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply({MakeId(2, 2), MakeValue("other"), {MakeId(1, 1)}}) == Merge::ApplyResult::Mismatch);
    Assert::IsTrue(target.Apply({MakeId(2, 2), MakeValue("second"), {}}) == Merge::ApplyResult::Mismatch);
    Assert::IsTrue(Read(target, Merge::HeldChanges{}) == Shown{{MakeId(2, 2), MakeValue("second")}});
  }

  TEST_METHOD(ANameMustPointBackwards)
  {
    Merge::Register target;
    // Its own id, a later height, another change of its own height, and a later operation of its own change.
    Assert::IsTrue(target.Apply({MakeId(2, 1), MakeValue("x"), {MakeId(2, 1)}}) == Merge::ApplyResult::Refused);
    Assert::IsTrue(target.Apply({MakeId(2, 1), MakeValue("x"), {MakeId(3, 2)}}) == Merge::ApplyResult::Refused);
    Assert::IsTrue(target.Apply({MakeId(2, 1), MakeValue("x"), {MakeId(2, 2)}}) == Merge::ApplyResult::Refused);
    Assert::IsTrue(target.Apply({MakeId(2, 1, 0, 0), MakeValue("x"), {MakeId(2, 1, 0, 1)}}) == Merge::ApplyResult::Refused);
    Assert::AreEqual<std::size_t>(0u, target.OperationCount());
    // An earlier operation of its own change is behind it.
    Assert::IsTrue(target.Apply({MakeId(2, 1, 0, 0), MakeValue("x"), {}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply({MakeId(2, 1, 0, 1), MakeValue("y"), {MakeId(2, 1, 0, 0)}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(Read(target, Merge::HeldChanges{}) == Shown{{MakeId(2, 1, 0, 1), MakeValue("y")}});
  }

  TEST_METHOD(AListOfNamesIsAscendingWithNoneTwiceAndNotTooLong)
  {
    Merge::Register target;
    Assert::IsTrue(target.Apply({MakeId(3, 1), MakeValue("x"), {MakeId(1, 2), MakeId(1, 1)}}) == Merge::ApplyResult::Refused);
    Assert::IsTrue(target.Apply({MakeId(3, 1), MakeValue("x"), {MakeId(1, 1), MakeId(1, 1)}}) == Merge::ApplyResult::Refused);

    std::vector<Merge::OperationId> names;
    names.reserve(Merge::NAMED_OPERATIONS_MAX + 1);
    for (std::uint32_t number = 0; number < Merge::NAMED_OPERATIONS_MAX; ++number)
    {
      names.push_back(MakeId(1, 1, 0, number));
    }
    Assert::IsTrue(target.Apply({MakeId(2, 1), MakeValue("x"), names}) == Merge::ApplyResult::Applied);
    names.push_back(MakeId(1, 1, 0, static_cast<std::uint32_t>(Merge::NAMED_OPERATIONS_MAX)));
    Assert::IsTrue(target.Apply({MakeId(2, 2), MakeValue("x"), names}) == Merge::ApplyResult::Refused);
  }

  TEST_METHOD(AValueHasACeilingAndAnIdAHeight)
  {
    Merge::Register target;
    Assert::IsTrue(target.Apply({MakeId(1, 1), Merge::Value(Merge::VALUE_BYTES_MAX, 0x41), {}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply({MakeId(1, 2), Merge::Value(Merge::VALUE_BYTES_MAX + 1, 0x41), {}}) == Merge::ApplyResult::Refused);
    Assert::IsTrue(target.Apply({MakeId(0, 3), MakeValue("x"), {}}) == Merge::ApplyResult::Refused);
    Assert::AreEqual<std::size_t>(1u, target.OperationCount());
  }

  TEST_METHOD(EveryOrderOfSevenOperationsShowsTheSameUnderEachChoiceOfHeldDevices)
  {
    // Three devices. 1 and 2 write apart, 3 chooses between them, 1 and 2 write apart again, and 3 writes over one.
    const std::vector<Merge::RegisterWrite> operations = {
      {MakeId(1, 1), MakeValue("a"), {}},
      {MakeId(1, 2), MakeValue("b"), {}},
      {MakeId(2, 3), MakeValue("c"), {MakeId(1, 1), MakeId(1, 2)}},
      {MakeId(3, 1, 1), MakeValue("d"), {MakeId(2, 3)}},
      {MakeId(3, 2, 1), MakeValue("e"), {MakeId(2, 3)}},
      {MakeId(4, 3, 1), MakeValue("f"), {MakeId(3, 1, 1)}},
      {MakeId(2, 2, 2), MakeValue("g"), {MakeId(1, 2)}},
    };
    const std::vector<Merge::OperationId> ids = IdsOf(operations);
    std::vector<Merge::HeldChanges> choices;
    std::vector<Shown> expected;
    for (std::uint32_t deviceMask = 0; deviceMask < 8; ++deviceMask)
    {
      choices.push_back(HoldDevices(deviceMask, ids));
      expected.push_back(Expected(operations, choices.back()));
    }
    // With nothing held: f replaced d, and e and g were seen by nothing.
    Assert::IsTrue(expected[0] ==
                   Shown{{MakeId(2, 2, 2), MakeValue("g")}, {MakeId(3, 2, 1), MakeValue("e")}, {MakeId(4, 3, 1), MakeValue("f")}});

    ForEachOrdering(operations.size(),
                    [&](const std::vector<std::size_t>& _order)
                    {
                      const Merge::Register target = Deliver(operations, _order);
                      for (std::size_t choice = 0; choice < choices.size(); ++choice)
                      {
                        Assert::IsTrue(Read(target, choices[choice]) == expected[choice]);
                      }
                    });
  }

  TEST_METHOD(GeneratedHistoriesShowTheSameInAnyOrderWithRepeats)
  {
    constexpr std::size_t DEVICE_COUNT = 4;
    Generator generator(0x5265676973746572u);
    for (std::uint32_t history = 0; history < 40; ++history)
    {
      // Each device holds a register of its own. It writes over what it holds, or takes everything another holds.
      std::vector<Merge::Register> devices(DEVICE_COUNT);
      std::vector<std::vector<std::size_t>> heldOperations(DEVICE_COUNT);
      std::vector<std::uint64_t> heights(DEVICE_COUNT, 0);
      std::vector<Merge::RegisterWrite> operations;
      const std::size_t stepCount = 5 + static_cast<std::size_t>(generator.Below(40));
      for (std::uint32_t step = 0; step < stepCount; ++step)
      {
        const std::size_t device = static_cast<std::size_t>(generator.Below(DEVICE_COUNT));
        if (generator.Below(3) == 0)
        {
          const std::size_t other = static_cast<std::size_t>(generator.Below(DEVICE_COUNT));
          for (const std::size_t index : heldOperations[other])
          {
            if (devices[device].Apply(operations[index]) == Merge::ApplyResult::Applied)
            {
              heldOperations[device].push_back(index);
            }
          }
          heights[device] = std::max(heights[device], heights[other]);
          continue;
        }
        heights[device] += 1;
        const Merge::Value value{static_cast<std::uint8_t>(step), static_cast<std::uint8_t>(device)};
        operations.push_back({MakeId(heights[device], static_cast<std::uint8_t>(device + 1), step), value, devices[device].Unreplaced()});
        Assert::IsTrue(devices[device].Apply(operations.back()) == Merge::ApplyResult::Applied);
        heldOperations[device].push_back(operations.size() - 1);
      }

      const std::vector<Merge::OperationId> ids = IdsOf(operations);
      for (std::uint32_t delivery = 0; delivery < 10; ++delivery)
      {
        const Merge::Register target = Deliver(operations, ShuffledDelivery(operations.size(), operations.size() / 2, generator));
        const Merge::HeldChanges held = HoldDevices(static_cast<std::uint32_t>(generator.Below(1u << DEVICE_COUNT)), ids);
        Assert::IsTrue(Read(target, held) == Expected(operations, held));
      }
    }
  }
};

} // namespace Neuron::MergeTests
