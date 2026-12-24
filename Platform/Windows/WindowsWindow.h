// Platform/Windows/WindowsWindow.h
//
// One window on Windows (ADR-122): a thread that owns it, takes its messages and paints it, and what passes between that
// thread and the process's own. A window belongs to the thread that made it, and a person who drags its edge keeps that
// thread inside Windows for as long as they do. So it is a thread of its own, and nothing of that reaches the process.
//
// What the thread has to tell waits in an InputQueue. The window announces it with a completion that names the window,
// and the port then asks Next for one event at a time, on the process's thread.
#pragma once

#include "Platform/Windows/WindowsSdk.h"

#include "Platform/Event.h"
#include "Platform/FrameCopy.h"
#include "Platform/Identifiers.h"
#include "Platform/InputQueue.h"
#include "Platform/Port.h"
#include "Platform/PortFault.h"
#include "Platform/Windows/UserFunctions.h"

#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string>

namespace Neuron::Platform
{

/// Where a window announces itself: the port's completion port, and the two keys its completions carry, each with the
/// window's number as the byte count.
struct WindowAnnouncement
{
  HANDLE completionPort;
  ULONG_PTR windowKey; // the window has an event, for Next
  ULONG_PTR endedKey;  // a window that was closed is gone, and can be destroyed without waiting
};

/// The class of every window a port has, by which another port finds it (WindowsSecurityKey.h).
inline constexpr const wchar_t* PORT_WINDOW_CLASS = L"NeuronCoreWindow";

class WindowsWindow
{
public:
  /// Starts opening the window. The functions must outlive it. Exhausted if there is no thread to be had.
  [[nodiscard]] static std::expected<std::unique_ptr<WindowsWindow>, PortFault>
  Start(WindowId _id, std::wstring _title, const UserFunctions& _user, const WindowAnnouncement& _announcement) noexcept;

  WindowsWindow(WindowId _id, std::wstring _title, const UserFunctions& _user, const WindowAnnouncement& _announcement) noexcept;
  /// Closes the window if it was not, and waits until its thread has ended.
  ~WindowsWindow();

  WindowsWindow(const WindowsWindow&) = delete;
  WindowsWindow& operator=(const WindowsWindow&) = delete;
  WindowsWindow(WindowsWindow&&) = delete;
  WindowsWindow& operator=(WindowsWindow&&) = delete;

  [[nodiscard]] WindowId Id() const noexcept;

  [[nodiscard]] std::expected<void, PortFault> ShowFrame(const Frame& _frame, const PixelRectangle& _changed) noexcept;

  /// Asks the thread to end, and returns at once.
  void Close() noexcept;

  /// The event a completion announced, and announces the next if there is one.
  [[nodiscard]] std::optional<Event> Next() noexcept;

private:
  static DWORD WINAPI ThreadMain(void* _self) noexcept;
  static LRESULT CALLBACK Procedure(HWND _handle, UINT _message, WPARAM _wide, LPARAM _long) noexcept;

  void Run() noexcept;
  [[nodiscard]] bool Open() noexcept;
  /// What the window does with a message, or nothing if Windows is to do what it always does.
  [[nodiscard]] std::optional<LRESULT> OnMessage(UINT _message, WPARAM _wide, LPARAM _long) noexcept;
  void OnKey(WPARAM _key, LPARAM _detail, bool _isDown) noexcept;
  void OnCharacter(char16_t _unit) noexcept;
  void OnButton(PointerButton _button, LPARAM _place, bool _isDown) noexcept;
  void OnWheel(WPARAM _turned, LPARAM _place, bool _isSideways) noexcept;
  void OnMove(LPARAM _place) noexcept;
  void Measure() noexcept;
  void TakeFrame() noexcept;
  void Paint(HDC _context, const RECT& _part) const noexcept;

  /// Does something to the queue under the lock, and announces what is in it.
  template <typename Fn> void Say(Fn _what) noexcept;
  void AnnounceIfNew() noexcept;

  const WindowId m_id;
  const std::wstring m_title;
  const UserFunctions& m_user;
  const WindowAnnouncement m_announcement;
  HANDLE m_thread = nullptr;

  // Touched by the process's thread alone.
  bool m_isOpen = false; // WindowChanged has been delivered
  bool m_isFrameOut = false;
  std::uint32_t m_frameWidthPixels = 0;
  std::uint32_t m_frameHeightPixels = 0;

  // Touched by the window's thread alone.
  HWND m_window = nullptr;
  KeptFrame m_frame;
  char16_t m_firstHalf = 0; // of a character that takes two units
  bool m_isTrackingLeave = false;

  // Shared by the two threads, and touched only under m_lock.
  SRWLOCK m_lock = SRWLOCK_INIT;
  HWND m_handle = nullptr; // for posting to, while the window is there
  bool m_closing = false;
  bool m_announced = false;
  InputQueue m_queue;
  std::optional<FramePart> m_nextFrame;
};

} // namespace Neuron::Platform
