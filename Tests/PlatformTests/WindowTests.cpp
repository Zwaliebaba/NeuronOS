// Tests/PlatformTests/WindowTests.cpp
//
// A window through the platform contract, on the machine the suite runs on (ADR-122). What every port does alike is in
// WindowContract.h. The person at it is this suite, which sends the window the messages Windows would: what it doesn't
// show is that Windows sends them. What a confined process may do with a window is here too, through Tests/PortProbe.
#include "pch.h"

#include "Platform/OpenPort.h"
#include "Platform/Port.h"
#include "Tests/PlatformTests/WindowContract.h"

#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <format>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::PlatformTests
{

namespace
{

constexpr std::uint64_t PROBE_WAIT_NANOSECONDS = 30'000'000'000;

std::span<const std::uint8_t> Bytes(std::string_view _text)
{
  return {reinterpret_cast<const std::uint8_t*>(_text.data()), _text.size()};
}

/// The virtual key the contract's tests mean, which is few of them.
WPARAM VirtualKey(Platform::Key _key)
{
  switch (_key)
  {
  case Platform::Key::Control:
    return VK_CONTROL;
  case Platform::Key::Shift:
    return VK_SHIFT;
  case Platform::Key::Escape:
    return VK_ESCAPE;
  default:
    return 'A' + static_cast<WPARAM>(_key) - static_cast<WPARAM>(Platform::Key::A);
  }
}

/// This machine and the person at it, for WindowContract.h.
class RealWorld
{
public:
  RealWorld()
  {
    auto opened = Platform::OpenPort();
    Assert::IsTrue(opened.has_value());
    m_port = std::move(*opened);
    // What this thread sees of windows is in the display's own pixels, as the port's is.
    m_awareness = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  }
  RealWorld(const RealWorld&) = delete;
  RealWorld& operator=(const RealWorld&) = delete;
  RealWorld(RealWorld&&) = delete;
  RealWorld& operator=(RealWorld&&) = delete;
  ~RealWorld()
  {
    SetThreadDpiAwarenessContext(m_awareness);
  }

  [[nodiscard]] Platform::Port& Port()
  {
    return *m_port;
  }

  void Resize(std::int32_t _width, std::int32_t _height)
  {
    SetWindowPos(Window(), nullptr, 0, 0, _width, _height, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
  }
  [[nodiscard]] std::pair<std::uint32_t, std::uint32_t> Size() const
  {
    RECT client{};
    Assert::IsTrue(GetClientRect(Window(), &client) != FALSE);
    return {static_cast<std::uint32_t>(client.right), static_cast<std::uint32_t>(client.bottom)};
  }
  void Focus(bool _has)
  {
    Send(_has ? WM_SETFOCUS : WM_KILLFOCUS);
  }
  void Press(Platform::Key _key)
  {
    Send(WM_KEYDOWN, VirtualKey(_key), 1);
  }
  void Release(Platform::Key _key)
  {
    Send(WM_KEYUP, VirtualKey(_key), static_cast<LPARAM>(0xC000'0001u));
  }
  void Type(char32_t _character)
  {
    if (_character < 0x10000)
    {
      Send(WM_CHAR, _character, 1);
      return;
    }
    Send(WM_CHAR, 0xD800u + ((_character - 0x10000u) >> 10u), 1);
    Send(WM_CHAR, 0xDC00u + ((_character - 0x10000u) & 0x3FFu), 1);
  }
  void Move(std::int32_t _x, std::int32_t _y)
  {
    Send(WM_MOUSEMOVE, 0, MAKELPARAM(_x, _y));
  }
  void Press(Platform::PointerButton _button, std::int32_t _x, std::int32_t _y)
  {
    Send(_button == Platform::PointerButton::Primary ? WM_LBUTTONDOWN : WM_RBUTTONDOWN, 0, MAKELPARAM(_x, _y));
  }
  void Release(Platform::PointerButton _button, std::int32_t _x, std::int32_t _y)
  {
    Send(_button == Platform::PointerButton::Primary ? WM_LBUTTONUP : WM_RBUTTONUP, 0, MAKELPARAM(_x, _y));
  }
  void Turn(std::int32_t _down, std::int32_t _x, std::int32_t _y)
  {
    POINT place{_x, _y};
    ClientToScreen(Window(), &place);
    Send(WM_MOUSEWHEEL, MAKEWPARAM(0, -_down), MAKELPARAM(place.x, place.y));
  }
  void AskToClose()
  {
    Send(WM_CLOSE);
  }

  [[nodiscard]] std::uint32_t Pixel(std::int32_t _x, std::int32_t _y) const
  {
    const HWND window = Window();
    const HDC context = GetDC(window);
    const COLORREF color = GetPixel(context, _x, _y);
    ReleaseDC(window, context);
    return (std::uint32_t{GetRValue(color)} << 16u) | (std::uint32_t{GetGValue(color)} << 8u) | GetBValue(color);
  }

  void Send(UINT _message, WPARAM _wide = 0, LPARAM _long = 0) const
  {
    SendMessageW(Window(), _message, _wide, _long);
  }

private:
  /// The port's window, which is the only one of its class in this process.
  [[nodiscard]] static HWND Window()
  {
    HWND window = nullptr;
    for (;;)
    {
      window = FindWindowExW(nullptr, window, L"NeuronCoreWindow", nullptr);
      Assert::IsTrue(window != nullptr, L"there is no window");
      DWORD process = 0;
      GetWindowThreadProcessId(window, &process);
      if (process == GetCurrentProcessId())
        return window;
    }
  }

  std::unique_ptr<Platform::Port> m_port;
  DPI_AWARENESS_CONTEXT m_awareness = nullptr;
};

/// A test that needs the probe, which Asan does not build. There it is marked as ignored, so that vstest counts it as skipped and not
/// as passed (ADR-070).
#if defined(__SANITIZE_ADDRESS__)
#   define PROBE_TEST_METHOD(_name)     \
     BEGIN_TEST_METHOD_ATTRIBUTE(_name) \
     TEST_IGNORE()                      \
     END_TEST_METHOD_ATTRIBUTE()        \
     TEST_METHOD(_name)
#else
#   define PROBE_TEST_METHOD(_name) TEST_METHOD(_name)
#endif

/// What the probe reports of the window it opens, started with these grants.
std::string ProbeDisplay(const Platform::ProcessGrants& _grants)
{
  const auto folder = std::filesystem::temp_directory_path() / L"NeuronCoreWindowTests";
  std::filesystem::create_directories(folder);
  const std::u8string path = folder.u8string();
  auto port = Platform::OpenPort();
  Assert::IsTrue(port.has_value());
  Assert::IsTrue((*port)->OpenInstallation({reinterpret_cast<const std::uint8_t*>(path.data()), path.size()}).has_value());
  const auto pair = (*port)->CreateChannelPair();
  Assert::IsTrue(pair.has_value());
  const auto process =
    (*port)->StartProcess({.program = "PortProbe", .channels = {&pair->second, 1}, .startupBytes = Bytes("display"), .grants = _grants});
  if (!process)
    Assert::Fail(std::format(L"StartProcess failed with fault {}", static_cast<std::uint32_t>(process.error())).c_str());

  std::string reports;
  for (;;)
  {
    const Platform::Event event = (*port)->Wait((*port)->MonotonicNanoseconds() + PROBE_WAIT_NANOSECONDS);
    if (const auto* message = std::get_if<Platform::MessageArrived>(&event))
    {
      const std::string report(message->bytes.begin(), message->bytes.end());
      if (report == "done")
        return reports;
      reports += report + "\n";
      continue;
    }
    if (const auto* ended = std::get_if<Platform::ProcessEnded>(&event))
      Assert::Fail(std::format(L"the probe ended with status {:#x}", ended->exitStatus).c_str());
    Assert::IsFalse(std::holds_alternative<Platform::TimedOut>(event), L"the probe did not answer");
  }
}

std::wstring Wide(std::string_view _text)
{
  return {_text.begin(), _text.end()};
}

} // namespace

TEST_CLASS(WindowTests)
{
public:
  TEST_METHOD(AWindowIsOpenedOnceAndClosed)
  {
    RealWorld world;
    WindowContract::AWindowIsOpenedOnceAndClosed(world);
  }
  TEST_METHOD(AWindowSaysItsSize)
  {
    RealWorld world;
    WindowContract::AWindowSaysItsSize(world);
  }
  TEST_METHOD(ClosingIsAskedAndNotDone)
  {
    RealWorld world;
    WindowContract::ClosingIsAskedAndNotDone(world);
  }
  TEST_METHOD(OnlyThePartThatChangedIsRead)
  {
    RealWorld world;
    WindowContract::OnlyThePartThatChangedIsRead(world);
  }
  TEST_METHOD(AFrameThatIsNoneIsRefused)
  {
    RealWorld world;
    WindowContract::AFrameThatIsNoneIsRefused(world);
  }
  TEST_METHOD(KeysAndTextAreSaidApart)
  {
    RealWorld world;
    WindowContract::KeysAndTextAreSaidApart(world);
  }
  TEST_METHOD(ThePointerIsFollowedWhileAButtonIsHeld)
  {
    RealWorld world;
    WindowContract::ThePointerIsFollowedWhileAButtonIsHeld(world);
  }
  TEST_METHOD(WhatIsHeldIsLostWithTheFocus)
  {
    RealWorld world;
    WindowContract::WhatIsHeldIsLostWithTheFocus(world);
  }
  TEST_METHOD(WhatIsNotTakenIsBounded)
  {
    RealWorld world;
    WindowContract::WhatIsNotTakenIsBounded(world);
  }

  /// AltGr writes characters and is no command, though Windows says it as Control and Alt.
  TEST_METHOD(AltGrIsNoModifier)
  {
    constexpr LPARAM RIGHT = 0x0100'0001;
    RealWorld world;
    WindowContract::Open(world);
    world.Send(WM_KEYDOWN, VK_CONTROL, 1);
    world.Send(WM_KEYDOWN, VK_MENU, RIGHT);
    world.Send(WM_KEYDOWN, 'E', 1);
    WindowContract::ExpectKey(world.Port(), Platform::Key::Control, true, false, {.control = true});
    WindowContract::ExpectKey(world.Port(), Platform::Key::Control, false, false, {});
    WindowContract::ExpectKey(world.Port(), Platform::Key::E, true, false, {});
    world.Send(WM_KEYUP, 'E', RIGHT);
    WindowContract::ExpectKey(world.Port(), Platform::Key::E, false, false, {});
    // Without the Control that Windows puts before it, the right Alt is an Alt.
    world.Send(WM_SYSKEYDOWN, VK_MENU, RIGHT);
    WindowContract::ExpectKey(world.Port(), Platform::Key::Alternate, true, false, {.alternate = true});
  }

  /// Windows can take a window away that its process did not close.
  TEST_METHOD(AWindowThatIsTakenAwayHasFailed)
  {
    RealWorld world;
    const Platform::WindowId window = WindowContract::Open(world);
    world.Send(WM_APP + 1); // what the port has its own thread destroy it with
    Assert::IsTrue(WindowContract::Expect<Platform::WindowFailed>(world.Port()).window == window);
    WindowContract::Open(world);
  }

  PROBE_TEST_METHOD(AProcessGrantedTheDisplayShowsAFrame)
  {
    const std::string reports = ProbeDisplay({.display = true});
    Assert::AreEqual(std::string("window open\nframe shown\nlimits 0xfe\n"), reports, Wide(reports).c_str());
  }

  /// A process without the grant has no window and no key, whether it asks the port or Windows itself.
  PROBE_TEST_METHOD(AProcessWithoutTheDisplayHasNoWindowAndNoKeys)
  {
    const std::string reports = ProbeDisplay({.network = true, .storage = true, .receivesChannels = true});
    Assert::AreEqual(std::string("window refused 4\nplatform denied\n"), reports, Wide(reports).c_str());
  }
};

} // namespace Neuron::PlatformTests
