// Drawing/EdgeList.h
//
// The outline of a shape as straight edges, in parts of a pixel (Drawing/PixelScale.h). Curves are cut into pieces here,
// and a stroke becomes the shape it covers. Drawing/Coverage.h says which pixels are inside.
#pragma once

#include "Drawing/Geometry.h"
#include "Drawing/PixelScale.h"

#include <cstdint>
#include <span>
#include <vector>

namespace Neuron::Drawing
{

/// A curve is cut into no more pieces than this. Up to there it stays within a sixteenth of a pixel.
inline constexpr std::int64_t CURVE_PIECE_COUNT_MAX = 64;

/// One edge that is not level, from its upper end to its lower. `winding` is 1 when the contour runs down it, or -1.
struct Edge
{
  PartPoint top;
  PartPoint bottom;
  std::int32_t winding = 0;
};

class EdgeList
{
public:
  void MoveTo(PartPoint _point) noexcept;
  void LineTo(PartPoint _point) noexcept;
  void QuadraticTo(PartPoint _first, PartPoint _end) noexcept;
  void CubicTo(PartPoint _first, PartPoint _second, PartPoint _end) noexcept;
  /// Back to where MoveTo was.
  void Close() noexcept;

  /// A rectangle with round corners, clockwise on the surface or the other way, which makes a hole in the first.
  void AddRoundedRectangle(PartPoint _topLeft, PartPoint _bottomRight, std::int64_t _radius, bool _isClockwise) noexcept;

  void AddDisc(PartPoint _center, std::int64_t _radius) noexcept;

  /// What a round pen of twice `_radius` covers on its way from one point to the other, without the two ends, which are
  /// discs: the next stroke shares one.
  void AddPenStroke(PartPoint _from, PartPoint _to, std::int64_t _radius) noexcept;

  [[nodiscard]] std::span<const Edge> Edges() const noexcept;
  /// The pixels the edges reach.
  [[nodiscard]] PixelRectangle Bounds() const noexcept;
  void Clear() noexcept;

private:
  std::vector<Edge> m_edges;
  PartPoint m_start;
  PartPoint m_at;
};

/// How many pieces a curve is cut into, so that none is further from it than a sixteenth of a pixel.
[[nodiscard]] std::int64_t QuadraticPieceCount(PartPoint _start, PartPoint _first, PartPoint _end) noexcept;
[[nodiscard]] std::int64_t CubicPieceCount(PartPoint _start, PartPoint _first, PartPoint _second, PartPoint _end) noexcept;

/// How many edges AddDisc and AddPenStroke make at most.
[[nodiscard]] std::int64_t DiscEdgeCount(std::int64_t _radius) noexcept;
inline constexpr std::int64_t PEN_STROKE_EDGE_COUNT = 4;

/// The point of a curve after `_piece` of `_pieceCount` pieces.
[[nodiscard]] PartPoint QuadraticAt(PartPoint _start, PartPoint _first, PartPoint _end, std::int64_t _piece,
                                    std::int64_t _pieceCount) noexcept;
[[nodiscard]] PartPoint CubicAt(PartPoint _start, PartPoint _first, PartPoint _second, PartPoint _end, std::int64_t _piece,
                                std::int64_t _pieceCount) noexcept;

} // namespace Neuron::Drawing
