// Drawing/FontFile.cpp
#include "pch.h"
#include "Drawing/FontFile.h"
#include "Drawing/IntegerMath.h"

#include <algorithm>
#include <array>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace Neuron::Drawing
{
namespace
{

constexpr std::uint32_t TRUETYPE_VERSION = 0x00010000;
constexpr std::size_t FILE_HEADER_BYTES = 12;
constexpr std::size_t TABLE_ENTRY_BYTES = 16;
constexpr std::uint32_t CODE_POINT_MAX = 0x10FFFF;

/// A part of the file. What is read outside it is 0 and is remembered, so that it is asked once, at the end of a step,
/// whether all of the step was there.
class Bytes
{
public:
  Bytes() noexcept = default;
  explicit Bytes(std::span<const std::uint8_t> _bytes) noexcept
    : m_bytes(_bytes)
  {
  }

  [[nodiscard]] std::uint32_t U8(std::size_t _at) noexcept
  {
    if (_at >= m_bytes.size())
    {
      m_isShort = true;
      return 0;
    }
    return m_bytes[_at];
  }
  [[nodiscard]] std::uint32_t U16(std::size_t _at) noexcept
  {
    return (U8(_at) << 8u) | U8(_at + 1);
  }
  [[nodiscard]] std::uint32_t U32(std::size_t _at) noexcept
  {
    return (U16(_at) << 16u) | U16(_at + 2);
  }
  [[nodiscard]] std::int32_t I8(std::size_t _at) noexcept
  {
    return static_cast<std::int8_t>(U8(_at));
  }
  [[nodiscard]] std::int32_t I16(std::size_t _at) noexcept
  {
    return static_cast<std::int16_t>(U16(_at));
  }

  /// Nothing when some of it is outside.
  [[nodiscard]] std::optional<Bytes> Part(std::size_t _at, std::size_t _byteCount) const noexcept
  {
    if (_at > m_bytes.size() || _byteCount > m_bytes.size() - _at)
    {
      return std::nullopt;
    }
    return Bytes(m_bytes.subspan(_at, _byteCount));
  }

  [[nodiscard]] std::size_t Size() const noexcept
  {
    return m_bytes.size();
  }
  [[nodiscard]] bool IsShort() const noexcept
  {
    return m_isShort;
  }

private:
  std::span<const std::uint8_t> m_bytes;
  bool m_isShort = false;
};

/// One number of a curve's outline: a corner or a point that a curve bends towards.
struct OutlinePoint
{
  Point place;
  bool isOnCurve = false;
};

[[nodiscard]] Point Middle(Point _first, Point _second) noexcept
{
  return {.x = static_cast<std::int32_t>(FloorDivide(std::int64_t{_first.x} + _second.x, 2)),
          .y = static_cast<std::int32_t>(FloorDivide(std::int64_t{_first.y} + _second.y, 2))};
}

/// Between two points that a curve bends towards, the curve passes through their middle, and the file leaves that out.
[[nodiscard]] Contour ContourOf(std::span<const OutlinePoint> _points) noexcept
{
  Contour contour{.start = {}, .isClosed = true, .segments = {}};
  const auto corner = std::ranges::find(_points, true, &OutlinePoint::isOnCurve);
  // The point the walk begins after. A contour with no corner at all begins between its last point and its first.
  const bool hasCorner = corner != _points.end();
  const std::size_t first = hasCorner ? static_cast<std::size_t>(corner - _points.begin()) + 1 : 0;
  contour.start = hasCorner ? corner->place : Middle(_points.back().place, _points.front().place);
  std::optional<Point> bend;
  const auto goTo = [&contour, &bend](Point _end) noexcept
  {
    contour.segments.push_back(
      {.kind = bend ? SegmentKind::Quadratic : SegmentKind::Line, .first = bend.value_or(Point{}), .second = {}, .end = _end});
    bend.reset();
  };
  const std::size_t walkedCount = hasCorner ? _points.size() - 1 : _points.size();
  for (std::size_t index = 0; index < walkedCount; ++index)
  {
    const OutlinePoint& point = _points[(first + index) % _points.size()];
    if (point.isOnCurve)
    {
      goTo(point.place);
      continue;
    }
    if (bend)
    {
      goTo(Middle(*bend, point.place));
    }
    bend = point.place;
  }
  if (bend)
  {
    goTo(contour.start);
  }
  return contour;
}

class FontReader
{
public:
  explicit FontReader(std::span<const std::uint8_t> _file) noexcept
    : m_file(_file)
  {
  }

  [[nodiscard]] FontFault Read(const FaceKind& _kind, Face& _outFace) noexcept
  {
    _outFace.family = _kind.family;
    _outFace.weight = _kind.weight;
    _outFace.slant = _kind.slant;
    if (m_file.Size() > FONT_FILE_BYTES_MAX)
    {
      return FontFault::TooLarge;
    }
    FontFault fault = FindTables();
    fault = fault == FontFault::None ? ReadMeasures(_outFace) : fault;
    fault = fault == FontFault::None ? ReadCodePoints() : fault;
    return fault == FontFault::None ? ReadGlyphs(_outFace) : fault;
  }

private:
  /// A code point and the glyph in the file that is drawn for it.
  struct Mapped
  {
    std::uint32_t codePoint = 0;
    std::uint32_t glyph = 0;
  };
  /// Where in `cmap` a table of code points is, and how it is written.
  struct CodePointTable
  {
    std::size_t at = 0;
    std::uint32_t format = 0;
  };

  [[nodiscard]] FontFault FindTables() noexcept
  {
    if (m_file.U32(0) != TRUETYPE_VERSION)
    {
      return FontFault::NotAFont;
    }
    const std::size_t tableCount = m_file.U16(4);
    const std::array<std::pair<std::string_view, Bytes*>, 9> wanted{{{"head", &m_head},
                                                                     {"hhea", &m_horizontalHeader},
                                                                     {"maxp", &m_profile},
                                                                     {"hmtx", &m_advances},
                                                                     {"cmap", &m_codePoints},
                                                                     {"loca", &m_places},
                                                                     {"glyf", &m_outlines},
                                                                     {"OS/2", &m_systemMeasures},
                                                                     {"post", &m_underline}}};
    std::size_t foundCount = 0;
    for (std::size_t index = 0; index < tableCount; ++index)
    {
      const std::size_t entry = FILE_HEADER_BYTES + index * TABLE_ENTRY_BYTES;
      const std::uint32_t tag = m_file.U32(entry);
      for (const auto& [name, table] : wanted)
      {
        if (tag != TagOf(name))
        {
          continue;
        }
        const std::optional<Bytes> part = m_file.Part(m_file.U32(entry + 8), m_file.U32(entry + 12));
        if (!part)
        {
          return FontFault::Truncated;
        }
        if (table->Size() != 0)
        {
          return FontFault::Malformed; // twice the same table
        }
        *table = *part;
        foundCount += part->Size() != 0 ? 1 : 0;
      }
    }
    if (m_file.IsShort())
    {
      return FontFault::Truncated;
    }
    return foundCount == wanted.size() ? FontFault::None : FontFault::Missing;
  }

  [[nodiscard]] static std::uint32_t TagOf(std::string_view _name) noexcept
  {
    std::uint32_t tag = 0;
    for (const char letter : _name)
    {
      tag = (tag << 8u) | static_cast<std::uint8_t>(letter);
    }
    return tag;
  }

  [[nodiscard]] FontFault ReadMeasures(Face& _outFace) noexcept
  {
    _outFace.unitsPerEm = static_cast<std::int32_t>(m_head.U16(18));
    const std::uint32_t placeFormat = m_head.U16(50);
    m_hasLongPlaces = placeFormat == 1;
    _outFace.ascent = m_horizontalHeader.I16(4);
    _outFace.descent = -m_horizontalHeader.I16(6);
    _outFace.lineGap = m_horizontalHeader.I16(8);
    m_advanceCount = m_horizontalHeader.U16(34);
    m_glyphCount = m_profile.U16(4);
    _outFace.strikeTop = m_systemMeasures.I16(28);
    _outFace.underlineTop = -m_underline.I16(8);
    _outFace.lineThickness = m_underline.I16(10);
    if (m_head.IsShort() || m_horizontalHeader.IsShort() || m_profile.IsShort() || m_systemMeasures.IsShort() || m_underline.IsShort())
    {
      return FontFault::Truncated;
    }
    if (placeFormat > 1 || m_glyphCount == 0 || m_advanceCount == 0 || m_advanceCount > m_glyphCount)
    {
      return FontFault::Malformed;
    }
    // Four bytes for each glyph with an advance of its own, and two for the others, which have the last one's.
    const std::size_t advanceBytes = m_advanceCount * 4 + (m_glyphCount - m_advanceCount) * 2;
    const std::size_t placeBytes = (m_glyphCount + 1) * (m_hasLongPlaces ? 4 : 2);
    return m_advances.Size() < advanceBytes || m_places.Size() < placeBytes ? FontFault::Truncated : FontFault::None;
  }

  // ── Which glyph a code point has ──

  [[nodiscard]] FontFault ReadCodePoints() noexcept
  {
    const std::optional<CodePointTable> table = BestCodePointTable();
    if (m_codePoints.IsShort())
    {
      return FontFault::Truncated;
    }
    if (!table)
    {
      return FontFault::Missing;
    }
    const FontFault fault = table->format == 12 ? ReadGroups(table->at) : ReadStretches(table->at);
    if (fault != FontFault::None)
    {
      return fault;
    }
    return m_codePoints.IsShort() ? FontFault::Truncated : FontFault::None;
  }

  /// The table with all of Unicode (format 12) if there is one, or else the one with its first 65,536 (format 4).
  [[nodiscard]] std::optional<CodePointTable> BestCodePointTable() noexcept
  {
    std::optional<CodePointTable> best;
    const std::size_t tableCount = m_codePoints.U16(2);
    for (std::size_t index = 0; index < tableCount && !m_codePoints.IsShort(); ++index)
    {
      const std::size_t entry = 4 + index * 8;
      const std::uint32_t platform = m_codePoints.U16(entry);
      const std::uint32_t encoding = m_codePoints.U16(entry + 2);
      const std::size_t at = m_codePoints.U32(entry + 4);
      const bool isUnicode = platform == 0 || (platform == 3 && (encoding == 1 || encoding == 10));
      if (!isUnicode)
      {
        continue;
      }
      const std::uint32_t format = m_codePoints.U16(at);
      if ((format == 4 || format == 12) && (!best || format > best->format))
      {
        best = CodePointTable{.at = at, .format = format};
      }
    }
    return best;
  }

  /// False when it is out of order or the face would have too many. Glyph 0 stands for a letter that is not there.
  [[nodiscard]] FontFault Map(std::uint32_t _codePoint, std::uint32_t _glyph) noexcept
  {
    if (_glyph == 0)
    {
      return FontFault::None;
    }
    if (_glyph >= m_glyphCount || _codePoint > CODE_POINT_MAX || (!m_mapped.empty() && m_mapped.back().codePoint >= _codePoint))
    {
      return FontFault::Malformed;
    }
    if (m_mapped.size() + 1 >= GLYPH_COUNT_MAX)
    {
      return FontFault::TooLarge;
    }
    m_mapped.push_back({.codePoint = _codePoint, .glyph = _glyph});
    return FontFault::None;
  }

  /// Format 12: groups of code points that follow each other, and so do their glyphs.
  [[nodiscard]] FontFault ReadGroups(std::size_t _at) noexcept
  {
    const std::size_t groupCount = m_codePoints.U32(_at + 12);
    for (std::size_t index = 0; index < groupCount; ++index)
    {
      const std::size_t group = _at + 16 + index * 12;
      const std::uint32_t first = m_codePoints.U32(group);
      const std::uint32_t last = m_codePoints.U32(group + 4);
      const std::uint32_t firstGlyph = m_codePoints.U32(group + 8);
      if (m_codePoints.IsShort())
      {
        return FontFault::Truncated;
      }
      if (first > last || last > CODE_POINT_MAX || firstGlyph >= m_glyphCount || last - first >= m_glyphCount - firstGlyph)
      {
        return FontFault::Malformed;
      }
      for (std::uint32_t codePoint = first; codePoint <= last; ++codePoint)
      {
        if (const FontFault fault = Map(codePoint, firstGlyph + (codePoint - first)); fault != FontFault::None)
        {
          return fault;
        }
      }
    }
    return FontFault::None;
  }

  /// Format 4: four lists beside each other with a stretch's last code point, its first, what to add to a code point for
  /// its glyph, and how far on from this very entry a list of glyphs is, or 0.
  [[nodiscard]] FontFault ReadStretches(std::size_t _at) noexcept
  {
    const std::size_t doubleCount = m_codePoints.U16(_at + 6);
    const std::size_t lastAt = _at + 14;
    const std::size_t firstAt = lastAt + doubleCount + 2;
    const std::size_t addAt = firstAt + doubleCount;
    const std::size_t onwardAt = addAt + doubleCount;
    if (doubleCount % 2 != 0)
    {
      return FontFault::Malformed;
    }
    for (std::size_t offset = 0; offset < doubleCount; offset += 2)
    {
      const std::uint32_t last = m_codePoints.U16(lastAt + offset);
      const std::uint32_t first = m_codePoints.U16(firstAt + offset);
      const std::uint32_t add = m_codePoints.U16(addAt + offset);
      const std::size_t onward = m_codePoints.U16(onwardAt + offset);
      if (m_codePoints.IsShort())
      {
        return FontFault::Truncated;
      }
      if (first > last)
      {
        return FontFault::Malformed;
      }
      if (first == 0xFFFF)
      {
        break; // the last stretch is only there to end the list, and what it says of a glyph is often nonsense
      }
      for (std::uint32_t codePoint = first; codePoint <= last; ++codePoint)
      {
        std::uint32_t glyph = codePoint;
        if (onward != 0)
        {
          glyph = m_codePoints.U16(onwardAt + offset + onward + std::size_t{codePoint - first} * 2);
        }
        // A 0 in the list stays one: nothing is added to it.
        glyph = onward != 0 && glyph == 0 ? 0 : (glyph + add) & 0xFFFFu;
        if (const FontFault fault = Map(codePoint, glyph); fault != FontFault::None)
        {
          return fault;
        }
      }
    }
    return FontFault::None;
  }

  // ── What a glyph looks like ──

  [[nodiscard]] FontFault ReadGlyphs(Face& _outFace) noexcept
  {
    _outFace.glyphs.reserve(m_mapped.size() + 1);
    // First the one for a letter that is not there.
    if (const FontFault fault = AddGlyph({.codePoint = 0, .glyph = 0}, _outFace); fault != FontFault::None)
    {
      return fault;
    }
    for (const Mapped& mapped : m_mapped)
    {
      if (const FontFault fault = AddGlyph(mapped, _outFace); fault != FontFault::None)
      {
        return fault;
      }
    }
    return FontFault::None;
  }

  [[nodiscard]] FontFault AddGlyph(const Mapped& _mapped, Face& _outFace) noexcept
  {
    const std::size_t advanceIndex = std::min<std::size_t>(_mapped.glyph, m_advanceCount - 1);
    Glyph glyph{.codePoint = _mapped.codePoint, .advance = static_cast<std::int32_t>(m_advances.U16(advanceIndex * 4)), .outline = {}};
    m_glyphSegmentCount = 0;
    const FontFault fault = ReadOutline(_mapped.glyph, {}, true, glyph.outline);
    m_segmentCount += m_glyphSegmentCount;
    if (fault != FontFault::None)
    {
      return fault;
    }
    if (m_segmentCount > FACE_SEGMENT_COUNT_MAX)
    {
      return FontFault::TooLarge;
    }
    _outFace.glyphs.push_back(std::move(glyph));
    return FontFault::None;
  }

  /// Adds the outline, moved by `_offset`. A part of a letter has no parts itself.
  [[nodiscard]] FontFault ReadOutline(std::uint32_t _glyph, Point _offset, bool _mayHaveParts, Path& _outPath) noexcept
  {
    if (_glyph >= m_glyphCount)
    {
      return FontFault::Malformed;
    }
    const std::size_t from = PlaceOf(_glyph);
    const std::size_t to = PlaceOf(std::size_t{_glyph} + 1);
    if (from == to)
    {
      return FontFault::None; // a space
    }
    std::optional<Bytes> outline = to > from ? m_outlines.Part(from, to - from) : std::nullopt;
    if (!outline)
    {
      return FontFault::Truncated;
    }
    const std::int32_t contourCount = outline->I16(0);
    if (contourCount >= 0)
    {
      return ReadContours(*outline, static_cast<std::size_t>(contourCount), _offset, _outPath);
    }
    return _mayHaveParts ? ReadParts(*outline, _outPath) : FontFault::Unsupported;
  }

  [[nodiscard]] std::size_t PlaceOf(std::size_t _glyph) noexcept
  {
    return m_hasLongPlaces ? m_places.U32(_glyph * 4) : std::size_t{m_places.U16(_glyph * 2)} * 2;
  }

  [[nodiscard]] FontFault ReadParts(Bytes& _outline, Path& _outPath) noexcept
  {
    constexpr std::uint32_t ARE_WORDS = 1u << 0u;
    constexpr std::uint32_t ARE_OFFSETS = 1u << 1u; // and not the numbers of two points that are laid on each other
    constexpr std::uint32_t HAS_SCALE = (1u << 3u) | (1u << 6u) | (1u << 7u);
    constexpr std::uint32_t HAS_MORE = 1u << 5u;
    std::size_t at = 10;
    for (std::size_t count = 0; count < GLYPH_PART_COUNT_MAX; ++count)
    {
      const std::uint32_t flags = _outline.U16(at);
      const std::uint32_t glyph = _outline.U16(at + 2);
      const bool areWords = (flags & ARE_WORDS) != 0;
      const Point offset =
        areWords ? Point{.x = _outline.I16(at + 4), .y = _outline.I16(at + 6)} : Point{.x = _outline.I8(at + 4), .y = _outline.I8(at + 5)};
      if (_outline.IsShort())
      {
        return FontFault::Truncated;
      }
      if ((flags & ARE_OFFSETS) == 0 || (flags & HAS_SCALE) != 0)
      {
        return FontFault::Unsupported;
      }
      if (const FontFault fault = ReadOutline(glyph, offset, false, _outPath); fault != FontFault::None)
      {
        return fault;
      }
      if ((flags & HAS_MORE) == 0)
      {
        return FontFault::None;
      }
      at += areWords ? 8 : 6;
    }
    return FontFault::TooLarge;
  }

  [[nodiscard]] FontFault ReadContours(Bytes& _outline, std::size_t _contourCount, Point _offset, Path& _outPath) noexcept
  {
    if (_contourCount == 0)
    {
      return FontFault::None;
    }
    // A curve with no corner is one segment for each point, and none is ever more than that. The start counts as one.
    const std::size_t pointCount = std::size_t{_outline.U16(10 + (_contourCount - 1) * 2)} + 1;
    m_glyphSegmentCount += pointCount + _contourCount;
    if (_outline.IsShort())
    {
      return FontFault::Truncated;
    }
    if (m_glyphSegmentCount > GLYPH_SEGMENT_COUNT_MAX)
    {
      return FontFault::TooLarge;
    }
    const std::size_t hintBytesAt = 10 + _contourCount * 2;
    const std::vector<OutlinePoint> points = ReadPoints(_outline, hintBytesAt + 2 + _outline.U16(hintBytesAt), pointCount, _offset);
    if (_outline.IsShort())
    {
      return FontFault::Truncated;
    }
    std::size_t first = 0;
    for (std::size_t index = 0; index < _contourCount; ++index)
    {
      const std::size_t end = std::size_t{_outline.U16(10 + index * 2)} + 1;
      if (end <= first || end > pointCount)
      {
        return FontFault::Malformed;
      }
      _outPath.push_back(ContourOf(std::span(points).subspan(first, end - first)));
      first = end;
    }
    return FontFault::None;
  }

  /// First what is said of each point, then all of their x and then all of their y, each from the one before it.
  [[nodiscard]] static std::vector<OutlinePoint> ReadPoints(Bytes& _outline, std::size_t _at, std::size_t _pointCount,
                                                            Point _offset) noexcept
  {
    constexpr std::uint32_t ON_CURVE = 1u << 0u;
    constexpr std::uint32_t X_IS_BYTE = 1u << 1u;
    constexpr std::uint32_t Y_IS_BYTE = 1u << 2u;
    constexpr std::uint32_t REPEATS = 1u << 3u;
    constexpr std::uint32_t X_IS_SAME = 1u << 4u; // or, of a byte, that it is not negative
    constexpr std::uint32_t Y_IS_SAME = 1u << 5u;
    std::size_t at = _at;
    std::vector<std::uint32_t> flags;
    flags.reserve(_pointCount);
    while (flags.size() < _pointCount && !_outline.IsShort())
    {
      const std::uint32_t flag = _outline.U8(at++);
      const std::size_t moreCount = (flag & REPEATS) != 0 ? _outline.U8(at++) : 0;
      flags.insert(flags.end(), std::min(moreCount + 1, _pointCount - flags.size()), flag);
    }
    flags.resize(_pointCount);
    const auto next = [&_outline, &at](std::uint32_t _flag, std::uint32_t _isByte, std::uint32_t _isSame) noexcept -> std::int32_t
    {
      if ((_flag & _isByte) != 0)
      {
        const auto step = static_cast<std::int32_t>(_outline.U8(at));
        at += 1;
        return (_flag & _isSame) != 0 ? step : -step;
      }
      if ((_flag & _isSame) != 0)
      {
        return 0;
      }
      const std::int32_t step = _outline.I16(at);
      at += 2;
      return step;
    };
    std::vector<OutlinePoint> points(_pointCount);
    // At most 1,024 points of 16 bits each, so the sums are far from the end of 32.
    std::int32_t x = _offset.x;
    for (std::size_t index = 0; index < _pointCount; ++index)
    {
      x += next(flags[index], X_IS_BYTE, X_IS_SAME);
      points[index] = {.place = {.x = x, .y = 0}, .isOnCurve = (flags[index] & ON_CURVE) != 0};
    }
    std::int32_t y = _offset.y;
    for (std::size_t index = 0; index < _pointCount; ++index)
    {
      y += next(flags[index], Y_IS_BYTE, Y_IS_SAME);
      points[index].place.y = y;
    }
    return points;
  }

  Bytes m_file;
  Bytes m_head;
  Bytes m_horizontalHeader;
  Bytes m_profile;
  Bytes m_advances;
  Bytes m_codePoints;
  Bytes m_places;
  Bytes m_outlines;
  Bytes m_systemMeasures;
  Bytes m_underline;
  std::size_t m_glyphCount = 0;
  std::size_t m_advanceCount = 0;
  bool m_hasLongPlaces = false;
  std::vector<Mapped> m_mapped;
  std::size_t m_glyphSegmentCount = 0;
  std::size_t m_segmentCount = 0;
};

} // namespace

std::expected<Face, FontFault> ReadFontFile(std::span<const std::uint8_t> _file, const FaceKind& _kind) noexcept
{
  Face face;
  FontReader reader(_file);
  if (const FontFault fault = reader.Read(_kind, face); fault != FontFault::None)
  {
    return std::unexpected(fault);
  }
  return face;
}

} // namespace Neuron::Drawing
