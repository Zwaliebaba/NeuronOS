// Drawing/TextPixels.cpp
#include "pch.h"
#include "Drawing/TextPixels.h"
#include "Drawing/IntegerMath.h"

#include <algorithm>

namespace Neuron::Drawing
{

PixelRectangle GlyphPixels(const PixelScale& _scale, const FontSet& _fonts, GlyphPlace _place, std::uint32_t _sizeSteps,
                           PartPoint _origin) noexcept
{
  const GlyphExtent& extent = _fonts.ExtentAt(_place);
  const std::int32_t unitsPerEm = _fonts.FaceAt(_place.face).unitsPerEm;
  // A pixel more on each side than the outline reaches, for what rounding a point of it can add.
  const auto toPixel = [](std::int64_t _parts, std::int64_t _more) noexcept
  {
    constexpr std::int64_t PIXEL_MAX = std::int64_t{1024} * 1024 * 1024;
    return static_cast<std::int32_t>(std::clamp(FloorDivide(_parts, PARTS_PER_PIXEL) + _more, -PIXEL_MAX, PIXEL_MAX));
  };
  if (extent.left >= extent.right || extent.bottom >= extent.top)
  {
    return {};
  }
  return {.left = toPixel(_origin.x + _scale.DesignToParts(extent.left, _sizeSteps, unitsPerEm), -1),
          .top = toPixel(_origin.y - _scale.DesignToParts(extent.top, _sizeSteps, unitsPerEm), -1),
          .right = toPixel(_origin.x + _scale.DesignToParts(extent.right, _sizeSteps, unitsPerEm), 2),
          .bottom = toPixel(_origin.y - _scale.DesignToParts(extent.bottom, _sizeSteps, unitsPerEm), 2)};
}

DecorationPixels DecorationsOf(const PixelScale& _scale, const Face& _face, const TextStyle& _style, const PlacedGlyph& _glyph,
                               TextOrigin _origin, std::int32_t _baseline) noexcept
{
  const auto toPixels = [&_scale, &_style, &_face](std::int32_t _design) noexcept
  { return static_cast<std::int32_t>(RoundDivide(_scale.DesignToParts(_design, _style.sizeSteps, _face.unitsPerEm), PARTS_PER_PIXEL)); };
  // The next letter's line begins at the pixel where this one's ends, so the line has no seam.
  const std::int32_t left = _scale.XToPixel(_origin.xSteps + _glyph.xSteps);
  const std::int32_t right = _scale.XToPixel(_origin.xSteps + _glyph.xSteps + _glyph.advanceSteps);
  const std::int32_t thickness = std::max(1, toPixels(_face.lineThickness));
  DecorationPixels decorations;
  if ((_style.decorations & TextStyle::UNDERLINED) != 0)
  {
    const std::int32_t top = _baseline + toPixels(_face.underlineTop);
    decorations.underline = {.left = left, .top = top, .right = right, .bottom = top + thickness};
  }
  if ((_style.decorations & TextStyle::STRUCK_THROUGH) != 0)
  {
    const std::int32_t top = _baseline - toPixels(_face.strikeTop);
    decorations.strike = {.left = left, .top = top, .right = right, .bottom = top + thickness};
  }
  return decorations;
}

PixelRectangle SelectionPixels(const PixelScale& _scale, const TextLayout& _layout, const TextLine& _line, const TextSelection& _selection,
                               TextOrigin _origin) noexcept
{
  const auto [from, to] = std::minmax(_selection.anchorBytes, _selection.caretBytes);
  if (to <= _line.firstByte || from >= _line.endByte)
  {
    return {};
  }
  std::int64_t endSteps = _layout.XOnLine(_line, to);
  if (_line.endsWithLineFeed && to >= _line.endByte)
  {
    // A selected line feed is seen as well, or an empty line in the middle of a selection would look left out.
    endSteps += _line.heightSteps / 4;
  }
  return {.left = _scale.XToPixel(_origin.xSteps + _layout.XOnLine(_line, from)),
          .top = _scale.YToPixel(_origin.ySteps + _line.topSteps),
          .right = _scale.XToPixel(_origin.xSteps + endSteps),
          .bottom = _scale.YToPixel(_origin.ySteps + _line.topSteps + _line.heightSteps)};
}

PixelRectangle CaretPixels(const PixelScale& _scale, const TextLayout& _layout, const TextBlock& _text, const TextSelection& _selection,
                           TextOrigin _origin) noexcept
{
  if (_selection.caretColor.value >> 24u == 0)
  {
    return {};
  }
  const CaretPlace caret = _layout.CaretAt(_selection.caretBytes);
  const std::int32_t width = _scale.WidthToPixels(STEPS_PER_UNIT);
  std::int32_t left = _scale.XToPixel(_origin.xSteps + caret.xSteps);
  if (_text.widthSteps != 0)
  {
    // At the right edge of the text's box the caret stands inside it, or an item that clips to that box would hide it.
    // What runs on past the box without breaking has its caret where it is, and the spaces that a broken line leaves
    // hanging there do not.
    const std::int32_t boxLeft = _scale.XToPixel(_origin.xSteps);
    const std::int32_t boxRight = _scale.XToPixel(_origin.xSteps + _text.widthSteps);
    if (left <= boxRight || _text.wrap == TextWrap::Words)
    {
      left = std::max(boxLeft, std::min(left, boxRight - width));
    }
  }
  return {.left = left,
          .top = _scale.YToPixel(_origin.ySteps + caret.topSteps),
          .right = left + width,
          .bottom = _scale.YToPixel(_origin.ySteps + caret.topSteps + caret.heightSteps)};
}

} // namespace Neuron::Drawing
