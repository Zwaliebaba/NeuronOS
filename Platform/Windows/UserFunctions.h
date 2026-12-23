// Platform/Windows/UserFunctions.h
//
// The functions of user32.dll and gdi32.dll the port calls, found when a window is opened (ADR-122). Linking them would
// load both libraries into every process this port is in, and a process that was not granted the display can't load them:
// Windows refuses it every call they make as they start.
#pragma once

#include "Platform/Windows/WindowsSdk.h"

#include <memory>

namespace Neuron::Platform
{

/// R8: a public aggregate, so plain fields, each named for the function it holds.
struct UserFunctions
{
  /// Loads both libraries for as long as the process lives, or gives nothing if one of them or a function isn't there.
  [[nodiscard]] static std::unique_ptr<UserFunctions> Load() noexcept;

  decltype(&::BeginPaint) beginPaint = nullptr;
  decltype(&::CreateWindowExW) createWindow = nullptr;
  decltype(&::DefWindowProcW) defaultProcedure = nullptr;
  decltype(&::DestroyWindow) destroyWindow = nullptr;
  decltype(&::DispatchMessageW) dispatchMessage = nullptr;
  decltype(&::EndPaint) endPaint = nullptr;
  decltype(&::GetClientRect) getClientRect = nullptr;
  decltype(&::GetDC) getContext = nullptr;
  decltype(&::GetDpiForWindow) getDpiForWindow = nullptr;
  decltype(&::GetMessageW) getMessage = nullptr;
  decltype(&::LoadCursorW) loadCursor = nullptr;
  decltype(&::PostMessageW) postMessage = nullptr;
  decltype(&::PostQuitMessage) postQuitMessage = nullptr;
  decltype(&::RegisterClassExW) registerClass = nullptr;
  decltype(&::ReleaseCapture) releaseCapture = nullptr;
  decltype(&::ReleaseDC) releaseContext = nullptr;
  decltype(&::ScreenToClient) screenToClient = nullptr;
  decltype(&::SetCapture) setCapture = nullptr;
  decltype(&::SetThreadDpiAwarenessContext) setThreadDpiAwareness = nullptr;
  decltype(&::SetWindowLongPtrW) setWindowLong = nullptr;
  decltype(&::SetWindowPos) setWindowPosition = nullptr;
  decltype(&::ShowWindow) showWindow = nullptr;
  decltype(&::TrackMouseEvent) trackMouse = nullptr;
  decltype(&::TranslateMessage) translateMessage = nullptr;
  decltype(&::PatBlt) fill = nullptr;
  decltype(&::SetDIBitsToDevice) copyPixels = nullptr;
};

} // namespace Neuron::Platform
