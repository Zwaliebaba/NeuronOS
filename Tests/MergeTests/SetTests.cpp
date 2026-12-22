// Tests/MergeTests/SetTests.cpp
#include "pch.h"
#include "Merge/Set.h"
#include "Tests/MergeTests/History.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <set>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::MergeTests
{

namespace
{
using SetOperation = std::variant<Merge::SetAdd, Merge::SetRemove>;
using Elements = std::vector<Merge::Value>;

[[nodiscard]] Elements Read(const Merge::Set& _set, const Merge::HeldChanges& _held)
{
  Elements elements;
  for (const Merge::ValueView element : _set.Elements(_held))
  {
    elements.emplace_back(element.begin(), element.end());
    Assert::IsTrue(_set.Contains(element, _held));
  }
  return elements;
}

[[nodiscard]] Merge::ApplyResult ApplyTo(Merge::Set& _set, const SetOperation& _operation)
{
  return std::visit([&](const auto& _body) { return _set.Apply(_body); }, _operation);
}

[[nodiscard]] Merge::OperationId IdOf(const SetOperation& _operation)
{
  return std::visit([](const auto& _body) { return _body.id; }, _operation);
}

[[nodiscard]] Merge::Set Deliver(const std::vector<SetOperation>& _operations, const std::vector<std::size_t>& _order)
{
  Merge::Set target;
  for (const std::size_t index : _order)
  {
    const Merge::ApplyResult result = ApplyTo(target, _operations[index]);
    Assert::IsTrue(result == Merge::ApplyResult::Applied || result == Merge::ApplyResult::AlreadyApplied);
  }
  return target;
}

[[nodiscard]] std::vector<Merge::OperationId> IdsOf(const std::vector<SetOperation>& _operations)
{
  std::vector<Merge::OperationId> ids;
  ids.reserve(_operations.size());
  for (const SetOperation& operation : _operations)
  {
    ids.push_back(IdOf(operation));
  }
  return ids;
}

/// What a set must hold, read straight off the rule: an element is in when some add of it counts and no remove that
/// counts names that add.
[[nodiscard]] Elements Expected(const std::vector<SetOperation>& _operations, const Merge::HeldChanges& _held)
{
  std::set<Merge::Value> elements;
  for (const SetOperation& operation : _operations)
  {
    const Merge::SetAdd* add = std::get_if<Merge::SetAdd>(&operation);
    if (add == nullptr || !_held.Counts(add->id))
    {
      continue;
    }
    bool isRemoved = false;
    for (const SetOperation& other : _operations)
    {
      const Merge::SetRemove* remove = std::get_if<Merge::SetRemove>(&other);
      if (remove != nullptr && _held.Counts(remove->id) &&
          std::find(remove->removes.begin(), remove->removes.end(), add->id) != remove->removes.end())
      {
        isRemoved = true;
      }
    }
    if (!isRemoved)
    {
      elements.insert(add->element);
    }
  }
  return Elements(elements.begin(), elements.end());
}

} // namespace

TEST_CLASS(SetTests)
{
public:
  TEST_METHOD(AnEmptySetHoldsNothing)
  {
    const Merge::Set target;
    Assert::IsTrue(target.Elements(Merge::HeldChanges{}).empty());
    Assert::IsFalse(target.Contains(MakeValue("a"), Merge::HeldChanges{}));
    Assert::IsTrue(target.AddsOf(MakeValue("a")).empty());
  }

  TEST_METHOD(ElementsComeInTheOrderOfTheirBytesEachOnce)
  {
    Merge::Set target;
    Assert::IsTrue(target.Apply(Merge::SetAdd{MakeId(1, 1), MakeValue("pear")}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Merge::SetAdd{MakeId(1, 2), MakeValue("apple")}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Merge::SetAdd{MakeId(2, 1, 1), MakeValue("pear")}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Merge::SetAdd{MakeId(2, 2, 1), MakeValue("")}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Merge::SetAdd{MakeId(3, 2, 2), MakeValue("app")}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(Read(target, Merge::HeldChanges{}) == Elements{MakeValue(""), MakeValue("app"), MakeValue("apple"), MakeValue("pear")});
    Assert::AreEqual<std::size_t>(5u, target.OperationCount());
  }

  TEST_METHOD(ARemoveTakesOutTheAddsItNames)
  {
    Merge::Set target;
    Assert::IsTrue(target.Apply(Merge::SetAdd{MakeId(1, 1), MakeValue("a")}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Merge::SetAdd{MakeId(1, 2), MakeValue("a")}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Merge::SetAdd{MakeId(1, 3), MakeValue("b")}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.AddsOf(MakeValue("a")) == std::vector<Merge::OperationId>{MakeId(1, 1), MakeId(1, 2)});
    Assert::IsTrue(target.Apply(Merge::SetRemove{MakeId(2, 1, 1), target.AddsOf(MakeValue("a"))}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(Read(target, Merge::HeldChanges{}) == Elements{MakeValue("b")});
    Assert::IsFalse(target.Contains(MakeValue("a"), Merge::HeldChanges{}));
  }

  TEST_METHOD(ARemoveOnlyRemovesWhatItSaw)
  {
    // Device 1 removes the add it holds while device 2 adds the same element again: the element stays.
    Merge::Set target;
    Assert::IsTrue(target.Apply(Merge::SetAdd{MakeId(1, 1), MakeValue("a")}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Merge::SetRemove{MakeId(2, 1, 1), {MakeId(1, 1)}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Merge::SetAdd{MakeId(2, 2), MakeValue("a")}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(Read(target, Merge::HeldChanges{}) == Elements{MakeValue("a")});
    // An element can be put back after it was removed.
    Assert::IsTrue(target.Apply(Merge::SetRemove{MakeId(3, 1, 2), {MakeId(1, 1), MakeId(2, 2)}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(Read(target, Merge::HeldChanges{}).empty());
    Assert::IsTrue(target.Apply(Merge::SetAdd{MakeId(4, 1, 3), MakeValue("a")}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(Read(target, Merge::HeldChanges{}) == Elements{MakeValue("a")});
  }

  TEST_METHOD(AHeldAddIsNotInTheSet)
  {
    Merge::Set target;
    Assert::IsTrue(target.Apply(Merge::SetAdd{MakeId(1, 1), MakeValue("mine")}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Merge::SetAdd{MakeId(1, 2), MakeValue("thief")}) == Merge::ApplyResult::Applied);
    Merge::HeldChanges held;
    held.Hold(MakeChange(2, 0));
    Assert::IsTrue(Read(target, held) == Elements{MakeValue("mine")});
    held.Accept(MakeChange(2, 0));
    Assert::IsTrue(Read(target, held) == Elements{MakeValue("mine"), MakeValue("thief")});
  }

  TEST_METHOD(ARemoveThatSawOnlyHeldAddsDoesNothingUntilTheyAreAccepted)
  {
    Merge::Set target;
    Assert::IsTrue(target.Apply(Merge::SetAdd{MakeId(1, 2), MakeValue("a")}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Merge::SetRemove{MakeId(2, 1), {MakeId(1, 2)}}) == Merge::ApplyResult::Applied);
    // An add of the same element that the remove did not see.
    Assert::IsTrue(target.Apply(Merge::SetAdd{MakeId(1, 3), MakeValue("a")}) == Merge::ApplyResult::Applied);

    Merge::HeldChanges held;
    held.Hold(MakeChange(2, 0));
    Assert::IsTrue(Read(target, held) == Elements{MakeValue("a")});
    // Accepted, the add counts and the remove that named it takes it out. The other add still keeps the element in.
    held.Accept(MakeChange(2, 0));
    Assert::IsTrue(Read(target, held) == Elements{MakeValue("a")});
    held.Hold(MakeChange(3, 0));
    Assert::IsTrue(Read(target, held).empty());
  }

  TEST_METHOD(AHeldRemoveRemovesNothing)
  {
    Merge::Set target;
    Assert::IsTrue(target.Apply(Merge::SetAdd{MakeId(1, 1), MakeValue("a")}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Merge::SetRemove{MakeId(2, 2), {MakeId(1, 1)}}) == Merge::ApplyResult::Applied);
    Merge::HeldChanges held;
    held.Hold(MakeChange(2, 0));
    Assert::IsTrue(Read(target, held) == Elements{MakeValue("a")});
    held.Accept(MakeChange(2, 0));
    Assert::IsTrue(Read(target, held).empty());
  }

  TEST_METHOD(ARemoveMayComeBeforeTheAddItNames)
  {
    Merge::Set target;
    Assert::IsTrue(target.Apply(Merge::SetRemove{MakeId(2, 2), {MakeId(1, 1)}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Merge::SetAdd{MakeId(1, 1), MakeValue("a")}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(Read(target, Merge::HeldChanges{}).empty());
  }

  TEST_METHOD(AnOperationThatComesTwiceChangesNothing)
  {
    Merge::Set target;
    Assert::IsTrue(target.Apply(Merge::SetAdd{MakeId(1, 1), MakeValue("a")}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Merge::SetAdd{MakeId(1, 1), MakeValue("a")}) == Merge::ApplyResult::AlreadyApplied);
    Assert::IsTrue(target.Apply(Merge::SetRemove{MakeId(2, 1, 1), {MakeId(1, 1)}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Merge::SetRemove{MakeId(2, 1, 1), {MakeId(1, 1)}}) == Merge::ApplyResult::AlreadyApplied);
    Assert::AreEqual<std::size_t>(2u, target.OperationCount());
  }

  TEST_METHOD(AnIdWithOtherContentIsAMismatchAndTheFirstStays)
  {
    Merge::Set target;
    Assert::IsTrue(target.Apply(Merge::SetAdd{MakeId(1, 1), MakeValue("a")}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Merge::SetAdd{MakeId(1, 1), MakeValue("b")}) == Merge::ApplyResult::Mismatch);
    Assert::IsTrue(target.Apply(Merge::SetRemove{MakeId(1, 1), {}}) == Merge::ApplyResult::Mismatch);
    Assert::IsTrue(target.Apply(Merge::SetRemove{MakeId(2, 2), {MakeId(1, 1)}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Merge::SetRemove{MakeId(2, 2), {}}) == Merge::ApplyResult::Mismatch);
    Assert::IsTrue(target.Apply(Merge::SetAdd{MakeId(2, 2), MakeValue("a")}) == Merge::ApplyResult::Mismatch);
    Assert::IsTrue(Read(target, Merge::HeldChanges{}).empty());
  }

  TEST_METHOD(WhatBreaksARuleIsRefused)
  {
    Merge::Set target;
    Assert::IsTrue(target.Apply(Merge::SetAdd{MakeId(0, 1), MakeValue("a")}) == Merge::ApplyResult::Refused);
    Assert::IsTrue(target.Apply(Merge::SetAdd{MakeId(1, 1), Merge::Value(Merge::VALUE_BYTES_MAX + 1, 0)}) == Merge::ApplyResult::Refused);
    Assert::IsTrue(target.Apply(Merge::SetRemove{MakeId(0, 1), {}}) == Merge::ApplyResult::Refused);
    // A name that does not point backwards, and names out of order.
    Assert::IsTrue(target.Apply(Merge::SetRemove{MakeId(2, 1), {MakeId(2, 2)}}) == Merge::ApplyResult::Refused);
    Assert::IsTrue(target.Apply(Merge::SetRemove{MakeId(3, 1), {MakeId(1, 2), MakeId(1, 1)}}) == Merge::ApplyResult::Refused);
    Assert::AreEqual<std::size_t>(0u, target.OperationCount());
    Assert::IsTrue(target.Apply(Merge::SetAdd{MakeId(1, 1), Merge::Value(Merge::VALUE_BYTES_MAX, 0)}) == Merge::ApplyResult::Applied);
  }

  TEST_METHOD(EveryOrderOfSevenOperationsHoldsTheSameUnderEachChoiceOfHeldDevices)
  {
    const std::vector<SetOperation> operations = {
      Merge::SetAdd{MakeId(1, 1), MakeValue("a")},
      Merge::SetAdd{MakeId(1, 2), MakeValue("a")},
      Merge::SetAdd{MakeId(1, 3), MakeValue("b")},
      Merge::SetRemove{MakeId(2, 1, 1), {MakeId(1, 1)}},
      Merge::SetRemove{MakeId(2, 3, 1), {MakeId(1, 1), MakeId(1, 2), MakeId(1, 3)}},
      Merge::SetAdd{MakeId(3, 2, 1), MakeValue("b")},
      Merge::SetRemove{MakeId(4, 1, 2), {MakeId(1, 3), MakeId(3, 2, 1)}},
    };
    const std::vector<Merge::OperationId> ids = IdsOf(operations);
    std::vector<Merge::HeldChanges> choices;
    std::vector<Elements> expected;
    for (std::uint32_t deviceMask = 0; deviceMask < 8; ++deviceMask)
    {
      choices.push_back(HoldDevices(deviceMask, ids));
      expected.push_back(Expected(operations, choices.back()));
    }
    Assert::IsTrue(expected[0].empty());
    // Device 3 held: its remove of everything counts for nothing, so the second add of "a" keeps it in.
    Assert::IsTrue(expected[4] == Elements{MakeValue("a")});

    ForEachOrdering(operations.size(),
                    [&](const std::vector<std::size_t>& _order)
                    {
                      const Merge::Set target = Deliver(operations, _order);
                      for (std::size_t choice = 0; choice < choices.size(); ++choice)
                      {
                        Assert::IsTrue(Read(target, choices[choice]) == expected[choice]);
                      }
                    });
  }

  TEST_METHOD(GeneratedHistoriesHoldTheSameInAnyOrderWithRepeats)
  {
    constexpr std::size_t DEVICE_COUNT = 4;
    Generator generator(0x536574u);
    for (std::uint32_t history = 0; history < 40; ++history)
    {
      // Each device holds a set of its own. It adds, removes what it holds of an element, or takes what another holds.
      std::vector<Merge::Set> devices(DEVICE_COUNT);
      std::vector<std::vector<std::size_t>> heldOperations(DEVICE_COUNT);
      std::vector<std::uint64_t> heights(DEVICE_COUNT, 0);
      std::vector<SetOperation> operations;
      const std::size_t stepCount = 5 + static_cast<std::size_t>(generator.Below(60));
      for (std::uint32_t step = 0; step < stepCount; ++step)
      {
        const std::size_t device = static_cast<std::size_t>(generator.Below(DEVICE_COUNT));
        const std::uint64_t action = generator.Below(4);
        if (action == 0)
        {
          const std::size_t other = static_cast<std::size_t>(generator.Below(DEVICE_COUNT));
          for (const std::size_t index : heldOperations[other])
          {
            if (ApplyTo(devices[device], operations[index]) == Merge::ApplyResult::Applied)
            {
              heldOperations[device].push_back(index);
            }
          }
          heights[device] = std::max(heights[device], heights[other]);
          continue;
        }
        heights[device] += 1;
        const Merge::OperationId id = MakeId(heights[device], static_cast<std::uint8_t>(device + 1), step);
        const Merge::Value element{static_cast<std::uint8_t>(generator.Below(5))};
        if (action == 1)
        {
          operations.emplace_back(Merge::SetRemove{id, devices[device].AddsOf(element)});
        }
        else
        {
          operations.emplace_back(Merge::SetAdd{id, element});
        }
        Assert::IsTrue(ApplyTo(devices[device], operations.back()) == Merge::ApplyResult::Applied);
        heldOperations[device].push_back(operations.size() - 1);
      }

      const std::vector<Merge::OperationId> ids = IdsOf(operations);
      for (std::uint32_t delivery = 0; delivery < 10; ++delivery)
      {
        const Merge::Set target = Deliver(operations, ShuffledDelivery(operations.size(), operations.size() / 2, generator));
        const Merge::HeldChanges held = HoldDevices(static_cast<std::uint32_t>(generator.Below(1u << DEVICE_COUNT)), ids);
        Assert::IsTrue(Read(target, held) == Expected(operations, held));
      }
    }
  }
};

} // namespace Neuron::MergeTests
