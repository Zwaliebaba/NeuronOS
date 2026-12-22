// Tests/MergeTests/ContentTests.cpp
#include "pch.h"
#include "Merge/Content.h"
#include "Tests/MergeTests/History.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::MergeTests
{

namespace
{
constexpr std::uint64_t OWN_HEIGHT = 7;

[[nodiscard]] Merge::ChangeId OwnChange()
{
  return MakeChange(9, 1);
}

[[nodiscard]] Merge::OperationId Own(std::uint32_t _index)
{
  return Merge::OperationId{OWN_HEIGHT, OwnChange(), _index};
}

/// One operation of every kind and every form a name, an object, a put and an insertion can take: on the object
/// itself and on nested ones, naming this change and others.
[[nodiscard]] std::vector<Merge::MapOperation> EveryForm()
{
  const Merge::OperationId other = MakeId(3, 2, 5, 4);
  const Merge::OperationId another = MakeId(6, 3, 1, 0);
  return {
    {Merge::MAP_ROOT, Merge::MapPut{Own(0), MakeValue("c"), Merge::ObjectKind::Counter, {}}},
    {Own(0), Merge::CounterAdd{Own(1), -2}},
    {Merge::MAP_ROOT, Merge::MapPut{Own(2), MakeValue("k"), MakeValue("value"), {other, another}}},
    {Merge::MAP_ROOT, Merge::MapPut{Own(3), MakeValue("k"), std::monostate{}, {Own(2)}}},
    {other, Merge::RegisterWrite{Own(4), MakeValue("written"), {another}}},
    {other, Merge::SetAdd{Own(5), MakeValue("element")}},
    {other, Merge::SetRemove{Own(6), {other, Own(5)}}},
    {another, Merge::SequenceInsert{Own(7), Merge::SEQUENCE_START, MakeValue("a")}},
    {another, Merge::SequenceInsert{Own(8), Own(7), MakeValue("b")}},
    {another, Merge::SequenceInsert{Own(9), other, Merge::Value{}}},
    {another, Merge::SequenceRemove{Own(10), {other, Own(7)}}},
    {Merge::MAP_ROOT, Merge::MapPut{Own(11), Merge::Value{}, Merge::ObjectKind::Sequence, {}}},
  };
}

[[nodiscard]] std::map<Merge::ChangeId, std::uint64_t> HeightsOfEveryForm()
{
  return {{MakeChange(2, 5), 3}, {MakeChange(3, 1), 6}};
}

[[nodiscard]] bool IsSame(const std::vector<Merge::MapOperation>& _left, const std::vector<Merge::MapOperation>& _right)
{
  if (_left.size() != _right.size())
  {
    return false;
  }
  for (std::size_t index = 0; index < _left.size(); ++index)
  {
    if (_left[index].object != _right[index].object || !(_left[index].body == _right[index].body))
    {
      return false;
    }
  }
  return true;
}

[[nodiscard]] std::vector<std::uint8_t> Written(const std::vector<Merge::MapOperation>& _operations)
{
  std::vector<std::uint8_t> bytes;
  Assert::IsTrue(Merge::WriteContent(_operations, bytes) == Merge::ContentFault::None);
  return bytes;
}

[[nodiscard]] Merge::ContentFault FaultOfWriting(const std::vector<Merge::MapOperation>& _operations)
{
  std::vector<std::uint8_t> bytes{0x5A};
  const Merge::ContentFault fault = Merge::WriteContent(_operations, bytes);
  if (fault != Merge::ContentFault::None)
  {
    Assert::IsTrue(bytes == std::vector<std::uint8_t>{0x5A});
  }
  return fault;
}

[[nodiscard]] Merge::ContentFault FaultOfReading(std::span<const std::uint8_t> _bytes)
{
  std::vector<Merge::MapOperation> operations;
  const Merge::ContentFault fault = Merge::ReadContent(_bytes, OwnChange(), OWN_HEIGHT, operations);
  if (fault != Merge::ContentFault::None)
  {
    Assert::IsTrue(operations.empty());
  }
  return fault;
}

/// Version 1, then one operation on the object itself: `_operationBytes` is everything after the count.
[[nodiscard]] std::vector<std::uint8_t> OneOperation(std::vector<std::uint8_t> _operationBytes)
{
  std::vector<std::uint8_t> bytes{0x01, 0x00, 0x01, 0x00, 0x00, 0x00};
  bytes.insert(bytes.end(), _operationBytes.begin(), _operationBytes.end());
  return bytes;
}
} // namespace

TEST_CLASS(ContentTests)
{
public:
  TEST_METHOD(ACounterAddIsTheseBytes)
  {
    // Version 1; one operation; on the object itself; a counter's add; -2 in eight bytes, least first.
    const std::vector<std::uint8_t> expected = {0x01, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x01,
                                                0xFE, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    Assert::IsTrue(Written({{Merge::MAP_ROOT, Merge::CounterAdd{Own(0), -2}}}) == expected);
  }

  TEST_METHOD(APutThatNamesBothSortsOfOperationIsTheseBytes)
  {
    const std::vector<Merge::MapOperation> operations = {
      {Merge::MAP_ROOT, Merge::SetAdd{Own(0), MakeValue("e")}},
      {Own(0), Merge::MapPut{Own(1), MakeValue("k"), Merge::ObjectKind::Map, {MakeId(3, 2, 5, 4), Own(0)}}},
    };
    std::vector<std::uint8_t> expected = {
      0x01, 0x00,             // version 1
      0x02, 0x00, 0x00, 0x00, // two operations
      0x01,                   // on the object itself
      0x03,                   // a set's add
      0x01, 0x00, 0x00, 0x00, // one byte
      0x65,                   // "e"
      0x02,                   // on a nested object,
      0x01,                   // named in this change
      0x00, 0x00, 0x00, 0x00, // as operation 0
      0x05,                   // a map's put
      0x01, 0x00, 0x00, 0x00, // a key of one byte
      0x6B,                   // "k"
      0x03,                   // of an object
      0x04,                   // that is a map
      0x02, 0x00, 0x00, 0x00, // replacing two puts:
      0x02,                   // one of another change,
    };
    const Merge::ChangeId otherChange = MakeChange(2, 5);
    expected.insert(expected.end(), otherChange.begin(), otherChange.end()); // by its hash
    const std::vector<std::uint8_t> rest = {
      0x04, 0x00, 0x00, 0x00, // its operation 4,
      0x01,                   // and one of this change,
      0x00, 0x00, 0x00, 0x00, // operation 0
    };
    expected.insert(expected.end(), rest.begin(), rest.end());
    Assert::IsTrue(Written(operations) == expected);
  }

  TEST_METHOD(EveryFormComesBackAsItWasWritten)
  {
    const std::vector<Merge::MapOperation> operations = EveryForm();
    const std::vector<std::uint8_t> bytes = Written(operations);

    std::vector<Merge::MapOperation> read;
    Assert::IsTrue(Merge::ReadContent(bytes, OwnChange(), OWN_HEIGHT, read) == Merge::ContentFault::None);
    // Other changes are named without their heights until those are filled in.
    Assert::IsFalse(IsSame(read, operations));
    Assert::IsTrue(Merge::ChangesWithoutHeight(read) == std::vector<Merge::ChangeId>{MakeChange(2, 5), MakeChange(3, 1)});
    Assert::IsTrue(Merge::SetHeights(read, HeightsOfEveryForm()));
    Assert::IsTrue(IsSame(read, operations));
    Assert::IsTrue(Merge::ChangesWithoutHeight(read).empty());
    // What was read is written back as the same bytes.
    Assert::IsTrue(Written(read) == bytes);
  }

  TEST_METHOD(TheStandInHashOfTheWriterIsReplacedByTheChangesOwn)
  {
    // The writer does not know its change's hash yet and uses zeros. The reader is told the hash.
    const Merge::ChangeId standIn{};
    const std::vector<Merge::MapOperation> operations = {
      {Merge::MAP_ROOT, Merge::SequenceInsert{{4, standIn, 0}, Merge::SEQUENCE_START, MakeValue("a")}},
      {Merge::MAP_ROOT, Merge::SequenceInsert{{4, standIn, 1}, {4, standIn, 0}, MakeValue("b")}},
    };
    std::vector<Merge::MapOperation> read;
    Assert::IsTrue(Merge::ReadContent(Written(operations), MakeChange(1, 1), 4, read) == Merge::ContentFault::None);
    const Merge::SequenceInsert* second = std::get_if<Merge::SequenceInsert>(&read[1].body);
    Assert::IsTrue(second != nullptr && second->id == MakeId(4, 1, 1, 1) && second->after == MakeId(4, 1, 1, 0));
  }

  TEST_METHOD(SetHeightsChangesNothingWhenAChangeIsMissing)
  {
    std::vector<Merge::MapOperation> read;
    Assert::IsTrue(Merge::ReadContent(Written(EveryForm()), OwnChange(), OWN_HEIGHT, read) == Merge::ContentFault::None);
    const std::vector<Merge::MapOperation> before = read;
    Assert::IsFalse(Merge::SetHeights(read, {{MakeChange(2, 5), 3}}));
    Assert::IsTrue(IsSame(read, before));
    Assert::IsFalse(Merge::SetHeights(read, {{MakeChange(2, 5), 3}, {MakeChange(3, 1), 0}}));
    Assert::IsTrue(IsSame(read, before));
  }

  TEST_METHOD(AMergeTypeRefusesANameWhoseHeightWasNotFilledIn)
  {
    const std::vector<Merge::MapOperation> operations = {
      {Merge::MAP_ROOT, Merge::MapPut{Own(0), MakeValue("k"), MakeValue("v"), {MakeId(3, 2, 5, 4)}}}};
    std::vector<Merge::MapOperation> read;
    Assert::IsTrue(Merge::ReadContent(Written(operations), OwnChange(), OWN_HEIGHT, read) == Merge::ContentFault::None);
    Merge::Map target;
    Assert::IsTrue(target.Apply(read[0]) == Merge::ApplyResult::Refused);
    Assert::IsTrue(Merge::SetHeights(read, {{MakeChange(2, 5), 3}}));
    Assert::IsTrue(target.Apply(read[0]) == Merge::ApplyResult::Applied);
  }

  TEST_METHOD(WhatIsNotOneChangeIsNotWritten)
  {
    Assert::IsTrue(FaultOfWriting({}) == Merge::ContentFault::Malformed);
    // Not numbered from 0, not in order, of two changes, of two heights, and of height 0.
    Assert::IsTrue(FaultOfWriting({{Merge::MAP_ROOT, Merge::CounterAdd{Own(1), 1}}}) == Merge::ContentFault::NotOneChange);
    Assert::IsTrue(FaultOfWriting({{Merge::MAP_ROOT, Merge::CounterAdd{Own(0), 1}}, {Merge::MAP_ROOT, Merge::CounterAdd{Own(2), 1}}}) ==
                   Merge::ContentFault::NotOneChange);
    Assert::IsTrue(FaultOfWriting({{Merge::MAP_ROOT, Merge::CounterAdd{Own(0), 1}},
                                   {Merge::MAP_ROOT, Merge::CounterAdd{{OWN_HEIGHT, MakeChange(8, 8), 1}, 1}}}) ==
                   Merge::ContentFault::NotOneChange);
    Assert::IsTrue(FaultOfWriting({{Merge::MAP_ROOT, Merge::CounterAdd{Own(0), 1}},
                                   {Merge::MAP_ROOT, Merge::CounterAdd{{OWN_HEIGHT + 1, OwnChange(), 1}, 1}}}) ==
                   Merge::ContentFault::NotOneChange);
    Assert::IsTrue(FaultOfWriting({{Merge::MAP_ROOT, Merge::CounterAdd{{0, OwnChange(), 0}, 1}}}) == Merge::ContentFault::NotOneChange);
  }

  TEST_METHOD(WhatAReaderWouldRefuseIsNotWritten)
  {
    // A name of this change that is not an earlier operation, or not at its height; a change named by zeros.
    Assert::IsTrue(FaultOfWriting({{Own(0), Merge::CounterAdd{Own(0), 1}}}) == Merge::ContentFault::Malformed);
    Assert::IsTrue(FaultOfWriting({{Merge::MAP_ROOT, Merge::SetRemove{Own(0), {Own(1)}}}}) == Merge::ContentFault::Malformed);
    Assert::IsTrue(FaultOfWriting({{Merge::MAP_ROOT, Merge::CounterAdd{Own(0), 1}},
                                   {Merge::MAP_ROOT, Merge::SetRemove{Own(1), {{OWN_HEIGHT - 1, OwnChange(), 0}}}}}) ==
                   Merge::ContentFault::Malformed);
    Assert::IsTrue(FaultOfWriting({{Merge::MAP_ROOT, Merge::SetRemove{Own(0), {{3, Merge::ChangeId{}, 1}}}}}) ==
                   Merge::ContentFault::Malformed);
    // A value and a list over their ceilings, and a kind of object there is none of.
    Assert::IsTrue(FaultOfWriting({{Merge::MAP_ROOT, Merge::SetAdd{Own(0), Merge::Value(Merge::VALUE_BYTES_MAX + 1, 0)}}}) ==
                   Merge::ContentFault::Malformed);
    Assert::IsTrue(
      FaultOfWriting(
        {{Merge::MAP_ROOT, Merge::SetRemove{Own(0), std::vector<Merge::OperationId>(Merge::NAMED_OPERATIONS_MAX + 1, MakeId(1, 1))}}}) ==
      Merge::ContentFault::Malformed);
    Assert::IsTrue(FaultOfWriting({{Merge::MAP_ROOT, Merge::MapPut{Own(0), {}, static_cast<Merge::ObjectKind>(6), {}}}}) ==
                   Merge::ContentFault::Malformed);
    Assert::IsTrue(FaultOfWriting({{Merge::MAP_ROOT, Merge::MapPut{Own(0), {}, static_cast<Merge::ObjectKind>(0x101), {}}}}) ==
                   Merge::ContentFault::Malformed);
  }

  TEST_METHOD(ContentOverACeilingIsTooLarge)
  {
    std::vector<Merge::MapOperation> operations;
    operations.reserve(Merge::CONTENT_OPERATIONS_MAX + 1);
    for (std::uint32_t number = 0; number <= Merge::CONTENT_OPERATIONS_MAX; ++number)
    {
      operations.push_back({Merge::MAP_ROOT, Merge::CounterAdd{Own(number), 1}});
    }
    Assert::IsTrue(FaultOfWriting(operations) == Merge::ContentFault::TooLarge);
    operations.pop_back();
    Assert::IsTrue(FaultOfWriting(operations) == Merge::ContentFault::None);

    // Sixty-five values of the greatest size are more bytes than one change may hold.
    operations.clear();
    for (std::uint32_t number = 0; number < 65; ++number)
    {
      operations.push_back({Merge::MAP_ROOT, Merge::SetAdd{Own(number), Merge::Value(Merge::VALUE_BYTES_MAX, 0)}});
    }
    Assert::IsTrue(FaultOfWriting(operations) == Merge::ContentFault::TooLarge);

    const std::vector<std::uint8_t> tooManyBytes(Merge::CONTENT_BYTES_MAX + 1, 0);
    Assert::IsTrue(FaultOfReading(tooManyBytes) == Merge::ContentFault::TooLarge);
  }

  TEST_METHOD(AnotherVersionIsUnsupportedWhateverFollows)
  {
    Assert::IsTrue(FaultOfReading(std::vector<std::uint8_t>{0x02, 0x00}) == Merge::ContentFault::UnsupportedVersion);
    Assert::IsTrue(FaultOfReading(std::vector<std::uint8_t>{0x00, 0x00, 0xFF, 0xFF}) == Merge::ContentFault::UnsupportedVersion);
    Assert::IsTrue(FaultOfReading(std::vector<std::uint8_t>{0x01, 0x01, 0x01}) == Merge::ContentFault::UnsupportedVersion);
    Assert::IsTrue(FaultOfReading(std::vector<std::uint8_t>{0x01}) == Merge::ContentFault::Malformed);
    Assert::IsTrue(FaultOfReading(std::vector<std::uint8_t>{}) == Merge::ContentFault::Malformed);
  }

  TEST_METHOD(ContentCutShortAnywhereOrWithAByteMoreIsRefused)
  {
    const std::vector<std::uint8_t> bytes = Written(EveryForm());
    for (std::size_t byteCount = 0; byteCount < bytes.size(); ++byteCount)
    {
      Assert::IsTrue(FaultOfReading(std::span(bytes).first(byteCount)) == Merge::ContentFault::Malformed);
    }
    std::vector<std::uint8_t> longer = bytes;
    longer.push_back(0);
    Assert::IsTrue(FaultOfReading(longer) == Merge::ContentFault::Malformed);
  }

  TEST_METHOD(ANumberThatNamesNoFormIsRefused)
  {
    const std::vector<std::uint8_t> zeroOperations = {0x01, 0x00, 0x00, 0x00, 0x00, 0x00};
    Assert::IsTrue(FaultOfReading(zeroOperations) == Merge::ContentFault::Malformed);
    // More operations than the bytes left could hold: refused before anything is reserved for them.
    const std::vector<std::uint8_t> countWithoutBytes = {0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x01, 0, 0, 0, 0, 0, 0, 0, 0};
    Assert::IsTrue(FaultOfReading(countWithoutBytes) == Merge::ContentFault::Malformed);

    // An object that is neither the object itself nor a nested one, and an operation of no kind.
    Assert::IsTrue(FaultOfReading(OneOperation({0x00, 0x01, 0, 0, 0, 0, 0, 0, 0, 0})) == Merge::ContentFault::Malformed);
    Assert::IsTrue(FaultOfReading(OneOperation({0x03, 0x01, 0, 0, 0, 0, 0, 0, 0, 0})) == Merge::ContentFault::Malformed);
    Assert::IsTrue(FaultOfReading(OneOperation({0x01, 0x00, 0, 0, 0, 0, 0, 0, 0, 0})) == Merge::ContentFault::Malformed);
    Assert::IsTrue(FaultOfReading(OneOperation({0x01, 0x08, 0, 0, 0, 0, 0, 0, 0, 0})) == Merge::ContentFault::Malformed);
    // A put of no form, and of an object of no kind. Key "k", then the form.
    Assert::IsTrue(FaultOfReading(OneOperation({0x01, 0x05, 1, 0, 0, 0, 0x6B, 0x00, 0, 0, 0, 0})) == Merge::ContentFault::Malformed);
    Assert::IsTrue(FaultOfReading(OneOperation({0x01, 0x05, 1, 0, 0, 0, 0x6B, 0x04, 0, 0, 0, 0})) == Merge::ContentFault::Malformed);
    Assert::IsTrue(FaultOfReading(OneOperation({0x01, 0x05, 1, 0, 0, 0, 0x6B, 0x03, 0x00, 0, 0, 0, 0})) == Merge::ContentFault::Malformed);
    Assert::IsTrue(FaultOfReading(OneOperation({0x01, 0x05, 1, 0, 0, 0, 0x6B, 0x03, 0x06, 0, 0, 0, 0})) == Merge::ContentFault::Malformed);
    Assert::IsTrue(FaultOfReading(OneOperation({0x01, 0x05, 1, 0, 0, 0, 0x6B, 0x03, 0x05, 0, 0, 0, 0})) == Merge::ContentFault::None);
    // An insertion at no place.
    Assert::IsTrue(FaultOfReading(OneOperation({0x01, 0x06, 0x00, 0, 0, 0, 0})) == Merge::ContentFault::Malformed);
    Assert::IsTrue(FaultOfReading(OneOperation({0x01, 0x06, 0x03, 0, 0, 0, 0})) == Merge::ContentFault::Malformed);
    Assert::IsTrue(FaultOfReading(OneOperation({0x01, 0x06, 0x01, 0, 0, 0, 0})) == Merge::ContentFault::None);
  }

  TEST_METHOD(ANameHasOneSpelling)
  {
    // A set's remove of one add, named in each way a name must not be.
    const auto removeOf = [](std::vector<std::uint8_t> _name)
    {
      std::vector<std::uint8_t> operation = {0x01, 0x04, 0x01, 0x00, 0x00, 0x00};
      operation.insert(operation.end(), _name.begin(), _name.end());
      return OneOperation(operation);
    };
    const auto nameOfChange = [](const Merge::ChangeId& _change)
    {
      std::vector<std::uint8_t> name = {0x02};
      name.insert(name.end(), _change.begin(), _change.end());
      name.insert(name.end(), {0x00, 0x00, 0x00, 0x00});
      return name;
    };
    // Of this change, but not an earlier operation: this is operation 0.
    Assert::IsTrue(FaultOfReading(removeOf({0x01, 0x00, 0x00, 0x00, 0x00})) == Merge::ContentFault::Malformed);
    // Of no form.
    Assert::IsTrue(FaultOfReading(removeOf({0x00, 0x00, 0x00, 0x00, 0x00})) == Merge::ContentFault::Malformed);
    Assert::IsTrue(FaultOfReading(removeOf({0x03, 0x00, 0x00, 0x00, 0x00})) == Merge::ContentFault::Malformed);
    // Of another change that is named by zeros, or that is this change after all.
    Assert::IsTrue(FaultOfReading(removeOf(nameOfChange(Merge::ChangeId{}))) == Merge::ContentFault::Malformed);
    Assert::IsTrue(FaultOfReading(removeOf(nameOfChange(OwnChange()))) == Merge::ContentFault::Malformed);
    Assert::IsTrue(FaultOfReading(removeOf(nameOfChange(MakeChange(2, 2)))) == Merge::ContentFault::None);
    // A list of more names than one operation may carry, and a value longer than a value may be.
    Assert::IsTrue(FaultOfReading(OneOperation({0x01, 0x04, 0x01, 0x10, 0x00, 0x00})) == Merge::ContentFault::Malformed);
    Assert::IsTrue(FaultOfReading(OneOperation({0x01, 0x03, 0x01, 0x00, 0x01, 0x00})) == Merge::ContentFault::Malformed);
  }

  TEST_METHOD(EveryByteChangedIsRefusedOrIsOtherContentInItsOneSpelling)
  {
    // What a fuzz target asks, on the inputs one byte away from good content: whatever is read is written back as
    // exactly the bytes it was read from, so no two spellings read as one content.
    const std::vector<std::uint8_t> bytes = Written(EveryForm());
    std::size_t readCount = 0;
    for (std::size_t position = 0; position < bytes.size(); ++position)
    {
      for (const std::uint8_t difference :
           {std::uint8_t{0x01}, std::uint8_t{0x02}, std::uint8_t{0x03}, std::uint8_t{0x80}, std::uint8_t{0xFF}})
      {
        std::vector<std::uint8_t> changed = bytes;
        changed[position] = static_cast<std::uint8_t>(changed[position] ^ difference);
        std::vector<Merge::MapOperation> read;
        if (Merge::ReadContent(changed, OwnChange(), OWN_HEIGHT, read) != Merge::ContentFault::None)
        {
          continue;
        }
        ++readCount;
        Assert::IsFalse(IsSame(read, EveryForm()));
        Assert::IsTrue(Written(read) == changed);
      }
    }
    Assert::IsTrue(readCount > 100);
  }

  TEST_METHOD(ContentWrittenOnOneDeviceGivesTheSameMapOnAnother)
  {
    // The first change makes a counter and a sequence, the second adds to them and names the first.
    const Merge::ChangeId standIn{};
    const std::vector<Merge::MapOperation> first = {
      {Merge::MAP_ROOT, Merge::MapPut{{1, standIn, 0}, MakeValue("count"), Merge::ObjectKind::Counter, {}}},
      {{1, standIn, 0}, Merge::CounterAdd{{1, standIn, 1}, 5}},
      {Merge::MAP_ROOT, Merge::MapPut{{1, standIn, 2}, MakeValue("text"), Merge::ObjectKind::Sequence, {}}},
      {{1, standIn, 2}, Merge::SequenceInsert{{1, standIn, 3}, Merge::SEQUENCE_START, MakeValue("a")}},
    };
    const Merge::ChangeId firstChange = MakeChange(1, 1);
    const std::vector<Merge::MapOperation> second = {
      {{1, firstChange, 0}, Merge::CounterAdd{{2, standIn, 0}, -2}},
      {{1, firstChange, 2}, Merge::SequenceInsert{{2, standIn, 1}, {1, firstChange, 3}, MakeValue("b")}},
    };
    const Merge::ChangeId secondChange = MakeChange(2, 1);

    Merge::Map target;
    std::vector<Merge::MapOperation> read;
    // The second change arrives first: its operations wait for their objects.
    Assert::IsTrue(Merge::ReadContent(Written(second), secondChange, 2, read) == Merge::ContentFault::None);
    Assert::IsTrue(Merge::ChangesWithoutHeight(read) == std::vector<Merge::ChangeId>{firstChange});
    Assert::IsTrue(Merge::SetHeights(read, {{firstChange, 1}}));
    for (const Merge::MapOperation& operation : read)
    {
      Assert::IsTrue(target.Apply(operation) == Merge::ApplyResult::Waiting);
    }
    Assert::IsTrue(Merge::ReadContent(Written(first), firstChange, 1, read) == Merge::ContentFault::None);
    Assert::IsTrue(Merge::ChangesWithoutHeight(read).empty());
    for (const Merge::MapOperation& operation : read)
    {
      Assert::IsTrue(target.Apply(operation) == Merge::ApplyResult::Applied);
    }

    const Merge::HeldChanges nothingHeld;
    Assert::AreEqual<std::int64_t>(3, target.FindCounter({1, firstChange, 0}, nothingHeld)->Value(nothingHeld));
    const std::vector<Merge::SequenceElement> text = target.FindSequence({1, firstChange, 2}, nothingHeld)->Elements(nothingHeld);
    Assert::AreEqual<std::size_t>(2u, text.size());
    Assert::IsTrue(text[0].value[0] == 'a' && text[1].value[0] == 'b');
  }
};

} // namespace Neuron::MergeTests
