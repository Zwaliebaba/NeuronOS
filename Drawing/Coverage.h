// Drawing/Coverage.h
//
// How much of each pixel is inside a shape, by the nonzero rule. Each row of pixels is looked at along sixteen lines,
// and along a line the inside is measured to a part of a pixel (ADR-121).
#pragma once

#include "Drawing/EdgeList.h"
#include "Drawing/Geometry.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace Neuron::Drawing
{

inline constexpr std::int64_t SAMPLE_LINES_PER_PIXEL = 16;

class Coverage
{
public:
  /// Begins with another shape, or the part of it in `_clip`, which is not empty. One Coverage is used for shape after
  /// shape, because a text has thousands of them and each would ask for memory of its own.
  void Begin(std::span<const Edge> _edges, const PixelRectangle& _clip) noexcept;

  /// The next row that may have something in it, from the top down. False after the last.
  [[nodiscard]] bool NextRow() noexcept;

  [[nodiscard]] std::int32_t Row() const noexcept;

  /// The coverage of the clip's pixels in this row, from its left side, as 0 to 255.
  [[nodiscard]] std::span<const std::uint8_t> Values() const noexcept;

private:
  /// An edge that the line being looked at crosses. From one line to the next its crossing moves by a whole number of
  /// parts and a remainder, so each is where a division of its own would put it.
  struct ActiveEdge
  {
    std::int64_t x = 0;
    std::int64_t remainder = 0; // of `height`
    std::int64_t stepX = 0;
    std::int64_t stepRemainder = 0;
    std::int64_t height = 0;
    std::int64_t bottomY = 0;
    std::int32_t winding = 0;
  };

  void Activate(const Edge& _edge, std::int64_t _y) noexcept;
  void SortActive(bool _hasNewEdges) noexcept;
  void AddSampleLine(std::int64_t _y) noexcept;
  void AddInside(std::int64_t _fromX, std::int64_t _toX) noexcept;

  PixelRectangle m_clip;
  std::int32_t m_row = 0;
  std::int32_t m_endRow = 0;
  std::vector<Edge> m_edges; // by their tops
  std::size_t m_nextEdge = 0;
  std::vector<ActiveEdge> m_active;    // from left to right on the last line that was looked at
  std::vector<std::int32_t> m_partial; // parts inside, in pixels that are not inside as a whole
  std::vector<std::int32_t> m_change;  // where a run of whole pixels begins and ends
  std::vector<std::uint8_t> m_values;
};

} // namespace Neuron::Drawing
