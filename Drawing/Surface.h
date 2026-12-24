// Drawing/Surface.h
//
// Pixels in memory. Whoever shows them hands them to the port.
#pragma once

#include "Drawing/Color.h"
#include "Drawing/Geometry.h"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::Drawing
{

/// Enough for a screen of 7680 by 4320, and 128 MiB of memory.
inline constexpr std::int64_t SURFACE_PIXEL_COUNT_MAX = std::int64_t{32} * 1024 * 1024;

class Surface
{
public:
  /// A surface of one color. Nothing when a side is not positive or the surface is too large.
  [[nodiscard]] static std::optional<Surface> Make(std::int32_t _width, std::int32_t _height, Color _color) noexcept;

  [[nodiscard]] PixelRectangle Bounds() const noexcept;

  /// The rows from the top down, with no gap between them: 0xFFRRGGBB each.
  [[nodiscard]] std::span<const std::uint32_t> Pixels() const noexcept;
  [[nodiscard]] std::span<std::uint32_t> Row(std::int32_t _y) noexcept;

  /// Makes a part of it one color again, before that part is drawn anew.
  void Clear(const PixelRectangle& _part, Color _color) noexcept;

private:
  Surface(std::int32_t _width, std::int32_t _height, Color _color) noexcept;

  std::int32_t m_width;
  std::int32_t m_height;
  std::vector<std::uint32_t> m_pixels;
};

} // namespace Neuron::Drawing
