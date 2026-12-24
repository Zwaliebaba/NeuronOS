// Tests/PlatformTests/WindowContract.h
//
// What the contract says of a window, its frames and what a person does there (ADR-122), written once and held against
// every port: WindowTests.cpp runs it on the port of the machine, and Tests/SimulatedPlatformTests on the simulated one.
// A World is where a port runs, and gives:
//   Port()                              the port of the process the window is to be of;
//   Resize(width, height)               the person sizes the window, about to this;
//   Size()                              the pixels there are to draw on, as a width and a height;
//   Focus(has)                          the window gets the person's attention or loses it;
//   Press(key), Release(key), Type(character), Move(x, y), Press(button, x, y), Release(button, x, y),
//   Turn(down, x, y), AskToClose()      what the person does there;
//   Pixel(x, y)                         what the window shows there, as 0xRRGGBB.
#pragma once

#include "CppUnitTest.h"

#include "Platform/Port.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::PlatformTests::WindowContract
{

using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;

inline constexpr std::uint64_t ANSWER_WAIT_NANOSECONDS = 30'000'000'000;
inline constexpr std::uint64_t QUIET_WAIT_NANOSECONDS = 200'000'000;
inline constexpr std::string_view TITLE = "NeuronCore t\xC3\xA9st";
inline constexpr std::uint32_t BLACK = 0x000000;

template <typename T> bool IsFault(const std::expected<T, Platform::PortFault>& _result, Platform::PortFault _fault)
{
  return !_result.has_value() && _result.error() == _fault;
}

/// The next event that is an E. How the window is may change by itself while a test runs, and so may where the real
/// pointer is: those are passed over unless they are what is asked for. Anything else is not to come first.
template <typename E> E Expect(Platform::Port& _port)
{
  const std::uint64_t deadline = _port.MonotonicNanoseconds() + ANSWER_WAIT_NANOSECONDS;
  for (;;)
  {
    const Platform::Event event = _port.Wait(deadline);
    if (const auto* expected = std::get_if<E>(&event))
      return *expected;
    const auto* pointer = std::get_if<Platform::PointerChanged>(&event);
    const bool isPassedOver =
      std::holds_alternative<Platform::WindowChanged>(event) ||
      (pointer != nullptr && (pointer->action == Platform::PointerAction::Moved || pointer->action == Platform::PointerAction::Left));
    Assert::IsTrue(isPassedOver, std::format(L"another event came: number {}", event.index()).c_str());
  }
}

/// Takes what comes until nothing more does.
inline std::vector<Platform::Event> TakeAll(Platform::Port& _port)
{
  std::vector<Platform::Event> events;
  for (;;)
  {
    const Platform::Event event = _port.Wait(_port.MonotonicNanoseconds() + QUIET_WAIT_NANOSECONDS);
    if (std::holds_alternative<Platform::TimedOut>(event))
      return events;
    events.push_back(event);
  }
}

/// Opens a window and waits until it is as it will be.
template <typename World> Platform::WindowId Open(World& _world)
{
  Platform::Port& port = _world.Port();
  const auto window = port.OpenWindow(TITLE);
  Assert::IsTrue(window.has_value(), L"the window was refused");
  const Platform::Event first = port.Wait(port.MonotonicNanoseconds() + ANSWER_WAIT_NANOSECONDS);
  const auto* changed = std::get_if<Platform::WindowChanged>(&first);
  Assert::IsNotNull(changed, std::format(L"event {} came before how the window is", first.index()).c_str());
  Assert::IsTrue(changed->window == *window);
  for (const Platform::Event& event : TakeAll(port))
    Assert::IsFalse(std::holds_alternative<Platform::WindowFailed>(event), L"the window did not stay");
  _world.Focus(true);
  TakeAll(port);
  return *window;
}

/// A frame of one color, in rows with something between them that is not to be shown.
class Picture
{
public:
  Picture(std::uint32_t _width, std::uint32_t _height, std::uint32_t _color)
    : m_width(_width),
      m_height(_height),
      m_rowBytes((std::size_t{_width} * Platform::PIXEL_BYTES) + GAP_BYTES),
      m_bytes(m_rowBytes * _height, 0xEE)
  {
    Fill({.left = 0, .top = 0, .widthPixels = _width, .heightPixels = _height}, _color);
  }

  void Fill(const Platform::PixelRectangle& _part, std::uint32_t _color)
  {
    for (std::uint32_t y = _part.top; y < _part.top + _part.heightPixels; ++y)
      for (std::uint32_t x = _part.left; x < _part.left + _part.widthPixels; ++x)
        for (std::size_t byte = 0; byte < Platform::PIXEL_BYTES - 1; ++byte)
          m_bytes[(y * m_rowBytes) + (std::size_t{x} * Platform::PIXEL_BYTES) + byte] = static_cast<std::uint8_t>(_color >> (8u * byte));
  }

  [[nodiscard]] Platform::Frame Frame() const
  {
    return {.pixels = m_bytes, .widthPixels = m_width, .heightPixels = m_height, .rowBytes = m_rowBytes};
  }
  [[nodiscard]] Platform::PixelRectangle Whole() const
  {
    return {.left = 0, .top = 0, .widthPixels = m_width, .heightPixels = m_height};
  }

private:
  static constexpr std::size_t GAP_BYTES = 12;
  std::uint32_t m_width;
  std::uint32_t m_height;
  std::size_t m_rowBytes;
  std::vector<std::uint8_t> m_bytes;
};

template <typename World>
void Show(World& _world, Platform::WindowId _window, const Picture& _picture, const Platform::PixelRectangle& _part)
{
  Assert::IsTrue(_world.Port().ShowFrame(_window, _picture.Frame(), _part).has_value(), L"the frame was refused");
  Assert::IsTrue(Expect<Platform::FrameShown>(_world.Port()).window == _window);
}

template <typename World> void ExpectPixel(World& _world, std::int32_t _x, std::int32_t _y, std::uint32_t _color)
{
  const std::uint32_t shown = _world.Pixel(_x, _y);
  Assert::IsTrue(shown == _color, std::format(L"{:06x} at {}, {} and not {:06x}", shown, _x, _y, _color).c_str());
}

// ── The window ──

template <typename World> void AWindowIsOpenedOnceAndClosed(World& _world)
{
  Platform::Port& port = _world.Port();
  Assert::IsTrue(IsFault(port.OpenWindow(""), Platform::PortFault::Invalid));
  Assert::IsTrue(IsFault(port.OpenWindow("two\nlines"), Platform::PortFault::Invalid));
  Assert::IsTrue(IsFault(port.OpenWindow("\xFF"), Platform::PortFault::Invalid));
  Assert::IsTrue(IsFault(port.OpenWindow(std::string(Platform::WINDOW_TITLE_BYTES_MAX + 1, 'x')), Platform::PortFault::Invalid));

  const Picture picture(8, 8, 0x102030);
  const auto early = port.OpenWindow(TITLE);
  Assert::IsTrue(early.has_value());
  Assert::IsTrue(IsFault(port.ShowFrame(*early, picture.Frame(), picture.Whole()), Platform::PortFault::Invalid), L"before it is known");
  Assert::IsTrue(IsFault(port.OpenWindow(TITLE), Platform::PortFault::Exhausted));
  port.CloseWindow(*early);
  Assert::IsTrue(TakeAll(port).empty(), L"a closed window was heard of");

  const Platform::WindowId window = Open(_world);
  Assert::IsTrue(window != *early);
  const auto [width, height] = _world.Size();
  Assert::IsTrue(width > 0 && height > 0);
  Show(_world, window, picture, picture.Whole());
  port.CloseWindow(window);
  port.CloseWindow(window);
  Assert::IsTrue(IsFault(port.ShowFrame(window, picture.Frame(), picture.Whole()), Platform::PortFault::Invalid));
  Assert::IsTrue(TakeAll(port).empty(), L"a closed window was heard of");
}

template <typename World> void AWindowSaysItsSize(World& _world)
{
  Open(_world);
  _world.Resize(500, 400);
  const auto changed = Expect<Platform::WindowChanged>(_world.Port());
  Platform::WindowChanged last = changed;
  for (const Platform::Event& event : TakeAll(_world.Port()))
    if (const auto* later = std::get_if<Platform::WindowChanged>(&event))
      last = *later;
  Assert::IsTrue(std::pair(last.widthPixels, last.heightPixels) == _world.Size(), L"it says another size");
  Assert::IsTrue(last.isVisible && last.hasFocus && last.dotsPerInch > 0);
}

template <typename World> void ClosingIsAskedAndNotDone(World& _world)
{
  const Platform::WindowId window = Open(_world);
  _world.AskToClose();
  Assert::IsTrue(Expect<Platform::WindowCloseAsked>(_world.Port()).window == window);
  const Picture picture(4, 4, 0x405060);
  Show(_world, window, picture, picture.Whole());
}

// ── Frames ──

template <typename World> void OnlyThePartThatChangedIsRead(World& _world)
{
  constexpr std::uint32_t RED = 0xC01020;
  constexpr std::uint32_t GREEN = 0x20B030;
  constexpr std::uint32_t BLUE = 0x3040D0;
  Platform::Port& port = _world.Port();
  const Platform::WindowId window = Open(_world);

  const Picture red(60, 40, RED);
  Show(_world, window, red, red.Whole());
  ExpectPixel(_world, 0, 0, RED);
  ExpectPixel(_world, 59, 39, RED);
  ExpectPixel(_world, 60, 39, BLACK);
  ExpectPixel(_world, 59, 40, BLACK);

  // All of it is blue, and only a part is said to have changed.
  const Platform::PixelRectangle part{.left = 10, .top = 5, .widthPixels = 20, .heightPixels = 15};
  Show(_world, window, Picture(60, 40, BLUE), part);
  ExpectPixel(_world, 10, 5, BLUE);
  ExpectPixel(_world, 29, 19, BLUE);
  ExpectPixel(_world, 9, 5, RED);
  ExpectPixel(_world, 30, 19, RED);
  ExpectPixel(_world, 29, 20, RED);
  ExpectPixel(_world, 10, 4, RED);

  // Another size: all of it is read, whatever part is named, and what it no longer covers is black.
  Show(_world, window, Picture(30, 50, GREEN), {});
  ExpectPixel(_world, 0, 0, GREEN);
  ExpectPixel(_world, 29, 49, GREEN);
  ExpectPixel(_world, 30, 0, BLACK);
  ExpectPixel(_world, 45, 10, BLACK);

  // One at a time, and the pixels are the port's from the call on.
  Picture frame(30, 50, BLUE);
  Assert::IsTrue(port.ShowFrame(window, frame.Frame(), frame.Whole()).has_value());
  frame.Fill(frame.Whole(), RED);
  Assert::IsTrue(IsFault(port.ShowFrame(window, frame.Frame(), frame.Whole()), Platform::PortFault::Full));
  Expect<Platform::FrameShown>(port);
  ExpectPixel(_world, 15, 25, BLUE);
}

template <typename World> void AFrameThatIsNoneIsRefused(World& _world)
{
  Platform::Port& port = _world.Port();
  const Platform::WindowId window = Open(_world);
  const Picture picture(10, 10, 0);
  const auto isRefused = [&](const Platform::Frame& _frame, const Platform::PixelRectangle& _part)
  { return IsFault(port.ShowFrame(window, _frame, _part), Platform::PortFault::Invalid); };
  const auto changed = [&](auto _change)
  {
    Platform::Frame frame = picture.Frame();
    _change(frame);
    return frame;
  };
  constexpr std::uint32_t MOST = std::numeric_limits<std::uint32_t>::max();

  Assert::IsTrue(isRefused(changed([](auto& _frame) { _frame.widthPixels = 0; }), {}));
  Assert::IsTrue(isRefused(changed([](auto& _frame) { _frame.heightPixels = 0; }), {}));
  Assert::IsTrue(isRefused(changed([](auto& _frame) { _frame.heightPixels = 11; }), {}), L"a row that is not there");
  Assert::IsTrue(isRefused(changed([](auto& _frame) { _frame.widthPixels = MOST; }), {}));
  Assert::IsTrue(isRefused(changed([](auto& _frame) { _frame.heightPixels = MOST; }), {}));
  Assert::IsTrue(isRefused(changed([](auto& _frame) { _frame.rowBytes = 39; }), {}), L"rows that overlap");
  Assert::IsTrue(isRefused(changed([](auto& _frame) { _frame.rowBytes = std::numeric_limits<std::uint64_t>::max(); }), {}));
  Assert::IsTrue(isRefused(changed([](auto& _frame) { _frame.pixels = {}; }), {}));
  Assert::IsTrue(isRefused(picture.Frame(), {.left = 1, .top = 0, .widthPixels = 10, .heightPixels = 1}));
  Assert::IsTrue(isRefused(picture.Frame(), {.left = 0, .top = 1, .widthPixels = 1, .heightPixels = 10}));
  Assert::IsTrue(isRefused(picture.Frame(), {.left = 2, .top = 2, .widthPixels = MOST, .heightPixels = MOST}));
  Assert::IsTrue(isRefused(picture.Frame(), {.left = MOST, .top = MOST, .widthPixels = 2, .heightPixels = 2}));
  Show(_world, window, picture, picture.Whole());
}

// ── What a person does ──

inline void ExpectKey(Platform::Port& _port, Platform::Key _key, bool _isDown, bool _isRepeated, const Platform::Modifiers& _held)
{
  const auto said = Expect<Platform::KeyChanged>(_port);
  Assert::AreEqual(static_cast<int>(_key), static_cast<int>(said.key));
  Assert::IsTrue(said.isDown == _isDown && said.isRepeated == _isRepeated && said.modifiers == _held);
}

template <typename World> void KeysAndTextAreSaidApart(World& _world)
{
  Platform::Port& port = _world.Port();
  Open(_world);
  _world.Press(Platform::Key::Control);
  _world.Press(Platform::Key::C);
  _world.Press(Platform::Key::C);
  _world.Release(Platform::Key::C);
  _world.Release(Platform::Key::Control);
  _world.Release(Platform::Key::Escape); // which never went down
  ExpectKey(port, Platform::Key::Control, true, false, {.control = true});
  ExpectKey(port, Platform::Key::C, true, false, {.control = true});
  ExpectKey(port, Platform::Key::C, true, true, {.control = true});
  ExpectKey(port, Platform::Key::C, false, false, {.control = true});
  ExpectKey(port, Platform::Key::Control, false, false, {});

  // A letter, a letter beyond ASCII, a character of two UTF-16 units, and a control character, which is no text.
  for (const char32_t character : {U'a', U'\u00E9', U'\U0001F600', U'\r', U'z'})
    _world.Type(character);
  for (const char32_t character : {U'a', U'\u00E9', U'\U0001F600', U'z'})
    Assert::IsTrue(Expect<Platform::TextEntered>(port).character == character);
}

inline void ExpectPointer(Platform::Port& _port, Platform::PointerAction _action, Platform::PointerButton _button, std::int32_t _x,
                          std::int32_t _y)
{
  // The real pointer is not where the test says it is, and a platform may notice that at any time.
  auto said = Expect<Platform::PointerChanged>(_port);
  while (said.action == Platform::PointerAction::Left && _action != Platform::PointerAction::Left)
    said = Expect<Platform::PointerChanged>(_port);
  Assert::AreEqual(static_cast<int>(_action), static_cast<int>(said.action));
  Assert::IsTrue(said.button == _button && said.x == _x && said.y == _y, std::format(L"at {}, {}", said.x, said.y).c_str());
}

template <typename World> void ThePointerIsFollowedWhileAButtonIsHeld(World& _world)
{
  using Action = Platform::PointerAction;
  using Button = Platform::PointerButton;
  Platform::Port& port = _world.Port();
  Open(_world);
  _world.Move(20, 30);
  ExpectPointer(port, Action::Moved, Button::None, 20, 30);
  _world.Press(Button::Primary, 20, 30);
  ExpectPointer(port, Action::Pressed, Button::Primary, 20, 30);
  _world.Move(-15, -5);
  ExpectPointer(port, Action::Moved, Button::None, -15, -5);
  _world.Press(Button::Secondary, -15, -5);
  _world.Release(Button::Secondary, -15, -5);
  ExpectPointer(port, Action::Pressed, Button::Secondary, -15, -5);
  ExpectPointer(port, Action::Released, Button::Secondary, -15, -5);
  _world.Move(40, 50);
  ExpectPointer(port, Action::Moved, Button::None, 40, 50);
  _world.Release(Button::Primary, 40, 50);
  ExpectPointer(port, Action::Released, Button::Primary, 40, 50);
  _world.Release(Button::Primary, 40, 50); // which is no longer down

  _world.Turn(240, 12, 34);
  const auto turned = Expect<Platform::WheelTurned>(port);
  Assert::IsTrue(turned.right == 0 && turned.down == 240 && turned.x == 12 && turned.y == 34);
}

template <typename World> void WhatIsHeldIsLostWithTheFocus(World& _world)
{
  Platform::Port& port = _world.Port();
  Open(_world);
  _world.Press(Platform::Key::Shift);
  _world.Press(Platform::PointerButton::Primary, 5, 5);
  ExpectKey(port, Platform::Key::Shift, true, false, {.shift = true});
  ExpectPointer(port, Platform::PointerAction::Pressed, Platform::PointerButton::Primary, 5, 5);
  _world.Focus(false);
  Expect<Platform::InputLost>(port);
  // They come up later, and that is the end of nothing.
  _world.Release(Platform::PointerButton::Primary, 5, 5);
  _world.Release(Platform::Key::Shift);
  for (const Platform::Event& event : TakeAll(port))
  {
    const auto* pointer = std::get_if<Platform::PointerChanged>(&event);
    Assert::IsTrue(std::holds_alternative<Platform::WindowChanged>(event) ||
                     (pointer != nullptr && pointer->action != Platform::PointerAction::Released),
                   std::format(L"event {} came", event.index()).c_str());
  }
  _world.Focus(true);
  _world.Press(Platform::Key::A);
  ExpectKey(port, Platform::Key::A, true, false, {});
}

template <typename World> void WhatIsNotTakenIsBounded(World& _world)
{
  Platform::Port& port = _world.Port();
  const Platform::WindowId window = Open(_world);
  constexpr char32_t FIRST = 0x4E00;
  constexpr std::uint32_t TYPED_COUNT = 1000;
  for (std::uint32_t index = 0; index < TYPED_COUNT; ++index)
    _world.Type(FIRST + index);
  _world.Resize(420, 320);

  const auto events = TakeAll(port);
  Assert::IsTrue(events.size() <= Platform::WINDOW_INPUT_COUNT_MAX, L"more waited than may");
  std::size_t lostCount = 0;
  char32_t last = 0;
  Platform::WindowChanged state{};
  for (const Platform::Event& event : events)
  {
    if (std::holds_alternative<Platform::InputLost>(event))
      ++lostCount;
    if (const auto* text = std::get_if<Platform::TextEntered>(&event))
    {
      Assert::IsTrue(last == 0 || text->character == last + 1, L"text is missing and nothing says so");
      last = text->character;
    }
    if (const auto* changed = std::get_if<Platform::WindowChanged>(&event))
      state = *changed;
  }
  Assert::AreEqual<std::size_t>(1, lostCount);
  Assert::IsTrue(last == FIRST + TYPED_COUNT - 1, L"the newest is there");
  Assert::IsTrue(std::pair(state.widthPixels, state.heightPixels) == _world.Size(), L"how the window is was lost");
  const Picture picture(4, 4, 0x010203);
  Show(_world, window, picture, picture.Whole());
}

} // namespace Neuron::PlatformTests::WindowContract
