// Drawing/WorkMeter.cpp
//
// A line of samples meets a straight edge once, a quadratic curve twice and a cubic one three times at most, so the
// crossings of a shape are bounded by the heights of its segments without cutting them up.
#include "pch.h"
#include "Drawing/WorkMeter.h"
#include "Drawing/Coverage.h"
#include "Drawing/EdgeList.h"
#include "Drawing/TextPixels.h"

#include <algorithm>
#include <cstdlib>

namespace Neuron::Drawing
{
namespace
{

/// For each command and each glyph, whatever it draws: finding out that it draws nothing takes time too.
constexpr std::int64_t WORK_EACH = 64;

class PathMeter
{
public:
  PathMeter(const SceneElement& _element, const PixelScale& _scale) noexcept
    : m_element(_element),
      m_scale(_scale)
  {
  }

  void AddFill(const Path& _path) noexcept
  {
    for (const Contour& contour : _path)
    {
      PartPoint from = Reach(contour.start, 0);
      const PartPoint start = from;
      for (const Segment& segment : contour.segments)
      {
        const Bounds bounds = BoundsOf(from, segment, 0);
        const std::int64_t pieceCount = PieceCountOf(from, segment);
        m_edgeCount += pieceCount;
        m_crossings += RowsIn(bounds.top, bounds.bottom) * static_cast<std::int64_t>(segment.kind) * SAMPLE_LINES_PER_PIXEL;
        from = Reach(segment.end, 0);
      }
      m_edgeCount += 1;
      m_crossings += RowsIn(std::min(from.y, start.y), std::max(from.y, start.y)) * SAMPLE_LINES_PER_PIXEL;
    }
  }

  void AddStroke(const Path& _path, std::int64_t _radius) noexcept
  {
    const std::int64_t discEdgeCount = DiscEdgeCount(_radius);
    // A disc and the stroke that leads to it: each is met twice by a line at most.
    const auto addPieces = [this, discEdgeCount, _radius](const Bounds& _bounds, std::int64_t _pieceCount, std::int64_t _bend) noexcept
    {
      // With even steps along the curve no piece is higher than its degree times its share of the whole.
      const std::int64_t rowsOfPiece =
        (_bounds.bottom - _bounds.top) * _bend / (_pieceCount * PARTS_PER_PIXEL) + 2 * _radius / PARTS_PER_PIXEL + 2;
      const std::int64_t rows = std::min(rowsOfPiece, RowsIn(_bounds.top, _bounds.bottom));
      m_edgeCount += _pieceCount * (discEdgeCount + PEN_STROKE_EDGE_COUNT);
      m_crossings += _pieceCount * rows * 4 * SAMPLE_LINES_PER_PIXEL;
    };
    for (const Contour& contour : _path)
    {
      PartPoint from = Reach(contour.start, _radius);
      const PartPoint start = from;
      addPieces({.top = start.y - _radius, .bottom = start.y + _radius}, 1, 1);
      for (const Segment& segment : contour.segments)
      {
        const Bounds bounds = BoundsOf(from, segment, _radius);
        const std::int64_t pieceCount = PieceCountOf(from, segment);
        addPieces(bounds, pieceCount, static_cast<std::int64_t>(segment.kind));
        from = Reach(segment.end, _radius);
      }
      addPieces({.top = std::min(from.y, start.y) - _radius, .bottom = std::max(from.y, start.y) + _radius}, 1, 1);
    }
  }

  [[nodiscard]] ElementWork Total() const noexcept
  {
    const PixelRectangle reached{.left = ToPixelBelow(m_left),
                                 .top = ToPixelBelow(m_top),
                                 .right = ToPixelBelow(m_right + PARTS_PER_PIXEL - 1),
                                 .bottom = ToPixelBelow(m_bottom + PARTS_PER_PIXEL - 1)};
    return {.work = Intersect(reached, m_element.clip).PixelCount() + m_crossings + m_edgeCount, .edgeCount = m_edgeCount};
  }

private:
  struct Bounds
  {
    std::int64_t top = 0;
    std::int64_t bottom = 0;
  };

