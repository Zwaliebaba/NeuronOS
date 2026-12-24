// Drawing/Utf8.h
//
// The text of a list is UTF-8, and it came from an app. It is checked once, when the list is read, and taken apart
// into code points when it is laid out.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace Neuron::Drawing
{

struct CodePoint
{
  std::uint32_t value = 0;
  std::uint32_t byteCount = 0; // 0 when there is no code point there
};

/// The code point that begins at `_offsetBytes`. Its byteCount is 0 at the end of the text, and where the bytes are
/// not the one spelling of a code point: too long a form, a surrogate, a number past U+10FFFF, or cut off.
[[nodiscard]] CodePoint CodePointAt(std::string_view _text, std::size_t _offsetBytes) noexcept;

[[nodiscard]] bool IsUtf8(std::string_view _text) noexcept;

/// Whether `_offsetBytes` is the start of a code point or the end of the text. `_text` is UTF-8.
[[nodiscard]] bool IsCodePointBoundary(std::string_view _text, std::size_t _offsetBytes) noexcept;

} // namespace Neuron::Drawing
