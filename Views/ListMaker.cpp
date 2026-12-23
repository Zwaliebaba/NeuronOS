// Views/ListMaker.cpp
#include "pch.h"
#include "Views/ListMaker.h"

#include "Drawing/Utf8.h"

#include <algorithm>
#include <cstddef>
#include <utility>
#include <variant>

namespace Neuron::Views
{
namespace
{

using Drawing::ItemState;
using Drawing::STEPS_PER_UNIT;

constexpr std::int32_t BUTTON_TEXT_UNITS = 14;
constexpr std::int32_t MARK_TEXT_UNITS = 12;
constexpr std::int32_t RADIUS = 6;

/// A letter's width in thousandths of the text's size, from above: a guess that is never too narrow for the letters of
/// ScreenCore/ShippedFonts.h, which a test holds it to for every one of them.
[[nodiscard]] std::int32_t LetterWidth(std::uint32_t _codePoint, std::uint32_t _weight) noexcept
{
  constexpr std::string_view NARROW = " .,:;'!|()[]{}ijltfr-/\\";
  constexpr std::string_view WIDE = "MWmw@%";
  std::int32_t width = 600; // a small letter or a digit
  if (_codePoint >= 0x80)
  {
    // The curly quotes, which NeuronCore's own words use; two dashes as long as two and three letters; the sign for a
    // thousandth and a font's own signs; and then whatever else.
    const bool isQuote = _codePoint == 0x2018 || _codePoint == 0x2019 || _codePoint == 0x201C || _codePoint == 0x201D;
    const bool isLongDash = _codePoint == 0x2E3A || _codePoint == 0x2E3B;
    const bool isWideSign = _codePoint == 0x2030 || (_codePoint >= 0xE000 && _codePoint < 0xF900);
    width = isQuote ? 510 : isLongDash ? 2200 : isWideSign ? 1360 : 1070;
  }
  else if (const char letter = static_cast<char>(_codePoint); NARROW.contains(letter))
  {
    width = 430;
  }
  else if (WIDE.contains(letter))
  {
    width = 950;
  }
  else if ((letter >= 'A' && letter <= 'Z') || letter == '&' || letter == '#')
  {
    width = 750;
  }
  return _weight > 400 ? width + 30 : width;
}

[[nodiscard]] Drawing::TextStyle StyleOf(const TextLook& _look) noexcept
{
  return {.weight = _look.weight, .sizeSteps = static_cast<std::uint32_t>(_look.sizeUnits * STEPS_PER_UNIT), .color = _look.color};
}

} // namespace

std::uint32_t ItemNumbers::NumberOf(const Target& _target) noexcept
{
  if (m_numbers.size() >= KEPT_MAX && !m_numbers.contains(_target))
  {
    m_numbers.clear();
    m_targets.clear();
  }
  const auto [found, isNew] = m_numbers.try_emplace(_target, 0);
  if (isNew)
  {
    found->second = ++m_last;
    m_targets.emplace(m_last, _target);
  }
  return found->second;
}

std::optional<Target> ItemNumbers::TargetOf(std::uint32_t _number) const noexcept
{
  const auto found = m_targets.find(_number);
  return found == m_targets.end() ? std::nullopt : std::optional(found->second);
}

std::int32_t LineHeight(std::int32_t _sizeUnits) noexcept
{
  return (_sizeUnits * LINE_UNITS_PER_16 + 15) / 16;
}

std::int32_t WidthAtMost(std::string_view _text, std::int32_t _sizeUnits, std::uint32_t _weight) noexcept
{
  std::int64_t width = 0;
  for (std::size_t offset = 0; offset < _text.size();)
  {
    const Drawing::CodePoint letter = Drawing::CodePointAt(_text, offset);
    if (letter.byteCount == 0)
    {
      break;
    }
    width += LetterWidth(letter.value, _weight);
    offset += letter.byteCount;
  }
  return static_cast<std::int32_t>(std::min<std::int64_t>((width * _sizeUnits + 999) / 1000, Drawing::COORDINATE_STEPS_MAX / 128));
}

std::int32_t LinesAtMost(std::string_view _text, std::int32_t _widthUnits, const TextLook& _look) noexcept
{
  // The lines are broken as Drawing/TextLayout does it: after a space or a hyphen, and between two letters where a word is
  // wider than a line. With letters that are never narrower than the real ones, no line holds more than the real one.
  const std::int32_t width = std::max(_widthUnits, 1);
  std::int32_t lines = 1;
  std::int32_t filled = 0;
  std::int32_t sinceBreak = 0; // the width of what goes along to the next line
  bool hasBreak = false;
  for (std::size_t offset = 0; offset < _text.size();)
  {
    const std::size_t count = std::max<std::size_t>(Drawing::CodePointAt(_text, offset).byteCount, 1);
    const std::string_view letter = _text.substr(offset, count);
    offset += count;
    if (letter == "\n")
    {
      ++lines;
      filled = 0;
      sinceBreak = 0;
      hasBreak = false;
      continue;
    }
    const std::int32_t letterWidth = WidthAtMost(letter, _look.sizeUnits, _look.weight);
    const bool isSpace = letter == " " || letter == "\t";
    if (!isSpace && filled != 0 && filled + letterWidth > width)
    {
      ++lines;
      filled = hasBreak ? sinceBreak : 0;
      if (filled != 0 && filled + letterWidth > width)
      {
        ++lines;
        filled = 0;
      }
      sinceBreak = filled;
      hasBreak = false;
    }
    filled += letterWidth;
    sinceBreak += letterWidth;
    if (isSpace || letter == "-" || letter == "\xE2\x80\x90")
    {
      sinceBreak = 0;
      hasBreak = true;
    }
  }
  return lines;
}

ListMaker::ListMaker(ItemNumbers& _numbers) noexcept
  : m_numbers(_numbers)
{
}

void ListMaker::SetFocus(const std::optional<Target>& _focus, const std::optional<Target>& _pointed) noexcept
{
  m_focus = _focus;
  m_pointed = _pointed;
}

void ListMaker::Begin(const Target& _target, const Drawing::Rectangle& _box, Item _item) noexcept
{
  const std::int32_t top = (m_open.empty() ? 0 : m_open.back().top) + _box.y / STEPS_PER_UNIT;
  const std::uint32_t outer = m_open.empty() ? 0 : m_open.back().panel;
  const std::uint32_t panel = _target.control == Control::Panel ? _target.number : outer;
  if ((_item.states & ItemState::FOCUSABLE) != 0 && (_item.states & ItemState::DISABLED) == 0)
  {
    m_stops.push_back({.target = _target, .top = top, .bottom = top + _box.height / STEPS_PER_UNIT, .panel = panel});
    if (m_focus == _target)
    {
      _item.states |= ItemState::FOCUSED;
    }
  }
  m_open.push_back({.command = m_commands.size(), .top = top, .panel = panel});
  Drawing::Description description;
  description.name = std::move(_item.name);
  description.value = std::move(_item.value);
  description.contentHeightSteps = static_cast<std::uint32_t>(_item.contentUnits * STEPS_PER_UNIT);
  m_commands.emplace_back(Drawing::BeginItem{.id = m_numbers.NumberOf(_target),
                                             .role = _item.role,
                                             .states = _item.states,
                                             .box = _box,
                                             .scroll = {.x = 0, .y = _item.scrollUnits * STEPS_PER_UNIT},
                                             .description = std::move(description)});
}

void ListMaker::End() noexcept
{
  m_commands.emplace_back(Drawing::EndItem{});
  m_open.pop_back();
}

void ListMaker::SetContent(std::int32_t _heightUnits) noexcept
{
  if (auto* begin = std::get_if<Drawing::BeginItem>(&m_commands[m_open.back().command]))
  {
    begin->description.contentHeightSteps = static_cast<std::uint32_t>(std::max(_heightUnits, 0) * STEPS_PER_UNIT);
  }
}

void ListMaker::Resize(std::int32_t _widthUnits, std::int32_t _heightUnits) noexcept
{
  if (auto* begin = std::get_if<Drawing::BeginItem>(&m_commands[m_open.back().command]))
  {
    begin->box.width = _widthUnits * STEPS_PER_UNIT;
    begin->box.height = _heightUnits * STEPS_PER_UNIT;
  }
}

std::size_t ListMaker::Reserve() noexcept
{
  Fill({}, 0, {});
  return m_commands.size() - 1;
}

void ListMaker::FillReserved(std::size_t _place, const Drawing::Rectangle& _box, std::int32_t _radius, Drawing::Color _color) noexcept
{
  m_commands[_place] = Drawing::FillRectangle{.box = _box, .radiusSteps = _radius * STEPS_PER_UNIT, .color = _color};
}

void ListMaker::Fill(const Drawing::Rectangle& _box, std::int32_t _radius, Drawing::Color _color) noexcept
{
  m_commands.emplace_back(Drawing::FillRectangle{.box = _box, .radiusSteps = _radius * STEPS_PER_UNIT, .color = _color});
}

void ListMaker::Border(const Drawing::Rectangle& _box, std::int32_t _radius, Drawing::Color _color, std::int32_t _width) noexcept
{
  m_commands.emplace_back(
    Drawing::DrawBorder{.box = _box, .radiusSteps = _radius * STEPS_PER_UNIT, .widthSteps = _width * STEPS_PER_UNIT, .color = _color});
}

void ListMaker::Line(std::string_view _text, std::int32_t _x, std::int32_t _y, std::int32_t _width, const TextLook& _look) noexcept
{
  if (_text.empty() || _width <= 0)
  {
    return;
  }
  // A line feed in a goal is no reason to show half of it.
  std::string text(_text);
  std::ranges::replace(text, '\n', ' ');
  m_commands.emplace_back(Drawing::TextBlock{.origin = {.x = _x * STEPS_PER_UNIT, .y = _y * STEPS_PER_UNIT},
                                             .widthSteps = _width * STEPS_PER_UNIT,
                                             .alignment = Drawing::TextAlignment::Start,
                                             .wrap = Drawing::TextWrap::None,
                                             .overflow = Drawing::TextOverflow::Ellipsis,
                                             .lineCountMax = 1,
                                             .lineHeightSteps = static_cast<std::uint32_t>(LineHeight(_look.sizeUnits) * STEPS_PER_UNIT),
                                             .selection = {},
                                             .runs = {{.style = StyleOf(_look), .text = std::move(text)}}});
}

void ListMaker::Centered(std::string_view _text, std::int32_t _y, std::int32_t _width, const TextLook& _look) noexcept
{
  m_commands.emplace_back(Drawing::TextBlock{.origin = {.x = 0, .y = _y * STEPS_PER_UNIT},
                                             .widthSteps = _width * STEPS_PER_UNIT,
                                             .alignment = Drawing::TextAlignment::Center,
                                             .wrap = Drawing::TextWrap::None,
                                             .overflow = Drawing::TextOverflow::Show,
                                             .lineCountMax = 1,
                                             .lineHeightSteps = static_cast<std::uint32_t>(LineHeight(_look.sizeUnits) * STEPS_PER_UNIT),
                                             .selection = {},
                                             .runs = {{.style = StyleOf(_look), .text = std::string(_text)}}});
}

std::int32_t ListMaker::Paragraph(std::string_view _text, std::int32_t _x, std::int32_t _y, std::int32_t _width,
                                  const TextLook& _look) noexcept
{
  if (_text.empty() || _width <= 0)
  {
    return 0;
  }
  m_commands.emplace_back(Drawing::TextBlock{.origin = {.x = _x * STEPS_PER_UNIT, .y = _y * STEPS_PER_UNIT},
                                             .widthSteps = _width * STEPS_PER_UNIT,
                                             .alignment = Drawing::TextAlignment::Start,
                                             .wrap = Drawing::TextWrap::Words,
                                             .overflow = Drawing::TextOverflow::Show,
                                             .lineCountMax = 0,
                                             .lineHeightSteps = static_cast<std::uint32_t>(LineHeight(_look.sizeUnits) * STEPS_PER_UNIT),
                                             .selection = {},
                                             .runs = {{.style = StyleOf(_look), .text = std::string(_text)}}});
  return LinesAtMost(_text, _width, _look) * LineHeight(_look.sizeUnits);
}

void ListMaker::DrawFocus(const Target& _target, std::int32_t _width, std::int32_t _height, std::int32_t _radius) noexcept
{
  if (m_focus == _target)
  {
    Border(Units(0, 0, _width, _height), _radius, Palette::INK, 2);
  }
}

std::int32_t ListMaker::Button(const Target& _target, std::string_view _label, std::int32_t _x, std::int32_t _y, ButtonLook _look,
                               bool _isEnabled) noexcept
{
  const std::int32_t width = WidthAtMost(_label, BUTTON_TEXT_UNITS, 700) + 24;
  Begin(_target, Units(_x, _y, width, BUTTON_UNITS),
        {.role = Drawing::Role::Button,
         .states = _isEnabled ? ItemState::ACTIONABLE | ItemState::FOCUSABLE : ItemState::DISABLED,
         .name = std::string(_label),
         .value = {},
         .scrollUnits = 0,
         .contentUnits = 0});
  const bool isOver = _isEnabled && m_pointed == _target;
  Drawing::Color ground = isOver ? Palette::SOFT_OVER : Palette::SOFT;
  Drawing::Color ink = Palette::ACTION;
  if (_look == ButtonLook::Main)
  {
    ground = isOver ? Palette::ACTION_OVER : Palette::ACTION;
    ink = Palette::ON_ACTION;
  }
  else if (_look == ButtonLook::Danger)
  {
    ground = isOver ? Palette::DANGER_OVER : Palette::DANGER_SOFT;
    ink = Palette::DANGER;
  }
  if (!_isEnabled)
  {
    ground = Palette::NEUTRAL_SOFT;
    ink = Palette::QUIET;
  }
  Fill(Units(0, 0, width, BUTTON_UNITS), RADIUS, ground);
  Centered(_label, 6, width, {.sizeUnits = BUTTON_TEXT_UNITS, .weight = 700, .color = ink});
  DrawFocus(_target, width, BUTTON_UNITS, RADIUS);
  End();
  return width;
}

void ListMaker::Field(const Target& _target, const TextField& _field, std::string_view _hint, const Drawing::Rectangle& _box) noexcept
{
  const std::int32_t width = _box.width / STEPS_PER_UNIT;
  const std::int32_t height = _box.height / STEPS_PER_UNIT;
  const bool isFocused = m_focus == _target;
  Begin(_target, _box,
        {.role = Drawing::Role::TextField,
         .states = ItemState::ACTIONABLE | ItemState::FOCUSABLE | ItemState::CLIPS,
         .name = std::string(_hint),
         .value = _field.text,
         .scrollUnits = 0,
         .contentUnits = 0});
  Fill(Units(0, 0, width, height), RADIUS, Palette::CARD);
  Border(Units(0, 0, width, height), RADIUS, isFocused ? Palette::ACTION : Palette::LINE, isFocused ? 2 : 1);
  if (_field.text.empty() && !isFocused)
  {
    Line(_hint, 10, 8, width - 20, {.color = Palette::QUIET});
  }
  else
  {
    // What is longer than the field shows its end, which is where one types.
    const std::int32_t excess = std::max(0, WidthAtMost(_field.text, 14) - (width - 20));
    Drawing::TextBlock text{.origin = {.x = 10 * STEPS_PER_UNIT, .y = 8 * STEPS_PER_UNIT},
                            .widthSteps = (width - 20 + excess) * STEPS_PER_UNIT,
                            .alignment = Drawing::TextAlignment::Start,
                            .wrap = Drawing::TextWrap::None,
                            .overflow = Drawing::TextOverflow::Show,
                            .lineCountMax = 1,
                            .lineHeightSteps = 20 * STEPS_PER_UNIT,
                            .selection = {},
                            .runs = {{.style = StyleOf({}), .text = _field.text}}};
    if (isFocused)
    {
      text.selection = Drawing::TextSelection{
        .anchorBytes = _field.anchor, .caretBytes = _field.caret, .background = Palette::SOFT_OVER, .caretColor = Palette::INK};
    }
    m_commands.emplace_back(std::move(text));
  }
  End();
}

std::int32_t ListMaker::Mark(std::string_view _text, std::int32_t _x, std::int32_t _y, Drawing::Color _ground, Drawing::Color _ink) noexcept
{
  const std::int32_t width = WidthAtMost(_text, MARK_TEXT_UNITS, 700) + 16;
  Begin({.control = Control::Label, .number = ++m_labels}, Units(_x, _y, width, MARK_UNITS),
        {.role = Drawing::Role::Status, .states = 0, .name = std::string(_text), .value = {}, .scrollUnits = 0, .contentUnits = 0});
  Fill(Units(0, 0, width, MARK_UNITS), MARK_UNITS / 2, _ground);
  Centered(_text, 4, width, {.sizeUnits = MARK_TEXT_UNITS, .weight = 700, .color = _ink});
  End();
  return width;
}

const std::vector<ListMaker::Stop>& ListMaker::Stops() const noexcept
{
  return m_stops;
}

std::optional<std::vector<std::uint8_t>> ListMaker::Take() noexcept
{
  auto list = Drawing::DrawList::Make(std::move(m_commands));
  m_commands.clear();
  return list ? std::optional(list->Write()) : std::nullopt;
}

} // namespace Neuron::Views
