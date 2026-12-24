// Tests/DrawingTests/TestFont.h
//
// A few glyphs drawn for these tests, from straight lines and one round shape. It is not a font to read: there is none
// in the tree until the owner chooses one. The em is 1000 design units, so a text of 10 units has 0.64 step for each.
#pragma once

#include "Drawing/FontSet.h"

#include <cstdint>
#include <cstdlib>
#include <utility>
#include <vector>

namespace Neuron::DrawingTests
{

/// What `_made` holds, which the test can't go on without.
template <class Made> [[nodiscard]] auto Need(Made _made)
{
  if (!_made)
  {
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(false);
    std::abort(); // the line above does not return
  }
  return *std::move(_made);
}

/// A box as a glyph's contour. Y grows upwards, and the corners run clockwise as they are seen.
[[nodiscard]] inline Drawing::Contour GlyphBox(std::int32_t _left, std::int32_t _bottom, std::int32_t _right, std::int32_t _top)
{
  const auto line = [](std::int32_t _x, std::int32_t _y)
  { return Drawing::Segment{.kind = Drawing::SegmentKind::Line, .first = {}, .second = {}, .end = {.x = _x, .y = _y}}; };
  return {
    .start = {.x = _left, .y = _top}, .isClosed = true, .segments = {line(_right, _top), line(_right, _bottom), line(_left, _bottom)}};
}

/// An ellipse as four quadratic curves, clockwise or not.
[[nodiscard]] inline Drawing::Contour GlyphRound(std::int32_t _left, std::int32_t _bottom, std::int32_t _right, std::int32_t _top,
                                                 bool _isClockwise)
{
  const std::int32_t middleX = (_left + _right) / 2;
  const std::int32_t middleY = (_bottom + _top) / 2;
  const auto curve = [](Drawing::Point _towards, Drawing::Point _end)
  { return Drawing::Segment{.kind = Drawing::SegmentKind::Quadratic, .first = _towards, .second = {}, .end = _end}; };
  const Drawing::Point top{.x = middleX, .y = _top};
  const Drawing::Point right{.x = _right, .y = middleY};
  const Drawing::Point bottom{.x = middleX, .y = _bottom};
  const Drawing::Point left{.x = _left, .y = middleY};
  if (_isClockwise)
  {
    return {.start = top,
            .isClosed = true,
            .segments = {curve({.x = _right, .y = _top}, right), curve({.x = _right, .y = _bottom}, bottom),
                         curve({.x = _left, .y = _bottom}, left), curve({.x = _left, .y = _top}, top)}};
  }
  return {.start = top,
          .isClosed = true,
          .segments = {curve({.x = _left, .y = _top}, left), curve({.x = _left, .y = _bottom}, bottom),
                       curve({.x = _right, .y = _bottom}, right), curve({.x = _right, .y = _top}, top)}};
}

/// `_stem` is how thick the letters are.
[[nodiscard]] inline Drawing::Face TestFace(std::uint32_t _weight, std::int32_t _stem)
{
  Drawing::Face face{.weight = _weight,
                     .unitsPerEm = 1000,
                     .ascent = 800,
                     .descent = 200,
                     .lineGap = 100,
                     .underlineTop = 100,
                     .strikeTop = 300,
                     .lineThickness = _stem,
                     .glyphs = {}};
  const auto add = [&face](std::uint32_t _codePoint, std::int32_t _advance, Drawing::Path _outline)
  { face.glyphs.push_back({.codePoint = _codePoint, .advance = _advance, .outline = std::move(_outline)}); };
  Drawing::Contour hole = GlyphBox(150, 50, 450, 650);
  std::swap(hole.segments.front(), hole.segments.back());
  add(0, 600, {GlyphBox(100, 0, 500, 700), hole});
  add(' ', 300, {});
  add('-', 400, {GlyphBox(50, 250, 350, 250 + _stem)});
  // The bar lies over both stems, so the H is right only when what overlaps is filled once.
  add('H', 700, {GlyphBox(100, 0, 100 + _stem, 700), GlyphBox(600 - _stem, 0, 600, 700), GlyphBox(100, 300, 600, 300 + _stem)});
  add('e', 600,
      {GlyphBox(100, 0, 100 + _stem, 500), GlyphBox(100, 0, 500, _stem), GlyphBox(100, 500 - _stem, 500, 500),
       GlyphBox(100, 220, 500, 220 + _stem), GlyphBox(500 - _stem, 220, 500, 500)});
  add('h', 600, {GlyphBox(100, 0, 100 + _stem, 700), GlyphBox(100, 500 - _stem, 500, 500), GlyphBox(500 - _stem, 0, 500, 500)});
  add('i', 300, {GlyphBox(100, 0, 100 + _stem, 500), GlyphBox(100, 600, 100 + _stem, 700)});
  add('l', 300, {GlyphBox(100, 0, 100 + _stem, 700)});
  add('n', 600, {GlyphBox(100, 0, 100 + _stem, 500), GlyphBox(100, 500 - _stem, 500, 500), GlyphBox(500 - _stem, 0, 500, 500)});
  add('o', 600, {GlyphRound(80, 0, 520, 500, true), GlyphRound(80 + _stem, _stem, 520 - _stem, 500 - _stem, false)});
  // An accent, drawn over the letter before it.
  add(0x0301, 0, {GlyphBox(-350, 600, -200, 750)});
  add(0x2026, 900, {GlyphBox(100, 0, 200, 100), GlyphBox(400, 0, 500, 100), GlyphBox(700, 0, 800, 100)});
  return face;
}

/// A regular face and a bold one, in which every letter has the same width.
[[nodiscard]] inline Drawing::FontSet TestFonts()
{
  return Need(Drawing::FontSet::Make({TestFace(400, 80), TestFace(700, 140)}));
}

} // namespace Neuron::DrawingTests
