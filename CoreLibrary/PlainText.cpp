// CoreLibrary/PlainText.cpp
#include "pch.h"
#include "CoreLibrary/PlainText.h"

#include <cstddef>
#include <cstdint>

namespace Neuron::CoreLibrary
{

bool IsPlainText(std::string_view _text) noexcept
{
  std::size_t at = 0;
  while (at != _text.size())
  {
    const auto lead = static_cast<std::uint8_t>(_text[at]);
    std::size_t byteCount = 1;
    char32_t character = lead;
    char32_t lowest = 0; // the lowest character that needs this many bytes
    if (lead >= 0xF0 && lead <= 0xF4)
    {
      byteCount = 4;
      character = lead & 0x07U;
      lowest = 0x10000;
    }
    else if (lead >= 0xE0 && lead < 0xF0)
    {
      byteCount = 3;
      character = lead & 0x0FU;
      lowest = 0x800;
    }
    else if (lead >= 0xC2 && lead < 0xE0)
    {
      byteCount = 2;
      character = lead & 0x1FU;
      lowest = 0x80;
    }
    else if (lead >= 0x80)
    {
      return false;
    }
    if (_text.size() - at < byteCount)
    {
      return false;
    }
    for (std::size_t next = 1; next != byteCount; ++next)
    {
      const auto byte = static_cast<std::uint8_t>(_text[at + next]);
      if ((byte & 0xC0U) != 0x80U)
      {
        return false;
      }
      character = (character << 6U) | (byte & 0x3FU);
    }
    const bool isSurrogate = character >= 0xD800 && character <= 0xDFFF;
    const bool isControl = character < 0x20 || (character >= 0x7F && character <= 0x9F);
    if (character < lowest || character > 0x10FFFF || isSurrogate || isControl)
    {
      return false;
    }
    at += byteCount;
  }
  return true;
}

} // namespace Neuron::CoreLibrary
