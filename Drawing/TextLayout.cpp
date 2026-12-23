// Drawing/TextLayout.cpp
#include "pch.h"
#include "Drawing/TextLayout.h"
#include "Drawing/IntegerMath.h"
#include "Drawing/Utf8.h"

#include <algorithm>

namespace Neuron::Drawing
{
namespace
{

constexpr std::uint32_t LINE_FEED = 0x0A;
constexpr std::uint32_t TAB = 0x09;
constexpr std::uint32_t SPACE = 0x20;
constexpr std::uint32_t HYPHEN_MINUS = 0x2D;
constexpr std::uint32_t HYPHEN = 0x2010;
constexpr std::uint32_t ELLIPSIS = 0x2026;
constexpr std::uint32_t TAB_SPACE_COUNT = 4;

/// What a code point does to the line it is on.
enum class Break : std::uint8_t
{
  None,
  AfterSpace, // the line may end after it, and it does not count in the line's width there
  After,      // the line may end after it
  Line        // the line ends here
};

struct CodePointRange
{
  std::uint32_t first = 0;
  std::uint32_t last = 0;
};

/// The marks that are drawn on the letter before them, the joiners and the variation selectors: the blocks that hold
/// nothing else. The marks of single scripts are not here (ADR-121).
constexpr CodePointRange JOINING[] = {{0x0300, 0x036F}, {0x1AB0, 0x1AFF}, {0x1DC0, 0x1DFF}, {0x200C, 0x200D},
                                      {0x20D0, 0x20FF}, {0xFE00, 0xFE0F}, {0xFE20, 0xFE2F}, {0xE0100, 0xE01EF}};

[[nodiscard]] bool JoinsPrevious(std::uint32_t _codePoint) noexcept
{
  return std::ranges::any_of(JOINING, [_codePoint](const CodePointRange& _range) noexcept
                             { return _codePoint >= _range.first && _codePoint <= _range.last; });
}

[[nodiscard]] Break BreakOf(std::uint32_t _codePoint) noexcept
{
  switch (_codePoint)
  {
  case LINE_FEED:
    return Break::Line;
  case SPACE:
  case TAB:
    return Break::AfterSpace;
  case HYPHEN_MINUS:
  case HYPHEN:
    return Break::After;
  default:
    return Break::None;
  }
}

/// `_design` units of a face as steps, for text of `_sizeSteps`.
[[nodiscard]] std::int64_t ToSteps(std::int32_t _design, std::uint32_t _sizeSteps, const Face& _face) noexcept
{
  return RoundDivide(std::int64_t{_design} * _sizeSteps, _face.unitsPerEm);
}

struct LineMeasures
{
  std::int64_t ascent = 0;
  std::int64_t descent = 0;
  std::int64_t gap = 0;

  void Include(const LineMeasures& _other) noexcept
  {
    ascent = std::max(ascent, _other.ascent);
    descent = std::max(descent, _other.descent);
    gap = std::max(gap, _other.gap);
  }
};

/// Takes a text apart and builds its lines, from the top down.
class LineBuilder
{
public:
  LineBuilder(const TextBlock& _text, const FontSet& _fonts, std::vector<PlacedGlyph>& _outGlyphs,
              std::vector<TextLine>& _outLines) noexcept
    : m_text(_text),
      m_fonts(_fonts),
      m_outGlyphs(_outGlyphs),
      m_outLines(_outLines)
  {
    for (const TextRun& run : _text.runs)
    {
      AddRun(run);
    }
  }

