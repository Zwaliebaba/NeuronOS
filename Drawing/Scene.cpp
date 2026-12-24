// Drawing/Scene.cpp
#include "pch.h"
#include "Drawing/Scene.h"
#include "Drawing/WorkMeter.h"

#include <algorithm>
#include <compare>
#include <cstdlib>
#include <utility>

namespace Neuron::Drawing
{
namespace
{

/// An item that has begun and not ended.
struct OpenItem
{
  std::size_t item = 0;
  std::int64_t originXSteps = 0;
  std::int64_t originYSteps = 0;
  PixelRectangle clip;
};

/// How far a point is from a text's lines. Up and down goes first, as it does in choosing a line.
struct Distance
{
  std::int64_t ySteps = 0;
  std::int64_t xSteps = 0;

  auto operator<=>(const Distance&) const = default;
};

/// How far `_place` is outside a stretch, and 0 inside it.
[[nodiscard]] std::int64_t OutsideOf(std::int64_t _place, std::int64_t _from, std::int64_t _length) noexcept
{
  return std::max({std::int64_t{0}, _from - _place, _place - _from - _length});
}

[[nodiscard]] Distance DistanceTo(const TextLayout& _layout, std::int64_t _xSteps, std::int64_t _ySteps) noexcept
{
  std::optional<Distance> nearest;
  for (const TextLine& line : _layout.Lines())
  {
    const Distance distance{.ySteps = OutsideOf(_ySteps, line.topSteps, line.heightSteps),
                            .xSteps = OutsideOf(_xSteps, line.leftSteps, line.widthSteps)};
    nearest = nearest ? std::min(*nearest, distance) : distance;
  }
  return nearest.value_or(Distance{});
}

[[nodiscard]] bool IsGoodPlacement(const Placement& _placement) noexcept
{
  const auto isOnSurface = [](std::int32_t _edge) noexcept { return _edge >= 0 && _edge <= SURFACE_SIDE_PIXELS_MAX; };
  const auto isInReach = [](std::int32_t _place) noexcept
  { return _place >= -SURFACE_SIDE_PIXELS_MAX && _place <= SURFACE_SIDE_PIXELS_MAX; };
  const PixelRectangle& clip = _placement.clip;
  return _placement.dotsPerInch >= DOTS_PER_INCH_MIN && _placement.dotsPerInch <= DOTS_PER_INCH_MAX && isInReach(_placement.origin.x) &&
         isInReach(_placement.origin.y) && isOnSurface(clip.left) && isOnSurface(clip.top) && isOnSurface(clip.right) &&
         isOnSurface(clip.bottom);
}

} // namespace

Scene::Scene(DrawList _list, const FontSet& _fonts, const Placement& _placement) noexcept
  : m_list(std::move(_list)),
    m_fonts(&_fonts),
    m_placement(_placement)
{
}

std::expected<Scene, SceneFault> Scene::Make(DrawList _list, const FontSet& _fonts, const Placement& _placement) noexcept
{
  if (!IsGoodPlacement(_placement))
  {
    return std::unexpected(SceneFault::BadPlacement);
  }
  Scene scene(std::move(_list), _fonts, _placement);
  if (!scene.Build())
  {
    return std::unexpected(SceneFault::TooMuchWork);
  }
  return scene;
}

bool Scene::Build() noexcept
{
  const PixelScale scale(m_placement.dotsPerInch, m_placement.origin);
  const std::int64_t workMax = m_placement.clip.PixelCount() * WORK_PER_PIXEL + WORK_ALWAYS;
  std::vector<OpenItem> open;
  for (std::size_t index = 0; index < m_list.Commands().size(); ++index)
  {
    const Command& command = m_list.Commands()[index];
    if (std::holds_alternative<EndItem>(command))
    {
      open.pop_back();
      continue;
    }
    const OpenItem outer = open.empty() ? OpenItem{.item = SceneItem::NO_PARENT, .clip = m_placement.clip} : open.back();
    if (const auto* item = std::get_if<BeginItem>(&command))
    {
      const std::int64_t left = outer.originXSteps + item->box.x;
      const std::int64_t top = outer.originYSteps + item->box.y;
      const PixelRectangle box = scale.BoxToPixels(left, top, item->box.width, item->box.height);
      const PixelRectangle visible = Intersect(box, outer.clip);
      open.push_back({.item = m_items.size(),
                      .originXSteps = left - item->scroll.x,
                      .originYSteps = top - item->scroll.y,
                      .clip = (item->states & ItemState::CLIPS) != 0 ? visible : outer.clip});
      m_items.push_back({.command = index, .parent = outer.item, .box = box, .visible = visible});
      continue;
    }
    SceneElement element{
      .command = index, .item = outer.item, .originXSteps = outer.originXSteps, .originYSteps = outer.originYSteps, .clip = outer.clip};
    const TextLayout* layout = nullptr;
    if (const auto* text = std::get_if<TextBlock>(&command))
    {
      element.layout = m_layouts.size();
      layout = &m_layouts.emplace_back(*text, *m_fonts);
    }
    const ElementWork measured = MeasureWork(command, element, layout, *m_fonts, scale);
    m_work += measured.work;
    if (m_work > workMax || measured.edgeCount > ELEMENT_EDGE_COUNT_MAX)
    {
      return false;
    }
    m_elements.push_back(element);
  }
  return true;
}

const Placement& Scene::Place() const noexcept
{
  return m_placement;
}

const FontSet& Scene::Fonts() const noexcept
{
  return *m_fonts;
}

std::span<const Command> Scene::Commands() const noexcept
{
  return m_list.Commands();
}

std::span<const SceneItem> Scene::Items() const noexcept
{
  return m_items;
}

std::span<const SceneElement> Scene::Elements() const noexcept
{
  return m_elements;
}

const TextLayout& Scene::LayoutOf(const SceneElement& _element) const noexcept
{
  return m_layouts[_element.layout];
}

const BeginItem& Scene::ItemCommand(const SceneItem& _item) const noexcept
{
  // Build made an item of a BeginItem and of nothing else.
  return *std::get_if<BeginItem>(&m_list.Commands()[_item.command]);
}

std::int64_t Scene::Work() const noexcept
{
  return m_work;
}

std::uint32_t Scene::OffsetIn(const SceneElement& _element, PixelPoint _point) const noexcept
{
  const auto* text = std::get_if<TextBlock>(&m_list.Commands()[_element.command]);
  if (text == nullptr)
  {
    return 0;
  }
  const PixelScale scale(m_placement.dotsPerInch, m_placement.origin);
  return LayoutOf(_element).OffsetAt(scale.PixelToXSteps(_point.x) - _element.originXSteps - text->origin.x,
                                     scale.PixelToYSteps(_point.y) - _element.originYSteps - text->origin.y);
}

std::optional<Hit> Scene::ItemAt(PixelPoint _point) const noexcept
{
  for (std::size_t index = m_items.size(); index-- > 0;)
  {
    const SceneItem& item = m_items[index];
    const BeginItem& command = ItemCommand(item);
    if (!item.visible.Contains(_point) || (command.states & ItemState::LETS_POINTER_THROUGH) != 0)
    {
      continue;
    }
    Hit hit{.itemId = command.id, .item = index, .place = std::nullopt};
    const PixelScale scale(m_placement.dotsPerInch, m_placement.origin);
    std::uint32_t textCount = 0;
    Distance nearest;
    for (const SceneElement& element : m_elements)
    {
      const auto* text = element.item == index ? std::get_if<TextBlock>(&m_list.Commands()[element.command]) : nullptr;
      if (text == nullptr)
      {
        continue;
      }
      // The nearest text, and the first of those that are equally near.
      const Distance distance = DistanceTo(LayoutOf(element), scale.PixelToXSteps(_point.x) - element.originXSteps - text->origin.x,
                                           scale.PixelToYSteps(_point.y) - element.originYSteps - text->origin.y);
      if (!hit.place || distance < nearest)
      {
        hit.place = Hit::TextPlace{.text = textCount, .offsetBytes = OffsetIn(element, _point)};
        nearest = distance;
      }
      ++textCount;
    }
    return hit;
  }
  return std::nullopt;
}

std::optional<std::uint32_t> Scene::TextOffsetAt(std::size_t _item, std::uint32_t _text, PixelPoint _point) const noexcept
{
  std::uint32_t textCount = 0;
  for (const SceneElement& element : m_elements)
  {
    if (element.item != _item || element.layout == SceneElement::NO_LAYOUT)
    {
      continue;
    }
    if (textCount == _text)
    {
      return OffsetIn(element, _point);
    }
    ++textCount;
  }
  return std::nullopt;
}

} // namespace Neuron::Drawing
