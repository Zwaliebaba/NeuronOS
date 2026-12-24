// Tests/DrawingTests/Lists.cpp
#include "pch.h"
#include "Tests/DrawingTests/Lists.h"
#include "Drawing/Painter.h"

namespace Neuron::DrawingTests
{

using Drawing::ItemState;
using Drawing::Role;

Drawing::Surface Drawn(Drawing::DrawList _list, std::int32_t _width, std::int32_t _height, std::uint32_t _dotsPerInch)
{
  const Drawing::FontSet fonts = TestFonts();
  Drawing::Surface surface = Need(Drawing::Surface::Make(_width, _height, PAPER));
  const Drawing::Scene scene =
    Need(Drawing::Scene::Make(std::move(_list), fonts, {.dotsPerInch = _dotsPerInch, .origin = {}, .clip = surface.Bounds()}));
  Drawing::Paint(scene, surface.Bounds(), surface);
  return surface;
}

std::vector<Drawing::Command> Everything()
{
  std::vector<Drawing::Command> commands;
  commands.emplace_back(Item(1, Role::Window, Box(0, 0, 120, 90)));
  commands.emplace_back(Fill(Box(0, 0, 120, 90), PAPER));

  Drawing::BeginItem heading = Item(2, Role::Heading, Box(4, 2, 100, 16));
  heading.description.level = 1;
  commands.emplace_back(heading);
  Drawing::TextRun bold = Run("one", 12, BLUE, 700);
  bold.style.decorations = Drawing::TextStyle::UNDERLINED;
  commands.emplace_back(Text({Run("Hello ", 12), bold}, 100));
  commands.emplace_back(Drawing::EndItem{});

  Drawing::BeginItem field = Item(3, Role::TextField, Box(4, 20, 60, 30), ItemState::FOCUSABLE | ItemState::FOCUSED | ItemState::CLIPS);
  field.scroll = PointAt(0, 2);
  field.description.value = "oh hello";
  field.description.help = "Say it";
  field.description.language = "en";
  field.description.labeledBy = 2;
  field.description.contentWidthSteps = 56 * 64;
  field.description.contentHeightSteps = 60 * 64;
  commands.emplace_back(field);
  Drawing::TextBlock note = Text({Run("oh hello hill-\nHe\xCC\x81")}, 56, Drawing::TextWrap::Words, PointAt(2, 1));
  note.selection = Drawing::TextSelection{.anchorBytes = 3, .caretBytes = 8, .background = {.value = 0xFFC0D8FF}, .caretColor = BLUE};
  commands.emplace_back(note);
  commands.emplace_back(Drawing::DrawBorder{.box = Box(0, 0, 60, 30), .radiusSteps = Units(4), .widthSteps = Units(1), .color = BLUE});
  commands.emplace_back(Drawing::EndItem{});

  commands.emplace_back(Item(4, Role::Button, Box(4, 56, 40, 16), ItemState::FOCUSABLE | ItemState::ACTIONABLE));
  commands.emplace_back(Fill(Box(0, 0, 40, 16), BLUE, 8));
  Drawing::TextBlock caption = Text({Run("hello hello", 10, PAPER)}, 40, Drawing::TextWrap::None, PointAt(0, 2));
  caption.alignment = Drawing::TextAlignment::Center;
  caption.overflow = Drawing::TextOverflow::Ellipsis;
  commands.emplace_back(caption);
  commands.emplace_back(Drawing::EndItem{});

  Drawing::BeginItem slider = Item(5, Role::Slider, Box(50, 56, 60, 16), ItemState::FOCUSABLE, "Hill");
  slider.description.range = Drawing::Range{.minimum = -10, .maximum = 10, .value = 0};
  slider.description.position = 2;
  slider.description.setSize = 5;
  commands.emplace_back(slider);
  commands.emplace_back(Drawing::StrokePath{
    .widthSteps = Units(2), .color = INK, .path = {{.start = PointAt(2, 8), .isClosed = false, .segments = {LineTo(58, 8)}}}});
  commands.emplace_back(
    Drawing::StrokePath{.widthSteps = Units(6), .color = RED_GLASS, .path = {{.start = PointAt(30, 8), .isClosed = true, .segments = {}}}});
  commands.emplace_back(Drawing::EndItem{});

  commands.emplace_back(Item(6, Role::Decoration, Box(70, 20, 44, 32)));
  const Drawing::Segment quadratic{.kind = Drawing::SegmentKind::Quadratic, .first = PointAt(44, 28), .second = {}, .end = PointAt(22, 28)};
  const Drawing::Segment cubic{
    .kind = Drawing::SegmentKind::Cubic, .first = PointAt(10, 28), .second = PointAt(0, 16), .end = PointAt(4, 4)};
  commands.emplace_back(Drawing::FillPath{
    .color = RED_GLASS,
    .path = {{.start = PointAt(4, 4), .isClosed = true, .segments = {LineTo(40, 4), quadratic, cubic}},
             {.start = PointAt(12, 10), .isClosed = true, .segments = {LineTo(12, 20), LineTo(28, 20), LineTo(28, 10)}}}});
  commands.emplace_back(Drawing::DrawBorder{.box = Box(0, 0, 44, 32), .radiusSteps = 0, .widthSteps = Units(2), .color = INK});
  commands.emplace_back(Drawing::EndItem{});

  commands.emplace_back(Drawing::EndItem{});
  return commands;
}

std::vector<std::uint8_t> FromHex(std::string_view _hex)
{
  const auto digit = [](char _digit) { return _digit <= '9' ? _digit - '0' : _digit - 'a' + 10; };
  std::vector<std::uint8_t> bytes;
  for (std::size_t index = 0; index + 1 < _hex.size(); index += 2)
  {
    bytes.push_back(static_cast<std::uint8_t>(digit(_hex[index]) * 16 + digit(_hex[index + 1])));
  }
  return bytes;
}

} // namespace Neuron::DrawingTests
