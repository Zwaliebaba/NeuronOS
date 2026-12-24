// Tests/DrawingTests/PainterTests.cpp
//
// What ends up on the surface. The pictures of PICTURES are compared as a whole: each number was made by g++ on Linux,
// so a build by another compiler that gives another pixel anywhere fails here (ADR-121).
#include "pch.h"
#include "Drawing/Painter.h"
#include "Tests/DrawingTests/Lists.h"

#include <algorithm>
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
using Drawing::ItemState;
using Drawing::Role;
using Drawing::Surface;

/// FNV-1a over the pixels' bytes. It names a picture and protects nothing, so it is no hash of R28's sort.
[[nodiscard]] std::uint64_t FingerprintOf(const Surface& _surface)
{
  std::uint64_t fingerprint = 0xCBF29CE484222325u;
  for (const std::uint32_t pixel : _surface.Pixels())
  {
    for (std::uint32_t shift = 0; shift < 32; shift += 8)
    {
      fingerprint = (fingerprint ^ ((pixel >> shift) & 0xFFu)) * 0x100000001B3u;
    }
  }
  return fingerprint;
}

struct Picture
{
  std::uint32_t dotsPerInch;
  std::uint64_t fingerprint;
};

constexpr Picture PICTURES[] = {
  {48, 0xAEFC33890C708A25u}, {96, 0xC4EC22B2DD5ED611u}, {120, 0x1FB6B7F9D4B4350Eu}, {144, 0x976009AE8079A576u}, {288, 0xD4324C964A744B2Fu}};

/// How many pixels of `_surface` are not PAPER.
[[nodiscard]] std::ptrdiff_t DrawnCount(const Surface& _surface)
{
  return std::ranges::count_if(_surface.Pixels(), [](std::uint32_t _pixel) { return _pixel != PAPER.value; });
}

[[nodiscard]] Surface DrawnInside(std::vector<Command> _inside, std::int32_t _side = 40, std::uint32_t _dotsPerInch = 96)
{
  return Drawn(ListOf(InOneItem(std::move(_inside))), _side, _side, _dotsPerInch);
}

} // namespace

