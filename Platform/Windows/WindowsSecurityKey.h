// Platform/Windows/WindowsSecurityKey.h
//
// One question to a security key through Windows's WebAuthn (ADR-145). Windows answers inside the call, after a person has
// come or not, so the call is made on a thread of its own, and a completion says that it has ended.
#pragma once

#include "Platform/Windows/WindowsSdk.h"

#include "Platform/Event.h"
#include "Platform/PortFault.h"
#include "Platform/SecurityKey.h"

#include <expected>
#include <memory>

namespace Neuron::Platform
{

class WindowsSecurityKey
{
public:
  struct Asking;

  /// Asks, and posts `_completionKey` to the completion port once there is an answer. Windows's own window belongs to the
  /// window that the port of the process `_windowOwner` has open. Exhausted if there is no thread or memory to be had.
  [[nodiscard]] static std::expected<std::unique_ptr<WindowsSecurityKey>, PortFault>
  Ask(const SecurityKeyQuestion& _question, DWORD _windowOwner, HANDLE _completionPort, ULONG_PTR _completionKey) noexcept;

  WindowsSecurityKey(std::shared_ptr<Asking> _asking, HANDLE _thread) noexcept;
  /// Gives up, and waits a second for Windows to agree. A thread still inside Windows then is left there, and says nothing
  /// more.
  ~WindowsSecurityKey();

  WindowsSecurityKey(const WindowsSecurityKey&) = delete;
  WindowsSecurityKey& operator=(const WindowsSecurityKey&) = delete;
  WindowsSecurityKey(WindowsSecurityKey&&) = delete;
  WindowsSecurityKey& operator=(WindowsSecurityKey&&) = delete;

  /// Asks Windows to end it. The answer comes as it always does.
  void GiveUp() noexcept;

  /// What the completion announced: views of what is wiped when this ends.
  [[nodiscard]] SecurityKeyAnswered Answer() const noexcept;

private:
  static DWORD WINAPI ThreadMain(void* _asking) noexcept;

  std::shared_ptr<Asking> m_asking; // shared with the thread
  HANDLE m_thread;
};

} // namespace Neuron::Platform
