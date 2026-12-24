// Platform/InputQueue.h
//
// What a window has to tell its process and has not yet told: bounded, in order, and with the contract's promises about
// what is held down (ADR-122). It is the same on every platform. A port feeds it what the platform says, on whatever
// thread that arrives, and takes events from it; keeping the two apart is the port's.
//
// - The first thing said is how the window is. Input from before that is dropped.
// - Movements that nobody has taken yet become one, and so do turns of the wheel and changes of the window.
// - A key or a button comes up only after it went down. Keys and text are the window's only while it has the focus.
// - What is held when the window loses the person's attention is not said to come up: InputLost says that it no longer
//   counts, so that nobody takes it for the end of a click.
// - Beyond WINDOW_INPUT_COUNT_MAX, everything that waits is dropped, and InputLost says so. A process that has not kept
//   up is not handed what the person did a while ago to something else.
#pragma once

#include "Platform/Event.h"
#include "Platform/Identifiers.h"
#include "Platform/Input.h"
#include "Platform/PortFault.h"

#include <bitset>
#include <cstdint>
#include <deque>
#include <optional>

namespace Neuron::Platform
{

class InputQueue
{
public:
  explicit InputQueue(WindowId _window) noexcept;

  /// How the window is now. The size is cut to what a frame may have. Nothing is said if nothing changed.
  void Change(std::uint32_t _widthPixels, std::uint32_t _heightPixels, std::uint32_t _dotsPerInch) noexcept;
  void Show(bool _isVisible) noexcept;
  void Focus(bool _hasFocus) noexcept;

  void PressKey(Key _key) noexcept;
  void ReleaseKey(Key _key) noexcept;
  /// One character of text. A control character, or a number that is no character, is dropped.
  void Type(char32_t _character) noexcept;

  void MovePointer(std::int32_t _x, std::int32_t _y) noexcept;
  void PressButton(PointerButton _button, std::int32_t _x, std::int32_t _y) noexcept;
  void ReleaseButton(PointerButton _button, std::int32_t _x, std::int32_t _y) noexcept;
  void LeavePointer() noexcept;
  void TurnWheel(std::int32_t _right, std::int32_t _down, std::int32_t _x, std::int32_t _y) noexcept;

  /// The platform took what was held away from the window, as when another window opens over a press.
  void LoseHeld() noexcept;

  void AskToClose() noexcept;
  void FinishFrame() noexcept;
  /// The window is gone. Nothing is said after that, and nothing that still waits before it.
  void Fail(PortFault _fault) noexcept;

  [[nodiscard]] bool IsHeld(Key _key) const noexcept;
  [[nodiscard]] bool IsButtonHeld() const noexcept;
  [[nodiscard]] bool IsEmpty() const noexcept;
  [[nodiscard]] std::optional<Event> Take() noexcept;

private:
  void SayChanged() noexcept;
  void Say(const Event& _event) noexcept;
  [[nodiscard]] Modifiers Held() const noexcept;
  [[nodiscard]] bool TakesInput() const noexcept;

  WindowId m_window;
  WindowChanged m_state;
  bool m_isSized = false;
  std::deque<Event> m_waiting;
  std::bitset<KEY_COUNT> m_keys;
  std::bitset<4> m_buttons; // by PointerButton's number
  std::int32_t m_x = 0;
  std::int32_t m_y = 0;
  bool m_isPointerIn = false;
  bool m_frameFinished = false;
  bool m_closeAsked = false;
  std::optional<PortFault> m_fault;
  bool m_isOver = false;
};

} // namespace Neuron::Platform