  /// Whether some of the text did not get a place.
  [[nodiscard]] bool Build() noexcept
  {
    bool isCut = false;
    std::size_t first = 0;
    bool isLast = false;
    while (!isLast)
    {
      const std::size_t end = EndOfLine(first);
      const bool hasLineFeed = end > first && m_breaks[end - 1] == Break::Line;
      // Text that ends with a line feed has an empty line after it, where the caret can stand.
      isLast = end == m_glyphs.size() && !hasLineFeed;
      const bool isLineCut = !isLast && m_text.lineCountMax != 0 && m_outLines.size() + 1 >= m_text.lineCountMax;
      // An empty last line that finds no room is nothing that is not shown.
      const bool isTextLeft = isLineCut && end < m_glyphs.size();
      isCut = PlaceLine(first, end, isTextLeft) || isTextLeft || isCut;
      isLast = isLast || isLineCut;
      first = end;
    }
    return isCut;
  }

private:
  void AddRun(const TextRun& _run) noexcept
  {
    const std::uint16_t faceNumber = m_fonts.FaceFor(_run.style);
    const Face& face = m_fonts.FaceAt(faceNumber);
    const auto run = static_cast<std::uint32_t>(m_measures.size());
    m_faces.push_back(faceNumber);
    m_measures.push_back({.ascent = ToSteps(face.ascent, _run.style.sizeSteps, face),
                          .descent = ToSteps(face.descent, _run.style.sizeSteps, face),
                          .gap = ToSteps(face.lineGap, _run.style.sizeSteps, face)});
    std::size_t offsetBytes = 0;
    for (CodePoint next = CodePointAt(_run.text, 0); next.byteCount != 0; next = CodePointAt(_run.text, offsetBytes))
    {
      const Break kind = BreakOf(next.value);
      PlacedGlyph glyph = MakeGlyph(run, next.value == TAB || next.value == LINE_FEED ? SPACE : next.value);
      if (next.value == TAB)
      {
        glyph.advanceSteps *= TAB_SPACE_COUNT;
      }
      if (kind == Break::Line)
      {
        glyph.advanceSteps = 0;
      }
      glyph.isDrawn = kind != Break::Line;
      glyph.offsetBytes = m_textBytes + static_cast<std::uint32_t>(offsetBytes);
      glyph.byteCount = static_cast<std::uint8_t>(next.byteCount);
      const bool canJoin = !m_glyphs.empty() && m_breaks.back() != Break::Line;
      glyph.joinsPrevious = canJoin && JoinsPrevious(next.value);
      if (glyph.joinsPrevious)
      {
        // The line may then not end between the two, but it may after both.
        m_breaks.push_back(m_breaks.back());
        m_breaks[m_breaks.size() - 2] = Break::None;
      }
      else
      {
        m_breaks.push_back(kind);
      }
      m_glyphs.push_back(glyph);
      offsetBytes += next.byteCount;
    }
    m_textBytes += static_cast<std::uint32_t>(_run.text.size());
  }

  [[nodiscard]] PlacedGlyph MakeGlyph(std::uint32_t _run, std::uint32_t _codePoint) const noexcept
  {
    const GlyphPlace place = m_fonts.GlyphFor(m_faces[_run], _codePoint);
    const std::int64_t advance = ToSteps(m_fonts.GlyphAt(place).advance, m_text.runs[_run].style.sizeSteps, m_fonts.FaceAt(place.face));
    return {.advanceSteps = static_cast<std::uint32_t>(advance), .run = _run, .place = place};
  }

  /// The first glyph after the line that begins with `_first`. Never `_first` itself, unless the text ends there.
  [[nodiscard]] std::size_t EndOfLine(std::size_t _first) const noexcept
  {
    std::int64_t x = 0;
    std::size_t breakBefore = _first; // where the line can end, once it is past _first
    for (std::size_t index = _first; index < m_glyphs.size(); ++index)
    {
      const PlacedGlyph& glyph = m_glyphs[index];
      const bool isTooFar = m_text.wrap == TextWrap::Words && m_breaks[index] != Break::AfterSpace && m_breaks[index] != Break::Line &&
                            !glyph.joinsPrevious && x + glyph.advanceSteps > m_text.widthSteps;
      if (isTooFar && index > _first)
      {
        // A word that is longer than a line is broken where the line is full.
        return breakBefore > _first ? breakBefore : index;
      }
      x += glyph.advanceSteps;
      if (m_breaks[index] == Break::Line)
      {
        return index + 1;
      }
      if (m_breaks[index] != Break::None)
      {
        breakBefore = index + 1;
      }
    }
    return m_glyphs.size();
  }

  /// The width of the glyphs from `_first` on that were put on the line, without the spaces and the line feed at its end.
  [[nodiscard]] std::int64_t WidthFrom(std::size_t _first, std::size_t _end) const noexcept
  {
    std::size_t end = _end;
    while (end > _first && (m_breaks[end - 1] == Break::AfterSpace || m_breaks[end - 1] == Break::Line))
    {
      --end;
    }
    std::int64_t width = 0;
    for (std::size_t index = _first; index < end; ++index)
    {
      width += m_glyphs[index].advanceSteps;
    }
    return width;
  }

