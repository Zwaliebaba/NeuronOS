// Drawing/Painter.cpp
#include "pch.h"
#include "Drawing/Painter.h"
#include "Drawing/Coverage.h"
#include "Drawing/EdgeList.h"
#include "Drawing/IntegerMath.h"
#include "Drawing/PixelScale.h"
#include "Drawing/TextPixels.h"

#include <algorithm>
#include <utility>

namespace Neuron::Drawing
{
namespace
{

class Painter
{
public:
  Painter(const Scene& _scene, const PixelRectangle& _part, Surface& _surface) noexcept
    : m_scene(_scene),
      m_scale(_scene.Place().dotsPerInch, _scene.Place().origin),
      m_part(Intersect(_part, _surface.Bounds())),
      m_surface(_surface)
  {
  }

  void Paint(const SceneElement& _element) noexcept
  {
    m_clip = Intersect(_element.clip, m_part);
    if (m_clip.IsEmpty())
    {
      return;
    }
    const Command& command = m_scene.Commands()[_element.command];
    if (const auto* rectangle = std::get_if<FillRectangle>(&command))
    {
      PaintRectangle(_element, *rectangle);
    }
    else if (const auto* border = std::get_if<DrawBorder>(&command))
    {
      PaintBorder(_element, *border);
    }
    else if (const auto* fill = std::get_if<FillPath>(&command))
    {
      m_edges.Clear();
      AddFill(_element, fill->path);
      FillEdges(fill->color);
    }
    else if (const auto* stroke = std::get_if<StrokePath>(&command))
    {
      m_edges.Clear();
      AddStroke(_element, *stroke);
      FillEdges(stroke->color);
    }
    else if (const auto* text = std::get_if<TextBlock>(&command))
    {
      PaintText(_element, *text);
    }
  }

private:
  [[nodiscard]] static PartPoint CornerOf(std::int32_t _x, std::int32_t _y) noexcept
  {
    return {.x = _x * PARTS_PER_PIXEL, .y = _y * PARTS_PER_PIXEL};
  }

  [[nodiscard]] PixelRectangle BoxOf(const SceneElement& _element, const Rectangle& _box) const noexcept
  {
    return m_scale.BoxToPixels(_element.originXSteps + _box.x, _element.originYSteps + _box.y, _box.width, _box.height);
  }

  [[nodiscard]] PartPoint PlaceOf(const SceneElement& _element, Point _point) const noexcept
  {
    return {.x = m_scale.XToParts(_element.originXSteps + _point.x), .y = m_scale.YToParts(_element.originYSteps + _point.y)};
  }

  /// Whole pixels of one color.
  void FillPixels(const PixelRectangle& _box, Color _color) noexcept
  {
    const PixelRectangle box = Intersect(_box, m_clip);
    const Glaze glaze(_color, OPAQUE_ALPHA);
    for (std::int32_t y = box.top; y < box.bottom; ++y)
    {
      const auto pixels = m_surface.Row(y).subspan(static_cast<std::size_t>(box.left), static_cast<std::size_t>(box.right - box.left));
      for (std::uint32_t& pixel : pixels)
      {
        pixel = glaze.Over(pixel);
      }
    }
  }

  void FillEdges(Color _color) noexcept
  {
    const PixelRectangle clip = Intersect(m_edges.Bounds(), m_clip);
    if (clip.IsEmpty())
    {
      return;
    }
    const Glaze whole(_color, OPAQUE_ALPHA);
    m_coverage.Begin(m_edges.Edges(), clip);
    while (m_coverage.NextRow())
    {
      const std::span<std::uint32_t> pixels = m_surface.Row(m_coverage.Row()).subspan(static_cast<std::size_t>(clip.left));
      const std::span<const std::uint8_t> values = m_coverage.Values();
      for (std::size_t index = 0; index < values.size(); ++index)
      {
        if (values[index] == OPAQUE_ALPHA)
        {
          pixels[index] = whole.Over(pixels[index]);
        }
        else if (values[index] != 0)
        {
          pixels[index] = Blend(pixels[index], _color, values[index]);
        }
      }
    }
  }

