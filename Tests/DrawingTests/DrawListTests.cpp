// Tests/DrawingTests/DrawListTests.cpp
//
// The bytes of a list, and each rule that a list can break.
#include "pch.h"
#include "Drawing/DrawList.h"
#include "Tests/DrawingTests/Lists.h"
#include "Tests/DrawingTests/Samples.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::DrawingTests
{
namespace
{

using Drawing::Command;
using Drawing::DrawList;
using Drawing::EndItem;
using Drawing::ItemState;
using Drawing::ListFault;
using Drawing::Role;

constexpr std::array SAMPLES{SAMPLE_NOTHING, SAMPLE_EVERYTHING, SAMPLE_EMPTY_FIELD};

[[nodiscard]] ListFault FaultOf(std::vector<Command> _commands)
{
  const auto list = DrawList::Make(std::move(_commands));
  return list ? ListFault::None : list.error();
}

[[nodiscard]] ListFault FaultOf(std::span<const std::uint8_t> _bytes)
{
  const auto list = DrawList::Read(_bytes);
  return list ? ListFault::None : list.error();
}

[[nodiscard]] ListFault FaultInside(Command _command)
{
  return FaultOf(InOneItem({std::move(_command)}));
}

/// The fault of an item by itself.
[[nodiscard]] ListFault FaultOfItem(const Drawing::BeginItem& _item)
{
  return FaultOf(std::vector<Command>{_item, EndItem{}});
}

void AreSame(ListFault _expected, ListFault _actual)
{
  Assert::AreEqual(static_cast<std::uint32_t>(_expected), static_cast<std::uint32_t>(_actual));
}

void Overwrite(std::vector<std::uint8_t>& _bytes, std::size_t _offsetBytes, std::uint32_t _value)
{
  for (std::size_t index = 0; index < 4; ++index)
  {
    _bytes[_offsetBytes + index] = static_cast<std::uint8_t>(_value >> (8 * index));
  }
}

} // namespace

TEST_CLASS(DrawListTests)
{
public:
  TEST_METHOD(AListIsWrittenAsTheOtherWriterWritesIt)
  {
    const DrawList list = ListOf(Everything());
    Assert::IsTrue(list.Write() == FromHex(SAMPLE_EVERYTHING));
    Assert::IsTrue(ListOf({}).Write() == FromHex(SAMPLE_NOTHING));
  }

  TEST_METHOD(EverySampleIsReadAndWrittenBack)
  {
    for (const std::string_view hex : SAMPLES)
    {
      const std::vector<std::uint8_t> bytes = FromHex(hex);
      const auto list = DrawList::Read(bytes);
      Assert::IsTrue(list.has_value());
      Assert::IsTrue(list->Write() == bytes);
    }
    Assert::IsTrue(Need(DrawList::Read(FromHex(SAMPLE_EVERYTHING))) == ListOf(Everything()));
  }

  TEST_METHOD(AListThatIsCutShortIsRefused)
  {
    const std::vector<std::uint8_t> bytes = FromHex(SAMPLE_EVERYTHING);
    for (std::size_t sizeBytes = 0; sizeBytes < bytes.size(); ++sizeBytes)
    {
      // Between two commands the cut is an item that does not end, and anywhere else a command that is not whole.
      const ListFault fault = FaultOf(std::span(bytes).first(sizeBytes));
      const bool isEmptyList = sizeBytes == 4;
      Assert::IsTrue(isEmptyList ? fault == ListFault::None : fault == ListFault::Truncated || fault == ListFault::BadNesting);
    }
  }

  TEST_METHOD(AnotherVersionIsRefusedBeforeAnythingElse)
  {
    std::vector<std::uint8_t> bytes = FromHex(SAMPLE_EVERYTHING);
    Overwrite(bytes, 0, 2);
    AreSame(ListFault::UnsupportedVersion, FaultOf(bytes));
    Overwrite(bytes, 4, 99);
    AreSame(ListFault::UnsupportedVersion, FaultOf(bytes));
  }

  TEST_METHOD(ACommandThatIsNotListedIsRefused)
  {
    for (const std::uint32_t number : {0u, 8u, 0xFFFFFFFFu})
    {
      std::vector<std::uint8_t> bytes = FromHex(SAMPLE_NOTHING);
      bytes.resize(8);
      Overwrite(bytes, 4, number);
      AreSame(ListFault::UnknownNumber, FaultOf(bytes));
    }
  }

  TEST_METHOD(AListThatIsTooLongIsRefusedUnread)
  {
    const std::vector<std::uint8_t> bytes(Drawing::LIST_BYTES_MAX + 1);
    AreSame(ListFault::TooLarge, FaultOf(bytes));
    AreSame(ListFault::TooLarge, FaultInside(Text({Run(std::string(Drawing::LIST_BYTES_MAX, 'e'))}, 100)));
  }

  TEST_METHOD(ACountThatIsNotBackedByBytesIsRefused)
  {
    // The last run count of the sample's empty field: 28 bytes of style, 4 of text length and 4 of the end after it.
    std::vector<std::uint8_t> bytes = FromHex(SAMPLE_EMPTY_FIELD);
    Overwrite(bytes, bytes.size() - 36, 0xFFFFFFFFu);
    Assert::IsTrue(FaultOf(bytes) != ListFault::None);
    // And a text that says it is as long as a number can be.
    bytes = FromHex(SAMPLE_EMPTY_FIELD);
    Overwrite(bytes, bytes.size() - 8, 0xFFFFFFFFu);
    AreSame(ListFault::Truncated, FaultOf(bytes));
  }

  TEST_METHOD(WhatFillsUpIsZero)
  {
    std::vector<std::uint8_t> bytes = ListOf({Item(1, Role::Button, Box(0, 0, 1, 1), 0, "H"), EndItem{}}).Write();
    bytes[bytes.size() - 5] = 1;
    AreSame(ListFault::BadPadding, FaultOf(bytes));
  }

  TEST_METHOD(ItemsBeginAndEndInPairs)
  {
    const Command item = Item(1, Role::Group, Box(0, 0, 9, 9));
    AreSame(ListFault::BadNesting, FaultOf(std::vector<Command>{item}));
    AreSame(ListFault::BadNesting, FaultOf(std::vector<Command>{EndItem{}}));
    AreSame(ListFault::BadNesting, FaultOf(std::vector<Command>{item, EndItem{}, EndItem{}}));
    AreSame(ListFault::BadNesting, FaultOf(std::vector<Command>{Fill(Box(0, 0, 9, 9), INK)}));
    AreSame(ListFault::BadNesting, FaultOf(std::vector<Command>{item, EndItem{}, Fill(Box(0, 0, 9, 9), INK)}));
  }

  TEST_METHOD(ItemsAreAsDeepAsTheyMayBeAndNoDeeper)
  {
    const auto nested = [](std::uint32_t _depth)
    {
      std::vector<Command> commands;
      for (std::uint32_t id = 1; id <= _depth; ++id)
      {
        commands.emplace_back(Item(id, Role::Group, Box(0, 0, 9, 9)));
      }
      commands.resize(std::size_t{2} * _depth, EndItem{});
      return commands;
    };
    AreSame(ListFault::None, FaultOf(nested(Drawing::ITEM_DEPTH_MAX)));
    AreSame(ListFault::BadNesting, FaultOf(nested(Drawing::ITEM_DEPTH_MAX + 1)));
  }

  TEST_METHOD(ThereAreAsManyItemsAndCommandsAsThereMayBe)
  {
    std::vector<Command> commands;
    for (std::uint32_t id = 1; id <= Drawing::ITEM_COUNT_MAX; ++id)
    {
      commands.emplace_back(Item(id, Role::None, Box(0, 0, 9, 9)));
      commands.emplace_back(EndItem{});
    }
    AreSame(ListFault::None, FaultOf(commands));
    commands.emplace_back(Item(Drawing::ITEM_COUNT_MAX + 1, Role::None, Box(0, 0, 9, 9)));
    commands.emplace_back(EndItem{});
    AreSame(ListFault::CountOutOfRange, FaultOf(commands));

    // Commands that are too many are refused where the first of them is met. Ends are the shortest there are.
    std::vector<std::uint8_t> bytes(4 + 4 * (Drawing::COMMAND_COUNT_MAX + 1));
    Overwrite(bytes, 0, Drawing::DRAW_LIST_VERSION);
    for (std::size_t offsetBytes = 4; offsetBytes < bytes.size(); offsetBytes += 4)
    {
      Overwrite(bytes, offsetBytes, 2);
    }
    AreSame(ListFault::CountOutOfRange, FaultOf(bytes));
  }

  TEST_METHOD(AnItemHasANumberOfItsOwn)
  {
    AreSame(ListFault::BadItem, FaultOfItem(Item(0, Role::Group, Box(0, 0, 9, 9))));
    const Command item = Item(7, Role::Group, Box(0, 0, 9, 9));
    AreSame(ListFault::BadItem, FaultOf(std::vector<Command>{item, EndItem{}, item, EndItem{}}));
  }

  TEST_METHOD(ALabelIsAnotherItemOfTheList)
  {
    Drawing::BeginItem field = Item(1, Role::TextField, Box(0, 0, 9, 9));
    field.description.labeledBy = 2;
    AreSame(ListFault::BadItem, FaultOfItem(field));
    AreSame(ListFault::None, FaultOf(std::vector<Command>{field, EndItem{}, Item(2, Role::Text, Box(0, 0, 9, 9)), EndItem{}}));
    field.description.labeledBy = 1;
    AreSame(ListFault::BadItem, FaultOfItem(field));
  }

  TEST_METHOD(StatesThatCanNotBothBeSoAreRefused)
  {
    const auto withStates = [](std::uint32_t _states) { return FaultOfItem(Item(1, Role::CheckBox, Box(0, 0, 9, 9), _states)); };
    AreSame(ListFault::Contradiction, withStates(ItemState::CHECKED | ItemState::PARTLY_CHECKED));
    AreSame(ListFault::Contradiction, withStates(ItemState::EXPANDED | ItemState::COLLAPSED));
    AreSame(ListFault::Contradiction, withStates(ItemState::FOCUSED));
    AreSame(ListFault::None, withStates(ItemState::FOCUSED | ItemState::FOCUSABLE));
    AreSame(ListFault::UnknownNumber, withStates(ItemState::ALL + 1));
    const Command first = Item(1, Role::Button, Box(0, 0, 9, 9), ItemState::FOCUSED | ItemState::FOCUSABLE);
    const Command second = Item(2, Role::Button, Box(0, 0, 9, 9), ItemState::FOCUSED | ItemState::FOCUSABLE);
    AreSame(ListFault::Contradiction, FaultOf(std::vector<Command>{first, EndItem{}, second, EndItem{}}));
  }

  TEST_METHOD(WhatIsTypedInSecretIsNotToldInWords)
  {
    Drawing::BeginItem field = Item(1, Role::TextField, Box(0, 0, 9, 9), ItemState::SECRET, "Passphrase");
    AreSame(ListFault::None, FaultOfItem(field));
    field.description.value = "hello";
    AreSame(ListFault::Contradiction, FaultOfItem(field));
    // Nor by an item inside it.
    Drawing::BeginItem inside = Item(2, Role::Text, Box(0, 0, 9, 9));
    inside.description.value = "hello";
    AreSame(ListFault::None, FaultOfItem(inside));
    const Command secret = Item(1, Role::TextField, Box(0, 0, 9, 9), ItemState::SECRET, "Passphrase");
    AreSame(ListFault::Contradiction, FaultOf(std::vector<Command>{secret, inside, EndItem{}, EndItem{}}));
    AreSame(ListFault::None, FaultOf(std::vector<Command>{secret, EndItem{}, inside, EndItem{}}));
  }

  TEST_METHOD(ADescriptionAgreesWithItself)
  {
    Drawing::BeginItem item = Item(1, Role::Slider, Box(0, 0, 9, 9));
    item.description.range = Drawing::Range{.minimum = 0, .maximum = 10, .value = 11};
    AreSame(ListFault::Contradiction, FaultOfItem(item));
    item.description.range = Drawing::Range{.minimum = 10, .maximum = 0, .value = 5};
    AreSame(ListFault::Contradiction, FaultOfItem(item));
    item.description.range.reset();
    item.description.position = 4;
    AreSame(ListFault::None, FaultOfItem(item));
    item.description.setSize = 3;
    AreSame(ListFault::Contradiction, FaultOfItem(item));
  }

  TEST_METHOD(ACoordinateIsWithinReachAlsoWithTheItemsAroundIt)
  {
    constexpr std::int32_t MAX = Drawing::COORDINATE_STEPS_MAX;
    AreSame(ListFault::None,
            FaultInside(Drawing::FillRectangle{.box = {.x = -MAX, .y = 0, .width = MAX, .height = MAX}, .radiusSteps = 0, .color = INK}));
    AreSame(ListFault::CoordinateOutOfRange,
            FaultInside(Drawing::FillRectangle{.box = {.x = MAX + 1, .y = 0, .width = 0, .height = 0}, .radiusSteps = 0, .color = INK}));
    AreSame(ListFault::CoordinateOutOfRange,
            FaultInside(Drawing::FillRectangle{.box = {.x = 1, .y = 0, .width = MAX, .height = 0}, .radiusSteps = 0, .color = INK}));
    AreSame(ListFault::SizeOutOfRange,
            FaultInside(Drawing::FillRectangle{.box = {.x = 0, .y = 0, .width = -1, .height = 0}, .radiusSteps = 0, .color = INK}));
    const Command distant = Item(1, Role::Group, {.x = MAX, .y = 0, .width = 0, .height = 0});
    const Command further = Item(2, Role::Group, {.x = 1, .y = 0, .width = 0, .height = 0});
    AreSame(ListFault::CoordinateOutOfRange, FaultOf(std::vector<Command>{distant, further, EndItem{}, EndItem{}}));
  }

  TEST_METHOD(WhatIsDrawnHasASizeThatIsAllowed)
  {
    AreSame(ListFault::SizeOutOfRange, FaultInside(Drawing::FillRectangle{.box = Box(0, 0, 9, 9), .radiusSteps = -1, .color = INK}));
    AreSame(ListFault::SizeOutOfRange,
            FaultInside(Drawing::DrawBorder{.box = Box(0, 0, 9, 9), .radiusSteps = 0, .widthSteps = 0, .color = INK}));
    AreSame(ListFault::SizeOutOfRange, FaultInside(Drawing::StrokePath{
                                         .widthSteps = Drawing::STROKE_WIDTH_STEPS_MAX + 1, .color = INK, .path = {Drawing::Contour{}}}));
    AreSame(ListFault::SizeOutOfRange, FaultInside(Text({Run("H", 0)}, 10)));
    AreSame(ListFault::SizeOutOfRange, FaultInside(Text({Run("H", 1025)}, 10)));
    AreSame(ListFault::SizeOutOfRange, FaultInside(Text({Run("H", 10, INK, 0)}, 10)));
    AreSame(ListFault::SizeOutOfRange, FaultInside(Text({Run("H", 10, INK, 1001)}, 10)));
  }

  TEST_METHOD(APathHasSomethingInItAndIsNotTooLong)
  {
    AreSame(ListFault::CountOutOfRange, FaultInside(Drawing::FillPath{.color = INK, .path = {}}));
    Drawing::Contour contour{.start = {}, .isClosed = true, .segments = {}};
    contour.segments.resize(Drawing::PATH_SEGMENT_COUNT_MAX - 1);
    AreSame(ListFault::None, FaultInside(Drawing::FillPath{.color = INK, .path = {contour}}));
    // All the paths of a list count together.
    AreSame(ListFault::CountOutOfRange,
            FaultOf(InOneItem({Drawing::FillPath{.color = INK, .path = {contour}},
                               Drawing::StrokePath{.widthSteps = 64, .color = INK, .path = {Drawing::Contour{}}}})));
  }

  TEST_METHOD(APathHasOneSpelling)
  {
    AreSame(ListFault::Contradiction,
            FaultInside(Drawing::FillPath{.color = INK, .path = {{.start = {}, .isClosed = false, .segments = {LineTo(1, 1)}}}}));
    Drawing::Segment line = LineTo(1, 1);
    line.first = PointAt(1, 0);
    AreSame(ListFault::Contradiction,
            FaultInside(Drawing::FillPath{.color = INK, .path = {{.start = {}, .isClosed = true, .segments = {line}}}}));
  }

  TEST_METHOD(TextIsUtf8)
  {
    // A lone continuation, a cut code point, a long form of '/', a surrogate, and a number past the last code point.
    for (const char* const bad : {"\x80", "H\xE2\x80", "\xC0\xAF", "\xED\xA0\x80", "\xF4\x90\x80\x80", "\xFF"})
    {
      AreSame(ListFault::BadText, FaultInside(Text({Run(bad)}, 10)));
      AreSame(ListFault::BadText, FaultOfItem(Item(1, Role::Button, Box(0, 0, 9, 9), 0, bad)));
    }
    AreSame(ListFault::None, FaultInside(Text({Run("H\xC3\xA9\xE2\x80\xA6\xF0\x9F\x98\x80")}, 10)));
  }

  TEST_METHOD(ARunIsEmptyOnlyWhenItIsTheOnlyOne)
  {
    AreSame(ListFault::CountOutOfRange, FaultInside(Text({}, 10)));
    AreSame(ListFault::None, FaultInside(Text({Run("")}, 10)));
    AreSame(ListFault::CountOutOfRange, FaultInside(Text({Run("H"), Run("")}, 10)));
  }

  TEST_METHOD(ASelectionIsBetweenTwoCodePoints)
  {
    const auto withSelection = [](std::uint32_t _anchor, std::uint32_t _caret)
    {
      Drawing::TextBlock text = Text({Run("H\xC3\xA9"), Run("ll")}, 10);
      text.selection = Drawing::TextSelection{.anchorBytes = _anchor, .caretBytes = _caret, .background = INK, .caretColor = INK};
      return FaultInside(text);
    };
    AreSame(ListFault::None, withSelection(0, 5));
    AreSame(ListFault::None, withSelection(4, 3));
    AreSame(ListFault::BadText, withSelection(2, 5));
    AreSame(ListFault::BadText, withSelection(0, 6));
    AreSame(ListFault::BadText, withSelection(0, 0xFFFFFFFFu));
  }
};

} // namespace Neuron::DrawingTests
