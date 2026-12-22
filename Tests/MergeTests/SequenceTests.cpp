// Tests/MergeTests/SequenceTests.cpp
#include "pch.h"
#include "Merge/Sequence.h"
#include "Tests/MergeTests/History.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::MergeTests
{

namespace
{
using SequenceOperation = std::variant<Merge::SequenceInsert, Merge::SequenceRemove>;

/// A sequence of one-byte elements, as text.
[[nodiscard]] std::string Read(const Merge::Sequence& _sequence, const Merge::HeldChanges& _held)
{
  std::string text;
  for (const Merge::SequenceElement& element : _sequence.Elements(_held))
  {
    Assert::AreEqual<std::size_t>(1u, element.value.size());
    text.push_back(static_cast<char>(element.value[0]));
  }
  return text;
}

[[nodiscard]] Merge::SequenceInsert Insert(const Merge::OperationId& _id, const Merge::OperationId& _after, char _letter)
{
  return Merge::SequenceInsert{_id, _after, Merge::Value{static_cast<std::uint8_t>(_letter)}};
}

[[nodiscard]] Merge::ApplyResult ApplyTo(Merge::Sequence& _sequence, const SequenceOperation& _operation)
{
  return std::visit([&](const auto& _body) { return _sequence.Apply(_body); }, _operation);
}

[[nodiscard]] Merge::OperationId IdOf(const SequenceOperation& _operation)
{
  return std::visit([](const auto& _body) { return _body.id; }, _operation);
}

[[nodiscard]] Merge::Sequence Deliver(const std::vector<SequenceOperation>& _operations, const std::vector<std::size_t>& _order)
{
  Merge::Sequence target;
  for (const std::size_t index : _order)
  {
    const Merge::ApplyResult result = ApplyTo(target, _operations[index]);
    Assert::IsTrue(result == Merge::ApplyResult::Applied || result == Merge::ApplyResult::AlreadyApplied);
  }
  return target;
}

[[nodiscard]] std::vector<Merge::OperationId> IdsOf(const std::vector<SequenceOperation>& _operations)
{
  std::vector<Merge::OperationId> ids;
  ids.reserve(_operations.size());
  for (const SequenceOperation& operation : _operations)
  {
    ids.push_back(IdOf(operation));
  }
  return ids;
}

/// What a sequence must show, worked out another way than the sequence does: by a function that calls itself for
/// what goes after each element, over the plain list of operations.
void ExpectedBelow(const std::vector<SequenceOperation>& _operations, const Merge::HeldChanges& _held, const Merge::OperationId& _parent,
                   std::string& _text)
{
  std::vector<const Merge::SequenceInsert*> followers;
  for (const SequenceOperation& operation : _operations)
  {
    const Merge::SequenceInsert* insert = std::get_if<Merge::SequenceInsert>(&operation);
    if (insert != nullptr && insert->after == _parent)
    {
      followers.push_back(insert);
    }
  }
  std::sort(followers.begin(), followers.end(),
            [](const Merge::SequenceInsert* _left, const Merge::SequenceInsert* _right) { return _right->id < _left->id; });
  for (const Merge::SequenceInsert* insert : followers)
  {
    bool isShown = _held.Counts(insert->id);
    for (const SequenceOperation& operation : _operations)
    {
      const Merge::SequenceRemove* remove = std::get_if<Merge::SequenceRemove>(&operation);
      if (remove != nullptr && _held.Counts(remove->id) &&
          std::find(remove->removes.begin(), remove->removes.end(), insert->id) != remove->removes.end())
      {
        isShown = false;
      }
    }
    if (isShown)
    {
      _text.push_back(static_cast<char>(insert->element[0]));
    }
    ExpectedBelow(_operations, _held, insert->id, _text);
  }
}

[[nodiscard]] std::string Expected(const std::vector<SequenceOperation>& _operations, const Merge::HeldChanges& _held)
{
  std::string text;
  ExpectedBelow(_operations, _held, Merge::SEQUENCE_START, text);
  return text;
}

/// Types `_text` on `_device` as one change at `_height`, each letter after the one before, the first after `_after`.
void Type(std::vector<SequenceOperation>& _operations, std::uint64_t _height, std::uint8_t _device, std::uint32_t _number,
          Merge::OperationId _after, std::string_view _text)
{
  std::uint32_t index = 0;
  for (const char letter : _text)
  {
    const Merge::OperationId id = MakeId(_height, _device, _number, index);
    _operations.emplace_back(Insert(id, _after, letter));
    _after = id;
    ++index;
  }
}

} // namespace

TEST_CLASS(SequenceTests)
{
public:
  TEST_METHOD(AnEmptySequenceShowsNothing)
  {
    const Merge::Sequence target;
    Assert::IsTrue(target.Elements(Merge::HeldChanges{}).empty());
    Assert::AreEqual<std::size_t>(0u, target.OperationCount());
  }

  TEST_METHOD(TextTypedForwardsReadsAsTyped)
  {
    std::vector<SequenceOperation> operations;
    Type(operations, 1, 1, 0, Merge::SEQUENCE_START, "hello");
    Merge::Sequence target;
    for (const SequenceOperation& operation : operations)
    {
      Assert::IsTrue(ApplyTo(target, operation) == Merge::ApplyResult::Applied);
    }
    Assert::IsTrue(Read(target, Merge::HeldChanges{}) == "hello");
    const std::vector<Merge::SequenceElement> elements = target.Elements(Merge::HeldChanges{});
    Assert::IsTrue(elements[1].id == MakeId(1, 1, 0, 1));
  }

  TEST_METHOD(AnElementInsertedLaterAtAPlaceComesFirstThere)
  {
    // "ac", then "b" after "a" by a device that held "c": the later insertion sits right after "a".
    Merge::Sequence target;
    Assert::IsTrue(target.Apply(Insert(MakeId(1, 9), Merge::SEQUENCE_START, 'a')) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Insert(MakeId(2, 9, 1), MakeId(1, 9), 'c')) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Insert(MakeId(3, 1), MakeId(1, 9), 'b')) == Merge::ApplyResult::Applied);
    Assert::IsTrue(Read(target, Merge::HeldChanges{}) == "abc");
    // And at the front.
    Assert::IsTrue(target.Apply(Insert(MakeId(4, 1, 1), Merge::SEQUENCE_START, '>')) == Merge::ApplyResult::Applied);
    Assert::IsTrue(Read(target, Merge::HeldChanges{}) == ">abc");
  }

  TEST_METHOD(RunsTypedAtOnePlaceOnTwoDevicesDoNotMix)
  {
    std::vector<SequenceOperation> operations;
    Type(operations, 1, 1, 0, Merge::SEQUENCE_START, "[]");
    const Merge::OperationId bracket = MakeId(1, 1, 0, 0);
    Type(operations, 2, 2, 0, bracket, "one");
    Type(operations, 2, 3, 0, bracket, "two");
    ForEachOrdering(operations.size(),
                    [&](const std::vector<std::size_t>& _order)
                    {
                      // Device 3's change has the greater id of the two at height 2, so its run comes first.
                      Assert::IsTrue(Read(Deliver(operations, _order), Merge::HeldChanges{}) == "[twoone]");
                    });
  }

  TEST_METHOD(ARemovedElementIsNotShownAndKeepsItsPlace)
  {
    Merge::Sequence target;
    Assert::IsTrue(target.Apply(Insert(MakeId(1, 1, 0, 0), Merge::SEQUENCE_START, 'a')) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Insert(MakeId(1, 1, 0, 1), MakeId(1, 1, 0, 0), 'b')) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Insert(MakeId(1, 1, 0, 2), MakeId(1, 1, 0, 1), 'c')) == Merge::ApplyResult::Applied);
    // Device 1 removes "b" while device 2 inserts "x" after it.
    Assert::IsTrue(target.Apply(Merge::SequenceRemove{MakeId(2, 1, 1), {MakeId(1, 1, 0, 1)}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Insert(MakeId(2, 2), MakeId(1, 1, 0, 1), 'x')) == Merge::ApplyResult::Applied);
    Assert::IsTrue(Read(target, Merge::HeldChanges{}) == "axc");
    Assert::AreEqual<std::size_t>(5u, target.OperationCount());
  }

  TEST_METHOD(AHeldInsertionIsNotShownAndStaysAsAnAnchor)
  {
    std::vector<SequenceOperation> operations;
    Type(operations, 1, 1, 0, Merge::SEQUENCE_START, "ab");
    // The thief's device types "XY" after "a", and my other device replies "!" after the thief's "Y".
    Type(operations, 2, 2, 0, MakeId(1, 1, 0, 0), "XY");
    Type(operations, 3, 3, 0, MakeId(2, 2, 0, 1), "!");
    const Merge::Sequence target = Deliver(operations, {0, 1, 2, 3, 4});

    Merge::HeldChanges held;
    held.Hold(MakeChange(2, 0));
    // What followed the held text stays where it was put, and is shown.
    Assert::IsTrue(Read(target, held) == "a!b");
    held.Accept(MakeChange(2, 0));
    Assert::IsTrue(Read(target, held) == "aXY!b");
  }

  TEST_METHOD(WhatAHeldChangeRemovedIsStillThere)
  {
    Merge::Sequence target;
    Assert::IsTrue(target.Apply(Insert(MakeId(1, 1), Merge::SEQUENCE_START, 'a')) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Merge::SequenceRemove{MakeId(2, 2), {MakeId(1, 1)}}) == Merge::ApplyResult::Applied);
    Merge::HeldChanges held;
    held.Hold(MakeChange(2, 0));
    Assert::IsTrue(Read(target, held) == "a");
    held.Accept(MakeChange(2, 0));
    Assert::IsTrue(Read(target, held).empty());
  }

  TEST_METHOD(AnInsertionMayComeBeforeTheElementItGoesAfter)
  {
    Merge::Sequence target;
    Assert::IsTrue(target.Apply(Insert(MakeId(1, 1, 0, 2), MakeId(1, 1, 0, 1), 'c')) == Merge::ApplyResult::Applied);
    Assert::IsTrue(Read(target, Merge::HeldChanges{}).empty());
    Assert::IsTrue(target.Apply(Insert(MakeId(1, 1, 0, 1), MakeId(1, 1, 0, 0), 'b')) == Merge::ApplyResult::Applied);
    Assert::IsTrue(Read(target, Merge::HeldChanges{}).empty());
    Assert::IsTrue(target.Apply(Merge::SequenceRemove{MakeId(2, 1, 1), {MakeId(1, 1, 0, 1)}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Insert(MakeId(1, 1, 0, 0), Merge::SEQUENCE_START, 'a')) == Merge::ApplyResult::Applied);
    Assert::IsTrue(Read(target, Merge::HeldChanges{}) == "ac");
  }

  TEST_METHOD(AnOperationThatComesTwiceChangesNothing)
  {
    Merge::Sequence target;
    Assert::IsTrue(target.Apply(Insert(MakeId(1, 1), Merge::SEQUENCE_START, 'a')) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Insert(MakeId(1, 1), Merge::SEQUENCE_START, 'a')) == Merge::ApplyResult::AlreadyApplied);
    Assert::IsTrue(target.Apply(Merge::SequenceRemove{MakeId(2, 1, 1), {MakeId(1, 1)}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Merge::SequenceRemove{MakeId(2, 1, 1), {MakeId(1, 1)}}) == Merge::ApplyResult::AlreadyApplied);
    Assert::AreEqual<std::size_t>(2u, target.OperationCount());
    Assert::IsTrue(Read(target, Merge::HeldChanges{}).empty());
  }

  TEST_METHOD(AnIdWithOtherContentIsAMismatchAndTheFirstStays)
  {
    Merge::Sequence target;
    Assert::IsTrue(target.Apply(Insert(MakeId(1, 1), Merge::SEQUENCE_START, 'a')) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Insert(MakeId(2, 2), MakeId(1, 1), 'b')) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Insert(MakeId(2, 2), MakeId(1, 1), 'c')) == Merge::ApplyResult::Mismatch);
    Assert::IsTrue(target.Apply(Insert(MakeId(2, 2), Merge::SEQUENCE_START, 'b')) == Merge::ApplyResult::Mismatch);
    Assert::IsTrue(target.Apply(Merge::SequenceRemove{MakeId(2, 2), {}}) == Merge::ApplyResult::Mismatch);
    Assert::IsTrue(target.Apply(Merge::SequenceRemove{MakeId(3, 3), {MakeId(1, 1)}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Merge::SequenceRemove{MakeId(3, 3), {MakeId(2, 2)}}) == Merge::ApplyResult::Mismatch);
    Assert::IsTrue(target.Apply(Insert(MakeId(3, 3), Merge::SEQUENCE_START, 'z')) == Merge::ApplyResult::Mismatch);
    Assert::IsTrue(Read(target, Merge::HeldChanges{}) == "b");
  }

  TEST_METHOD(WhatBreaksARuleIsRefused)
  {
    Merge::Sequence target;
    Assert::IsTrue(target.Apply(Insert(MakeId(0, 1), Merge::SEQUENCE_START, 'a')) == Merge::ApplyResult::Refused);
    // After itself, after a later height, after another change of its own height, after a later one of its own change.
    Assert::IsTrue(target.Apply(Insert(MakeId(2, 1), MakeId(2, 1), 'a')) == Merge::ApplyResult::Refused);
    Assert::IsTrue(target.Apply(Insert(MakeId(2, 1), MakeId(3, 2), 'a')) == Merge::ApplyResult::Refused);
    Assert::IsTrue(target.Apply(Insert(MakeId(2, 1), MakeId(2, 2), 'a')) == Merge::ApplyResult::Refused);
    Assert::IsTrue(target.Apply(Insert(MakeId(2, 1, 0, 0), MakeId(2, 1, 0, 1), 'a')) == Merge::ApplyResult::Refused);
    // Height 0 is the start's alone.
    Assert::IsTrue(target.Apply(Insert(MakeId(2, 1), MakeId(0, 7), 'a')) == Merge::ApplyResult::Refused);
    Assert::IsTrue(target.Apply(Merge::SequenceInsert{MakeId(1, 1), Merge::SEQUENCE_START, Merge::Value(Merge::VALUE_BYTES_MAX + 1, 0)}) ==
                   Merge::ApplyResult::Refused);
    Assert::IsTrue(target.Apply(Merge::SequenceRemove{MakeId(0, 1), {}}) == Merge::ApplyResult::Refused);
    Assert::IsTrue(target.Apply(Merge::SequenceRemove{MakeId(2, 1), {MakeId(2, 2)}}) == Merge::ApplyResult::Refused);
    Assert::IsTrue(target.Apply(Merge::SequenceRemove{MakeId(3, 1), {MakeId(1, 2), MakeId(1, 1)}}) == Merge::ApplyResult::Refused);
    Assert::AreEqual<std::size_t>(0u, target.OperationCount());
  }

  TEST_METHOD(ALongChainIsReadWithoutRunningOutOfStack)
  {
    constexpr std::uint32_t LETTER_COUNT = 50000;
    Merge::Sequence target;
    Merge::OperationId after = Merge::SEQUENCE_START;
    for (std::uint32_t index = 0; index < LETTER_COUNT; ++index)
    {
      const Merge::OperationId id = MakeId(1, 1, 0, index);
      Assert::IsTrue(target.Apply(Insert(id, after, 'a')) == Merge::ApplyResult::Applied);
      after = id;
    }
    Assert::AreEqual<std::size_t>(LETTER_COUNT, target.Elements(Merge::HeldChanges{}).size());
  }

  TEST_METHOD(EveryOrderOfSevenOperationsReadsTheSameUnderEachChoiceOfHeldDevices)
  {
    std::vector<SequenceOperation> operations;
    Type(operations, 1, 1, 0, Merge::SEQUENCE_START, "ab");
    Type(operations, 2, 2, 0, MakeId(1, 1, 0, 0), "X");
    Type(operations, 2, 3, 0, MakeId(1, 1, 0, 0), "Y");
    operations.emplace_back(Merge::SequenceRemove{MakeId(3, 1, 1), {MakeId(1, 1, 0, 1), MakeId(2, 2, 0, 0)}});
    Type(operations, 3, 2, 1, MakeId(2, 2, 0, 0), "!");
    Type(operations, 3, 3, 1, Merge::SEQUENCE_START, ">");
    Assert::AreEqual<std::size_t>(7u, operations.size());

    const std::vector<Merge::OperationId> ids = IdsOf(operations);
    std::vector<Merge::HeldChanges> choices;
    std::vector<std::string> expected;
    for (std::uint32_t deviceMask = 0; deviceMask < 8; ++deviceMask)
    {
      choices.push_back(HoldDevices(deviceMask, ids));
      expected.push_back(Expected(operations, choices.back()));
    }
    Assert::IsTrue(expected[0] == ">aY!");
    // Device 1 held: its two letters are anchors and its remove counts for nothing.
    Assert::IsTrue(expected[1] == ">YX!");

    ForEachOrdering(operations.size(),
                    [&](const std::vector<std::size_t>& _order)
                    {
                      const Merge::Sequence target = Deliver(operations, _order);
                      for (std::size_t choice = 0; choice < choices.size(); ++choice)
                      {
                        Assert::IsTrue(Read(target, choices[choice]) == expected[choice]);
                      }
                    });
  }

  TEST_METHOD(GeneratedHistoriesReadTheSameInAnyOrderWithRepeats)
  {
    constexpr std::size_t DEVICE_COUNT = 4;
    Generator generator(0x53657175656E6365u);
    for (std::uint32_t history = 0; history < 40; ++history)
    {
      // Each device holds a sequence of its own. It inserts after an element it shows or at the front, removes an
      // element it shows, or takes what another device holds.
      std::vector<Merge::Sequence> devices(DEVICE_COUNT);
      std::vector<std::vector<std::size_t>> heldOperations(DEVICE_COUNT);
      std::vector<std::uint64_t> heights(DEVICE_COUNT, 0);
      std::vector<SequenceOperation> operations;
      const std::size_t stepCount = 5 + static_cast<std::size_t>(generator.Below(60));
      for (std::uint32_t step = 0; step < stepCount; ++step)
      {
        const std::size_t device = static_cast<std::size_t>(generator.Below(DEVICE_COUNT));
        const std::uint64_t action = generator.Below(5);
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
        const std::vector<Merge::SequenceElement> shown = devices[device].Elements(Merge::HeldChanges{});
        heights[device] += 1;
        const Merge::OperationId id = MakeId(heights[device], static_cast<std::uint8_t>(device + 1), step);
        if (action == 1 && !shown.empty())
        {
          operations.emplace_back(Merge::SequenceRemove{id, {shown[static_cast<std::size_t>(generator.Below(shown.size()))].id}});
        }
        else
        {
          const std::size_t place = static_cast<std::size_t>(generator.Below(shown.size() + 1));
          const Merge::OperationId after = place == 0 ? Merge::SEQUENCE_START : shown[place - 1].id;
          operations.emplace_back(Insert(id, after, static_cast<char>('a' + generator.Below(26))));

          // Where the device put it is where the device then sees it.
          Assert::IsTrue(ApplyTo(devices[device], operations.back()) == Merge::ApplyResult::Applied);
          heldOperations[device].push_back(operations.size() - 1);
          const std::vector<Merge::SequenceElement> afterwards = devices[device].Elements(Merge::HeldChanges{});
          Assert::IsTrue(afterwards[place].id == id);
          continue;
        }
        Assert::IsTrue(ApplyTo(devices[device], operations.back()) == Merge::ApplyResult::Applied);
        heldOperations[device].push_back(operations.size() - 1);
      }

      const std::vector<Merge::OperationId> ids = IdsOf(operations);
      for (std::uint32_t delivery = 0; delivery < 10; ++delivery)
      {
        const Merge::Sequence target = Deliver(operations, ShuffledDelivery(operations.size(), operations.size() / 2, generator));
        const Merge::HeldChanges held = HoldDevices(static_cast<std::uint32_t>(generator.Below(1u << DEVICE_COUNT)), ids);
        Assert::IsTrue(Read(target, held) == Expected(operations, held));
      }
    }
  }
};

} // namespace Neuron::MergeTests