  [[nodiscard]] PartPoint Place(Point _point) const noexcept
  {
    return {.x = m_scale.XToParts(m_element.originXSteps + _point.x), .y = m_scale.YToParts(m_element.originYSteps + _point.y)};
  }

  PartPoint Reach(Point _point, std::int64_t _radius) noexcept
  {
    const PartPoint point = Place(_point);
    m_left = m_hasPoint ? std::min(m_left, point.x - _radius) : point.x - _radius;
    m_right = m_hasPoint ? std::max(m_right, point.x + _radius) : point.x + _radius;
    m_top = m_hasPoint ? std::min(m_top, point.y - _radius) : point.y - _radius;
    m_bottom = m_hasPoint ? std::max(m_bottom, point.y + _radius) : point.y + _radius;
    m_hasPoint = true;
    return point;
  }

  [[nodiscard]] std::int64_t PieceCountOf(PartPoint _from, const Segment& _segment) const noexcept
  {
    switch (_segment.kind)
    {
    case SegmentKind::Quadratic:
      return QuadraticPieceCount(_from, Place(_segment.first), Place(_segment.end));
    case SegmentKind::Cubic:
      return CubicPieceCount(_from, Place(_segment.first), Place(_segment.second), Place(_segment.end));
    case SegmentKind::Line:
      break;
    }
    return 1;
  }

  [[nodiscard]] Bounds BoundsOf(PartPoint _from, const Segment& _segment, std::int64_t _radius) noexcept
  {
    const std::int64_t endY = Reach(_segment.end, _radius).y;
    Bounds bounds{.top = std::min(_from.y, endY), .bottom = std::max(_from.y, endY)};
    const auto include = [this, &bounds, _radius](Point _point) noexcept
    {
      const std::int64_t y = Reach(_point, _radius).y;
      bounds = {.top = std::min(bounds.top, y), .bottom = std::max(bounds.bottom, y)};
    };
    if (_segment.kind != SegmentKind::Line)
    {
      include(_segment.first);
    }
    if (_segment.kind == SegmentKind::Cubic)
    {
      include(_segment.second);
    }
    return {.top = bounds.top - _radius, .bottom = bounds.bottom + _radius};
  }

  /// The rows of the clip that are touched between two heights.
  [[nodiscard]] std::int64_t RowsIn(std::int64_t _top, std::int64_t _bottom) const noexcept
  {
    const std::int64_t top = std::max<std::int64_t>(FloorDivide(_top, PARTS_PER_PIXEL), m_element.clip.top);
    const std::int64_t bottom = std::min<std::int64_t>(FloorDivide(_bottom, PARTS_PER_PIXEL) + 1, m_element.clip.bottom);
    return std::max<std::int64_t>(0, bottom - top);
  }

  [[nodiscard]] static std::int32_t ToPixelBelow(std::int64_t _parts) noexcept
  {
    return static_cast<std::int32_t>(FloorDivide(_parts, PARTS_PER_PIXEL));
  }

