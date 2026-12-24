// Drawing/Coverage.cpp
#include "pch.h"
#include "Drawing/Coverage.h"
#include "Drawing/IntegerMath.h"
#include "Drawing/PixelScale.h"

#include <algorithm>

namespace Neuron::Drawing
{
namespace
{

constexpr std::int64_t SAMPLE_LINE_PARTS = PARTS_PER_PIXEL / SAMPLE_LINES_PER_PIXEL;
constexpr std::int32_t FULL_PARTS = static_cast<std::int32_t>(PARTS_PER_PIXEL * SAMPLE_LINES_PER_PIXEL);
constexpr std::int32_t FULL_VALUE = 255;

} // namespace

void Coverage::Begin(std::span<const Edge> _edges, const PixelRectangle& _clip) noexcept
{
  m_clip = _clip;
  m_row = _clip.top;
  m_endRow = _clip.top;
  m_edges.clear();
  m_nextEdge = 0;
  m_active.clear();
  const std::int64_t clipTop = _clip.top * PARTS_PER_PIXEL;
  const std::int64_t clipBottom = _clip.bottom * PARTS_PER_PIXEL;
  std::int64_t top = clipBottom;
  std::int64_t bottom = clipTop;
  for (const Edge& edge : _edges)
  {
    if (edge.bottom.y > clipTop && edge.top.y < clipBottom)
    {
      m_edges.push_back(edge);
      top = std::min(top, edge.top.y);
      bottom = std::max(bottom, edge.bottom.y);
    }
  }
  if (m_edges.empty())
  {
    return;
  }
  // The order of edges with one top changes nothing: what is inside is a sum over all of them.
  std::ranges::sort(m_edges, {}, [](const Edge& _edge) noexcept { return _edge.top.y; });
  m_row = static_cast<std::int32_t>(FloorDivide(std::max(top, clipTop), PARTS_PER_PIXEL));
  m_endRow = static_cast<std::int32_t>(FloorDivide(std::min(bottom, clipBottom) + PARTS_PER_PIXEL - 1, PARTS_PER_PIXEL));
  // NextRow goes one down before it does anything.
  --m_row;
  const auto width = static_cast<std::size_t>(std::int64_t{_clip.right} - _clip.left);
  // NextRow sets every one of them.
  m_partial.resize(width + 1);
  m_change.resize(width + 1);
  m_values.resize(width);
}

bool Coverage::NextRow() noexcept
{
  if (m_edges.empty() || m_row + 1 >= m_endRow)
  {
    return false;
  }
  ++m_row;
  const std::int64_t firstLine = m_row * PARTS_PER_PIXEL + SAMPLE_LINE_PARTS / 2;
  const std::int64_t lastLine = firstLine + (SAMPLE_LINES_PER_PIXEL - 1) * SAMPLE_LINE_PARTS;
  std::ranges::fill(m_partial, 0);
  std::ranges::fill(m_change, 0);
  for (std::int64_t line = firstLine; line <= lastLine; line += SAMPLE_LINE_PARTS)
  {
    AddSampleLine(line);
  }
  std::int32_t whole = 0;
  for (std::size_t index = 0; index < m_values.size(); ++index)
  {
    whole += m_change[index];
    m_values[index] = static_cast<std::uint8_t>(((whole + m_partial[index]) * FULL_VALUE + FULL_PARTS / 2) / FULL_PARTS);
  }
  return true;
}

void Coverage::Activate(const Edge& _edge, std::int64_t _y) noexcept
{
  const std::int64_t width = _edge.bottom.x - _edge.top.x;
  const std::int64_t height = _edge.bottom.y - _edge.top.y;
  const std::int64_t toLine = width * (_y - _edge.top.y);
  const std::int64_t toNext = width * SAMPLE_LINE_PARTS;
  const std::int64_t x = FloorDivide(toLine, height);
  const std::int64_t stepX = FloorDivide(toNext, height);
  m_active.push_back({.x = _edge.top.x + x,
                      .remainder = toLine - x * height,
                      .stepX = stepX,
                      .stepRemainder = toNext - stepX * height,
                      .height = height,
                      .bottomY = _edge.bottom.y,
                      .winding = _edge.winding});
}

void Coverage::SortActive(bool _hasNewEdges) noexcept
{
  // Two edges change places once at most, so from one line to the next nearly all stand as they stood. Each is moved
  // back past those it has passed. A shape made to have many of them is sorted from the start instead.
  std::size_t movesLeft = _hasNewEdges ? 0 : 4 * m_active.size();
  for (std::size_t index = 1; index < m_active.size(); ++index)
  {
    if (m_active[index - 1].x <= m_active[index].x)
    {
      continue;
    }
    const ActiveEdge moved = m_active[index];
    std::size_t place = index;
    for (; place > 0 && m_active[place - 1].x > moved.x && movesLeft > 0; --place, --movesLeft)
    {
      m_active[place] = m_active[place - 1];
    }
    m_active[place] = moved;
    if (movesLeft == 0)
    {
      std::ranges::sort(m_active, {}, &ActiveEdge::x);
      return;
    }
  }
}

void Coverage::AddSampleLine(std::int64_t _y) noexcept
{
  std::erase_if(m_active, [_y](const ActiveEdge& _edge) noexcept { return _edge.bottomY <= _y; });
  const std::size_t oldCount = m_active.size();
  for (; m_nextEdge < m_edges.size() && m_edges[m_nextEdge].top.y <= _y; ++m_nextEdge)
  {
    if (m_edges[m_nextEdge].bottom.y > _y)
    {
      Activate(m_edges[m_nextEdge], _y);
    }
  }
  SortActive(m_active.size() != oldCount);

  // The order of edges that cross at one place changes nothing: what is between them has no width.
  std::int32_t winding = 0;
  std::int64_t enteredX = 0;
  for (ActiveEdge& edge : m_active)
  {
    const bool wasInside = winding != 0;
    winding += edge.winding;
    const bool isInside = winding != 0;
    if (!wasInside && isInside)
    {
      enteredX = edge.x;
    }
    else if (wasInside && !isInside)
    {
      AddInside(enteredX, edge.x);
    }
    edge.x += edge.stepX;
    edge.remainder += edge.stepRemainder;
    if (edge.remainder >= edge.height)
    {
      edge.remainder -= edge.height;
      ++edge.x;
    }
  }
}

void Coverage::AddInside(std::int64_t _fromX, std::int64_t _toX) noexcept
{
  const std::int64_t clipLeft = m_clip.left * PARTS_PER_PIXEL;
  const std::int64_t width = (std::int64_t{m_clip.right} - m_clip.left) * PARTS_PER_PIXEL;
  const std::int64_t from = std::clamp<std::int64_t>(_fromX - clipLeft, 0, width);
  const std::int64_t to = std::clamp<std::int64_t>(_toX - clipLeft, 0, width);
  if (from >= to)
  {
    return;
  }
  const auto firstPixel = static_cast<std::size_t>(from / PARTS_PER_PIXEL);
  const auto lastPixel = static_cast<std::size_t>(to / PARTS_PER_PIXEL);
  if (firstPixel == lastPixel)
  {
    m_partial[firstPixel] += static_cast<std::int32_t>(to - from);
    return;
  }
  // The first pixel to its end, the whole ones after it, and the last up to where the inside stops.
  m_partial[firstPixel] += static_cast<std::int32_t>(PARTS_PER_PIXEL - from % PARTS_PER_PIXEL);
  m_change[firstPixel + 1] += static_cast<std::int32_t>(PARTS_PER_PIXEL);
  m_change[lastPixel] -= static_cast<std::int32_t>(PARTS_PER_PIXEL);
  m_partial[lastPixel] += static_cast<std::int32_t>(to % PARTS_PER_PIXEL);
}

std::int32_t Coverage::Row() const noexcept
{
  return m_row;
}

std::span<const std::uint8_t> Coverage::Values() const noexcept
{
  return m_values;
}

} // namespace Neuron::Drawing
