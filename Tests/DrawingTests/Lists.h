// Tests/DrawingTests/Lists.h
//
// Short ways to write a list down, in units, and the list that Build/DrawingSamples.py calls Everything.
#pragma once

#include "Drawing/DrawList.h"
#include "Drawing/Scene.h"
#include "Drawing/Surface.h"
#include "Tests/DrawingTests/TestFont.h"

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Neuron::DrawingTests
{

inline constexpr Drawing::Color INK{.value = 0xFF102030};
inline constexpr Drawing::Color PAPER{.value = 0xFFFFFFFF};
inline constexpr Drawing::Color BLUE{.value = 0xFF2050E0};
inline constexpr Drawing::Color RED_GLASS{.value = 0x80E02020};
inline constexpr Drawing::Color BLACK{.value = 0xFF000000};

[[nodiscard]] constexpr std::int32_t Units(std::int32_t _units)
{
  return _units * Drawing::STEPS_PER_UNIT;
}

[[nodiscard]] constexpr Drawing::Point PointAt(std::int32_t _x, std::int32_t _y)
{
  return {.x = Units(_x), .y = Units(_y)};
}

[[nodiscard]] constexpr Drawing::Rectangle Box(std::int32_t _x, std::int32_t _y, std::int32_t _width, std::int32_t _height)
{
  return {.x = Units(_x), .y = Units(_y), .width = Units(_width), .height = Units(_height)};
}

[[nodiscard]] inline Drawing::BeginItem Item(std::uint32_t _id, Drawing::Role _role, const Drawing::Rectangle& _box,
                                             std::uint32_t _states = 0, std::string _name = {})
{
  Drawing::BeginItem item{.id = _id, .role = _role, .states = _states, .box = _box, .scroll = {}, .description = {}};
  item.description.name = std::move(_name);
  return item;
}

[[nodiscard]] inline Drawing::FillRectangle Fill(const Drawing::Rectangle& _box, Drawing::Color _color, std::int32_t _radius = 0)
{
  return {.box = _box, .radiusSteps = Units(_radius), .color = _color};
}

[[nodiscard]] inline Drawing::Segment LineTo(std::int32_t _x, std::int32_t _y)
{
  return {.kind = Drawing::SegmentKind::Line, .first = {}, .second = {}, .end = PointAt(_x, _y)};
}

[[nodiscard]] inline Drawing::TextRun Run(std::string _text, std::int32_t _size = 10, Drawing::Color _color = INK,
                                          std::uint32_t _weight = 400)
{
  Drawing::TextRun run;
  run.style.sizeSteps = static_cast<std::uint32_t>(Units(_size));
  run.style.color = _color;
  run.style.weight = _weight;
  run.text = std::move(_text);
  return run;
}

[[nodiscard]] inline Drawing::TextBlock Text(std::vector<Drawing::TextRun> _runs, std::int32_t _width,
                                             Drawing::TextWrap _wrap = Drawing::TextWrap::None, Drawing::Point _origin = {})
{
  Drawing::TextBlock text;
  text.origin = _origin;
  text.widthSteps = Units(_width);
  text.wrap = _wrap;
  text.runs = std::move(_runs);
  return text;
}

/// `_inside`, in one item of 200 by 200 with the id 1.
[[nodiscard]] inline std::vector<Drawing::Command> InOneItem(std::vector<Drawing::Command> _inside)
{
  _inside.insert(_inside.begin(), Item(1, Drawing::Role::Window, Box(0, 0, 200, 200)));
  _inside.emplace_back(Drawing::EndItem{});
  return _inside;
}

[[nodiscard]] inline Drawing::DrawList ListOf(std::vector<Drawing::Command> _commands)
{
  return Need(Drawing::DrawList::Make(std::move(_commands)));
}

/// A surface of one color with `_list` drawn on the whole of it.
[[nodiscard]] Drawing::Surface Drawn(Drawing::DrawList _list, std::int32_t _width, std::int32_t _height, std::uint32_t _dotsPerInch = 96);

/// The sample called Everything, built from its parts.
[[nodiscard]] std::vector<Drawing::Command> Everything();

/// The bytes that `_hex` spells.
[[nodiscard]] std::vector<std::uint8_t> FromHex(std::string_view _hex);

[[nodiscard]] inline std::uint32_t PixelAt(const Drawing::Surface& _surface, std::int32_t _x, std::int32_t _y)
{
  return _surface.Pixels()[static_cast<std::size_t>(_y) * static_cast<std::size_t>(_surface.Bounds().right) + static_cast<std::size_t>(_x)];
}

} // namespace Neuron::DrawingTests
