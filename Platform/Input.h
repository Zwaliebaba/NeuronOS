// Platform/Input.h
//
// What a person does at a window, as the platform contract says it (ADR-122): keys by what they are called and not by
// where they are, and the pointer. Nothing here is a platform's number for a key or a button.
#pragma once

#include <cstdint>

namespace Neuron::Platform
{

/// A key, by what the person's keyboard layout has on it. A key that has no name here is not reported; the text it
/// writes is. The digits and signs of a number pad are the same keys as the others.
enum class Key : std::uint8_t
{
  A = 1,
  B,
  C,
  D,
  E,
  F,
  G,
  H,
  I,
  J,
  K,
  L,
  M,
  N,
  O,
  P,
  Q,
  R,
  S,
  T,
  U,
  V,
  W,
  X,
  Y,
  Z,
  Digit0,
  Digit1,
  Digit2,
  Digit3,
  Digit4,
  Digit5,
  Digit6,
  Digit7,
  Digit8,
  Digit9,
  F1,
  F2,
  F3,
  F4,
  F5,
  F6,
  F7,
  F8,
  F9,
  F10,
  F11,
  F12,
  Escape,
  Tab,
  Space,
  Enter,
  Backspace,
  Delete,
  Insert,
  Home,
  End,
  PageUp,
  PageDown,
  Left,
  Right,
  Up,
  Down,
  Plus,
  Minus,
  Comma,
  Period,
  Menu, // the key that asks for what a right click does
  Shift,
  Control,
  Alternate
};

/// One more than the last Key's number.
inline constexpr std::uint8_t KEY_COUNT = static_cast<std::uint8_t>(Key::Alternate) + 1;

/// The keys that change what another key or a click means, held while it happened. A key that a layout uses to write
/// more characters, as AltGr, is none of them.
/// R8: a public aggregate, so plain fields.
struct Modifiers
{
  bool shift = false;
  bool control = false;
  bool alternate = false;

  bool operator==(const Modifiers&) const = default;
};

enum class PointerAction : std::uint8_t
{
  Moved,
  Pressed,
  Released,
  Left // the pointer went off the window; where it was last is what it says
};

enum class PointerButton : std::uint8_t
{
  None, // for an action that has none
  Primary,
  Secondary,
  Middle
};

} // namespace Neuron::Platform