  /// Puts the glyphs from `_first` up to `_end` on a line of their own. Returns whether some were left out for an
  /// ellipsis, which there is when more text follows that is not shown, or when the line is too wide.
  [[nodiscard]] bool PlaceLine(std::size_t _first, std::size_t _end, bool _isTextLeft) noexcept
  {
    // An empty line is as high as the text around it: that of the glyph it would have held, or the last one.
    LineMeasures measures = m_measures[_first < m_glyphs.size() ? m_glyphs[_first].run : m_measures.size() - 1];
    for (std::size_t index = _first; index < _end; ++index)
    {
      measures.Include(m_measures[m_glyphs[index].run]);
    }
    TextLine line{.firstGlyph = m_outGlyphs.size(),
                  .topSteps = m_topSteps,
                  .heightSteps =
                    m_text.lineHeightSteps != 0 ? std::int64_t{m_text.lineHeightSteps} : measures.ascent + measures.descent + measures.gap,
                  .widthSteps = WidthFrom(_first, _end),
                  .firstByte = _first < m_glyphs.size() ? m_glyphs[_first].offsetBytes : m_textBytes,
                  .endByte = _end < m_glyphs.size() ? m_glyphs[_end].offsetBytes : m_textBytes,
                  .endsWithLineFeed = _end > _first && m_breaks[_end - 1] == Break::Line};
    line.baselineSteps = line.topSteps + FloorDivide(line.heightSteps - measures.ascent - measures.descent, 2) + measures.ascent;

    const bool hasEllipsis = m_text.overflow == TextOverflow::Ellipsis && (_isTextLeft || line.widthSteps > m_text.widthSteps);
    std::size_t end = _end;
    PlacedGlyph ellipsis;
    if (hasEllipsis)
    {
      end = EndBeforeEllipsis(_first, _end, ellipsis, line.widthSteps);
      line.endByte = ellipsis.offsetBytes;
      line.endsWithLineFeed = false;
    }

    const std::int64_t roomSteps = std::max<std::int64_t>(0, m_text.widthSteps - line.widthSteps);
    if (m_text.alignment != TextAlignment::Start)
    {
      line.leftSteps = m_text.alignment == TextAlignment::Center ? roomSteps / 2 : roomSteps;
    }
    std::int64_t x = line.leftSteps;
    const auto put = [this, &x](PlacedGlyph _glyph) noexcept
    {
      _glyph.xSteps = x;
      x += _glyph.advanceSteps;
      m_outGlyphs.push_back(_glyph);
    };
    std::for_each(m_glyphs.begin() + static_cast<std::ptrdiff_t>(_first), m_glyphs.begin() + static_cast<std::ptrdiff_t>(end), put);
    if (hasEllipsis)
    {
      put(ellipsis);
    }
    line.glyphCount = m_outGlyphs.size() - line.firstGlyph;
    m_topSteps += line.heightSteps;
    m_outLines.push_back(line);
    return hasEllipsis;
  }

  /// How many glyphs stay in front of an ellipsis, so that both fit if they can. The spaces in front of it go as well.
  [[nodiscard]] std::size_t EndBeforeEllipsis(std::size_t _first, std::size_t _end, PlacedGlyph& _outEllipsis,
                                              std::int64_t& _outWidthSteps) const noexcept
  {
    std::size_t end = _end;
    std::int64_t width = 0;
    for (std::size_t index = _first; index < _end; ++index)
    {
      width += m_glyphs[index].advanceSteps;
    }
    for (;;)
    {
      const std::uint32_t run = m_glyphs[end > _first ? end - 1 : _first].run;
      _outEllipsis = MakeGlyph(run, ELLIPSIS);
      _outEllipsis.offsetBytes = end < m_glyphs.size() ? m_glyphs[end].offsetBytes : m_textBytes;
      const bool isAfterSpace = end > _first && m_breaks[end - 1] != Break::None && m_breaks[end - 1] != Break::After;
      const bool isSplit = end < m_glyphs.size() && m_glyphs[end].joinsPrevious;
      const bool fits = width + _outEllipsis.advanceSteps <= m_text.widthSteps && !isAfterSpace && !isSplit;
      if (fits || end == _first)
      {
        _outWidthSteps = width + _outEllipsis.advanceSteps;
        return end;
      }
      --end;
      width -= m_glyphs[end].advanceSteps;
    }
  }

