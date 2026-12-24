// Drawing/Scene.h
//
// A list put in its place on a surface: every command with the pixels it may touch, and every text laid out. What is
// drawn (Drawing/Painter.h), what a point is on, and what is told in words (Drawing/Outline.h) are all read from one
// scene, so they can't disagree.
#pragma once

#include "Drawing/DrawList.h"
#include "Drawing/FontSet.h"
#include "Drawing/Geometry.h"
#include "Drawing/PixelScale.h"
#include "Drawing/TextLayout.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::Drawing
{

inline constexpr std::uint32_t DOTS_PER_INCH_MIN = 48;
inline constexpr std::uint32_t DOTS_PER_INCH_MAX = 480;
inline constexpr std::int32_t SURFACE_SIDE_PIXELS_MAX = 16384;
/// Work is counted in pixels touched and in crossings of an edge with a line of samples. A list gets this much for
/// each pixel it may draw on, and this much besides, so that a small one with much text is not refused (ADR-121).
inline constexpr std::int64_t WORK_PER_PIXEL = 8;
inline constexpr std::int64_t WORK_ALWAYS = std::int64_t{16} * 1024 * 1024;

/// One element makes no more edges than this. They are in memory together, so that what overlaps is drawn once.
inline constexpr std::int64_t ELEMENT_EDGE_COUNT_MAX = std::int64_t{1024} * 1024;

/// Where a list goes, which is the host's to say and never the list's.
struct Placement
{
  std::uint32_t dotsPerInch = 96;
  PixelPoint origin;   // where the list's own (0, 0) is on the surface
  PixelRectangle clip; // no pixel outside it is touched
};

enum class SceneFault : std::uint32_t
{
  None = 0,
  BadPlacement, // a resolution, an origin or a clip that is not allowed
  TooMuchWork   // the list would take more drawing than its share
};

struct SceneItem
{
  static constexpr std::size_t NO_PARENT = SIZE_MAX;

  std::size_t command = 0; // its BeginItem's place in the list
  std::size_t parent = NO_PARENT;
  PixelRectangle box;     // where it is, seen or not
  PixelRectangle visible; // the part of the box that the items around it let through
};

/// Something to draw: a command that is not an item's begin or end.
struct SceneElement
{
  static constexpr std::size_t NO_LAYOUT = SIZE_MAX;

  std::size_t command = 0;
  std::size_t item = 0;
  std::size_t layout = NO_LAYOUT; // of a text
  std::int64_t originXSteps = 0;  // of the item it is in, from the list's own
  std::int64_t originYSteps = 0;
  PixelRectangle clip;
};

/// What is at a point.
struct Hit
{
  struct TextPlace
  {
    std::uint32_t text = 0; // which of the texts right inside the item, from 0
    std::uint32_t offsetBytes = 0;
  };

  std::uint32_t itemId = 0;
  std::size_t item = 0;           // its place among the scene's items
  std::optional<TextPlace> place; // when the item has text of its own: in the text nearest to the point
};

class Scene
{
public:
  /// `_fonts` has to outlive the scene.
  [[nodiscard]] static std::expected<Scene, SceneFault> Make(DrawList _list, const FontSet& _fonts, const Placement& _placement) noexcept;

  [[nodiscard]] const Placement& Place() const noexcept;
  [[nodiscard]] const FontSet& Fonts() const noexcept;
  [[nodiscard]] std::span<const Command> Commands() const noexcept;
  [[nodiscard]] std::span<const SceneItem> Items() const noexcept;
  [[nodiscard]] std::span<const SceneElement> Elements() const noexcept;
  [[nodiscard]] const TextLayout& LayoutOf(const SceneElement& _element) const noexcept;
  /// What the items' own command says: `_item` is one of Items().
  [[nodiscard]] const BeginItem& ItemCommand(const SceneItem& _item) const noexcept;

  /// The work that drawing the whole scene takes at most.
  [[nodiscard]] std::int64_t Work() const noexcept;

  /// The item in front of all others whose box has the pixel in it, or nothing. It is the last one drawn, not counting
  /// those that let the pointer through.
  [[nodiscard]] std::optional<Hit> ItemAt(PixelPoint _point) const noexcept;

  /// The place in a text nearest to a point that may be outside it, for a pointer that is dragged. `_item` and `_text`
  /// are as in a Hit. Nothing when the item has no such text.
  [[nodiscard]] std::optional<std::uint32_t> TextOffsetAt(std::size_t _item, std::uint32_t _text, PixelPoint _point) const noexcept;

private:
  Scene(DrawList _list, const FontSet& _fonts, const Placement& _placement) noexcept;

  /// False when the work is more than the share of the clip.
  [[nodiscard]] bool Build() noexcept;
  [[nodiscard]] std::uint32_t OffsetIn(const SceneElement& _element, PixelPoint _point) const noexcept;

  DrawList m_list;
  const FontSet* m_fonts;
  Placement m_placement;
  std::vector<SceneItem> m_items;
  std::vector<SceneElement> m_elements;
  std::vector<TextLayout> m_layouts;
  std::int64_t m_work = 0;
};

} // namespace Neuron::Drawing
