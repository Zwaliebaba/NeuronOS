// Tests/DrawingTests/SceneTests.cpp
//
// Tracing a point back to what is there, the share of work a list gets, and the scene told in words.
#include "pch.h"
#include "Drawing/Outline.h"
#include "Drawing/Scene.h"
#include "Tests/DrawingTests/Lists.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::DrawingTests
{
namespace
{

using Drawing::Command;
using Drawing::EndItem;
using Drawing::ItemState;
using Drawing::Role;
using Drawing::Scene;
using Drawing::SceneFault;

constexpr Drawing::PixelRectangle SCREEN{.left = 0, .top = 0, .right = 200, .bottom = 200};

/// Where a list goes in most of these tests.
constexpr Drawing::Placement ON_SCREEN{.dotsPerInch = 96, .origin = {}, .clip = SCREEN};

/// A scene keeps a pointer to its fonts, so the two are kept together.
struct TestScene
{
  explicit TestScene(std::vector<Command> _commands, const Drawing::Placement& _placement = ON_SCREEN)
    : fonts(TestFonts()),
      scene(Need(Scene::Make(ListOf(std::move(_commands)), fonts, _placement)))
  {
  }

  /// The id of the item at a point, or 0.
  [[nodiscard]] std::uint32_t IdAt(std::int32_t _x, std::int32_t _y) const
  {
    const auto hit = scene.ItemAt({.x = _x, .y = _y});
    return hit ? hit->itemId : 0;
  }

  /// The place in the text at a point that is in one.
  [[nodiscard]] Drawing::Hit::TextPlace TextAt(std::int32_t _x, std::int32_t _y) const
  {
    return Need(Need(scene.ItemAt({.x = _x, .y = _y})).place);
  }

  Drawing::FontSet fonts;
  Scene scene;
};

[[nodiscard]] SceneFault FaultOf(std::vector<Command> _commands, const Drawing::Placement& _placement = ON_SCREEN)
{
  const Drawing::FontSet fonts = TestFonts();
  const auto scene = Scene::Make(ListOf(std::move(_commands)), fonts, _placement);
  return scene ? SceneFault::None : scene.error();
}

} // namespace

TEST_CLASS(SceneTests)
{
public:
  TEST_METHOD(APointIsTracedToTheItemInFront)
  {
    const TestScene test({Item(1, Role::Window, Box(0, 0, 100, 100)), Item(2, Role::Button, Box(10, 10, 20, 20)), EndItem{},
                          Item(3, Role::Button, Box(20, 20, 20, 20)), Item(4, Role::Image, Box(5, 5, 5, 5)), EndItem{}, EndItem{},
                          EndItem{}});
    Assert::AreEqual(1u, test.IdAt(5, 5));
    Assert::AreEqual(2u, test.IdAt(10, 10));
    // Where both are, the one that is drawn later. A box ends before its far edge.
    Assert::AreEqual(3u, test.IdAt(20, 20));
    Assert::AreEqual(4u, test.IdAt(25, 25));
    Assert::AreEqual(3u, test.IdAt(30, 30));
    Assert::AreEqual(1u, test.IdAt(40, 40));
    Assert::AreEqual(0u, test.IdAt(100, 100));
    Assert::AreEqual(0u, test.IdAt(-1, 5));
  }

  TEST_METHOD(WhatIsClippedAwayIsNotFound)
  {
    Drawing::BeginItem list = Item(1, Role::List, Box(10, 10, 20, 20), ItemState::CLIPS);
    list.scroll = PointAt(0, 30);
    const TestScene test(
      {list, Item(2, Role::ListItem, Box(0, 0, 20, 20)), EndItem{}, Item(3, Role::ListItem, Box(0, 35, 20, 20)), EndItem{}, EndItem{}});
    Assert::AreEqual(0u, test.IdAt(15, 5));
    Assert::AreEqual(1u, test.IdAt(15, 14));
    Assert::AreEqual(3u, test.IdAt(15, 15));
    Assert::AreEqual(0u, test.IdAt(15, 32));
  }

  TEST_METHOD(AnItemCanLetThePointerThrough)
  {
    const TestScene test({Item(1, Role::Window, Box(0, 0, 100, 100)), EndItem{},
                          Item(2, Role::None, Box(0, 0, 100, 100), ItemState::LETS_POINTER_THROUGH),
                          Item(3, Role::Status, Box(80, 80, 20, 20)), EndItem{}, EndItem{}});
    Assert::AreEqual(1u, test.IdAt(10, 10));
    Assert::AreEqual(3u, test.IdAt(90, 90));
  }

  TEST_METHOD(APointInTextIsTracedToTheLetter)
  {
    // Two texts in one item: a line is 11 units high, and an H 7 wide.
    const TestScene test({Item(1, Role::TextField, Box(10, 10, 60, 60)), Text({Run("HHH")}, 50),
                          Text({Run("oh"), Run("HHH")}, 50, Drawing::TextWrap::None, PointAt(0, 20)), EndItem{}});
    Assert::AreEqual(0u, test.TextAt(18, 15).text);
    Assert::AreEqual(1u, test.TextAt(18, 15).offsetBytes);
    Assert::AreEqual(1u, test.TextAt(28, 35).text);
    Assert::AreEqual(3u, test.TextAt(28, 35).offsetBytes);
    // A pointer that was dragged out of the item still selects.
    Assert::AreEqual(5u, Need(test.scene.TextOffsetAt(0, 1, {.x = 199, .y = 199})));
    Assert::AreEqual(0u, Need(test.scene.TextOffsetAt(0, 1, {.x = -50, .y = 0})));
    Assert::IsFalse(test.scene.TextOffsetAt(0, 2, {}).has_value());
    Assert::IsFalse(test.scene.TextOffsetAt(9, 0, {}).has_value());
  }

  TEST_METHOD(APointIsTracedToTheTextThatIsNearest)
  {
    const TestScene test({Item(1, Role::Group, Box(0, 0, 200, 60)), Text({Run("HHH")}, 50),
                          Text({Run("HHH")}, 50, Drawing::TextWrap::None, PointAt(100, 0)), EndItem{}});
    Assert::AreEqual(1u, test.TextAt(109, 5).text);
    Assert::AreEqual(1u, test.TextAt(109, 5).offsetBytes);
    // Between the two, and under them: the first ends at 21 and the second begins at 100.
    Assert::AreEqual(0u, test.TextAt(58, 5).text);
    Assert::AreEqual(1u, test.TextAt(64, 5).text);
    Assert::AreEqual(1u, test.TextAt(110, 50).text);
    Assert::AreEqual(0u, test.TextAt(10, 50).text);
  }

  TEST_METHOD(APointIsTracedAtAnyResolutionAndPlace)
  {
    const TestScene test({Item(1, Role::Button, Box(10, 10, 10, 10)), Text({Run("HH")}, 50), EndItem{}},
                         {.dotsPerInch = 192, .origin = {.x = 50, .y = 60}, .clip = SCREEN});
    Assert::AreEqual(0u, test.IdAt(69, 80));
    Assert::AreEqual(1u, test.IdAt(70, 80));
    Assert::AreEqual(1u, test.IdAt(89, 99));
    Assert::AreEqual(0u, test.IdAt(90, 99));
    Assert::AreEqual(1u, test.TextAt(86, 85).offsetBytes);
  }

  TEST_METHOD(APlacementThatIsNotAllowedIsRefused)
  {
    const auto withPlacement = [](const Drawing::Placement& _placement) { return FaultOf({}, _placement); };
    Assert::IsTrue(withPlacement({.dotsPerInch = 96, .origin = {}, .clip = SCREEN}) == SceneFault::None);
    Assert::IsTrue(withPlacement({.dotsPerInch = 0, .origin = {}, .clip = SCREEN}) == SceneFault::BadPlacement);
    Assert::IsTrue(withPlacement({.dotsPerInch = 481, .origin = {}, .clip = SCREEN}) == SceneFault::BadPlacement);
    Assert::IsTrue(withPlacement({.dotsPerInch = 96, .origin = {.x = -20000, .y = 0}, .clip = SCREEN}) == SceneFault::BadPlacement);
    Assert::IsTrue(withPlacement({.dotsPerInch = 96, .origin = {}, .clip = {.left = -1, .top = 0, .right = 9, .bottom = 9}}) ==
                   SceneFault::BadPlacement);
    Assert::IsTrue(withPlacement({.dotsPerInch = 96, .origin = {}, .clip = {.left = 0, .top = 0, .right = 20000, .bottom = 9}}) ==
                   SceneFault::BadPlacement);
  }

  TEST_METHOD(AListThatAsksForMoreThanItsShareIsRefused)
  {
    // 200 by 200 pixels and what a list always gets are 17.1 million, and each of these takes 40,064.
    const auto covering = [](std::size_t _count)
    { return FaultOf(InOneItem(std::vector<Command>(_count, Fill(Box(0, 0, 200, 200), RED_GLASS)))); };
    Assert::IsTrue(covering(420) == SceneFault::None);
    Assert::IsTrue(covering(430) == SceneFault::TooMuchWork);
    // What is outside the clip costs next to nothing.
    Assert::IsTrue(FaultOf(InOneItem(std::vector<Command>(10000, Fill(Box(300, 0, 200, 200), RED_GLASS)))) == SceneFault::None);
  }

  TEST_METHOD(WhatGoesWithLettersCountsAsWork)
  {
    // Every space is on a line of a step high, and has a bar under it that is as wide and high as its size asks.
    std::string spaces;
    for (int count = 0; count < 5000; ++count)
    {
      spaces += " \n";
    }
    Drawing::TextRun run = Run(spaces, 1000);
    const auto drawn = [&run]
    {
      Drawing::TextBlock text = Text({run}, 0);
      text.lineHeightSteps = 1;
      return FaultOf(InOneItem({text}));
    };
    Assert::IsTrue(drawn() == SceneFault::None);
    run.style.decorations = Drawing::TextStyle::STRUCK_THROUGH;
    Assert::IsTrue(drawn() == SceneFault::TooMuchWork);
  }

  TEST_METHOD(ACaretCountsAsWork)
  {
    Drawing::TextBlock text = Text({Run("")}, 0);
    text.lineHeightSteps = Drawing::LINE_HEIGHT_STEPS_MAX;
    text.selection = Drawing::TextSelection{.anchorBytes = 0, .caretBytes = 0, .background = {}, .caretColor = {}};
    const auto workOf = [&text] { return TestScene(InOneItem({text})).scene.Work(); };
    const std::int64_t unseen = workOf();
    text.selection->caretColor = BLUE;
    // One pixel wide and as high as the screen.
    Assert::AreEqual<std::int64_t>(unseen + 200, workOf());
  }

  TEST_METHOD(AStrokeWithTooManyEdgesIsRefused)
  {
    Drawing::Contour contour{.start = {}, .isClosed = false, .segments = {}};
    const Drawing::Segment bend{
      .kind = Drawing::SegmentKind::Cubic, .first = PointAt(9000, -9000), .second = PointAt(-9000, 9000), .end = PointAt(1, 1)};
    contour.segments.assign(1000, bend);
    // Off the clip, so that it is the edges and not the pixels that are too many.
    const Drawing::StrokePath stroke{.widthSteps = Units(900), .color = INK, .path = {contour}};
    Assert::IsTrue(FaultOf(InOneItem({stroke})) == SceneFault::TooMuchWork);
  }

  TEST_METHOD(TheOutlineSaysWhatEverythingIs)
  {
    const TestScene test(Everything());
    const std::vector<Drawing::OutlineEntry> outline = Drawing::MakeOutline(test.scene);
    // The decoration has nothing to say.
    Assert::AreEqual<std::size_t>(5, outline.size());
    Assert::IsTrue(outline[0].role == Role::Window);
    Assert::AreEqual<std::size_t>(Drawing::OutlineEntry::NO_PARENT, outline[0].parent);
    Assert::AreEqual(std::string("Hello one"), outline[1].name);
    // The text field is called by the heading that labels it.
    Assert::AreEqual(std::string("Hello one"), outline[2].name);
    Assert::AreEqual(std::string("hello hello"), outline[3].name);
    Assert::AreEqual(std::string("Hill"), outline[4].name);
    Assert::AreEqual<std::size_t>(0, outline[4].parent);
    Assert::IsTrue(outline[3].box == Drawing::PixelRectangle{.left = 4, .top = 56, .right = 44, .bottom = 72});
    Assert::IsTrue(Drawing::ItemsWithoutName(outline) == std::vector<std::uint32_t>{1});
  }

  TEST_METHOD(ANameIsPutTogetherFromWhatIsInside)
  {
    const TestScene test({Item(1, Role::ListItem, Box(0, 0, 90, 90)), Text({Run("one")}, 50), Item(2, Role::None, Box(0, 0, 9, 9)),
                          Text({Run("two")}, 50), EndItem{}, Item(3, Role::Image, Box(0, 0, 9, 9), 0, "a hill"),
                          Text({Run("not this")}, 50), EndItem{}, Item(4, Role::Decoration, Box(0, 0, 9, 9)), Text({Run("nor this")}, 50),
                          EndItem{}, Text({Run("three")}, 50), EndItem{}});
    const std::vector<Drawing::OutlineEntry> outline = Drawing::MakeOutline(test.scene);
    Assert::AreEqual<std::size_t>(2, outline.size());
    Assert::AreEqual(std::string("one two a hill three"), outline[0].name);
    Assert::AreEqual<std::size_t>(0, outline[1].parent);
  }

  TEST_METHOD(ASecretIsNotToldThroughAName)
  {
    const TestScene test({Item(1, Role::Button, Box(0, 0, 90, 90)), Item(2, Role::TextField, Box(0, 0, 9, 9), ItemState::SECRET),
                          Text({Run("hello")}, 50), EndItem{}, EndItem{}, Item(3, Role::Text, Box(0, 0, 9, 9), ItemState::SECRET),
                          Text({Run("hello")}, 50), EndItem{}});
    for (const Drawing::OutlineEntry& entry : Drawing::MakeOutline(test.scene))
    {
      Assert::AreEqual(std::string(), entry.name);
    }
  }

  TEST_METHOD(ASecretIsNotToldByAnItemInsideIt)
  {
    Drawing::BeginItem labeled = Item(3, Role::Text, Box(0, 0, 9, 9));
    labeled.description.labeledBy = 2;
    const TestScene test({Item(1, Role::TextField, Box(0, 0, 9, 9), ItemState::SECRET, "Passphrase"), Item(2, Role::Text, Box(0, 0, 9, 9)),
                          Text({Run("hello")}, 50), EndItem{}, EndItem{}, labeled, EndItem{}});
    const std::vector<Drawing::OutlineEntry> outline = Drawing::MakeOutline(test.scene);
    Assert::AreEqual(std::string("Passphrase"), outline[0].name);
    Assert::AreEqual(std::string(), outline[1].name);
    Assert::AreEqual<std::uint32_t>(ItemState::SECRET, outline[1].states);
    Assert::AreEqual(std::string(), outline[2].name);
    Assert::AreEqual(0u, outline[2].states);
  }

  TEST_METHOD(ALabelWithoutANameLeavesTheItemItsOwn)
  {
    Drawing::BeginItem button = Item(1, Role::Button, Box(0, 0, 90, 90));
    button.description.labeledBy = 2;
    const TestScene test({button, Text({Run("OK")}, 50), EndItem{}, Item(2, Role::Image, Box(0, 0, 9, 9)), EndItem{}});
    Assert::AreEqual(std::string("OK"), Drawing::MakeOutline(test.scene)[0].name);
  }

  TEST_METHOD(ANameThatIsPutTogetherIsCutBetweenCodePoints)
  {
    std::string accents;
    for (int count = 0; count < 700; ++count)
    {
      accents += "\xC3\xA9";
    }
    const TestScene test({Item(1, Role::Text, Box(0, 0, 9, 9)), Text({Run("H")}, 50), Text({Run(accents)}, 50), EndItem{}});
    // "H" and a space leave 1022 bytes, which are 511 accents.
    Assert::AreEqual<std::size_t>(1024, Drawing::MakeOutline(test.scene)[0].name.size());
    const TestScene odd({Item(1, Role::Text, Box(0, 0, 9, 9)), Text({Run("HH")}, 50), Text({Run(accents)}, 50), EndItem{}});
    Assert::AreEqual<std::size_t>(1023, Drawing::MakeOutline(odd.scene)[0].name.size());
  }

  TEST_METHOD(AFontSetIsCheckedAndTheNearestFaceIsUsed)
  {
    using Drawing::FontSet;
    Assert::IsFalse(FontSet::Make({}).has_value());
    Drawing::Face unordered = TestFace(400, 80);
    std::swap(unordered.glyphs[1], unordered.glyphs[2]);
    Assert::IsFalse(FontSet::Make({unordered}).has_value());
    Drawing::Face farReaching = TestFace(400, 80);
    farReaching.glyphs[3].outline[0].start.x = 4001;
    Assert::IsFalse(FontSet::Make({farReaching}).has_value());
    Drawing::Face flat = TestFace(400, 80);
    flat.ascent = 0;
    Assert::IsFalse(FontSet::Make({flat}).has_value());

    Drawing::Face italic = TestFace(400, 80);
    italic.slant = Drawing::FontSlant::Italic;
    Drawing::Face monospaced = TestFace(400, 80);
    monospaced.family = Drawing::FontFamily::Monospaced;
    const FontSet fonts = Need(FontSet::Make({TestFace(400, 80), TestFace(700, 80), italic, monospaced}));
    const auto faceFor = [&fonts](Drawing::FontFamily _family, std::uint32_t _weight, Drawing::FontSlant _slant)
    {
      Drawing::TextStyle style;
      style.family = _family;
      style.weight = _weight;
      style.slant = _slant;
      return static_cast<int>(fonts.FaceFor(style));
    };
    using enum Drawing::FontFamily;
    using enum Drawing::FontSlant;
    Assert::AreEqual(0, faceFor(Standard, 100, Upright));
    // As near to one as to the other: the lighter.
    Assert::AreEqual(0, faceFor(Standard, 550, Upright));
    Assert::AreEqual(1, faceFor(Standard, 551, Upright));
    Assert::AreEqual(2, faceFor(Standard, 900, Italic));
    Assert::AreEqual(3, faceFor(Monospaced, 900, Italic));
  }
};

} // namespace Neuron::DrawingTests
