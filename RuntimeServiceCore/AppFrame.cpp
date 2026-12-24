// RuntimeServiceCore/AppFrame.cpp
#include "pch.h"
#include "RuntimeServiceCore/AppFrame.h"

#include "Drawing/Geometry.h"
#include "Platform/Input.h"

#include <utility>

namespace Neuron::RuntimeServiceCore
{
namespace
{

using Encoding::ScreenLayer;

/// Goes to the open app and comes back from it. It is the workspace's own key, so no app can keep it.
constexpr Platform::Key SWITCH_KEY = Platform::Key::F6;

[[nodiscard]] std::uint32_t ModifiersOf(const Encoding::KeyPressed& _key) noexcept
{
  return (_key.hasShift ? ViewEvent::SHIFT : 0) | (_key.hasControl ? ViewEvent::CONTROL : 0) |
         (_key.hasAlternate ? ViewEvent::ALTERNATE : 0) | (_key.isRepeated ? ViewEvent::REPEATED : 0);
}

/// An event at a place, which is beside every item of the app when it isn't in the app's layer.
[[nodiscard]] ViewEvent EventAt(ViewEventKind _kind, const Encoding::ScreenPlace& _place) noexcept
{
  const bool isInApp = _place.layer == ScreenLayer::App;
  ViewEvent event;
  event.kind = _kind;
  event.item = isInApp ? _place.item : 0;
  event.textOffset = isInApp ? _place.textOffset.value_or(ViewEvent::NO_TEXT) : ViewEvent::NO_TEXT;
  return event;
}

[[nodiscard]] ViewEvent RoomEvent(const Views::Room& _frame) noexcept
{
  ViewEvent event;
  event.kind = ViewEventKind::Room;
  event.across = _frame.width * Drawing::STEPS_PER_UNIT;
  event.down = _frame.height * Drawing::STEPS_PER_UNIT;
  return event;
}

} // namespace

void AppFrame::Tell(ViewEvent _event) noexcept
{
  m_commands.emplace_back(std::move(_event));
}

void AppFrame::SetFocus(bool _isFocused) noexcept
{
  if (std::exchange(m_isFocused, _isFocused) != _isFocused)
  {
    ViewEvent event;
    event.kind = ViewEventKind::Focus;
    event.across = _isFocused ? 1 : 0;
    Tell(std::move(event));
  }
}

void AppFrame::Follow(const std::optional<Crypto::Hash256>& _app, const Crypto::Hash256& _task, const Views::Room& _frame,
                      std::uint64_t _picture) noexcept
{
  if (_app == m_app && (!m_app || _task == m_task))
  {
    if (m_app && _frame != m_frame)
    {
      m_frame = _frame;
      Tell(RoomEvent(_frame));
    }
    return;
  }
  if (m_app)
  {
    m_commands.emplace_back(CloseViewCommand{});
  }
  m_app = _app;
  m_task = _task;
  m_frame = _frame;
  m_list.clear();
  m_since = _picture;
  m_isFocused = false;
  m_isPressed = false;
  if (m_app)
  {
    const ViewEvent room = RoomEvent(_frame);
    m_commands.emplace_back(OpenViewCommand{.app = *m_app, .task = m_task, .widthSteps = room.across, .heightSteps = room.down});
  }
}

bool AppFrame::OnShown(ViewShown _shown) noexcept
{
  if (_shown.app != m_app)
  {
    return false;
  }
  m_list = std::move(_shown.list);
  return true;
}

bool AppFrame::OnEnded(const ViewEnded& _ended) noexcept
{
  if (_ended.app != m_app)
  {
    return false;
  }
  m_app.reset();
  m_list.clear();
  m_isFocused = false;
  m_isPressed = false;
  return true;
}

void AppFrame::OnLeftOut() noexcept
{
  if (m_app)
  {
    ViewEvent event;
    event.kind = ViewEventKind::Refused;
    Tell(std::move(event));
  }
}

bool AppFrame::Take(const Encoding::TakeInput& _taken) noexcept
{
  if (!m_app)
  {
    return false;
  }
  if (std::holds_alternative<Encoding::PressesLost>(_taken.input))
  {
    LosePresses();
    return false;
  }
  if (const auto* released = std::get_if<Encoding::PointerReleased>(&_taken.input))
  {
    if (std::exchange(m_isPressed, false))
    {
      ViewEvent event = EventAt(ViewEventKind::Released, released->place);
      event.button = static_cast<std::uint32_t>(released->button);
      Tell(std::move(event));
      return true;
    }
    return false; // it began in the workspace, which gives it up where it ends here
  }
  if (_taken.picture < m_since)
  {
    return false; // what had this place before was meant
  }
  if (const auto* pressed = std::get_if<Encoding::PointerPressed>(&_taken.input))
  {
    const bool isInApp = pressed->place.layer == ScreenLayer::App;
    SetFocus(isInApp);
    if (isInApp)
    {
      m_isPressed = true;
      ViewEvent event = EventAt(ViewEventKind::Pressed, pressed->place);
      event.button = static_cast<std::uint32_t>(pressed->button);
      Tell(std::move(event));
    }
    return isInApp;
  }
  if (const auto* scrolled = std::get_if<Encoding::Scrolled>(&_taken.input))
  {
    if (scrolled->place.layer != ScreenLayer::App)
    {
      return false;
    }
    ViewEvent event = EventAt(ViewEventKind::Scrolled, scrolled->place);
    event.across = scrolled->rightSteps;
    event.down = scrolled->downSteps;
    Tell(std::move(event));
    return true;
  }
  if (const auto* key = std::get_if<Encoding::KeyPressed>(&_taken.input))
  {
    if (static_cast<Platform::Key>(key->key) == SWITCH_KEY)
    {
      SetFocus(key->isRepeated ? m_isFocused : !m_isFocused);
      return true;
    }
    if (m_isFocused)
    {
      ViewEvent event;
      event.kind = ViewEventKind::Key;
      event.key = key->key;
      event.modifiers = ModifiersOf(*key);
      Tell(std::move(event));
    }
    return m_isFocused;
  }
  if (const auto* typed = std::get_if<Encoding::TextTyped>(&_taken.input))
  {
    if (m_isFocused)
    {
      ViewEvent event;
      event.kind = ViewEventKind::Text;
      event.text = typed->text;
      Tell(std::move(event));
    }
    return m_isFocused;
  }
  return false;
}

void AppFrame::LosePresses() noexcept
{
  if (m_app)
  {
    m_isPressed = false;
    ViewEvent event;
    event.kind = ViewEventKind::PressesLost;
    Tell(std::move(event));
  }
}

std::optional<Encoding::AppPicture> AppFrame::Picture(std::uint32_t _frameItem, std::string_view _name) const noexcept
{
  if (!m_app || m_list.empty())
  {
    return std::nullopt;
  }
  return Encoding::AppPicture{.list = m_list, .frameItem = _frameItem, .name = {_name.begin(), _name.end()}};
}

std::vector<ViewCommand> AppFrame::TakeCommands() noexcept
{
  return std::exchange(m_commands, {});
}

} // namespace Neuron::RuntimeServiceCore
