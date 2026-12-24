// Drawing/Utf8.cpp
#include "pch.h"
#include "Drawing/Utf8.h"

namespace Neuron::Drawing
{
namespace
{

[[nodiscard]] constexpr bool IsContinuation(std::uint32_t _byte) noexcept
{
  return (_byte & 0xC0u) == 0x80u;
}

} // namespace

CodePoint CodePointAt(std::string_view _text, std::size_t _offsetBytes) noexcept
{
  if (_offsetBytes >= _text.size())
  {
    return {};
  }
  const std::uint32_t lead = static_cast<unsigned char>(_text[_offsetBytes]);
  if (lead < 0x80u)
  {
    return {.value = lead, .byteCount = 1};
  }

  std::uint32_t byteCount = 0;
  std::uint32_t value = 0;
  std::uint32_t valueMin = 0;
  if ((lead & 0xE0u) == 0xC0u)
  {
    byteCount = 2;
    value = lead & 0x1Fu;
    valueMin = 0x80;
  }
  else if ((lead & 0xF0u) == 0xE0u)
  {
    byteCount = 3;
    value = lead & 0x0Fu;
    valueMin = 0x800;
  }
  else if ((lead & 0xF8u) == 0xF0u)
  {
    byteCount = 4;
    value = lead & 0x07u;
    valueMin = 0x10000;
  }
  if (byteCount == 0 || _text.size() - _offsetBytes < byteCount)
  {
    return {};
  }
  for (std::uint32_t index = 1; index < byteCount; ++index)
  {
    const std::uint32_t next = static_cast<unsigned char>(_text[_offsetBytes + index]);
    if (!IsContinuation(next))
    {
      return {};
    }
    value = (value << 6u) | (next & 0x3Fu);
  }
  if (value < valueMin || value > 0x10FFFFu || (value >= 0xD800u && value <= 0xDFFFu))
  {
    return {};
  }
  return {.value = value, .byteCount = byteCount};
}

bool IsUtf8(std::string_view _text) noexcept
{
  std::size_t offsetBytes = 0;
  while (offsetBytes < _text.size())
  {
    const CodePoint codePoint = CodePointAt(_text, offsetBytes);
    if (codePoint.byteCount == 0)
    {
      return false;
    }
    offsetBytes += codePoint.byteCount;
  }
  return true;
}

bool IsCodePointBoundary(std::string_view _text, std::size_t _offsetBytes) noexcept
{
  if (_offsetBytes >= _text.size())
  {
    return _offsetBytes == _text.size();
  }
  return !IsContinuation(static_cast<unsigned char>(_text[_offsetBytes]));
}

} // namespace Neuron::Drawing
