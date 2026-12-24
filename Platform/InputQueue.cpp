// Platform/InputQueue.cpp
#include "pch.h"

#include "Platform/InputQueue.h"

#include "Platform/Port.h"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <utility>
#include <variant>

namespace Neuron::Platform
{

namespace
{

std::int32_t AddSaturated(std::int32_t _one, std::int32_t _other) noexcept
{
  const std::int64_t sum = std::int64_t{_one} + _other;
  return static_cast<std::int32_t>(
    std::clamp<std::int64_t>(sum, std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int32_t>::max()));
}

bool IsText(char32_t _character) noexcept
{
  const bool isControl = _character < 0x20 || (_character >= 0x7F && _character < 0xA0);
  const bool isSurrogate = _character >= 0xD800 && _character < 0xE000;
  return !isControl && !isSurrogate && _character <= 0x10FFFF;
}

} // namespace

InputQueue::InputQueue(WindowId _window) noexcept
  : m_window(_window),
    m_state{.window = _window, .widthPixels = 0, .heightPixels = 0, .dotsPerInch = 0, .isVisible = false, .hasFocus = false}
{
}

// ── The window ──

void InputQueue::Change(std::uint32_t _widthPixels, std::uint32_t _heightPixels, std::uint32_t _dotsPerInch) noexcept
{
  const std::uint32_t width = std::min(_widthPixels, WINDOW_SIDE_PIXELS_MAX);
  const std::uint32_t height = std::min({_heightPixels, WINDOW_SIDE_PIXELS_MAX, WINDOW_PIXELS_MAX / std::max(width, 1u)});
  if (m_isSized && m_state.widthPixels == width && m_state.heightPixels == height && m_state.dotsPerInch == _dotsPerInch)
    return;
  m_state.widthPixels = width;
  m_state.heightPixels = height;
  m_state.dotsPerInch = _dotsPerInch;
  m_isSized = true;
  SayChanged();
}

void InputQueue::Show(bool _isVisible) noexcept
{
  if (std::exchange(m_state.isVisible, _isVisible) != _isVisible)
    SayChanged();
}

void InputQueue::Focus(bool _hasFocus) noexcept
{
  if (!_hasFocus)
    LoseHeld();
  if (std::exchange(m_state.hasFocus, _hasFocus) != _hasFocus)
    SayChanged();
}

void InputQueue::SayChanged() noexcept
{
  if (!m_isSized || m_isOver)
    return; // it is said once the size is known
  if (!m_waiting.empty() && std::holds_alternative<WindowChanged>(m_waiting.back()))
    m_waiting.back() = m_state;
  else
    Say(m_state);
}

// ── Keys and text ──

void InputQueue::PressKey(Key _key) noexcept
{
  if (!TakesInput() || !m_state.hasFocus)
    return;
  const auto number = static_cast<std::size_t>(_key);
  const bool isRepeated = m_keys.test(number);
  m_keys.set(number);
  Say(KeyChanged{.window = m_window, .key = _key, .isDown = true, .isRepeated = isRepeated, .modifiers = Held()});
}

void InputQueue::ReleaseKey(Key _key) noexcept
{
  const auto number = static_cast<std::size_t>(_key);
  if (!m_keys.test(number))
    return;
  m_keys.reset(number);
  Say(KeyChanged{.window = m_window, .key = _key, .isDown = false, .isRepeated = false, .modifiers = Held()});
}

void InputQueue::Type(char32_t _character) noexcept
{
  if (TakesInput() && m_state.hasFocus && IsText(_character))
    Say(TextEntered{.window = m_window, .character = _character});
}

Modifiers InputQueue::Held() const noexcept
{
  return {.shift = m_keys.test(static_cast<std::size_t>(Key::Shift)),
          .control = m_keys.test(static_cast<std::size_t>(Key::Control)),
          .alternate = m_keys.test(static_cast<std::size_t>(Key::Alternate))};
}

// ── The pointer ──

void InputQueue::MovePointer(std::int32_t _x, std::int32_t _y) noexcept
{
  if (!TakesInput() || (m_isPointerIn && m_x == _x && m_y == _y))
    return; // a platform repeats where the pointer is when nothing moved
  m_x = _x;
  m_y = _y;
  m_isPointerIn = true;
  const PointerChanged moved{
    .window = m_window, .action = PointerAction::Moved, .button = PointerButton::None, .x = _x, .y = _y, .modifiers = Held()};
  if (!m_waiting.empty())
  {
    auto* const last = std::get_if<PointerChanged>(&m_waiting.back());
    if (last != nullptr && last->action == PointerAction::Moved)
    {
      *last = moved;
      return;
    }
  }
  Say(moved);
}

void InputQueue::PressButton(PointerButton _button, std::int32_t _x, std::int32_t _y) noexcept
{
  const auto number = static_cast<std::size_t>(_button);
  if (!TakesInput() || _button == PointerButton::None || m_buttons.test(number))
    return;
  m_x = _x;
  m_y = _y;
  m_isPointerIn = true;
  m_buttons.set(number);
  Say(PointerChanged{.window = m_window, .action = PointerAction::Pressed, .button = _button, .x = _x, .y = _y, .modifiers = Held()});
}

void InputQueue::ReleaseButton(PointerButton _button, std::int32_t _x, std::int32_t _y) noexcept
{
  const auto number = static_cast<std::size_t>(_button);
  if (!m_buttons.test(number))
    return;
  m_x = _x;
  m_y = _y;
  m_buttons.reset(number);
  Say(PointerChanged{.window = m_window, .action = PointerAction::Released, .button = _button, .x = _x, .y = _y, .modifiers = Held()});
}

void InputQueue::LeavePointer() noexcept
{
  if (!m_isPointerIn)
    return;
  m_isPointerIn = false;
  Say(PointerChanged{
    .window = m_window, .action = PointerAction::Left, .button = PointerButton::None, .x = m_x, .y = m_y, .modifiers = Held()});
}

void InputQueue::TurnWheel(std::int32_t _right, std::int32_t _down, std::int32_t _x, std::int32_t _y) noexcept
{
  if (!TakesInput() || (_right == 0 && _down == 0))
    return;
  const Modifiers held = Held();
  if (!m_waiting.empty())
  {
    auto* const last = std::get_if<WheelTurned>(&m_waiting.back());
    if (last != nullptr && last->x == _x && last->y == _y && last->modifiers == held)
    {
      last->right = AddSaturated(last->right, _right);
      last->down = AddSaturated(last->down, _down);
      return;
    }
  }
  Say(WheelTurned{.window = m_window, .right = _right, .down = _down, .x = _x, .y = _y, .modifiers = held});
}

void InputQueue::LoseHeld() noexcept
{
  if (m_keys.none() && m_buttons.none())
    return;
  m_keys.reset();
  m_buttons.reset();
  Say(InputLost{m_window});
}

// ── The rest, and taking ──

void InputQueue::AskToClose() noexcept
{
  m_closeAsked = true;
}

void InputQueue::FinishFrame() noexcept
{
  m_frameFinished = true;
}

void InputQueue::Fail(PortFault _fault) noexcept
{
  if (!m_isOver)
    m_fault = _fault;
  m_isOver = true;
  m_waiting.clear();
}

bool InputQueue::IsHeld(Key _key) const noexcept
{
  return m_keys.test(static_cast<std::size_t>(_key));
}

bool InputQueue::IsButtonHeld() const noexcept
{
  return m_buttons.any();
}

bool InputQueue::TakesInput() const noexcept
{
  return m_isSized && !m_isOver;
}

void InputQueue::Say(const Event& _event) noexcept
{
  if (m_isOver)
    return;
  if (m_waiting.size() < WINDOW_INPUT_COUNT_MAX)
  {
    m_waiting.push_back(_event);
    return;
  }
  // Too much: all of it goes, this too. How the window is has to be known whatever is lost.
  m_waiting.clear();
  m_keys.reset();
  m_buttons.reset();
  m_isPointerIn = false;
  m_waiting.emplace_back(m_state);
  m_waiting.emplace_back(InputLost{m_window});
}

bool InputQueue::IsEmpty() const noexcept
{
  return !m_fault && (m_isOver || (!m_frameFinished && !m_closeAsked && m_waiting.empty()));
}

std::optional<Event> InputQueue::Take() noexcept
{
  if (const auto fault = std::exchange(m_fault, std::nullopt))
    return WindowFailed{.window = m_window, .fault = *fault};
  if (m_isOver)
    return std::nullopt;
  if (std::exchange(m_frameFinished, false))
    return FrameShown{m_window};
  if (!m_waiting.empty())
  {
    const Event event = m_waiting.front();
    m_waiting.pop_front();
    return event;
  }
  if (std::exchange(m_closeAsked, false))
    return WindowCloseAsked{m_window};
  return std::nullopt;
}

} // namespace Neuron::Platform
