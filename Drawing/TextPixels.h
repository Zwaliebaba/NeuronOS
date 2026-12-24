// Drawing/TextPixels.h
//
// The pixels that a text touches besides those of its letters' outlines. The painter fills these and the work meter
// counts them, from the same functions, so a list can't have drawn what was not counted (ADR-121).
#pragma once

#include "Drawing/DrawList.h"
#include "Drawing/FontSet.h"
#include "Drawing/Geometry.h"
#include "Drawing/PixelScale.h"
#include "Drawing/TextLayout.h"

#include <cstdint>

namespace Neuron::Drawing
{

/// Where a text's own origin is, in steps from the list's.
struct TextOrigin
{
  std::int64_t xSteps = 0;
  std::int64_t ySteps = 0;
};

/// The lines that go with a letter. One that it does not have is empty.
struct DecorationPixels
{
  PixelRectangle underline;
  PixelRectangle strike;
};

/// The pixels a glyph may touch, with its own origin at `_origin`.
[[nodiscard]] PixelRectangle GlyphPixels(const PixelScale& _scale, const FontSet& _fonts, GlyphPlace _place, std::uint32_t _sizeSteps,
                                         PartPoint _origin) noexcept;

/// `_baseline` is the row the letter stands on.
[[nodiscard]] DecorationPixels DecorationsOf(const PixelScale& _scale, const Face& _face, const TextStyle& _style,
                                             const PlacedGlyph& _glyph, TextOrigin _origin, std::int32_t _baseline) noexcept;

/// What is behind the selected part of a line: empty when none of it is selected.
[[nodiscard]] PixelRectangle SelectionPixels(const PixelScale& _scale, const TextLayout& _layout, const TextLine& _line,
                                             const TextSelection& _selection, TextOrigin _origin) noexcept;

/// The caret of a text that has a selection: empty when the caret has no color.
[[nodiscard]] PixelRectangle CaretPixels(const PixelScale& _scale, const TextLayout& _layout, const TextBlock& _text,
                                         const TextSelection& _selection, TextOrigin _origin) noexcept;

} // namespace Neuron::Drawing
