// Drawing/FontSet.cpp
#include "pch.h"
#include "Drawing/FontSet.h"

#include <algorithm>
#include <tuple>
#include <utility>

namespace Neuron::Drawing
{
namespace
{

/// The furthest a contour's segments reach, and the work of their edges.
class ExtentMeter
{
public:
  void Add(const Contour& _contour) noexcept
  {
    Reach(_contour.start);
    Point from = _contour.start;
    for (const Segment& segment : _contour.segments)
    {
      std::int32_t low = std::min(from.y, segment.end.y);
      std::int32_t high = std::max(from.y, segment.end.y);
      if (segment.kind != SegmentKind::Line)
      {
        Reach(segment.first);
        low = std::min(low, segment.first.y);
        high = std::max(high, segment.first.y);
      }
      if (segment.kind == SegmentKind::Cubic)
      {
        Reach(segment.second);
        low = std::min(low, segment.second.y);
        high = std::max(high, segment.second.y);
      }
      Reach(segment.end);
      m_extent.crossedHeight += (std::int64_t{high} - low) * static_cast<std::int64_t>(segment.kind);
      from = segment.end;
    }
    m_extent.crossedHeight += std::abs(std::int64_t{from.y} - _contour.start.y);
  }

  [[nodiscard]] const GlyphExtent& Extent() const noexcept
  {
    return m_extent;
  }

private:
  void Reach(Point _point) noexcept
  {
    m_extent.left = m_hasPoint ? std::min(m_extent.left, _point.x) : _point.x;
    m_extent.right = m_hasPoint ? std::max(m_extent.right, _point.x) : _point.x;
    m_extent.bottom = m_hasPoint ? std::min(m_extent.bottom, _point.y) : _point.y;
    m_extent.top = m_hasPoint ? std::max(m_extent.top, _point.y) : _point.y;
    m_hasPoint = true;
  }

  GlyphExtent m_extent;
  bool m_hasPoint = false;
};

/// The measures of `_glyph`, or nothing when it breaks a rule. `_reach` is the furthest a point may be from zero.
[[nodiscard]] std::optional<GlyphExtent> Measure(const Glyph& _glyph, std::int32_t _reach) noexcept
{
  if (_glyph.advance < 0 || _glyph.advance > _reach)
  {
    return std::nullopt;
  }
  ExtentMeter meter;
  std::size_t segmentCount = 0;
  for (const Contour& contour : _glyph.outline)
  {
    segmentCount += contour.segments.size() + 1;
    if (!contour.isClosed || segmentCount > GLYPH_SEGMENT_COUNT_MAX)
    {
      return std::nullopt;
    }
    meter.Add(contour);
  }
  const GlyphExtent extent = meter.Extent();
  const bool isInReach = extent.left >= -_reach && extent.right <= _reach && extent.bottom >= -_reach && extent.top <= _reach;
  return isInReach ? std::optional(extent) : std::nullopt;
}

[[nodiscard]] bool HasGoodMeasures(const Face& _face) noexcept
{
  if (_face.unitsPerEm < DESIGN_UNITS_PER_EM_MIN || _face.unitsPerEm > DESIGN_UNITS_PER_EM_MAX)
  {
    return false;
  }
  const std::int32_t reach = _face.unitsPerEm * DESIGN_EMS_MAX;
  const auto isMeasure = [reach](std::int32_t _measure) noexcept { return _measure >= 0 && _measure <= reach; };
  return _face.ascent > 0 && isMeasure(_face.ascent) && isMeasure(_face.descent) && isMeasure(_face.lineGap) &&
         isMeasure(_face.underlineTop) && isMeasure(_face.strikeTop) && _face.lineThickness > 0 && isMeasure(_face.lineThickness) &&
         _face.weight >= FONT_WEIGHT_MIN && _face.weight <= FONT_WEIGHT_MAX;
}

} // namespace

std::optional<FontSet> FontSet::Make(std::vector<Face> _faces) noexcept
{
  if (_faces.empty() || _faces.size() > FACE_COUNT_MAX)
  {
    return std::nullopt;
  }
  FontSet fonts;
  for (const Face& face : _faces)
  {
    if (!HasGoodMeasures(face) || face.glyphs.empty() || face.glyphs.size() > GLYPH_COUNT_MAX)
    {
      return std::nullopt;
    }
    std::vector<GlyphExtent>& extents = fonts.m_extents.emplace_back();
    for (std::size_t index = 0; index < face.glyphs.size(); ++index)
    {
      const std::optional<GlyphExtent> extent = Measure(face.glyphs[index], face.unitsPerEm * DESIGN_EMS_MAX);
      const bool isInOrder = index < 2 || face.glyphs[index - 1].codePoint < face.glyphs[index].codePoint;
      if (!extent || !isInOrder)
      {
        return std::nullopt;
      }
      extents.push_back(*extent);
    }
  }
  fonts.m_faces = std::move(_faces);
  return fonts;
}

std::uint16_t FontSet::FaceFor(const TextStyle& _style) const noexcept
{
  const auto distance = [&_style](const Face& _face) noexcept
  {
    const std::uint32_t heavier = std::max(_face.weight, _style.weight);
    const std::uint32_t lighter = std::min(_face.weight, _style.weight);
    return std::tuple(_face.family != _style.family, _face.slant != _style.slant, heavier - lighter, _face.weight);
  };
  std::size_t best = 0;
  for (std::size_t index = 1; index < m_faces.size(); ++index)
  {
    if (distance(m_faces[index]) < distance(m_faces[best]))
    {
      best = index;
    }
  }
  return static_cast<std::uint16_t>(best);
}

GlyphPlace FontSet::GlyphFor(std::uint16_t _face, std::uint32_t _codePoint) const noexcept
{
  const std::span<const Glyph> named = std::span(m_faces[_face].glyphs).subspan(1);
  const auto found = std::ranges::lower_bound(named, _codePoint, {}, &Glyph::codePoint);
  if (found == named.end() || found->codePoint != _codePoint)
  {
    return {.face = _face, .glyph = 0};
  }
  return {.face = _face, .glyph = static_cast<std::uint32_t>(found - named.begin()) + 1};
}

const Face& FontSet::FaceAt(std::uint16_t _face) const noexcept
{
  return m_faces[_face];
}

const Glyph& FontSet::GlyphAt(GlyphPlace _place) const noexcept
{
  return m_faces[_place.face].glyphs[_place.glyph];
}

const GlyphExtent& FontSet::ExtentAt(GlyphPlace _place) const noexcept
{
  return m_extents[_place.face][_place.glyph];
}

} // namespace Neuron::Drawing