  const SceneElement& m_element;
  const PixelScale& m_scale;
  std::int64_t m_left = 0;
  std::int64_t m_top = 0;
  std::int64_t m_right = 0;
  std::int64_t m_bottom = 0;
  bool m_hasPoint = false;
  std::int64_t m_edgeCount = 0;
  std::int64_t m_crossings = 0;
};

[[nodiscard]] ElementWork BoxWork(const SceneElement& _element, const Rectangle& _box, bool _isRound, const PixelScale& _scale) noexcept
{
  const PixelRectangle box = _scale.BoxToPixels(_element.originXSteps + _box.x, _element.originYSteps + _box.y, _box.width, _box.height);
  const PixelRectangle touched = Intersect(box, _element.clip);
  if (!_isRound || touched.IsEmpty())
  {
    return {.work = touched.PixelCount()};
  }
  // Two outlines at most, of four straight sides and four corners.
  const std::int64_t rows = std::int64_t{touched.bottom} - touched.top;
  constexpr std::int64_t EDGE_COUNT = std::int64_t{2} * 4 * (1 + CURVE_PIECE_COUNT_MAX);
  return {.work = touched.PixelCount() + rows * SAMPLE_LINES_PER_PIXEL * 4 + EDGE_COUNT, .edgeCount = EDGE_COUNT};
}

[[nodiscard]] std::int64_t TextWork(const TextBlock& _text, const SceneElement& _element, const TextLayout& _layout, const FontSet& _fonts,
                                    const PixelScale& _scale) noexcept
{
  std::int64_t work = 0;
  const TextOrigin start{.xSteps = _element.originXSteps + _text.origin.x, .ySteps = _element.originYSteps + _text.origin.y};
  const auto countOf = [&_element](const PixelRectangle& _pixels) noexcept { return Intersect(_pixels, _element.clip).PixelCount(); };
  if (_text.selection)
  {
    work += countOf(CaretPixels(_scale, _layout, _text, *_text.selection, start));
  }
  for (const TextLine& line : _layout.Lines())
  {
    if (_text.selection)
    {
      work += countOf(SelectionPixels(_scale, _layout, line, *_text.selection, start));
    }
    const std::int32_t baseline = _scale.YToPixel(start.ySteps + line.baselineSteps);
    for (const PlacedGlyph& glyph : _layout.GlyphsOf(line))
    {
      const TextStyle& style = _text.runs[glyph.run].style;
      const Face& face = _fonts.FaceAt(glyph.place.face);
      const PartPoint origin{.x = _scale.XToParts(start.xSteps + glyph.xSteps), .y = baseline * PARTS_PER_PIXEL};
      const PixelRectangle pixels = Intersect(GlyphPixels(_scale, _fonts, glyph.place, style.sizeSteps, origin), _element.clip);
      work += WORK_EACH + pixels.PixelCount();
      if (!pixels.IsEmpty())
      {
        const GlyphExtent& extent = _fonts.ExtentAt(glyph.place);
        work += _scale.DesignToParts(extent.crossedHeight, style.sizeSteps, face.unitsPerEm) * SAMPLE_LINES_PER_PIXEL / PARTS_PER_PIXEL;
      }
      const DecorationPixels decorations = DecorationsOf(_scale, face, style, glyph, start, baseline);
      work += countOf(decorations.underline) + countOf(decorations.strike);
    }
  }
  return work;
}

} // namespace

ElementWork MeasureWork(const Command& _command, const SceneElement& _element, const TextLayout* _layout, const FontSet& _fonts,
                        const PixelScale& _scale) noexcept
{
  ElementWork measured;
  if (_element.clip.IsEmpty())
  {
    // Nothing of it is drawn.
  }
  else if (const auto* rectangle = std::get_if<FillRectangle>(&_command))
  {
    measured = BoxWork(_element, rectangle->box, rectangle->radiusSteps != 0, _scale);
  }
  else if (const auto* border = std::get_if<DrawBorder>(&_command))
  {
    measured = BoxWork(_element, border->box, border->radiusSteps != 0, _scale);
  }
  else if (const auto* fill = std::get_if<FillPath>(&_command))
  {
    PathMeter meter(_element, _scale);
    meter.AddFill(fill->path);
    measured = meter.Total();
  }
  else if (const auto* stroke = std::get_if<StrokePath>(&_command))
  {
    PathMeter meter(_element, _scale);
    meter.AddStroke(stroke->path, std::max(PARTS_PER_PIXEL, _scale.LengthToParts(stroke->widthSteps)) / 2);
    measured = meter.Total();
  }
  else if (const auto* text = std::get_if<TextBlock>(&_command); text != nullptr && _layout != nullptr)
  {
    measured.work = TextWork(*text, _element, *_layout, _fonts, _scale);
  }
  measured.work += WORK_EACH;
  return measured;
}

} // namespace Neuron::Drawing
