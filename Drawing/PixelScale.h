// Drawing/PixelScale.h
//
// From steps to pixels. The rasterizer counts in parts: 256 to a pixel.
#pragma once

#include "Drawing/Geometry.h"
#include "Drawing/IntegerMath.h"

#include <algorithm>
#include <cstdint>

namespace Neuron::Drawing
{

inline constexpr std::int64_t PARTS_PER_PIXEL = 256;

struct PartPoint
{
  std::int64_t x = 0;
  std::int64_t y = 0;
};

class PixelScale
{
public:
  constexpr PixelScale(std::uint32_t _dotsPerInch, PixelPoint _origin) noexcept
    : m_dotsPerInch(_dotsPerInch),
      m_origin(_origin)
  {
  }

  /// 64 steps to a unit and 96 units to an inch: a step is dotsPerInch / 6144 pixel, or dotsPerInch / 24 parts.
  [[nodiscard]] constexpr std::int64_t LengthToParts(std::int64_t _steps) const noexcept
  {
    return RoundDivide(_steps * m_dotsPerInch, PARTS_DIVISOR);
  }

  [[nodiscard]] constexpr std::int64_t XToParts(std::int64_t _steps) const noexcept
  {
    return LengthToParts(_steps) + m_origin.x * PARTS_PER_PIXEL;
  }

  [[nodiscard]] constexpr std::int64_t YToParts(std::int64_t _steps) const noexcept
  {
    return LengthToParts(_steps) + m_origin.y * PARTS_PER_PIXEL;
  }

  /// A measure of a face, for text of `_sizeSteps`, straight to parts and not through steps.
  [[nodiscard]] constexpr std::int64_t DesignToParts(std::int64_t _design, std::uint32_t _sizeSteps,
                                                     std::int32_t _unitsPerEm) const noexcept
  {
    return RoundDivide(_design * _sizeSteps * m_dotsPerInch, PARTS_DIVISOR * _unitsPerEm);
  }

  /// The whole pixel nearest to a place. Edges go through here, so two boxes that share one in the list share it on
  /// the surface as well, with no gap and nothing drawn twice.
  [[nodiscard]] constexpr std::int32_t XToPixel(std::int64_t _steps) const noexcept
  {
    return ToPixel(XToParts(_steps));
  }

  [[nodiscard]] constexpr std::int32_t YToPixel(std::int64_t _steps) const noexcept
  {
    return ToPixel(YToParts(_steps));
  }

  /// A width as whole pixels, and at least one.
  [[nodiscard]] constexpr std::int32_t WidthToPixels(std::int64_t _steps) const noexcept
  {
    return std::max(1, ToPixel(LengthToParts(_steps)));
  }

  /// The middle of a pixel, back in steps.
  [[nodiscard]] constexpr std::int64_t PixelToXSteps(std::int32_t _x) const noexcept
  {
    return ToSteps(std::int64_t{_x} - m_origin.x);
  }

  [[nodiscard]] constexpr std::int64_t PixelToYSteps(std::int32_t _y) const noexcept
  {
    return ToSteps(std::int64_t{_y} - m_origin.y);
  }

  /// A box, from an origin in steps.
  [[nodiscard]] constexpr PixelRectangle BoxToPixels(std::int64_t _left, std::int64_t _top, std::int64_t _width,
                                                     std::int64_t _height) const noexcept
  {
    return {.left = XToPixel(_left), .top = YToPixel(_top), .right = XToPixel(_left + _width), .bottom = YToPixel(_top + _height)};
  }

private:
  static constexpr std::int64_t PARTS_DIVISOR = 24;
  /// Further out than any coordinate a list can reach, and not where 32 bits end: a long line of text can get there.
  static constexpr std::int64_t PIXEL_MAX = std::int64_t{1024} * 1024 * 1024;

  [[nodiscard]] static constexpr std::int32_t ToPixel(std::int64_t _parts) noexcept
  {
    return static_cast<std::int32_t>(std::clamp(RoundDivide(_parts, PARTS_PER_PIXEL), -PIXEL_MAX, PIXEL_MAX));
  }

  [[nodiscard]] constexpr std::int64_t ToSteps(std::int64_t _pixels) const noexcept
  {
    return FloorDivide((_pixels * PARTS_PER_PIXEL + PARTS_PER_PIXEL / 2) * PARTS_DIVISOR, m_dotsPerInch);
  }

  std::int64_t m_dotsPerInch;
  PixelPoint m_origin;
};

} // namespace Neuron::Drawing