  void PaintRectangle(const SceneElement& _element, const FillRectangle& _fill) noexcept
  {
    const PixelRectangle box = BoxOf(_element, _fill.box);
    if (_fill.radiusSteps == 0)
    {
      FillPixels(box, _fill.color);
      return;
    }
    m_edges.Clear();
    m_edges.AddRoundedRectangle(CornerOf(box.left, box.top), CornerOf(box.right, box.bottom), m_scale.LengthToParts(_fill.radiusSteps),
                                true);
    FillEdges(_fill.color);
  }

  void PaintBorder(const SceneElement& _element, const DrawBorder& _border) noexcept
  {
    const PixelRectangle outer = BoxOf(_element, _border.box);
    if (outer.IsEmpty())
    {
      return;
    }
    const std::int32_t width = m_scale.WidthToPixels(_border.widthSteps);
    const PixelRectangle inner{
      .left = outer.left + width, .top = outer.top + width, .right = outer.right - width, .bottom = outer.bottom - width};
    if (_border.radiusSteps == 0)
    {
      if (inner.IsEmpty())
      {
        FillPixels(outer, _border.color);
        return;
      }
      FillPixels({.left = outer.left, .top = outer.top, .right = outer.right, .bottom = inner.top}, _border.color);
      FillPixels({.left = outer.left, .top = inner.top, .right = inner.left, .bottom = inner.bottom}, _border.color);
      FillPixels({.left = inner.right, .top = inner.top, .right = outer.right, .bottom = inner.bottom}, _border.color);
      FillPixels({.left = outer.left, .top = inner.bottom, .right = outer.right, .bottom = outer.bottom}, _border.color);
      return;
    }
    const PartPoint topLeft = CornerOf(outer.left, outer.top);
    const PartPoint bottomRight = CornerOf(outer.right, outer.bottom);
    // The radius that is drawn, so that the inner corners keep the same center.
    const std::int64_t radius =
      std::min({m_scale.LengthToParts(_border.radiusSteps), (bottomRight.x - topLeft.x) / 2, (bottomRight.y - topLeft.y) / 2});
    m_edges.Clear();
    m_edges.AddRoundedRectangle(topLeft, bottomRight, radius, true);
    if (!inner.IsEmpty())
    {
      m_edges.AddRoundedRectangle(CornerOf(inner.left, inner.top), CornerOf(inner.right, inner.bottom), radius - width * PARTS_PER_PIXEL,
                                  false);
    }
    FillEdges(_border.color);
  }

  void AddFill(const SceneElement& _element, const Path& _path) noexcept
  {
    AddOutline(_path, [this, &_element](Point _point) noexcept { return PlaceOf(_element, _point); });
  }

  template <class PlacePoint> void AddOutline(const Path& _path, PlacePoint _place) noexcept
  {
    for (const Contour& contour : _path)
    {
      m_edges.MoveTo(_place(contour.start));
      for (const Segment& segment : contour.segments)
      {
        switch (segment.kind)
        {
        case SegmentKind::Line:
          m_edges.LineTo(_place(segment.end));
          break;
        case SegmentKind::Quadratic:
          m_edges.QuadraticTo(_place(segment.first), _place(segment.end));
          break;
        case SegmentKind::Cubic:
          m_edges.CubicTo(_place(segment.first), _place(segment.second), _place(segment.end));
          break;
        }
      }
      m_edges.Close();
    }
  }

