// Views/QuestionView.cpp
#include "pch.h"
#include "Views/QuestionView.h"

#include "Platform/Input.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>
#include <variant>

namespace Neuron::Views
{
namespace
{

using Drawing::ItemState;
using Platform::Key;

constexpr std::int32_t BOX_WIDTH_MAX = 620;
constexpr std::int32_t MARGIN = 28;
constexpr std::int32_t AROUND = 24; // between the box and the edge that the screen draws, and more
constexpr std::int32_t LABEL_UNITS = 190;
constexpr std::int32_t LINE_GAP = 12;
constexpr std::int32_t BUTTONS_UNITS = BUTTON_UNITS + 24;
constexpr TextLook TITLE{.sizeUnits = 22, .weight = 700, .color = Palette::INK};
constexpr TextLook LABEL{.sizeUnits = 14, .weight = 400, .color = Palette::QUIET};
constexpr TextLook TEXT{.sizeUnits = 14, .weight = 700, .color = Palette::INK};
constexpr TextLook WARNING{.sizeUnits = 14, .weight = 700, .color = Palette::DANGER};
constexpr TextLook NOTE{.sizeUnits = 14, .weight = 400, .color = Palette::DANGER};
constexpr std::string_view DECLINE_LABEL = "Not now";

[[nodiscard]] bool TakesPresses(Control _control) noexcept
{
  return _control == Control::Approve || _control == Control::Decline || _control == Control::NextPage || _control == Control::PreviousPage;
}

} // namespace

QuestionView::QuestionView(QuestionText _text, std::string _note, std::uint64_t _firstNumber, const Room& _room) noexcept
  : m_text(std::move(_text)),
    m_note(std::move(_note)),
    m_number(_firstNumber),
    m_room(_room)
{
  BreakIntoPages();
}

std::int32_t QuestionView::WidthOfBox() const noexcept
{
  return std::clamp(m_room.width - 2 * AROUND, 200, BOX_WIDTH_MAX);
}

std::int32_t QuestionView::HeightOf(const QuestionLine& _line) const noexcept
{
  const std::int32_t inside = WidthOfBox() - 2 * MARGIN;
  const std::int32_t label = LinesAtMost(_line.label, LABEL_UNITS - 12, LABEL) * LineHeight(LABEL.sizeUnits);
  const std::int32_t text = LinesAtMost(_line.text, inside - LABEL_UNITS, TEXT) * LineHeight(TEXT.sizeUnits);
  return std::max(label, text) + LINE_GAP;
}

void QuestionView::BreakIntoPages() noexcept
{
  const std::int32_t inside = WidthOfBox() - 2 * MARGIN;
  const std::int32_t head = MARGIN + LinesAtMost(m_text.title, inside, TITLE) * LineHeight(TITLE.sizeUnits) + 16;
  const std::int32_t foot = BUTTONS_UNITS + LineHeight(LABEL.sizeUnits) + MARGIN;
  const std::int32_t room = m_room.height - 2 * AROUND - head - foot;
  const std::int32_t note = m_note.empty() ? 0 : LinesAtMost(m_note, inside, NOTE) * LineHeight(NOTE.sizeUnits) + LINE_GAP;
  m_pages.assign(1, {});
  std::int32_t filled = 0;
  for (std::size_t line = 0; line < m_text.lines.size(); ++line)
  {
    const std::int32_t height = HeightOf(m_text.lines[line]);
    // A line that is higher than the room has a page of its own, which the screen then says is not whole.
    if (filled != 0 && filled + height > room)
    {
      m_pages.push_back({.firstLine = line, .endLine = line, .hasNote = false});
      filled = 0;
    }
    filled += height;
    m_pages.back().endLine = line + 1;
  }
  if (note != 0 && filled != 0 && filled + note > room)
  {
    m_pages.push_back({.firstLine = m_text.lines.size(), .endLine = m_text.lines.size(), .hasNote = false});
  }
  m_pages.back().hasNote = note != 0;
}

void QuestionView::SetRoom(const Room& _room) noexcept
{
  if (_room == m_room)
  {
    return;
  }
  m_room = _room;
  BreakIntoPages();
  // The pages are others now, so it is read from the start.
  TurnTo(0);
}

void QuestionView::TurnTo(std::size_t _page) noexcept
{
  m_page = std::min(_page, m_pages.size() - 1);
  ++m_number;
  m_press.reset();
  m_since.reset();
  m_focus = {.control = Control::Decline};
}

std::optional<Encoding::RequestPicture> QuestionView::Draw(std::uint64_t _picture) noexcept
{
  const Page& page = m_pages[m_page];
  const std::int32_t width = WidthOfBox();
  const std::int32_t inside = width - 2 * MARGIN;
  std::int32_t height = MARGIN + LinesAtMost(m_text.title, inside, TITLE) * LineHeight(TITLE.sizeUnits) + 16;
  for (std::size_t line = page.firstLine; line < page.endLine; ++line)
  {
    height += HeightOf(m_text.lines[line]);
  }
  if (page.hasNote)
  {
    height += LinesAtMost(m_note, inside, NOTE) * LineHeight(NOTE.sizeUnits) + LINE_GAP;
  }
  height += LineHeight(LABEL.sizeUnits) + BUTTONS_UNITS + MARGIN;

  ListMaker maker(m_numbers);
  maker.SetFocus(m_focus, m_pointed);
  const std::int32_t left = (m_room.width - width) / 2;
  const std::int32_t top = std::max(AROUND, (m_room.height - height) / 3);
  maker.Begin(
    {.control = Control::Panel}, Units(left, top, width, height),
    {.role = Drawing::Role::Dialog, .states = ItemState::MODAL, .name = m_text.title, .value = {}, .scrollUnits = 0, .contentUnits = 0});
  maker.Fill(Units(0, 0, width, height), 10, Palette::CARD);
  std::int32_t y = MARGIN;
  y += maker.Paragraph(m_text.title, MARGIN, y, inside, TITLE) + 16;
  for (std::size_t line = page.firstLine; line < page.endLine; ++line)
  {
    const QuestionLine& said = m_text.lines[line];
    static_cast<void>(maker.Paragraph(said.label, MARGIN, y, LABEL_UNITS - 12, LABEL));
    static_cast<void>(maker.Paragraph(said.text, MARGIN + LABEL_UNITS, y, inside - LABEL_UNITS, said.isWarning ? WARNING : TEXT));
    y += HeightOf(said);
  }
  if (page.hasNote)
  {
    y += maker.Paragraph(m_note, MARGIN, y, inside, NOTE) + LINE_GAP;
  }
  const bool isLast = m_page + 1 == m_pages.size();
  if (m_pages.size() > 1)
  {
    maker.Line(Filled("Page {} of {}{}",
                      {std::to_string(m_page + 1), std::to_string(m_pages.size()), isLast ? "" : ". You can answer on the last one."}),
               MARGIN, y, inside, LABEL);
  }
  y += LineHeight(LABEL.sizeUnits) + 12;
  std::int32_t x = MARGIN;
  x += maker.Button({.control = Control::Decline}, DECLINE_LABEL, x, y, ButtonLook::Plain) + 12;
  if (m_page != 0)
  {
    x += maker.Button({.control = Control::PreviousPage}, "Back", x, y, ButtonLook::Plain) + 12;
  }
  if (isLast)
  {
    maker.Button({.control = Control::Approve}, m_text.approveLabel, x, y, ButtonLook::Main);
  }
  else
  {
    maker.Button({.control = Control::NextPage}, "Next page", x, y, ButtonLook::Main);
  }
  maker.End();
  auto list = maker.Take();
  if (!list)
  {
    return std::nullopt;
  }
  m_since = m_since.value_or(_picture);
  return Encoding::RequestPicture{.list = *std::move(list), .question = m_number};
}

void QuestionView::Act(const Target& _target) noexcept
{
  switch (_target.control)
  {
  case Control::Approve:
    m_answer = QuestionAnswer::Approved;
    break;
  case Control::Decline:
    m_answer = QuestionAnswer::Declined;
    break;
  case Control::NextPage:
    TurnTo(m_page + 1);
    break;
  case Control::PreviousPage:
    TurnTo(m_page == 0 ? 0 : m_page - 1);
    break;
  default:
    break;
  }
}

bool QuestionView::Take(const Encoding::TakeInput& _taken) noexcept
{
  if (m_answer || !m_since || _taken.picture < *m_since)
  {
    return false; // meant for what was there before this page
  }
  const auto targetAt = [this](const Encoding::ScreenPlace& _place) -> std::optional<Target>
  {
    const auto target = _place.layer == Encoding::ScreenLayer::Request ? m_numbers.TargetOf(_place.item) : std::nullopt;
    return target && TakesPresses(target->control) ? target : std::nullopt;
  };
  if (std::holds_alternative<Encoding::PressesLost>(_taken.input))
  {
    m_press.reset();
    return false;
  }
  if (const auto* moved = std::get_if<Encoding::PointerMoved>(&_taken.input))
  {
    const auto pointed = targetAt(moved->place);
    const bool isOther = pointed != m_pointed;
    m_pointed = pointed;
    return isOther;
  }
  // To say no is always possible, so that a question which can't be read doesn't hold the screen.
  const auto counts = [&_taken](const Target& _target) { return _taken.isQuestionReadable || _target.control == Control::Decline; };
  if (const auto* pressed = std::get_if<Encoding::PointerPressed>(&_taken.input))
  {
    const auto target = targetAt(pressed->place);
    m_press.reset();
    if (target && counts(*target) && pressed->button == Encoding::ScreenButton::Primary)
    {
      m_press = Press{.number = m_number, .target = *target};
      m_focus = *target;
      return true;
    }
    return false;
  }
  if (const auto* released = std::get_if<Encoding::PointerReleased>(&_taken.input))
  {
    const auto press = std::exchange(m_press, std::nullopt);
    const auto target = targetAt(released->place);
    if (press && target && press->number == m_number && press->target == *target && counts(*target) &&
        released->button == Encoding::ScreenButton::Primary)
    {
      Act(*target);
      return true;
    }
    return false;
  }
  if (const auto* key = std::get_if<Encoding::KeyPressed>(&_taken.input))
  {
    if (key->isRepeated || key->hasControl || key->hasAlternate)
    {
      return false;
    }
    const bool isLast = m_page + 1 == m_pages.size();
    std::vector<Target> stops{{.control = Control::Decline}};
    if (m_page != 0)
    {
      stops.push_back({.control = Control::PreviousPage});
    }
    stops.push_back({.control = isLast ? Control::Approve : Control::NextPage});
    const auto at = static_cast<std::size_t>(std::ranges::find(stops, m_focus) - stops.begin()) % stops.size();
    switch (static_cast<Key>(key->key))
    {
    case Key::Escape:
      Act({.control = Control::Decline});
      return true;
    case Key::Tab:
      m_focus = stops[(at + (key->hasShift ? stops.size() - 1 : 1)) % stops.size()];
      return true;
    case Key::Right:
      m_focus = stops[std::min(at + 1, stops.size() - 1)];
      return true;
    case Key::Left:
      m_focus = stops[at == 0 ? 0 : at - 1];
      return true;
    case Key::Enter:
    case Key::Space:
      if (counts(m_focus))
      {
        Act(Target(m_focus));
        return true;
      }
      return false;
    default:
      break;
    }
  }
  return false;
}

std::optional<QuestionAnswer> QuestionView::Answer() const noexcept
{
  return m_answer;
}

std::uint64_t QuestionView::LastNumber() const noexcept
{
  return m_number;
}

} // namespace Neuron::Views
