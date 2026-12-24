// Drawing/EdgeList.cpp
#include "pch.h"
#include "Drawing/EdgeList.h"
#include "Drawing/IntegerMath.h"

#include <algorithm>
#include <cstdlib>

namespace Neuron::Drawing
{
namespace
{

/// How far along the side of a square the control point of a quarter circle is, in 65536ths: 4/3 * (sqrt(2) - 1).
constexpr std::int64_t CIRCLE_CONTROL = 36195;
constexpr std::int64_t CIRCLE_CONTROL_ONE = 65536;

/// How far a curve bends away from a straight line: the greatest second difference of three points in a row.
[[nodiscard]] std::int64_t Bend(PartPoint _first, PartPoint _second, PartPoint _third) noexcept
{
  return std::max(std::abs(_first.x - 2 * _second.x + _third.x), std::abs(_first.y - 2 * _second.y + _third.y));
}

[[nodiscard]] std::int64_t PieceCount(std::int64_t _squared) noexcept
{
  const auto count = static_cast<std::int64_t>(SquareRootRoundedUp(static_cast<std::uint64_t>(_squared)));
  return std::clamp<std::int64_t>(count, 1, CURVE_PIECE_COUNT_MAX);
}

} // namespace

// A piece of a curve is at most h * h * b / 8 from it, where h is its share of the whole and b the greatest second
// derivative: 2 * Bend for a quadratic curve and at most 6 * Bend for a cubic one. A sixteenth of a pixel is 16 parts. The two
// coordinates are bounded one at a time, so on a slope it can be up to 1.42 times that.
std::int64_t QuadraticPieceCount(PartPoint _start, PartPoint _first, PartPoint _end) noexcept
{
  return PieceCount((Bend(_start, _first, _end) + 63) / 64);
}

std::int64_t CubicPieceCount(PartPoint _start, PartPoint _first, PartPoint _second, PartPoint _end) noexcept
{
  const std::int64_t bend = std::max(Bend(_start, _first, _second), Bend(_first, _second, _end));
  return PieceCount((bend * 3 + 63) / 64);
}

std::int64_t DiscEdgeCount(std::int64_t _radius) noexcept
{
  const std::int64_t control = _radius - RoundDivide(_radius * CIRCLE_CONTROL, CIRCLE_CONTROL_ONE);
  const std::int64_t quarter =
    CubicPieceCount({.x = 0, .y = 0}, {.x = _radius - control, .y = 0}, {.x = _radius, .y = control}, {.x = _radius, .y = _radius});
  return 4 * (quarter + 1);
}

PartPoint QuadraticAt(PartPoint _start, PartPoint _first, PartPoint _end, std::int64_t _piece, std::int64_t _pieceCount) noexcept
{
  const std::int64_t rest = _pieceCount - _piece;
  const auto mix = [=](std::int64_t _a, std::int64_t _b, std::int64_t _c) noexcept
  { return RoundDivide(_a * rest * rest + 2 * _b * rest * _piece + _c * _piece * _piece, _pieceCount * _pieceCount); };
  return {.x = mix(_start.x, _first.x, _end.x), .y = mix(_start.y, _first.y, _end.y)};
}

PartPoint CubicAt(PartPoint _start, PartPoint _first, PartPoint _second, PartPoint _end, std::int64_t _piece,
                  std::int64_t _pieceCount) noexcept
{
  const std::int64_t rest = _pieceCount - _piece;
  const auto mix = [=](std::int64_t _a, std::int64_t _b, std::int64_t _c, std::int64_t _d) noexcept
  {
    return RoundDivide(_a * rest * rest * rest + 3 * _b * rest * rest * _piece + 3 * _c * rest * _piece * _piece +
                         _d * _piece * _piece * _piece,
                       _pieceCount * _pieceCount * _pieceCount);
  };
  return {.x = mix(_start.x, _first.x, _second.x, _end.x), .y = mix(_start.y, _first.y, _second.y, _end.y)};
}

void EdgeList::MoveTo(PartPoint _point) noexcept
{
  m_start = _point;
  m_at = _point;
}

void EdgeList::LineTo(PartPoint _point) noexcept
{
  if (_point.y > m_at.y)
  {
    m_edges.push_back({.top = m_at, .bottom = _point, .winding = 1});
  }
  else if (_point.y < m_at.y)
  {
    m_edges.push_back({.top = _point, .bottom = m_at, .winding = -1});
  }
  m_at = _point;
}

void EdgeList::QuadraticTo(PartPoint _first, PartPoint _end) noexcept
{
  const PartPoint start = m_at;
  const std::int64_t pieceCount = QuadraticPieceCount(start, _first, _end);
  for (std::int64_t piece = 1; piece <= pieceCount; ++piece)
  {
    LineTo(QuadraticAt(start, _first, _end, piece, pieceCount));
  }
}

void EdgeList::CubicTo(PartPoint _first, PartPoint _second, PartPoint _end) noexcept
{
  const PartPoint start = m_at;
  const std::int64_t pieceCount = CubicPieceCount(start, _first, _second, _end);
  for (std::int64_t piece = 1; piece <= pieceCount; ++piece)
  {
    LineTo(CubicAt(start, _first, _second, _end, piece, pieceCount));
  }
}

void EdgeList::Close() noexcept
{
  LineTo(m_start);
}

void EdgeList::AddRoundedRectangle(PartPoint _topLeft, PartPoint _bottomRight, std::int64_t _radius, bool _isClockwise) noexcept
{
  const std::int64_t width = _bottomRight.x - _topLeft.x;
  const std::int64_t height = _bottomRight.y - _topLeft.y;
  if (width <= 0 || height <= 0)
  {
    return;
  }
  const std::int64_t radius = std::clamp<std::int64_t>(_radius, 0, std::min(width, height) / 2);
  // From the corner to the control point.
  const std::int64_t control = radius - RoundDivide(radius * CIRCLE_CONTROL, CIRCLE_CONTROL_ONE);
  const std::int64_t left = _topLeft.x;
  const std::int64_t top = _topLeft.y;
  const std::int64_t right = _bottomRight.x;
  const std::int64_t bottom = _bottomRight.y;
  if (_isClockwise)
  {
    MoveTo({.x = left + radius, .y = top});
    LineTo({.x = right - radius, .y = top});
    CubicTo({.x = right - control, .y = top}, {.x = right, .y = top + control}, {.x = right, .y = top + radius});
    LineTo({.x = right, .y = bottom - radius});
    CubicTo({.x = right, .y = bottom - control}, {.x = right - control, .y = bottom}, {.x = right - radius, .y = bottom});
    LineTo({.x = left + radius, .y = bottom});
    CubicTo({.x = left + control, .y = bottom}, {.x = left, .y = bottom - control}, {.x = left, .y = bottom - radius});
    LineTo({.x = left, .y = top + radius});
    CubicTo({.x = left, .y = top + control}, {.x = left + control, .y = top}, {.x = left + radius, .y = top});
  }
  else
  {
    MoveTo({.x = left + radius, .y = top});
    CubicTo({.x = left + control, .y = top}, {.x = left, .y = top + control}, {.x = left, .y = top + radius});
    LineTo({.x = left, .y = bottom - radius});
    CubicTo({.x = left, .y = bottom - control}, {.x = left + control, .y = bottom}, {.x = left + radius, .y = bottom});
    LineTo({.x = right - radius, .y = bottom});
    CubicTo({.x = right - control, .y = bottom}, {.x = right, .y = bottom - control}, {.x = right, .y = bottom - radius});
    LineTo({.x = right, .y = top + radius});
    CubicTo({.x = right, .y = top + control}, {.x = right - control, .y = top}, {.x = right - radius, .y = top});
  }
  Close();
}

void EdgeList::AddDisc(PartPoint _center, std::int64_t _radius) noexcept
{
  AddRoundedRectangle({.x = _center.x - _radius, .y = _center.y - _radius}, {.x = _center.x + _radius, .y = _center.y + _radius}, _radius,
                      true);
}

void EdgeList::AddPenStroke(PartPoint _from, PartPoint _to, std::int64_t _radius) noexcept
{
  const std::int64_t alongX = _to.x - _from.x;
  const std::int64_t alongY = _to.y - _from.y;
  if (alongX == 0 && alongY == 0)
  {
    return;
  }
  // A piece of a curve is a part or two long, so its length is taken 256 times finer. It is rounded up, because a pen
  // that is wider than its discs would stick out at every corner. A long one is fine enough as it is.
  constexpr std::int64_t SHORT_PARTS_MAX = std::int64_t{4} * 1024 * 1024;
  const std::int64_t finer = std::max(std::abs(alongX), std::abs(alongY)) <= SHORT_PARTS_MAX ? 256 : 1;
  const auto squared = [finer](std::int64_t _length) noexcept
  { return static_cast<std::uint64_t>(_length * finer) * static_cast<std::uint64_t>(_length * finer); };
  const auto length = static_cast<std::int64_t>(SquareRootRoundedUp(squared(alongX) + squared(alongY)));
  // Across the line, a quarter turn to its left on the surface. The four corners then run clockwise, as the discs do.
  const PartPoint across{.x = RoundDivide(alongY * finer * _radius, length), .y = RoundDivide(-alongX * finer * _radius, length)};
  MoveTo({.x = _from.x + across.x, .y = _from.y + across.y});
  LineTo({.x = _to.x + across.x, .y = _to.y + across.y});
  LineTo({.x = _to.x - across.x, .y = _to.y - across.y});
  LineTo({.x = _from.x - across.x, .y = _from.y - across.y});
  Close();
}

std::span<const Edge> EdgeList::Edges() const noexcept
{
  return m_edges;
}

PixelRectangle EdgeList::Bounds() const noexcept
{
  if (m_edges.empty())
  {
    return {};
  }
  PartPoint low = m_edges.front().top;
  PartPoint high = m_edges.front().bottom;
  for (const Edge& edge : m_edges)
  {
    low = {.x = std::min({low.x, edge.top.x, edge.bottom.x}), .y = std::min(low.y, edge.top.y)};
    high = {.x = std::max({high.x, edge.top.x, edge.bottom.x}), .y = std::max(high.y, edge.bottom.y)};
  }
  const auto toPixel = [](std::int64_t _parts) noexcept { return static_cast<std::int32_t>(FloorDivide(_parts, PARTS_PER_PIXEL)); };
  return {.left = toPixel(low.x),
          .top = toPixel(low.y),
          .right = toPixel(high.x + PARTS_PER_PIXEL - 1),
          .bottom = toPixel(high.y + PARTS_PER_PIXEL - 1)};
}

void EdgeList::Clear() noexcept
{
  m_edges.clear();
}

} // namespace Neuron::Drawing
