// Drawing/Surface.cpp
#include "pch.h"
#include "Drawing/Surface.h"
#include "Drawing/Scene.h"

#include <algorithm>

namespace Neuron::Drawing
{

Surface::Surface(std::int32_t _width, std::int32_t _height, Color _color) noexcept
  : m_width(_width),
    m_height(_height),
    m_pixels(static_cast<std::size_t>(_width) * static_cast<std::size_t>(_height), _color.value | 0xFF000000u)
{
}

std::optional<Surface> Surface::Make(std::int32_t _width, std::int32_t _height, Color _color) noexcept
{
  if (_width <= 0 || _height <= 0 || _width > SURFACE_SIDE_PIXELS_MAX || _height > SURFACE_SIDE_PIXELS_MAX ||
      std::int64_t{_width} * _height > SURFACE_PIXEL_COUNT_MAX)
  {
    return std::nullopt;
  }
  return Surface(_width, _height, _color);
}

PixelRectangle Surface::Bounds() const noexcept
{
  return {.left = 0, .top = 0, .right = m_width, .bottom = m_height};
}

std::span<const std::uint32_t> Surface::Pixels() const noexcept
{
  return m_pixels;
}

std::span<std::uint32_t> Surface::Row(std::int32_t _y) noexcept
{
  const auto width = static_cast<std::size_t>(m_width);
  return std::span(m_pixels).subspan(static_cast<std::size_t>(_y) * width, width);
}

void Surface::Clear(const PixelRectangle& _part, Color _color) noexcept
{
  const PixelRectangle part = Intersect(_part, Bounds());
  for (std::int32_t y = part.top; y < part.bottom; ++y)
  {
    std::ranges::fill(Row(y).subspan(static_cast<std::size_t>(part.left), static_cast<std::size_t>(part.right - part.left)),
                      _color.value | 0xFF000000u);
  }
}

} // namespace Neuron::Drawing