  const TextBlock& m_text;
  const FontSet& m_fonts;
  std::vector<PlacedGlyph>& m_outGlyphs;
  std::vector<TextLine>& m_outLines;
  std::vector<PlacedGlyph> m_glyphs;  // of the whole text, not yet placed
  std::vector<Break> m_breaks;        // beside them
  std::vector<std::uint16_t> m_faces; // beside the runs
  std::vector<LineMeasures> m_measures;
  std::uint32_t m_textBytes = 0;
  std::int64_t m_topSteps = 0;
};

} // namespace

TextLayout::TextLayout(const TextBlock& _text, const FontSet& _fonts) noexcept
{
  LineBuilder builder(_text, _fonts, m_glyphs, m_lines);
  m_isCut = builder.Build();
}

std::span<const TextLine> TextLayout::Lines() const noexcept
{
  return m_lines;
}

std::span<const PlacedGlyph> TextLayout::GlyphsOf(const TextLine& _line) const noexcept
{
  return std::span(m_glyphs).subspan(_line.firstGlyph, _line.glyphCount);
}

std::int64_t TextLayout::WidthSteps() const noexcept
{
  return std::ranges::max(m_lines, {}, &TextLine::widthSteps).widthSteps;
}

std::int64_t TextLayout::HeightSteps() const noexcept
{
  return m_lines.back().topSteps + m_lines.back().heightSteps;
}

bool TextLayout::IsCut() const noexcept
{
  return m_isCut;
}

std::int64_t TextLayout::XOnLine(const TextLine& _line, std::uint32_t _offsetBytes) const noexcept
{
  std::int64_t x = _line.leftSteps;
  for (const PlacedGlyph& glyph : GlyphsOf(_line))
  {
    if (glyph.offsetBytes >= _offsetBytes)
    {
      return glyph.xSteps;
    }
    x = glyph.xSteps + glyph.advanceSteps;
  }
  return x;
}

CaretPlace TextLayout::CaretAt(std::uint32_t _offsetBytes) const noexcept
{
  // The last line that begins at or before the place: where a line was broken, the caret is on the later one.
  const auto after = std::ranges::upper_bound(m_lines, _offsetBytes, {}, &TextLine::firstByte);
  const TextLine& line = after == m_lines.begin() ? m_lines.front() : *(after - 1);
  return {.xSteps = XOnLine(line, _offsetBytes), .topSteps = line.topSteps, .heightSteps = line.heightSteps};
}

std::uint32_t TextLayout::OffsetAt(std::int64_t _xSteps, std::int64_t _ySteps) const noexcept
{
  const auto after = std::ranges::upper_bound(m_lines, _ySteps, {}, &TextLine::topSteps);
  const TextLine& line = after == m_lines.begin() ? m_lines.front() : *(after - 1);
  const std::span<const PlacedGlyph> glyphs = GlyphsOf(line);
  std::uint32_t lastOffsetBytes = line.firstByte;
  for (const PlacedGlyph& glyph : glyphs)
  {
    if (glyph.joinsPrevious)
    {
      continue;
    }
    // Nearer to the glyph's start than to its end, or where nothing on this line comes after it.
    if (_xSteps < glyph.xSteps + glyph.advanceSteps / 2 || !glyph.isDrawn || glyph.byteCount == 0)
    {
      return glyph.offsetBytes;
    }
    lastOffsetBytes = glyph.offsetBytes;
  }
  // A line that was broken after a space ends before that space: the place after it is on the next line.
  const bool isBroken = &line != &m_lines.back() && !line.endsWithLineFeed;
  const bool endsWithSpace = isBroken && line.widthSteps < XOnLine(line, line.endByte) - line.leftSteps;
  return endsWithSpace ? lastOffsetBytes : line.endByte;
}

} // namespace Neuron::Drawing
