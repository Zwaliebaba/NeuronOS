// Drawing/Color.h
//
// A color as a list and a surface hold it: 0xAARRGGBB, eight bits each, in sRGB. In memory on the machines NeuronCore
// runs on that is blue, green, red, alpha.
#pragma once

#include <cstdint>

namespace Neuron::Drawing
{

struct Color
{
  std::uint32_t value = 0;

  bool operator==(const Color&) const = default;
};

inline constexpr std::uint32_t OPAQUE_ALPHA = 255;

/// One color laid over others at one strength. Mixed in sRGB as it is stored, and rounded to the nearest (ADR-121). What
/// is under it is opaque, and so is the result.
class Glaze
{
public:
  /// `_coverage` is how much of 255 parts of each pixel the color is on.
  constexpr Glaze(Color _color, std::uint32_t _coverage) noexcept
  {
    const std::uint32_t alpha = ((_color.value >> 24u) * _coverage + 127u) / OPAQUE_ALPHA;
    m_rest = OPAQUE_ALPHA - alpha;
    m_redBlue = (_color.value & EVERY_OTHER_BYTE) * alpha + HALVES;
    m_green = ((_color.value >> 8u) & 0xFFu) * alpha + 0x80u;
  }

  /// Red and blue go through one multiplication, 16 bits apart. For any sum up to 255 * 255, adding half and then its own
  /// upper byte divides by 255 and rounds to the nearest, exactly.
  [[nodiscard]] constexpr std::uint32_t Over(std::uint32_t _under) const noexcept
  {
    const std::uint32_t redBlue = (_under & EVERY_OTHER_BYTE) * m_rest + m_redBlue;
    const std::uint32_t green = ((_under >> 8u) & 0xFFu) * m_rest + m_green;
    return 0xFF000000u | (((redBlue + ((redBlue >> 8u) & EVERY_OTHER_BYTE)) >> 8u) & EVERY_OTHER_BYTE) |
           ((green + (green >> 8u)) & 0xFF00u);
  }

private:
  static constexpr std::uint32_t EVERY_OTHER_BYTE = 0x00FF00FFu;
  static constexpr std::uint32_t HALVES = 0x00800080u;

  std::uint32_t m_rest = 0;
  std::uint32_t m_redBlue = 0;
  std::uint32_t m_green = 0;
};

[[nodiscard]] constexpr std::uint32_t Blend(std::uint32_t _under, Color _over, std::uint32_t _coverage) noexcept
{
  return Glaze(_over, _coverage).Over(_under);
}

} // namespace Neuron::Drawing
