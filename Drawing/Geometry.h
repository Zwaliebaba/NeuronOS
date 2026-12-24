// Drawing/Geometry.h
//
// The two measures of Drawing (ADR-120, ADR-121). A list is written in **steps**: 64 to a unit, and 96 units to an
// inch, whatever the screen. A surface is made of pixels. A type says which of the two it holds (AGENTS.md R6).
#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

namespace Neuron::Drawing
{

inline constexpr std::int32_t STEPS_PER_UNIT = 64;
/// No coordinate, size or origin in a list is further from zero, which is half a million units. It keeps every
/// product the rasterizer takes inside 64 bits.
inline constexpr std::int32_t COORDINATE_STEPS_MAX = std::int32_t{32} * 1024 * 1024;

/// A point in steps, from the origin of the item that holds it. Y grows downwards.
struct Point
{
  std::int32_t x = 0;
  std::int32_t y = 0;

  bool operator==(const Point&) const = default;
};

/// A rectangle in steps.
struct Rectangle
{
  std::int32_t x = 0;
  std::int32_t y = 0;
  std::int32_t width = 0;
  std::int32_t height = 0;

  bool operator==(const Rectangle&) const = default;
};

struct PixelPoint
{
  std::int32_t x = 0;
  std::int32_t y = 0;

  bool operator==(const PixelPoint&) const = default;
};

/// The pixels from (left, top) up to and not including (right, bottom).
struct PixelRectangle
{
  std::int32_t left = 0;
  std::int32_t top = 0;
  std::int32_t right = 0;
  std::int32_t bottom = 0;

  bool operator==(const PixelRectangle&) const = default;

  [[nodiscard]] constexpr bool IsEmpty() const noexcept
  {
    return left >= right || top >= bottom;
  }

  [[nodiscard]] constexpr bool Contains(PixelPoint _point) const noexcept
  {
    return _point.x >= left && _point.x < right && _point.y >= top && _point.y < bottom;
  }

  [[nodiscard]] constexpr std::int64_t PixelCount() const noexcept
  {
    return IsEmpty() ? 0 : (std::int64_t{right} - left) * (std::int64_t{bottom} - top);
  }
};

/// The pixels that are in both. Empty rectangles are all given as the same one.
[[nodiscard]] constexpr PixelRectangle Intersect(const PixelRectangle& _first, const PixelRectangle& _second) noexcept
{
  const PixelRectangle both{.left = std::max(_first.left, _second.left),
                            .top = std::max(_first.top, _second.top),
                            .right = std::min(_first.right, _second.right),
                            .bottom = std::min(_first.bottom, _second.bottom)};
  return both.IsEmpty() ? PixelRectangle{} : both;
}

/// How a segment of a contour gets from where the last one ended to `end`.
enum class SegmentKind : std::uint32_t
{
  Line = 1,      // straight
  Quadratic = 2, // bent towards `first`
  Cubic = 3      // bent towards `first`, then towards `second`
};

struct Segment
{
  SegmentKind kind = SegmentKind::Line;
  Point first;  // not used by a line
  Point second; // used by a cubic alone
  Point end;

  bool operator==(const Segment&) const = default;
};

/// A run of segments. A closed one ends with a line back to its start.
struct Contour
{
  Point start;
  bool isClosed = true;
  std::vector<Segment> segments;

  bool operator==(const Contour&) const = default;
};

using Path = std::vector<Contour>;

} // namespace Neuron::Drawing
