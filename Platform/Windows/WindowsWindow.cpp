// Platform/Windows/WindowsWindow.cpp
#include "pch.h"

#include "Platform/Windows/WindowsWindow.h"

#include "Platform/Windows/ExclusiveLock.h"

#include <windowsx.h>

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace Neuron::Platform
{

namespace
{

constexpr const wchar_t* WINDOW_CLASS = L"NeuronCoreWindow";
// The messages the process's thread posts to the window.
constexpr UINT FRAME_MESSAGE = WM_APP;
constexpr UINT CLOSE_MESSAGE = WM_APP + 1;
// In a key message's detail: the key is one of those that a keyboard has twice, and is the right or the added one.
constexpr ULONG_PTR KEY_IS_EXTENDED = ULONG_PTR{1} << 24u;

// The window of this thread, which has no other: what Windows calls with a message is a plain function.
thread_local WindowsWindow* g_window = nullptr;

/// The key a virtual key is, or nothing for one the contract has no name for.
std::optional<Key> KeyOf(WPARAM _key) noexcept
{
  const auto offset = [_key](Key _first, WPARAM _from) noexcept
  { return static_cast<Key>(static_cast<std::uint8_t>(_first) + static_cast<std::uint8_t>(_key - _from)); };
  if (_key >= 'A' && _key <= 'Z')
    return offset(Key::A, 'A');
  if (_key >= '0' && _key <= '9')
    return offset(Key::Digit0, '0');
  if (_key >= VK_NUMPAD0 && _key <= VK_NUMPAD9)
    return offset(Key::Digit0, VK_NUMPAD0);
  if (_key >= VK_F1 && _key <= VK_F12)
    return offset(Key::F1, VK_F1);
  switch (_key)
  {
  case VK_ESCAPE:
    return Key::Escape;
  case VK_TAB:
    return Key::Tab;
  case VK_SPACE:
    return Key::Space;
  case VK_RETURN:
    return Key::Enter;
  case VK_BACK:
    return Key::Backspace;
  case VK_DELETE:
    return Key::Delete;
  case VK_INSERT:
    return Key::Insert;
  case VK_HOME:
    return Key::Home;
  case VK_END:
    return Key::End;
  case VK_PRIOR:
    return Key::PageUp;
  case VK_NEXT:
    return Key::PageDown;
  case VK_LEFT:
    return Key::Left;
  case VK_RIGHT:
    return Key::Right;
  case VK_UP:
    return Key::Up;
  case VK_DOWN:
    return Key::Down;
  case VK_OEM_PLUS:
  case VK_ADD:
    return Key::Plus;
  case VK_OEM_MINUS:
  case VK_SUBTRACT:
    return Key::Minus;
  case VK_OEM_COMMA:
    return Key::Comma;
  case VK_OEM_PERIOD:
  case VK_DECIMAL:
    return Key::Period;
  case VK_APPS:
    return Key::Menu;
  case VK_SHIFT:
    return Key::Shift;
  case VK_CONTROL:
    return Key::Control;
  case VK_MENU:
    return Key::Alternate;
  default:
    return std::nullopt;
  }
}

} // namespace

std::expected<std::unique_ptr<WindowsWindow>, PortFault> WindowsWindow::Start(WindowId _id, std::wstring _title, const UserFunctions& _user,
                                                                              const WindowAnnouncement& _announcement) noexcept
{
  auto window = std::make_unique<WindowsWindow>(_id, std::move(_title), _user, _announcement);
  window->m_thread = CreateThread(nullptr, 0, &WindowsWindow::ThreadMain, window.get(), 0, nullptr);
  if (window->m_thread == nullptr)
    return std::unexpected(PortFault::Exhausted);
  return window;
}

WindowsWindow::WindowsWindow(WindowId _id, std::wstring _title, const UserFunctions& _user,
                             const WindowAnnouncement& _announcement) noexcept
  : m_id(_id),
    m_title(std::move(_title)),
    m_user(_user),
    m_announcement(_announcement),
    m_queue(_id)
{
}

WindowsWindow::~WindowsWindow()
{
  if (m_thread == nullptr)
    return;
  Close();
  WaitForSingleObject(m_thread, INFINITE);
  CloseHandle(m_thread);
}

WindowId WindowsWindow::Id() const noexcept
{
  return m_id;
}

// ── The process's thread ──

std::expected<void, PortFault> WindowsWindow::ShowFrame(const Frame& _frame, const PixelRectangle& _changed) noexcept
{
  if (!m_isOpen || !IsFrame(_frame, _changed))
    return std::unexpected(PortFault::Invalid);
  if (m_isFrameOut)
    return std::unexpected(PortFault::Full);
  const bool isSameSize = m_frameWidthPixels == _frame.widthPixels && m_frameHeightPixels == _frame.heightPixels;
  const PixelRectangle whole{.left = 0, .top = 0, .widthPixels = _frame.widthPixels, .heightPixels = _frame.heightPixels};
  FramePart part = CopyPart(_frame, isSameSize ? _changed : whole);

  const ExclusiveLock lock(m_lock);
  if (m_handle == nullptr)
    return std::unexpected(PortFault::Closed); // it is gone, and WindowFailed is on its way
  m_nextFrame = std::move(part);
  if (m_user.postMessage(m_handle, FRAME_MESSAGE, 0, 0) == FALSE)
    return std::unexpected(PortFault::Failed);
  m_isFrameOut = true;
  m_frameWidthPixels = _frame.widthPixels;
  m_frameHeightPixels = _frame.heightPixels;
  return {};
}

void WindowsWindow::Close() noexcept
{
  const ExclusiveLock lock(m_lock);
  if (std::exchange(m_closing, true) || m_handle == nullptr)
    return; // the thread sees m_closing once it has opened the window
  if (m_user.postMessage(m_handle, CLOSE_MESSAGE, 0, 0) == FALSE)
    std::abort(); // its queue holds ten thousand messages, and this thread would wait for it for ever
}

std::optional<Event> WindowsWindow::Next() noexcept
{
  std::optional<Event> event;
  {
    const ExclusiveLock lock(m_lock);
    m_announced = false;
    event = m_queue.Take();
    AnnounceIfNew();
  }
  if (event && std::holds_alternative<WindowChanged>(*event))
    m_isOpen = true;
  if (event && std::holds_alternative<FrameShown>(*event))
    m_isFrameOut = false;
  return event;
}

// ── The window's thread ──

template <typename Fn> void WindowsWindow::Say(Fn _what) noexcept
{
  const ExclusiveLock lock(m_lock);
  _what(m_queue);
  AnnounceIfNew();
}

/// Posts one completion for as long as there is something to take, under the lock.
void WindowsWindow::AnnounceIfNew() noexcept
{
  if (m_announced || m_queue.IsEmpty())
    return;
  m_announced = true;
  if (PostQueuedCompletionStatus(m_announcement.completionPort, static_cast<DWORD>(m_id), m_announcement.windowKey, nullptr) == FALSE)
    std::abort(); // the process would never hear of its window again
}

DWORD WINAPI WindowsWindow::ThreadMain(void* _self) noexcept
{
  auto* const window = static_cast<WindowsWindow*>(_self);
  window->Run();
  // The last this thread does with the window, which may be destroyed from here on: its destructor waits for the thread.
  PostQueuedCompletionStatus(window->m_announcement.completionPort, static_cast<DWORD>(window->m_id), window->m_announcement.endedKey,
                             nullptr);
  return 0;
}

void WindowsWindow::Run() noexcept
{
  if (!Open())
  {
    Say([](InputQueue& _queue) { _queue.Fail(PortFault::Failed); });
    return;
  }
  MSG message{};
  while (m_user.getMessage(&message, nullptr, 0, 0) > 0)
  {
    m_user.translateMessage(&message);
    m_user.dispatchMessage(&message);
  }
  // Closed by the process, or taken away by Windows. To a process that closed it, this says nothing.
  Say([](InputQueue& _queue) { _queue.Fail(PortFault::Failed); });
}

bool WindowsWindow::Open() noexcept
{
  g_window = this;
  // The window's pixels are the display's, whatever scale the person has set and whichever display it is moved to.
  m_user.setThreadDpiAwareness(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

  // Until the window is this thread's own below, Windows does with its messages what it always does.
  const HMODULE module = GetModuleHandleW(nullptr);
  WNDCLASSEXW windowClass{};
  windowClass.cbSize = sizeof(windowClass);
  windowClass.lpfnWndProc = m_user.defaultProcedure;
  windowClass.hInstance = module;
  windowClass.hCursor = m_user.loadCursor(nullptr, IDC_ARROW);
  windowClass.lpszClassName = WINDOW_CLASS;
  if (m_user.registerClass(&windowClass) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
    return false;
  m_window = m_user.createWindow(0, WINDOW_CLASS, m_title.c_str(), WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                                 CW_USEDEFAULT, nullptr, nullptr, module, nullptr);
  if (m_window == nullptr)
    return false;
  m_user.setWindowLong(m_window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&WindowsWindow::Procedure));
  bool isClosed = false;
  {
    const ExclusiveLock lock(m_lock);
    m_handle = m_window;
    isClosed = m_closing;
  }
  if (isClosed)
  {
    m_user.destroyWindow(m_window);
    return true; // the loop ends with what that posted
  }
  m_user.showWindow(m_window, SW_SHOWNORMAL);
  Say([](InputQueue& _queue) { _queue.Show(true); });
  Measure();
  return true;
}

LRESULT CALLBACK WindowsWindow::Procedure(HWND _handle, UINT _message, WPARAM _wide, LPARAM _long) noexcept
{
  if (const auto answer = g_window->OnMessage(_message, _wide, _long))
    return *answer;
  return g_window->m_user.defaultProcedure(_handle, _message, _wide, _long);
}

std::optional<LRESULT> WindowsWindow::OnMessage(UINT _message, WPARAM _wide, LPARAM _long) noexcept
{
  switch (_message)
  {
  case FRAME_MESSAGE:
    TakeFrame();
    return 0;
  case CLOSE_MESSAGE:
    m_user.destroyWindow(m_window);
    return 0;
  case WM_DESTROY:
  {
    const ExclusiveLock lock(m_lock);
    m_handle = nullptr;
    m_user.postQuitMessage(0);
    return 0;
  }
  case WM_CLOSE:
    Say([](InputQueue& _queue) { _queue.AskToClose(); });
    return 0;
  case WM_SIZE:
    Say([_wide](InputQueue& _queue) { _queue.Show(_wide != SIZE_MINIMIZED); });
    Measure();
    return 0;
  case WM_DPICHANGED:
  {
    // Windows says where the window goes to stay as large to the person as it was.
    const RECT place = *reinterpret_cast<const RECT*>(_long); // NOLINT(performance-no-int-to-ptr): how Windows hands it over
    m_user.setWindowPosition(m_window, nullptr, place.left, place.top, place.right - place.left, place.bottom - place.top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
    Measure();
    return 0;
  }
  case WM_SETFOCUS:
  case WM_KILLFOCUS:
    Say([_message](InputQueue& _queue) { _queue.Focus(_message == WM_SETFOCUS); });
    return 0;
  case WM_ERASEBKGND:
    return 1; // painting covers all of it
  case WM_PAINT:
  {
    PAINTSTRUCT paint{};
    if (const HDC context = m_user.beginPaint(m_window, &paint); context != nullptr)
      Paint(context, paint.rcPaint);
    m_user.endPaint(m_window, &paint);
    return 0;
  }
  case WM_SYSCOMMAND:
    // Alt and F10 would open a menu the window does not have, and hold what is typed until they are pressed again. Alt
    // with the space bar opens the one it has.
    if ((_wide & 0xFFF0u) == SC_KEYMENU && _long != L' ')
      return 0;
    return std::nullopt;
  case WM_KEYDOWN:
  case WM_KEYUP:
    OnKey(_wide, _long, _message == WM_KEYDOWN);
    return 0;
  case WM_SYSKEYDOWN:
  case WM_SYSKEYUP:
    OnKey(_wide, _long, _message == WM_SYSKEYDOWN);
    return std::nullopt; // Alt and F4 is Windows's to read
  case WM_CHAR:
    OnCharacter(static_cast<char16_t>(_wide));
    return 0;
  case WM_LBUTTONDOWN:
  case WM_LBUTTONUP:
    OnButton(PointerButton::Primary, _long, _message == WM_LBUTTONDOWN);
    return 0;
  case WM_RBUTTONDOWN:
  case WM_RBUTTONUP:
    OnButton(PointerButton::Secondary, _long, _message == WM_RBUTTONDOWN);
    return 0;
  case WM_MBUTTONDOWN:
  case WM_MBUTTONUP:
    OnButton(PointerButton::Middle, _long, _message == WM_MBUTTONDOWN);
    return 0;
  case WM_MOUSEMOVE:
    OnMove(_long);
    return 0;
  case WM_MOUSELEAVE:
    m_isTrackingLeave = false;
    Say(
      [](InputQueue& _queue)
      {
        if (!_queue.IsButtonHeld())
          _queue.LeavePointer();
      });
    return 0;
  case WM_CAPTURECHANGED:
    // Taken by another window, as when one opens while a button is held; not given back, for then none is held.
    if (_long != reinterpret_cast<LPARAM>(m_window))
      Say(
        [](InputQueue& _queue)
        {
          if (_queue.IsButtonHeld())
            _queue.LoseHeld();
        });
    return 0;
  case WM_MOUSEWHEEL:
  case WM_MOUSEHWHEEL:
    OnWheel(_wide, _long, _message == WM_MOUSEHWHEEL);
    return 0;
  default:
    return std::nullopt;
  }
}

void WindowsWindow::OnKey(WPARAM _key, LPARAM _detail, bool _isDown) noexcept
{
  const auto key = KeyOf(_key);
  if (!key)
    return;
  const bool isRightAlternate = _key == VK_MENU && (static_cast<ULONG_PTR>(_detail) & KEY_IS_EXTENDED) != 0;
  Say(
    [&](InputQueue& _queue)
    {
      if (!_isDown)
        _queue.ReleaseKey(*key);
      else if (isRightAlternate && _queue.IsHeld(Key::Control))
        _queue.ReleaseKey(Key::Control); // AltGr: Windows says it as Control and then the right Alt
      else
        _queue.PressKey(*key);
    });
}

void WindowsWindow::OnCharacter(char16_t _unit) noexcept
{
  const char16_t firstHalf = std::exchange(m_firstHalf, u'\0');
  if (_unit >= 0xD800 && _unit < 0xDC00)
  {
    m_firstHalf = _unit;
    return;
  }
  char32_t character = _unit;
  if (_unit >= 0xDC00 && _unit < 0xE000)
  {
    if (firstHalf == 0)
      return;
    character = 0x10000 + ((static_cast<char32_t>(firstHalf) - 0xD800) << 10u) + (static_cast<char32_t>(_unit) - 0xDC00);
  }
  Say([character](InputQueue& _queue) { _queue.Type(character); });
}

void WindowsWindow::OnButton(PointerButton _button, LPARAM _place, bool _isDown) noexcept
{
  const POINT place{GET_X_LPARAM(_place), GET_Y_LPARAM(_place)};
  if (_isDown)
  {
    // Held, the pointer is this window's wherever it goes, so that the button is heard to come up.
    m_user.setCapture(m_window);
    Say([&](InputQueue& _queue) { _queue.PressButton(_button, place.x, place.y); });
    return;
  }
  RECT client{};
  m_user.getClientRect(m_window, &client);
  const bool isInside = place.x >= 0 && place.y >= 0 && place.x < client.right && place.y < client.bottom;
  bool isLast = false;
  Say(
    [&](InputQueue& _queue)
    {
      _queue.ReleaseButton(_button, place.x, place.y);
      isLast = !_queue.IsButtonHeld();
      if (isLast && !isInside)
        _queue.LeavePointer();
    });
  if (isLast)
    m_user.releaseCapture();
}

void WindowsWindow::OnWheel(WPARAM _turned, LPARAM _place, bool _isSideways) noexcept
{
  // Alone among the pointer's messages, these say the place on the display.
  POINT place{GET_X_LPARAM(_place), GET_Y_LPARAM(_place)};
  m_user.screenToClient(m_window, &place);
  const std::int32_t turned = GET_WHEEL_DELTA_WPARAM(_turned);
  Say(
    [&](InputQueue& _queue)
    {
      // Windows counts a wheel turned away from the person as positive, which is up.
      if (_isSideways)
        _queue.TurnWheel(turned, 0, place.x, place.y);
      else
        _queue.TurnWheel(0, -turned, place.x, place.y);
    });
}

void WindowsWindow::OnMove(LPARAM _place) noexcept
{
  if (!m_isTrackingLeave)
  {
    TRACKMOUSEEVENT track{.cbSize = sizeof(TRACKMOUSEEVENT), .dwFlags = TME_LEAVE, .hwndTrack = m_window, .dwHoverTime = 0};
    m_isTrackingLeave = m_user.trackMouse(&track) != FALSE;
  }
  Say([_place](InputQueue& _queue) { _queue.MovePointer(GET_X_LPARAM(_place), GET_Y_LPARAM(_place)); });
}

/// Says how large the window is now, and for how many dots per inch.
void WindowsWindow::Measure() noexcept
{
  RECT client{};
  if (m_user.getClientRect(m_window, &client) == FALSE)
    return;
  const UINT dotsPerInch = m_user.getDpiForWindow(m_window);
  Say([&](InputQueue& _queue)
      { _queue.Change(static_cast<std::uint32_t>(client.right), static_cast<std::uint32_t>(client.bottom), dotsPerInch); });
}

// ── Pixels ──

void WindowsWindow::TakeFrame() noexcept
{
  std::optional<FramePart> next;
  {
    const ExclusiveLock lock(m_lock);
    next = std::exchange(m_nextFrame, std::nullopt);
  }
  if (!next)
    return;
  const bool isSameSize = m_frame.widthPixels == next->widthPixels && m_frame.heightPixels == next->heightPixels;
  PutPart(m_frame, *next);
  RECT changed{static_cast<LONG>(next->part.left), static_cast<LONG>(next->part.top),
               static_cast<LONG>(next->part.left + next->part.widthPixels), static_cast<LONG>(next->part.top + next->part.heightPixels)};
  if (!isSameSize)
    m_user.getClientRect(m_window, &changed); // what the last frame covered and this one does not turns black
  if (const HDC context = m_user.getContext(m_window); context != nullptr)
  {
    Paint(context, changed);
    m_user.releaseContext(m_window, context);
  }
  Say([](InputQueue& _queue) { _queue.FinishFrame(); });
}

/// Paints a part of the window: the frame as far as it reaches, and black beyond it.
void WindowsWindow::Paint(HDC _context, const RECT& _part) const noexcept
{
  const auto frameWidth = static_cast<LONG>(m_frame.widthPixels);
  const auto frameHeight = static_cast<LONG>(m_frame.heightPixels);
  const LONG left = std::max(_part.left, 0L);
  const LONG top = std::max(_part.top, 0L);
  const LONG right = std::min(_part.right, frameWidth);
  const LONG bottom = std::min(_part.bottom, frameHeight);
  if (left < right && top < bottom)
  {
    BITMAPINFO information{};
    information.bmiHeader.biSize = sizeof(information.bmiHeader);
    information.bmiHeader.biWidth = frameWidth;
    information.bmiHeader.biHeight = top - bottom; // negative: the rows go from the top down
    information.bmiHeader.biPlanes = 1;
    information.bmiHeader.biBitCount = 32;
    information.bmiHeader.biCompression = BI_RGB;
    const std::uint8_t* const rows =
      m_frame.pixels.data() + (static_cast<std::size_t>(top) * static_cast<std::size_t>(frameWidth) * PIXEL_BYTES);
    const auto rowCount = static_cast<DWORD>(bottom - top);
    m_user.copyPixels(_context, left, top, static_cast<DWORD>(right - left), rowCount, left, 0, 0, rowCount, rows, &information,
                      DIB_RGB_COLORS);
  }
  if (_part.right > frameWidth)
  {
    const LONG from = std::max(left, frameWidth);
    m_user.fill(_context, from, top, _part.right - from, _part.bottom - top, BLACKNESS);
  }
  if (_part.bottom > frameHeight)
  {
    const LONG from = std::max(top, frameHeight);
    m_user.fill(_context, left, from, _part.right - left, _part.bottom - from, BLACKNESS);
  }
}

} // namespace Neuron::Platform
