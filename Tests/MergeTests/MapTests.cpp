// Tests/MergeTests/MapTests.cpp
#include "pch.h"
#include "Merge/Map.h"
#include "Tests/MergeTests/History.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::MergeTests
{

namespace
{

[[nodiscard]] Merge::MapOperation Put(const Merge::OperationId& _map, const Merge::OperationId& _id, std::string_view _key,
                                      Merge::MapContent _content, std::vector<Merge::OperationId> _replaces = {})
{
  return Merge::MapOperation{_map, Merge::MapPut{_id, MakeValue(_key), std::move(_content), std::move(_replaces)}};
}

[[nodiscard]] Merge::MapOperation Add(const Merge::OperationId& _counter, const Merge::OperationId& _id, std::int64_t _amount)
{
  return Merge::MapOperation{_counter, Merge::CounterAdd{_id, _amount}};
}

[[nodiscard]] Merge::OperationId IdOf(const Merge::MapOperation& _operation)
{
  return std::visit([](const auto& _body) { return _body.id; }, _operation.body);
}

[[nodiscard]] std::vector<Merge::OperationId> IdsOf(const std::vector<Merge::MapOperation>& _operations)
{
  std::vector<Merge::OperationId> ids;
  ids.reserve(_operations.size());
  for (const Merge::MapOperation& operation : _operations)
  {
    ids.push_back(IdOf(operation));
  }
  return ids;
}

[[nodiscard]] std::string Name(const Merge::OperationId& _id)
{
  return std::to_string(_id.height) + "." + std::to_string(_id.change[0]) + "." + std::to_string(_id.change[1]) + "." +
         std::to_string(_id.index);
}

[[nodiscard]] std::string Text(Merge::ValueView _value)
{
  return std::string(_value.begin(), _value.end());
}

/// Everything a map shows, as text, read through the map's own readers: `{key=[...],...}` with each entry a plain
/// value in quotes, or a nested object as its put's id and what it shows.
[[nodiscard]] std::string Render(const Merge::Map& _map, const Merge::OperationId& _object, const Merge::HeldChanges& _held)
{
  std::string text = "{";
  for (const Merge::ValueView key : _map.Keys(_object, _held))
  {
    text += Text(key) + "=[";
    for (const Merge::MapEntry& entry : _map.Entries(_object, key, _held))
    {
      Assert::IsTrue(!entry.kind.has_value() || _map.IsShown(entry.id, _held));
      if (!entry.kind.has_value())
      {
        text += "'" + Text(entry.value) + "'";
      }
      else if (*entry.kind == Merge::ObjectKind::Counter)
      {
        text += Name(entry.id) + ":" + std::to_string(_map.FindCounter(entry.id, _held)->Value(_held));
      }
      else if (*entry.kind == Merge::ObjectKind::Map)
      {
        text += Name(entry.id) + ":" + Render(_map, entry.id, _held);
      }
      else if (*entry.kind == Merge::ObjectKind::Register)
      {
        text += Name(entry.id) + ":<";
        for (const Merge::RegisterValue& value : _map.FindRegister(entry.id, _held)->Values(_held))
        {
          text += Text(value.value) + "|";
        }
        text += '>';
      }
      else if (*entry.kind == Merge::ObjectKind::Set)
      {
        text += Name(entry.id) + ":(";
        for (const Merge::ValueView element : _map.FindSet(entry.id, _held)->Elements(_held))
        {
          text += Text(element) + "|";
        }
        text += ')';
      }
      else
      {
        text += Name(entry.id) + ":\"";
        for (const Merge::SequenceElement& element : _map.FindSequence(entry.id, _held)->Elements(_held))
        {
          text += Text(element.value);
        }
        text += '"';
      }
      text += ',';
    }
    text += "],";
  }
  return text + "}";
}

[[nodiscard]] std::string Render(const Merge::Map& _map, const Merge::HeldChanges& _held = Merge::HeldChanges{})
{
  return Render(_map, Merge::MAP_ROOT, _held);
}

[[nodiscard]] Merge::Map Deliver(const std::vector<Merge::MapOperation>& _operations, const std::vector<std::size_t>& _order)
{
  Merge::Map target;
  for (const std::size_t index : _order)
  {
    const Merge::ApplyResult result = target.Apply(_operations[index]);
    Assert::IsTrue(result == Merge::ApplyResult::Applied || result == Merge::ApplyResult::AlreadyApplied ||
                   result == Merge::ApplyResult::Waiting);
  }
  Assert::AreEqual<std::size_t>(0u, target.WaitingCount());
  return target;
}

/// What a map of plain values, counters and nested maps must show, worked out from the plain list of operations
/// without the map: the same text `Render` gives.
[[nodiscard]] std::string ExpectedRender(const std::vector<Merge::MapOperation>& _operations, const Merge::OperationId& _object,
                                         const Merge::HeldChanges& _held)
{
  // The puts on this object, by key.
  std::map<Merge::Value, std::vector<const Merge::MapPut*>> putsByKey;
  for (const Merge::MapOperation& operation : _operations)
  {
    const Merge::MapPut* put = std::get_if<Merge::MapPut>(&operation.body);
    if (put != nullptr && operation.object == _object)
    {
      putsByKey[put->key].push_back(put);
    }
  }
  std::string text = "{";
  for (const auto& [key, puts] : putsByKey)
  {
    // A put is in the past of another when a chain of names leads to it: closed by repeating until nothing changes.
    const std::size_t count = puts.size();
    std::vector<std::vector<bool>> isInPastOf(count, std::vector<bool>(count, false));
    for (std::size_t later = 0; later < count; ++later)
    {
      for (std::size_t earlier = 0; earlier < count; ++earlier)
      {
        const auto& names = puts[later]->replaces;
        isInPastOf[earlier][later] = std::find(names.begin(), names.end(), puts[earlier]->id) != names.end();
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
    std::map<Merge::OperationId, std::string> shown;
    for (std::size_t index = 0; index < count; ++index)
    {
      const Merge::MapPut& put = *puts[index];
      bool isShown = _held.Counts(put.id) && !std::holds_alternative<std::monostate>(put.content);
      for (std::size_t later = 0; later < count && isShown; ++later)
      {
        if (isInPastOf[index][later] && _held.Counts(puts[later]->id))
        {
          isShown = false;
        }
      }
      if (!isShown)
      {
        continue;
      }
      if (const Merge::Value* value = std::get_if<Merge::Value>(&put.content))
      {
        shown[put.id] = "'" + Text(*value) + "'";
      }
      else if (std::get<Merge::ObjectKind>(put.content) == Merge::ObjectKind::Map)
      {
        shown[put.id] = Name(put.id) + ":" + ExpectedRender(_operations, put.id, _held);
      }
      else
      {
        std::int64_t sum = 0;
        for (const Merge::MapOperation& operation : _operations)
        {
          const Merge::CounterAdd* add = std::get_if<Merge::CounterAdd>(&operation.body);
          if (add != nullptr && operation.object == put.id && _held.Counts(add->id))
          {
            sum += add->amount;
          }
        }
        shown[put.id] = Name(put.id) + ":" + std::to_string(sum);
      }
    }
    if (shown.empty())
    {
      continue;
    }
    text += Text(key) + "=[";
    for (const auto& [id, entry] : shown)
    {
      text += entry + ",";
    }
    text += "],";
  }
  return text + "}";
}
} // namespace

TEST_CLASS(MapTests)
{
public:
  TEST_METHOD(AnEmptyMapHasNoKeys)
  {
    const Merge::Map target;
    Assert::IsTrue(Render(target) == "{}");
    Assert::IsTrue(target.IsShown(Merge::MAP_ROOT, Merge::HeldChanges{}));
    Assert::AreEqual<std::size_t>(0u, target.OperationCount());
  }

  TEST_METHOD(KeysComeInTheOrderOfTheirBytesAndAPutReplacesWhatItNames)
  {
    Merge::Map target;
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, MakeId(1, 1), "pear", MakeValue("1"))) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, MakeId(1, 2), "apple", MakeValue("2"))) == Merge::ApplyResult::Applied);
    Assert::IsTrue(Render(target) == "{apple=['2',],pear=['1',],}");
    Assert::IsTrue(target.Unreplaced(Merge::MAP_ROOT, MakeValue("pear")) == std::vector<Merge::OperationId>{MakeId(1, 1)});
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, MakeId(2, 2, 1), "pear", MakeValue("3"), {MakeId(1, 1)})) ==
                   Merge::ApplyResult::Applied);
    Assert::IsTrue(Render(target) == "{apple=['2',],pear=['3',],}");
    Assert::AreEqual<std::size_t>(3u, target.OperationCount());
  }

  TEST_METHOD(PutsThatDidNotSeeEachOtherAreBothShownUntilOneIsChosen)
  {
    Merge::Map target;
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, MakeId(1, 2), "k", MakeValue("two"))) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, MakeId(1, 1), "k", MakeValue("one"))) == Merge::ApplyResult::Applied);
    Assert::IsTrue(Render(target) == "{k=['one','two',],}");
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, MakeId(2, 1, 1), "k", MakeValue("one"),
                                    target.Unreplaced(Merge::MAP_ROOT, MakeValue("k")))) == Merge::ApplyResult::Applied);
    Assert::IsTrue(Render(target) == "{k=['one',],}");
  }

  TEST_METHOD(PuttingNothingRemovesAKeyAndAPutItDidNotSeeKeepsIt)
  {
    Merge::Map target;
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, MakeId(1, 1), "k", MakeValue("one"))) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, MakeId(2, 1, 1), "k", std::monostate{}, {MakeId(1, 1)})) ==
                   Merge::ApplyResult::Applied);
    Assert::IsTrue(Render(target) == "{}");
    Assert::IsTrue(target.Entries(Merge::MAP_ROOT, MakeValue("k"), Merge::HeldChanges{}).empty());
    // Another device wrote the key without seeing the removal.
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, MakeId(2, 2), "k", MakeValue("two"), {MakeId(1, 1)})) == Merge::ApplyResult::Applied);
    Assert::IsTrue(Render(target) == "{k=['two',],}");
  }

  TEST_METHOD(EachKindOfObjectNestsAndIsReachedByThePutThatCreatedIt)
  {
    Merge::Map target;
    const Merge::OperationId counter = MakeId(1, 1, 0, 0);
    const Merge::OperationId reg = MakeId(1, 1, 0, 1);
    const Merge::OperationId set = MakeId(1, 1, 0, 2);
    const Merge::OperationId sequence = MakeId(1, 1, 0, 3);
    const Merge::OperationId inner = MakeId(1, 1, 0, 4);
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, counter, "c", Merge::ObjectKind::Counter)) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, reg, "r", Merge::ObjectKind::Register)) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, set, "s", Merge::ObjectKind::Set)) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, sequence, "t", Merge::ObjectKind::Sequence)) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, inner, "m", Merge::ObjectKind::Map)) == Merge::ApplyResult::Applied);

    // In the same change, which is behind none of them but after each by its number.
    Assert::IsTrue(target.Apply(Add(counter, MakeId(1, 1, 0, 5), 7)) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply({reg, Merge::RegisterWrite{MakeId(1, 1, 0, 6), MakeValue("v"), {}}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply({set, Merge::SetAdd{MakeId(1, 1, 0, 7), MakeValue("e")}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply({set, Merge::SetRemove{MakeId(2, 1, 1, 0), {MakeId(1, 1, 0, 7)}}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply({set, Merge::SetAdd{MakeId(2, 1, 1, 1), MakeValue("f")}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply({sequence, Merge::SequenceInsert{MakeId(2, 1, 1, 2), Merge::SEQUENCE_START, MakeValue("x")}}) ==
                   Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply({sequence, Merge::SequenceInsert{MakeId(2, 1, 1, 3), MakeId(2, 1, 1, 2), MakeValue("y")}}) ==
                   Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply({sequence, Merge::SequenceRemove{MakeId(3, 1, 2), {MakeId(2, 1, 1, 2)}}}) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Put(inner, MakeId(2, 1, 1, 4), "deep", MakeValue("d"))) == Merge::ApplyResult::Applied);

    Assert::IsTrue(Render(target) ==
                   "{c=[1.1.0.0:7,],m=[1.1.0.4:{deep=['d',],},],r=[1.1.0.1:<v|>,],s=[1.1.0.2:(f|),],t=[1.1.0.3:\"y\",],}");
    Assert::AreEqual<std::size_t>(14u, target.OperationCount());
    // An object answers only as the kind it is.
    Assert::IsTrue(target.FindCounter(reg, Merge::HeldChanges{}) == nullptr);
    Assert::IsTrue(target.FindRegister(counter, Merge::HeldChanges{}) == nullptr);
    Assert::IsTrue(target.FindSet(counter, Merge::HeldChanges{}) == nullptr);
    Assert::IsTrue(target.FindSequence(counter, Merge::HeldChanges{}) == nullptr);
    Assert::IsTrue(target.Keys(counter, Merge::HeldChanges{}).empty());
    Assert::IsTrue(target.FindCounter(MakeId(9, 9), Merge::HeldChanges{}) == nullptr);
  }

  TEST_METHOD(TwoDevicesThatEachCreateACounterUnderOneKeyMakeTwo)
  {
    Merge::Map target;
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, MakeId(1, 1), "likes", Merge::ObjectKind::Counter)) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, MakeId(1, 2), "likes", Merge::ObjectKind::Counter)) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Add(MakeId(1, 1), MakeId(2, 1, 1), 2)) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Add(MakeId(1, 2), MakeId(2, 2, 1), 5)) == Merge::ApplyResult::Applied);
    Assert::IsTrue(Render(target) == "{likes=[1.1.0.0:2,1.2.0.0:5,],}");
  }

  TEST_METHOD(AHeldPutHidesTheObjectItCreatedWithEverythingWrittenInside)
  {
    Merge::Map target;
    const Merge::OperationId inner = MakeId(1, 2);
    const Merge::OperationId counter = MakeId(2, 2, 1);
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, inner, "m", Merge::ObjectKind::Map)) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Put(inner, counter, "c", Merge::ObjectKind::Counter)) == Merge::ApplyResult::Applied);
    // My own device adds to the counter the thief's device made.
    Assert::IsTrue(target.Apply(Add(counter, MakeId(3, 1), 4)) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Put(inner, MakeId(3, 1, 0, 1), "mine", MakeValue("x"))) == Merge::ApplyResult::Applied);

    Merge::HeldChanges held;
    held.Hold(MakeChange(2, 0));
    Assert::IsTrue(Render(target, held) == "{}");
    Assert::IsFalse(target.IsShown(inner, held));
    Assert::IsFalse(target.IsShown(counter, held));
    Assert::IsTrue(target.FindCounter(counter, held) == nullptr);
    Assert::IsTrue(target.Keys(inner, held).empty());
    Assert::IsTrue(target.Entries(inner, MakeValue("mine"), held).empty());

    // Only the inner counter's put held: the map shows, the counter does not.
    held.Accept(MakeChange(2, 0));
    held.Hold(MakeChange(2, 1));
    Assert::IsTrue(Render(target, held) == "{m=[1.2.0.0:{mine=['x',],},],}");
    held.Accept(MakeChange(2, 1));
    Assert::IsTrue(Render(target, held) == "{m=[1.2.0.0:{c=[2.2.1.0:4,],mine=['x',],},],}");
  }

  TEST_METHOD(APutThatReplacedAnObjectHidesItWithWhatWasWrittenToItMeanwhile)
  {
    Merge::Map target;
    const Merge::OperationId counter = MakeId(1, 1);
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, counter, "c", Merge::ObjectKind::Counter)) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, MakeId(2, 1, 1), "c", std::monostate{}, {counter})) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Add(counter, MakeId(2, 2), 4)) == Merge::ApplyResult::Applied);
    Assert::IsTrue(Render(target) == "{}");
    Assert::IsTrue(target.FindCounter(counter, Merge::HeldChanges{}) == nullptr);
    // The removal held: the counter is back, with what was added.
    Merge::HeldChanges held;
    held.Hold(MakeChange(1, 1));
    Assert::IsTrue(Render(target, held) == "{c=[1.1.0.0:4,],}");
  }

  TEST_METHOD(AnOperationWaitsForItsObject)
  {
    Merge::Map target;
    const Merge::OperationId inner = MakeId(1, 1);
    const Merge::OperationId counter = MakeId(2, 1, 1);
    Assert::IsTrue(target.Apply(Add(counter, MakeId(3, 2), 4)) == Merge::ApplyResult::Waiting);
    Assert::IsTrue(target.Apply(Add(counter, MakeId(3, 2), 4)) == Merge::ApplyResult::Waiting);
    Assert::IsTrue(target.Apply(Add(counter, MakeId(3, 2), 5)) == Merge::ApplyResult::Mismatch);
    Assert::IsTrue(target.Apply(Put(inner, counter, "c", Merge::ObjectKind::Counter)) == Merge::ApplyResult::Waiting);
    Assert::AreEqual<std::size_t>(2u, target.WaitingCount());
    Assert::AreEqual<std::size_t>(2u, target.OperationCount());
    Assert::IsTrue(Render(target) == "{}");
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, inner, "m", Merge::ObjectKind::Map)) == Merge::ApplyResult::Applied);
    Assert::AreEqual<std::size_t>(0u, target.WaitingCount());
    Assert::AreEqual<std::size_t>(3u, target.OperationCount());
    Assert::IsTrue(Render(target) == "{m=[1.1.0.0:{c=[2.1.1.0:4,],},],}");
    Assert::IsTrue(target.Apply(Add(counter, MakeId(3, 2), 4)) == Merge::ApplyResult::AlreadyApplied);
  }

  TEST_METHOD(AnOperationOfTheWrongKindHasNoEffectWhicheverComesFirst)
  {
    const Merge::OperationId counter = MakeId(1, 1);
    const Merge::MapOperation create = Put(Merge::MAP_ROOT, counter, "c", Merge::ObjectKind::Counter);
    const Merge::MapOperation wrong = Put(counter, MakeId(2, 1, 1), "k", MakeValue("v"));
    const Merge::MapOperation wrongToo{Merge::MAP_ROOT, Merge::CounterAdd{MakeId(2, 2), 1}};

    Merge::Map first;
    Assert::IsTrue(first.Apply(create) == Merge::ApplyResult::Applied);
    Assert::IsTrue(first.Apply(wrong) == Merge::ApplyResult::WrongKind);
    Assert::IsTrue(first.Apply(wrongToo) == Merge::ApplyResult::WrongKind);

    Merge::Map second;
    Assert::IsTrue(second.Apply(wrong) == Merge::ApplyResult::Waiting);
    Assert::IsTrue(second.Apply(create) == Merge::ApplyResult::Applied);

    Assert::IsTrue(Render(first) == "{c=[1.1.0.0:0,],}");
    Assert::IsTrue(Render(second) == Render(first));
    Assert::AreEqual<std::size_t>(1u, first.OperationCount());
    Assert::AreEqual<std::size_t>(1u, second.OperationCount());
  }

  TEST_METHOD(WhatBreaksARuleIsRefusedWhetherOrNotItsObjectIsHere)
  {
    Merge::Map target;
    // The object is named backwards like anything else, and height 0 is the root's alone.
    Assert::IsTrue(target.Apply(Add(MakeId(2, 2), MakeId(2, 1), 1)) == Merge::ApplyResult::Refused);
    Assert::IsTrue(target.Apply(Add(MakeId(3, 2), MakeId(2, 1), 1)) == Merge::ApplyResult::Refused);
    Assert::IsTrue(target.Apply(Add(MakeId(0, 2), MakeId(2, 1), 1)) == Merge::ApplyResult::Refused);
    // The operation's own rules, asked before its object is here.
    Assert::IsTrue(target.Apply(Add(MakeId(1, 2), MakeId(0, 1), 1)) == Merge::ApplyResult::Refused);
    Assert::IsTrue(target.Apply({MakeId(1, 2), Merge::SetRemove{MakeId(2, 1), {MakeId(2, 2)}}}) == Merge::ApplyResult::Refused);
    Assert::IsTrue(target.Apply(Put(MakeId(1, 2), MakeId(2, 1), "k", MakeValue("v"), {MakeId(2, 2)})) == Merge::ApplyResult::Refused);
    Assert::AreEqual<std::size_t>(0u, target.WaitingCount());

    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, MakeId(0, 1), "k", MakeValue("v"))) == Merge::ApplyResult::Refused);
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, MakeId(1, 1), "k", Merge::Value(Merge::VALUE_BYTES_MAX + 1, 0))) ==
                   Merge::ApplyResult::Refused);
    Assert::IsTrue(target.Apply({Merge::MAP_ROOT, Merge::MapPut{MakeId(1, 1), Merge::Value(Merge::VALUE_BYTES_MAX + 1, 0), {}, {}}}) ==
                   Merge::ApplyResult::Refused);
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, MakeId(1, 1), "k", static_cast<Merge::ObjectKind>(0))) == Merge::ApplyResult::Refused);
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, MakeId(1, 1), "k", static_cast<Merge::ObjectKind>(6))) == Merge::ApplyResult::Refused);
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, MakeId(2, 1), "k", MakeValue("v"), {MakeId(1, 2), MakeId(1, 1)})) ==
                   Merge::ApplyResult::Refused);
    // A refused put leaves nothing, not even its key.
    Assert::IsTrue(Render(target) == "{}");
    Assert::AreEqual<std::size_t>(0u, target.OperationCount());
    Assert::IsTrue(target.Unreplaced(Merge::MAP_ROOT, MakeValue("k")).empty());
  }

  TEST_METHOD(AnIdWithOtherContentIsAMismatchAndTheFirstStays)
  {
    Merge::Map target;
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, MakeId(1, 1), "k", Merge::ObjectKind::Counter)) == Merge::ApplyResult::Applied);
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, MakeId(1, 1), "k", Merge::ObjectKind::Counter)) == Merge::ApplyResult::AlreadyApplied);
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, MakeId(1, 1), "k", Merge::ObjectKind::Set)) == Merge::ApplyResult::Mismatch);
    Assert::IsTrue(target.Apply(Put(Merge::MAP_ROOT, MakeId(1, 1), "other", Merge::ObjectKind::Counter)) == Merge::ApplyResult::Mismatch);
    Assert::IsTrue(Render(target) == "{k=[1.1.0.0:0,],}");
  }

  TEST_METHOD(MapsNestedVeryDeepArriveInnermostFirstAndAreStillRead)
  {
    // Each map is created inside the one before, and the puts are handed over from the innermost outwards, so that
    // every one waits and the outermost sets the whole chain off.
    constexpr std::uint32_t DEPTH = 20000;
    std::vector<Merge::MapOperation> operations;
    Merge::OperationId parent = Merge::MAP_ROOT;
    for (std::uint32_t level = 0; level < DEPTH; ++level)
    {
      const Merge::OperationId id = MakeId(1, 1, 0, level);
      operations.push_back(Put(parent, id, "m", Merge::ObjectKind::Map));
      parent = id;
    }
    Merge::Map target;
    for (std::size_t index = operations.size(); index > 1; --index)
    {
      Assert::IsTrue(target.Apply(operations[index - 1]) == Merge::ApplyResult::Waiting);
    }
    Assert::IsTrue(target.Apply(operations[0]) == Merge::ApplyResult::Applied);
    Assert::AreEqual<std::size_t>(0u, target.WaitingCount());
    Assert::AreEqual<std::size_t>(DEPTH, target.OperationCount());
    Assert::IsTrue(target.IsShown(MakeId(1, 1, 0, 200), Merge::HeldChanges{}));
    Assert::AreEqual<std::size_t>(1u, target.Keys(MakeId(1, 1, 0, 200), Merge::HeldChanges{}).size());
  }

  TEST_METHOD(EveryOrderOfSevenOperationsShowsTheSameUnderEachChoiceOfHeldDevices)
  {
    const Merge::OperationId inner = MakeId(1, 1);
    const Merge::OperationId counter = MakeId(2, 2);
    const std::vector<Merge::MapOperation> operations = {
      Put(Merge::MAP_ROOT, inner, "m", Merge::ObjectKind::Map),
      Put(inner, counter, "c", Merge::ObjectKind::Counter),
      Put(inner, MakeId(2, 3), "c", MakeValue("plain")),
      Add(counter, MakeId(3, 1, 1), 5),
      Add(counter, MakeId(3, 3, 1), -2),
      Put(Merge::MAP_ROOT, MakeId(4, 3, 2), "m", std::monostate{}, {inner}),
      Put(Merge::MAP_ROOT, MakeId(2, 2, 1), "top", MakeValue("t")),
    };
    const std::vector<Merge::OperationId> ids = IdsOf(operations);
    std::vector<Merge::HeldChanges> choices;
    std::vector<std::string> expected;
    for (std::uint32_t deviceMask = 0; deviceMask < 8; ++deviceMask)
    {
      choices.push_back(HoldDevices(deviceMask, ids));
      expected.push_back(ExpectedRender(operations, Merge::MAP_ROOT, choices.back()));
    }
    Assert::IsTrue(expected[0] == "{top=['t',],}");
    // Device 3 held: its removal of the inner map, its plain value and its decrement count for nothing.
    Assert::IsTrue(expected[4] == "{m=[1.1.0.0:{c=[2.2.0.0:5,],},],top=['t',],}");

    ForEachOrdering(operations.size(),
                    [&](const std::vector<std::size_t>& _order)
                    {
                      const Merge::Map target = Deliver(operations, _order);
                      for (std::size_t choice = 0; choice < choices.size(); ++choice)
                      {
                        Assert::IsTrue(Render(target, Merge::MAP_ROOT, choices[choice]) == expected[choice]);
                      }
                    });
  }

  TEST_METHOD(GeneratedHistoriesShowTheSameInAnyOrderWithRepeats)
  {
    constexpr std::size_t DEVICE_COUNT = 4;
    Generator generator(0x4D6170u);
    for (std::uint32_t history = 0; history < 30; ++history)
    {
      // Each device holds a map of its own, and knows the maps and counters whose puts it holds. It puts a value, a
      // counter, a map or nothing under one of three keys of a map it knows, adds to a counter it knows, or takes
      // what another device holds.
      std::vector<Merge::Map> devices(DEVICE_COUNT);
      std::vector<std::vector<std::size_t>> heldOperations(DEVICE_COUNT);
      std::vector<std::uint64_t> heights(DEVICE_COUNT, 0);
      std::vector<Merge::MapOperation> operations;
      const std::size_t stepCount = 5 + static_cast<std::size_t>(generator.Below(60));
      for (std::uint32_t step = 0; step < stepCount; ++step)
      {
        const std::size_t device = static_cast<std::size_t>(generator.Below(DEVICE_COUNT));
        const std::uint64_t action = generator.Below(8);
        if (action == 0)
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
        std::vector<Merge::OperationId> maps{Merge::MAP_ROOT};
        std::vector<Merge::OperationId> counters;
        for (const std::size_t index : heldOperations[device])
        {
          const Merge::MapPut* put = std::get_if<Merge::MapPut>(&operations[index].body);
          const Merge::ObjectKind* kind = put == nullptr ? nullptr : std::get_if<Merge::ObjectKind>(&put->content);
          if (kind != nullptr)
          {
            (*kind == Merge::ObjectKind::Map ? maps : counters).push_back(put->id);
          }
        }
        heights[device] += 1;
        const Merge::OperationId id = MakeId(heights[device], static_cast<std::uint8_t>(device + 1), step);
        if (action <= 2 && !counters.empty())
        {
          const Merge::OperationId counter = counters[static_cast<std::size_t>(generator.Below(counters.size()))];
          operations.push_back(Add(counter, id, static_cast<std::int64_t>(generator.Below(21)) - 10));
        }
        else
        {
          const Merge::OperationId map = maps[static_cast<std::size_t>(generator.Below(maps.size()))];
          const std::string key(1, static_cast<char>('a' + generator.Below(3)));
          Merge::MapContent content = std::monostate{};
          switch (generator.Below(4))
          {
          case 0:
            content = Merge::Value{static_cast<std::uint8_t>('0' + generator.Below(10))};
            break;
          case 1:
            content = Merge::ObjectKind::Counter;
            break;
          case 2:
            content = Merge::ObjectKind::Map;
            break;
          default:
            break;
          }
          operations.push_back(Put(map, id, key, content, devices[device].Unreplaced(map, MakeValue(key))));
        }
        Assert::IsTrue(devices[device].Apply(operations.back()) == Merge::ApplyResult::Applied);
        heldOperations[device].push_back(operations.size() - 1);
      }

      const std::vector<Merge::OperationId> ids = IdsOf(operations);
      for (std::uint32_t delivery = 0; delivery < 10; ++delivery)
      {
        const Merge::Map target = Deliver(operations, ShuffledDelivery(operations.size(), operations.size() / 2, generator));
        const Merge::HeldChanges held = HoldDevices(static_cast<std::uint32_t>(generator.Below(1u << DEVICE_COUNT)), ids);
        Assert::IsTrue(Render(target, Merge::MAP_ROOT, held) == ExpectedRender(operations, Merge::MAP_ROOT, held));
      }
    }
  }
};

} // namespace Neuron::MergeTests