  void AddStroke(const SceneElement& _element, const StrokePath& _stroke) noexcept
  {
    // Never thinner than a pixel, or a line would fade away on a coarse screen.
    const std::int64_t radius = std::max(PARTS_PER_PIXEL, m_scale.LengthToParts(_stroke.widthSteps)) / 2;
    for (const Contour& contour : _stroke.path)
    {
      const PartPoint start = PlaceOf(_element, contour.start);
      PartPoint at = start;
      m_edges.AddDisc(start, radius);
      const auto goTo = [this, &at, radius](PartPoint _to) noexcept
      {
        m_edges.AddPenStroke(at, _to, radius);
        m_edges.AddDisc(_to, radius);
        at = _to;
      };
      for (const Segment& segment : contour.segments)
      {
        const PartPoint from = at;
        const PartPoint first = PlaceOf(_element, segment.first);
        const PartPoint second = PlaceOf(_element, segment.second);
        const PartPoint end = PlaceOf(_element, segment.end);
        if (segment.kind == SegmentKind::Line)
        {
          goTo(end);
          continue;
        }
        const bool isCubic = segment.kind == SegmentKind::Cubic;
        const std::int64_t pieceCount = isCubic ? CubicPieceCount(from, first, second, end) : QuadraticPieceCount(from, first, end);
        for (std::int64_t piece = 1; piece <= pieceCount; ++piece)
        {
          goTo(isCubic ? CubicAt(from, first, second, end, piece, pieceCount) : QuadraticAt(from, first, end, piece, pieceCount));
        }
      }
      if (contour.isClosed)
      {
        m_edges.AddPenStroke(at, start, radius);
      }
    }
  }

  void PaintText(const SceneElement& _element, const TextBlock& _text) noexcept
  {
    const TextLayout& layout = m_scene.LayoutOf(_element);
    const TextOrigin origin{.xSteps = _element.originXSteps + _text.origin.x, .ySteps = _element.originYSteps + _text.origin.y};
    if (_text.selection)
    {
      // Behind all the letters: with lines close together, one line's letters hang into the next.
      for (const TextLine& line : layout.Lines())
      {
        FillPixels(SelectionPixels(m_scale, layout, line, *_text.selection, origin), _text.selection->background);
      }
    }
    for (const TextLine& line : layout.Lines())
    {
      // Letters stand on whole pixels. From side to side they stand where they are, so that a word keeps its width.
      PaintGlyphs(_text, layout.GlyphsOf(line), origin, m_scale.YToPixel(origin.ySteps + line.baselineSteps));
    }
    if (_text.selection)
    {
      FillPixels(CaretPixels(m_scale, layout, _text, *_text.selection, origin), _text.selection->caretColor);
    }
  }

  void PaintGlyphs(const TextBlock& _text, std::span<const PlacedGlyph> _glyphs, TextOrigin _origin, std::int32_t _baseline) noexcept
  {
    const PixelRectangle textClip = m_clip;
    for (const PlacedGlyph& glyph : _glyphs)
    {
      if (!glyph.isDrawn)
      {
        continue;
      }
      const TextStyle& style = _text.runs[glyph.run].style;
      const Face& face = m_scene.Fonts().FaceAt(glyph.place.face);
      const PartPoint origin{.x = m_scale.XToParts(_origin.xSteps + glyph.xSteps), .y = _baseline * PARTS_PER_PIXEL};
      m_clip = Intersect(textClip, GlyphPixels(m_scale, m_scene.Fonts(), glyph.place, style.sizeSteps, origin));
      if (!m_clip.IsEmpty())
      {
        m_edges.Clear();
        AddOutline(m_scene.Fonts().GlyphAt(glyph.place).outline,
                   [this, &style, &face, origin](Point _point) noexcept -> PartPoint
                   {
                     return {.x = origin.x + m_scale.DesignToParts(_point.x, style.sizeSteps, face.unitsPerEm),
                             .y = origin.y - m_scale.DesignToParts(_point.y, style.sizeSteps, face.unitsPerEm)};
                   });
        FillEdges(style.color);
      }
      m_clip = textClip;
      const DecorationPixels decorations = DecorationsOf(m_scale, face, style, glyph, _origin, _baseline);
      FillPixels(decorations.underline, style.color);
      FillPixels(decorations.strike, style.color);
    }
  }

  const Scene& m_scene;
  PixelScale m_scale;
  PixelRectangle m_part;
  PixelRectangle m_clip;
  Surface& m_surface;
  EdgeList m_edges;
  Coverage m_coverage;
};

} // namespace

void Paint(const Scene& _scene, const PixelRectangle& _part, Surface& _surface) noexcept
{
  Painter painter(_scene, _part, _surface);
  for (const SceneElement& element : _scene.Elements())
  {
    painter.Paint(element);
  }
}

} // namespace Neuron::Drawing
