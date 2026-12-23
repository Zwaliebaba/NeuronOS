// Platform/Windows/UserFunctions.cpp
#include "pch.h"

#include "Platform/Windows/UserFunctions.h"

namespace Neuron::Platform
{

namespace
{

template <typename T> [[nodiscard]] bool Find(HMODULE _library, const char* _name, T& _function) noexcept
{
  _function = reinterpret_cast<T>(GetProcAddress(_library, _name));
  return _function != nullptr;
}

} // namespace

std::unique_ptr<UserFunctions> UserFunctions::Load() noexcept
{
  // Never freed: user32.dll does not come apart from a process whose threads have used it.
  const HMODULE user = LoadLibraryExW(L"user32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  const HMODULE graphics = user == nullptr ? nullptr : LoadLibraryExW(L"gdi32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (graphics == nullptr)
    return nullptr;
  auto found = std::make_unique<UserFunctions>();
  const bool isWhole = Find(user, "BeginPaint", found->beginPaint) && Find(user, "CreateWindowExW", found->createWindow) &&
                       Find(user, "DefWindowProcW", found->defaultProcedure) && Find(user, "DestroyWindow", found->destroyWindow) &&
                       Find(user, "DispatchMessageW", found->dispatchMessage) && Find(user, "EndPaint", found->endPaint) &&
                       Find(user, "GetClientRect", found->getClientRect) && Find(user, "GetDC", found->getContext) &&
                       Find(user, "GetDpiForWindow", found->getDpiForWindow) && Find(user, "GetMessageW", found->getMessage) &&
                       Find(user, "LoadCursorW", found->loadCursor) && Find(user, "PostMessageW", found->postMessage) &&
                       Find(user, "PostQuitMessage", found->postQuitMessage) && Find(user, "RegisterClassExW", found->registerClass) &&
                       Find(user, "ReleaseCapture", found->releaseCapture) && Find(user, "ReleaseDC", found->releaseContext) &&
                       Find(user, "ScreenToClient", found->screenToClient) && Find(user, "SetCapture", found->setCapture) &&
                       Find(user, "SetThreadDpiAwarenessContext", found->setThreadDpiAwareness) &&
                       Find(user, "SetWindowLongPtrW", found->setWindowLong) && Find(user, "SetWindowPos", found->setWindowPosition) &&
                       Find(user, "ShowWindow", found->showWindow) && Find(user, "TrackMouseEvent", found->trackMouse) &&
                       Find(user, "TranslateMessage", found->translateMessage) && Find(graphics, "PatBlt", found->fill) &&
                       Find(graphics, "SetDIBitsToDevice", found->copyPixels);
  return isWhole ? std::move(found) : nullptr;
}

} // namespace Neuron::Platform
