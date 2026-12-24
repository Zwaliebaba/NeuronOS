// Tests/DrawingTests/GeometryTests.cpp
//
// Whole-number arithmetic at its edges, colors, and which pixels a shape covers.
#include "pch.h"
#include "Drawing/Color.h"
#include "Drawing/Coverage.h"
#include "Drawing/EdgeList.h"
#include "Drawing/IntegerMath.h"
#include "Drawing/PixelScale.h"

#include <cstdint>
#include <limits>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::DrawingTests
{
namespace
{

using Drawing::Coverage;
using Drawing::EdgeList;

[[nodiscard]] Drawing::PartPoint AtPixel(std::int64_t _x, std::int64_t _y)
{
  return {.x = _x * Drawing::PARTS_PER_PIXEL, .y = _y * Drawing::PARTS_PER_PIXEL};
}

/// The coverage of each pixel of a clip from (0, 0), row after row.
[[nodiscard]] std::vector<int> CoverageOf(const EdgeList& _edges, std::int32_t _width, std::int32_t _height)
{
  std::vector<int> values(static_cast<std::size_t>(_width) * static_cast<std::size_t>(_height));
  Coverage coverage;
  coverage.Begin(_edges.Edges(), {.left = 0, .top = 0, .right = _width, .bottom = _height});
  while (coverage.NextRow())
  {
    for (std::size_t x = 0; x < coverage.Values().size(); ++x)
    {
      values[static_cast<std::size_t>(coverage.Row()) * static_cast<std::size_t>(_width) + x] = coverage.Values()[x];
    }
  }
  return values;
}

void AddBox(EdgeList& _edges, Drawing::PartPoint _topLeft, Drawing::PartPoint _bottomRight)
{
  _edges.AddRoundedRectangle(_topLeft, _bottomRight, 0, true);
}

} // namespace

TEST_CLASS(GeometryTests)
{
public:
  TEST_METHOD(DivisionRoundsDownAndToTheNearest)
  {
    Assert::AreEqual<std::int64_t>(2, Drawing::FloorDivide(7, 3));
    Assert::AreEqual<std::int64_t>(-3, Drawing::FloorDivide(-7, 3));
    Assert::AreEqual<std::int64_t>(-2, Drawing::FloorDivide(-6, 3));
    Assert::AreEqual<std::int64_t>(2, Drawing::RoundDivide(3, 2));
    Assert::AreEqual<std::int64_t>(-1, Drawing::RoundDivide(-3, 2));
    Assert::AreEqual<std::int64_t>(-2, Drawing::RoundDivide(-7, 4));
  }

  TEST_METHOD(ARootIsRightAtItsEdges)
  {
    for (std::uint64_t root = 0; root < 300; ++root)
    {
      Assert::AreEqual(root, Drawing::IntegerSquareRoot(root * root));
      Assert::AreEqual(root, Drawing::IntegerSquareRoot(root * root + 2 * root));
      Assert::AreEqual(root, Drawing::SquareRootRoundedUp(root * root));
      Assert::AreEqual(root + 1, Drawing::SquareRootRoundedUp(root * root + 1));
    }
    Assert::AreEqual<std::uint64_t>(0xFFFFFFFFu, Drawing::IntegerSquareRoot(std::numeric_limits<std::uint64_t>::max()));
  }

  TEST_METHOD(ColorsMixToTheNearest)
  {
    Assert::AreEqual(0xFF102030u, Drawing::Blend(0xFFFFFFFFu, {.value = 0xFF102030u}, 255));
    Assert::AreEqual(0xFFABCDEFu, Drawing::Blend(0xFFABCDEFu, {.value = 0xFF102030u}, 0));
    Assert::AreEqual(0xFFABCDEFu, Drawing::Blend(0xFFABCDEFu, {.value = 0x00102030u}, 255));
    Assert::AreEqual(0xFF808080u, Drawing::Blend(0xFF000000u, {.value = 0x80FFFFFFu}, 255));
    Assert::AreEqual(0xFF404040u, Drawing::Blend(0xFF000000u, {.value = 0x80FFFFFFu}, 128));
  }

  TEST_METHOD(AShapeOnWholePixelsCoversThemWhole)
  {
    EdgeList edges;
    AddBox(edges, AtPixel(1, 1), AtPixel(3, 2));
    Assert::IsTrue(CoverageOf(edges, 4, 3) == std::vector<int>{0, 0, 0, 0, 0, 255, 255, 0, 0, 0, 0, 0});
  }

  TEST_METHOD(APixelIsCoveredByThePartThatIsInside)
  {
    EdgeList edges;
    AddBox(edges, {.x = 128, .y = 64}, {.x = 576, .y = 256});
    // Half, whole and a quarter from side to side, and three quarters from top to bottom.
    Assert::IsTrue(CoverageOf(edges, 4, 1) == std::vector<int>{96, 191, 48, 0});
  }

  TEST_METHOD(WhatOverlapsIsFilledOnceAndWhatTurnsBackIsAHole)
  {
    EdgeList edges;
    AddBox(edges, AtPixel(0, 0), AtPixel(3, 1));
    AddBox(edges, AtPixel(1, 0), AtPixel(4, 1));
    Assert::IsTrue(CoverageOf(edges, 5, 1) == std::vector<int>{255, 255, 255, 255, 0});
    edges.Clear();
    AddBox(edges, AtPixel(0, 0), AtPixel(4, 1));
    edges.AddRoundedRectangle(AtPixel(1, 0), AtPixel(2, 1), 0, false);
    Assert::IsTrue(CoverageOf(edges, 5, 1) == std::vector<int>{255, 0, 255, 255, 0});
  }

  TEST_METHOD(TwoHalvesOfOnePixelMakeAWholeOne)
  {
    // Both cover half of it, and together they leave no gap, which adding up two shapes that overlap could not say.
    EdgeList edges;
    AddBox(edges, {.x = 0, .y = 0}, {.x = 100, .y = 256});
    AddBox(edges, {.x = 100, .y = 0}, {.x = 256, .y = 256});
    Assert::IsTrue(CoverageOf(edges, 1, 1) == std::vector<int>{255});
  }

  TEST_METHOD(AShapeThatReachesFarOutsideIsCutAtTheClip)
  {
    constexpr std::int64_t FAR_PIXELS = std::int64_t{4} * 1024 * 1024;
    EdgeList edges;
    AddBox(edges, AtPixel(-FAR_PIXELS, -FAR_PIXELS), AtPixel(FAR_PIXELS, FAR_PIXELS));
    Assert::IsTrue(CoverageOf(edges, 2, 2) == std::vector<int>{255, 255, 255, 255});
    // The slope of a line that is as long as a line can be.
    edges.Clear();
    edges.MoveTo(AtPixel(-FAR_PIXELS, -FAR_PIXELS));
    edges.LineTo(AtPixel(FAR_PIXELS, FAR_PIXELS));
    edges.LineTo(AtPixel(-FAR_PIXELS, FAR_PIXELS));
    edges.Close();
    Assert::IsTrue(CoverageOf(edges, 2, 2) == std::vector<int>{128, 0, 255, 128});
  }

  TEST_METHOD(ADiscHasTheAreaOfACircle)
  {
    EdgeList edges;
    edges.AddDisc(AtPixel(50, 50), 40 * Drawing::PARTS_PER_PIXEL);
    std::int64_t area = 0;
    for (const int value : CoverageOf(edges, 100, 100))
    {
      area += value;
    }
    // 1600 * pi is 5026.5 pixels. The straight pieces lie inside the circle, by a sixteenth of a pixel at most.
    Assert::IsTrue(area > std::int64_t{5015} * 255 && area < std::int64_t{5029} * 255);
    Assert::IsTrue(static_cast<std::int64_t>(edges.Edges().size()) <= Drawing::DiscEdgeCount(40 * Drawing::PARTS_PER_PIXEL));
  }

  TEST_METHOD(APenStrokeAndItsEndsAreOneShape)
  {
    // If the stroke ran the other way round than the discs, they would cut holes in each other.
    EdgeList edges;
    for (const Drawing::PartPoint to : {AtPixel(30, 20), AtPixel(10, 20), AtPixel(20, 30), AtPixel(20, 10), AtPixel(27, 27)})
    {
      edges.Clear();
      edges.AddPenStroke(AtPixel(20, 20), to, 4 * Drawing::PARTS_PER_PIXEL);
      edges.AddDisc(AtPixel(20, 20), 4 * Drawing::PARTS_PER_PIXEL);
      edges.AddDisc(to, 4 * Drawing::PARTS_PER_PIXEL);
      const std::vector<int> values = CoverageOf(edges, 40, 40);
      for (std::int64_t step = 0; step <= 10; ++step)
      {
        const std::int64_t x = (20 * (10 - step) + to.x / Drawing::PARTS_PER_PIXEL * step) / 10;
        const std::int64_t y = (20 * (10 - step) + to.y / Drawing::PARTS_PER_PIXEL * step) / 10;
        Assert::AreEqual(255, values[static_cast<std::size_t>(y * 40 + x)]);
      }
    }
  }

  TEST_METHOD(StepsBecomePixelsAtEveryResolution)
  {
    const Drawing::PixelScale plain(96, {.x = 10, .y = 20});
    Assert::AreEqual(11, plain.XToPixel(64));
    Assert::AreEqual(21, plain.YToPixel(64));
    const Drawing::PixelScale half(144, {});
    Assert::AreEqual(3, half.XToPixel(128));
    Assert::AreEqual(2, half.XToPixel(64));
    Assert::AreEqual(-1, half.XToPixel(-64));
    Assert::AreEqual(1, half.WidthToPixels(1));
    // The middle of a pixel is in that pixel, wherever it is.
    for (const std::uint32_t dotsPerInch : {48u, 96u, 120u, 144u, 192u, 480u})
    {
      const Drawing::PixelScale scale(dotsPerInch, {.x = 3, .y = 0});
      for (std::int32_t x = -20; x < 20; ++x)
      {
        const std::int64_t parts = scale.XToParts(scale.PixelToXSteps(x));
        Assert::AreEqual<std::int64_t>(x, Drawing::FloorDivide(parts, Drawing::PARTS_PER_PIXEL));
      }
    }
  }
};

} // namespace Neuron::DrawingTests