TEST_CLASS(PainterTests)
{
public:
  TEST_METHOD(OnePictureHasTheSameBytesInEveryBuild)
  {
    for (const Picture& picture : PICTURES)
    {
      const auto toPixels = [&picture](std::int32_t _units) { return _units * static_cast<std::int32_t>(picture.dotsPerInch) / 96; };
      const Surface surface = Drawn(ListOf(Everything()), toPixels(120), toPixels(90), picture.dotsPerInch);
      const std::uint64_t fingerprint = FingerprintOf(surface);
      Logger::WriteMessage((std::to_string(picture.dotsPerInch) + ": " + std::to_string(fingerprint) + "\n").c_str());
      Assert::AreEqual(picture.fingerprint, fingerprint);
    }
  }

  TEST_METHOD(BoxesThatShareAnEdgeLeaveNoSeam)
  {
    // At 120 dots per inch the edge is at pixel 8.75. Two glassy boxes that both touched a pixel would show there.
    const Surface surface = DrawnInside({Fill(Box(0, 0, 7, 20), RED_GLASS), Fill(Box(7, 0, 7, 20), RED_GLASS)}, 20, 120);
    for (std::int32_t x = 0; x < 18; ++x)
    {
      Assert::AreEqual(PixelAt(surface, 0, 0), PixelAt(surface, x, 5));
    }
    Assert::AreEqual(PAPER.value, PixelAt(surface, 18, 5));
  }

  TEST_METHOD(NothingIsDrawnOutsideAnItemThatClips)
  {
    const std::vector<Command> commands{Item(1, Role::Group, Box(10, 10, 10, 10), ItemState::CLIPS),
                                        Item(2, Role::Group, Box(-5, -5, 30, 30)),
                                        Fill(Box(0, 0, 30, 30), INK, 3),
                                        Drawing::EndItem{},
                                        Text({Run("HHHHHH\nHHHHHH")}, 100),
                                        Drawing::EndItem{}};
    const Surface surface = Drawn(ListOf(commands), 40, 40);
    Assert::AreEqual<std::ptrdiff_t>(100, DrawnCount(surface));
    Assert::AreEqual(INK.value, PixelAt(surface, 10, 10));
    Assert::AreEqual(PAPER.value, PixelAt(surface, 9, 10));
    Assert::AreEqual(PAPER.value, PixelAt(surface, 20, 19));
  }

  TEST_METHOD(WhatIsScrolledMovesAndTheItemDoesNot)
  {
    Drawing::BeginItem item = Item(1, Role::List, Box(10, 10, 20, 20), ItemState::CLIPS);
    item.scroll = PointAt(0, 5);
    const Surface surface = Drawn(ListOf({item, Fill(Box(0, 0, 4, 10), INK), Drawing::EndItem{}}), 40, 40);
    Assert::AreEqual<std::ptrdiff_t>(20, DrawnCount(surface));
    Assert::AreEqual(INK.value, PixelAt(surface, 10, 14));
    Assert::AreEqual(PAPER.value, PixelAt(surface, 10, 15));
  }

  TEST_METHOD(AListIsDrawnInItsPlaceAndNowhereElse)
  {
    const Drawing::FontSet fonts = TestFonts();
    Surface surface = Need(Surface::Make(60, 60, PAPER));
    const Drawing::PixelRectangle clip{.left = 20, .top = 20, .right = 40, .bottom = 30};
    const Drawing::Scene scene = Need(Drawing::Scene::Make(ListOf(InOneItem({Fill(Box(-100, -100, 300, 300), INK, 5)})), fonts,
                                                           {.dotsPerInch = 96, .origin = {.x = 25, .y = 20}, .clip = clip}));
    Drawing::Paint(scene, surface.Bounds(), surface);
    Assert::AreEqual<std::ptrdiff_t>(200, DrawnCount(surface));
    Assert::AreEqual(INK.value, PixelAt(surface, 20, 20));
    Assert::AreEqual(INK.value, PixelAt(surface, 39, 29));
  }

  TEST_METHOD(PartsDrawnOneByOneMakeTheWhole)
  {
    const Drawing::FontSet fonts = TestFonts();
    Surface parts = Need(Surface::Make(150, 113, PAPER));
    const Surface whole = Drawn(ListOf(Everything()), 150, 113, 120);
    const Drawing::Scene scene =
      Need(Drawing::Scene::Make(ListOf(Everything()), fonts, {.dotsPerInch = 120, .origin = {}, .clip = parts.Bounds()}));
    for (std::int32_t y = 0; y < 113; y += 17)
    {
      for (std::int32_t x = 0; x < 150; x += 23)
      {
        Drawing::Paint(scene, {.left = x, .top = y, .right = x + 23, .bottom = y + 17}, parts);
      }
    }
    Assert::IsTrue(std::ranges::equal(whole.Pixels(), parts.Pixels()));
  }

  TEST_METHOD(APartIsClearedAndDrawnAgain)
  {
    const Drawing::FontSet fonts = TestFonts();
    Surface surface = Drawn(ListOf(Everything()), 120, 90);
    const Surface before = surface;
    const Drawing::Scene scene =
      Need(Drawing::Scene::Make(ListOf(Everything()), fonts, {.dotsPerInch = 96, .origin = {}, .clip = surface.Bounds()}));
    const Drawing::PixelRectangle part{.left = 60, .top = 15, .right = 500, .bottom = 50};
    surface.Clear(part, INK);
    Assert::AreEqual(INK.value, PixelAt(surface, 119, 49));
    Assert::AreEqual(PixelAt(before, 59, 15), PixelAt(surface, 59, 15));
    surface.Clear(part, PAPER);
    Drawing::Paint(scene, part, surface);
    Assert::IsTrue(std::ranges::equal(before.Pixels(), surface.Pixels()));
  }

  TEST_METHOD(ALetterWhosePartsOverlapIsOneShape)
  {
    // See-through, so what was filled twice would be darker.
    const Surface surface = DrawnInside({Text({Run("H", 40, RED_GLASS)}, 40)});
    std::vector<std::uint32_t> inside;
    inside.reserve(40);
    for (std::int32_t y = 0; y < 40; ++y)
    {
      inside.push_back(PixelAt(surface, 5, y));
    }
    std::ranges::sort(inside);
    const auto repeated = std::ranges::unique(inside);
    inside.erase(repeated.begin(), repeated.end());
    const std::uint32_t whole = Drawing::Blend(PAPER.value, RED_GLASS, 255);
    // The stem is one color from top to bottom, also where the bar crosses it.
    Assert::IsTrue(inside == std::vector<std::uint32_t>{whole, PAPER.value} || inside == std::vector<std::uint32_t>{PAPER.value, whole});
  }

  TEST_METHOD(ABorderIsInsideItsBoxAndNeverThinnerThanAPixel)
  {
    const Drawing::DrawBorder border{.box = Box(4, 4, 20, 10), .radiusSteps = 0, .widthSteps = Units(1), .color = INK};
    Assert::AreEqual<std::ptrdiff_t>(56, DrawnCount(DrawnInside({border})));
    Drawing::DrawBorder thin = border;
    thin.widthSteps = 1;
    Assert::AreEqual<std::ptrdiff_t>(56, DrawnCount(DrawnInside({thin})));
    // One that is wider than its box fills it.
    Drawing::DrawBorder thick = border;
    thick.widthSteps = Units(8);
    Assert::AreEqual<std::ptrdiff_t>(200, DrawnCount(DrawnInside({thick})));
    thick.radiusSteps = Units(2);
    Assert::AreEqual(INK.value, PixelAt(DrawnInside({thick}), 14, 9));
  }

  TEST_METHOD(ARoundCornerIsAsRoundAsTheBoxLets)
  {
    const Surface square = DrawnInside({Fill(Box(0, 0, 10, 10), BLACK)});
    const Surface round = DrawnInside({Fill(Box(0, 0, 10, 10), BLACK, 1000)});
    const Surface disc = DrawnInside({Fill(Box(0, 0, 10, 10), BLACK, 5)});
    Assert::AreEqual(BLACK.value, PixelAt(square, 0, 0));
    Assert::AreEqual(PAPER.value, PixelAt(round, 0, 0));
    Assert::IsTrue(std::ranges::equal(round.Pixels(), disc.Pixels()));
  }

  TEST_METHOD(AStrokeCoversItsLineAndADotIsRound)
  {
    const Surface line = DrawnInside(
      {Drawing::StrokePath{.widthSteps = Units(4),
                           .color = INK,
                           .path = {{.start = PointAt(10, 10), .isClosed = false, .segments = {LineTo(20, 10), LineTo(20, 20)}}}}});
    Assert::AreEqual(INK.value, PixelAt(line, 15, 8));
    Assert::AreEqual(INK.value, PixelAt(line, 15, 11));
    Assert::AreEqual(PAPER.value, PixelAt(line, 15, 12));
    Assert::AreEqual(INK.value, PixelAt(line, 20, 15));
    Assert::AreEqual(PAPER.value, PixelAt(line, 13, 16));
    const Surface triangle = DrawnInside(
      {Drawing::StrokePath{.widthSteps = Units(4),
                           .color = INK,
                           .path = {{.start = PointAt(10, 10), .isClosed = true, .segments = {LineTo(20, 10), LineTo(20, 20)}}}}});
    Assert::AreEqual(INK.value, PixelAt(triangle, 15, 15));
    const Surface dot = DrawnInside(
      {Drawing::StrokePath{.widthSteps = Units(6), .color = INK, .path = {{.start = PointAt(10, 10), .isClosed = false, .segments = {}}}}});
    Assert::AreEqual(INK.value, PixelAt(dot, 9, 9));
    Assert::AreEqual(PAPER.value, PixelAt(dot, 6, 10));
    Assert::AreNotEqual(INK.value, PixelAt(dot, 7, 7));
  }

  TEST_METHOD(TheSelectionIsBehindTheTextAndTheCaretInFrontOfIt)
  {
    Drawing::TextBlock text = Text({Run("HH\n\nH")}, 100);
    text.selection = Drawing::TextSelection{.anchorBytes = 5, .caretBytes = 1, .background = RED_GLASS, .caretColor = BLUE};
    const Surface surface = DrawnInside({text});
    const std::uint32_t selected = Drawing::Blend(PAPER.value, RED_GLASS, 255);
    // The first H is not selected and the second is. H is 7 units wide and a line 11 high.
    Assert::AreEqual(PAPER.value, PixelAt(surface, 3, 1));
    Assert::AreEqual(selected, PixelAt(surface, 10, 0));
    // The empty line shows that it is in the selection, and so does the end of the last one, before its end.
    Assert::AreEqual(selected, PixelAt(surface, 1, 15));
    Assert::AreEqual(selected, PixelAt(surface, 3, 22));
    Assert::AreEqual(BLUE.value, PixelAt(surface, 7, 5));
    Assert::AreEqual(PAPER.value, PixelAt(surface, 12, 25));
  }

  TEST_METHOD(TheCaretIsSeenAtTheRightEdge)
  {
    // A box of 21 units holds three of an H, and the item clips to it.
    const auto caretOf = [](std::string _text, Drawing::TextAlignment _alignment, std::uint32_t _caret)
    {
      Drawing::TextBlock text = Text({Run(std::move(_text))}, 21);
      text.alignment = _alignment;
      text.selection = Drawing::TextSelection{.anchorBytes = _caret, .caretBytes = _caret, .background = {}, .caretColor = BLUE};
      return Drawn(ListOf({Item(1, Role::TextField, Box(0, 0, 21, 20), ItemState::CLIPS), text, Drawing::EndItem{}}), 40, 40);
    };
    Assert::AreEqual(BLUE.value, PixelAt(caretOf("", Drawing::TextAlignment::End, 0), 20, 5));
    Assert::AreEqual(BLUE.value, PixelAt(caretOf("H", Drawing::TextAlignment::End, 1), 20, 5));
    Assert::AreEqual(BLUE.value, PixelAt(caretOf("HHH", Drawing::TextAlignment::Start, 3), 20, 5));
    Assert::AreEqual(BLUE.value, PixelAt(caretOf("HHH", Drawing::TextAlignment::Start, 0), 0, 5));
  }

  TEST_METHOD(ASelectionDoesNotCoverTheLineAboveIt)
  {
    Drawing::TextBlock text = Text({Run("H\n ", 20, INK, 700)}, 100);
    text.lineHeightSteps = static_cast<std::uint32_t>(Units(8));
    const Surface plain = DrawnInside({text});
    text.selection = Drawing::TextSelection{.anchorBytes = 0, .caretBytes = 3, .background = {.value = 0xFFFFFF00}, .caretColor = {}};
    const Surface selected = DrawnInside({text});
    // Wherever a letter covers a pixel wholly, it still does.
    Assert::IsTrue(std::ranges::count(plain.Pixels(), INK.value) > 0);
    Assert::AreEqual(std::ranges::count(plain.Pixels(), INK.value), std::ranges::count(selected.Pixels(), INK.value));
  }

  TEST_METHOD(AShortStrokeIsNoWiderThanItsPen)
  {
    // One step to the side and one down, with a pen of 30 units: all of it is within 15 units and a bit of the middle.
    Drawing::Segment step = LineTo(0, 0);
    step.end = {.x = Units(20) + 1, .y = Units(20) + 1};
    const Surface surface = DrawnInside({Drawing::StrokePath{
      .widthSteps = Units(30), .color = INK, .path = {{.start = PointAt(20, 20), .isClosed = false, .segments = {step}}}}});
    for (std::int32_t y = 0; y < 40; ++y)
    {
      for (std::int32_t x = 0; x < 40; ++x)
      {
        const std::int32_t fromMiddle = (2 * x - 39) * (2 * x - 39) + (2 * y - 39) * (2 * y - 39);
        // In half pixels, from the middle of the pixel: 16 pixels are 32 halves.
        Assert::IsTrue(fromMiddle < 32 * 32 || PixelAt(surface, x, y) == PAPER.value);
      }
    }
  }

  TEST_METHOD(AnUnderlineRunsOnUnderSpaces)
  {
    Drawing::TextRun run = Run("H H", 20, BLUE);
    run.style.decorations = Drawing::TextStyle::UNDERLINED | Drawing::TextStyle::STRUCK_THROUGH;
    const Surface surface = DrawnInside({Text({run}, 40)});
    // The baseline is at 17, the line under it at 19, and the one through it at 11: 34 units of text.
    for (std::int32_t x = 0; x < 34; ++x)
    {
      Assert::AreEqual(BLUE.value, PixelAt(surface, x, 19));
      Assert::AreEqual(BLUE.value, PixelAt(surface, x, 11));
    }
    Assert::AreEqual(PAPER.value, PixelAt(surface, 35, 19));
  }

  TEST_METHOD(ASurfaceHasASizeThatIsAllowed)
  {
    Assert::IsFalse(Surface::Make(0, 10, PAPER).has_value());
    Assert::IsFalse(Surface::Make(10, -1, PAPER).has_value());
    Assert::IsFalse(Surface::Make(Drawing::SURFACE_SIDE_PIXELS_MAX, Drawing::SURFACE_SIDE_PIXELS_MAX, PAPER).has_value());
    Assert::IsFalse(Surface::Make(Drawing::SURFACE_SIDE_PIXELS_MAX + 1, 1, PAPER).has_value());
    // It is opaque whatever it is given.
    Assert::AreEqual(0xFF123456u, Need(Surface::Make(1, 1, {.value = 0x00123456})).Pixels()[0]);
  }
};

} // namespace Neuron::DrawingTests
