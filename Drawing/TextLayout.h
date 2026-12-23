// Drawing/TextLayout.h
//
// Text taken apart into lines and placed (ADR-121). Everything is in steps and never in pixels, so the lines break at
// the same words on every screen. The host asks here for a view how large a text is, where the caret goes, and which
// place in the text a point is at.
//
// One glyph for each code point, from left to right. What that leaves out is listed in ADR-121.
#pragma once

#include "Drawing/DrawList.h"
#include "Drawing/FontSet.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace Neuron::Drawing
{

struct PlacedGlyph
{
  std::int64_t xSteps = 0; // from the text's origin
  std::uint32_t advanceSteps = 0;
  std::uint32_t offsetBytes = 0; // of its code point in the whole text
  std::uint32_t run = 0;
  GlyphPlace place;
  std::uint8_t byteCount = 0; // of its code point, and 0 for an ellipsis
  bool isDrawn = true;        // false for a line feed
  bool joinsPrevious = false; // it belongs on the one before it, and no caret goes between
};

struct TextLine
{
  std::size_t firstGlyph = 0;
  std::size_t glyphCount = 0;
  std::int64_t topSteps = 0; // from the text's origin
  std::int64_t heightSteps = 0;
  std::int64_t baselineSteps = 0;
  std::int64_t leftSteps = 0;
  std::int64_t widthSteps = 0; // without the spaces at its end
  std::uint32_t firstByte = 0;
  std::uint32_t endByte = 0; // of what it shows, after its line feed if it has one
  bool endsWithLineFeed = false;
};

/// A place for the caret, from the text's origin.
struct CaretPlace
{
  std::int64_t xSteps = 0;
  std::int64_t topSteps = 0;
  std::int64_t heightSteps = 0;
};

class TextLayout
{
public:
  TextLayout(const TextBlock& _text, const FontSet& _fonts) noexcept;

  [[nodiscard]] std::span<const TextLine> Lines() const noexcept;
  [[nodiscard]] std::span<const PlacedGlyph> GlyphsOf(const TextLine& _line) const noexcept;

  /// The width of the longest line, and the height of all.
  [[nodiscard]] std::int64_t WidthSteps() const noexcept;
  [[nodiscard]] std::int64_t HeightSteps() const noexcept;

  /// Whether some of the text is not shown.
  [[nodiscard]] bool IsCut() const noexcept;

  /// Where the caret is drawn that stands before the byte at `_offsetBytes`.
  [[nodiscard]] CaretPlace CaretAt(std::uint32_t _offsetBytes) const noexcept;

  /// The place in the text, in bytes, that is nearest to a point given from the text's origin.
  [[nodiscard]] std::uint32_t OffsetAt(std::int64_t _xSteps, std::int64_t _ySteps) const noexcept;

  /// Where on `_line` the byte at `_offsetBytes` begins: its end when that is after it.
  [[nodiscard]] std::int64_t XOnLine(const TextLine& _line, std::uint32_t _offsetBytes) const noexcept;

private:
  std::vector<PlacedGlyph> m_glyphs;
  std::vector<TextLine> m_lines;
  bool m_isCut = false;
};

} // namespace Neuron::Drawing
