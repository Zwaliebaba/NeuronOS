// CoreLibrary/DigitGroups.cpp
#include "pch.h"
#include "CoreLibrary/DigitGroups.h"

#include <cstddef>
#include <string_view>

namespace Neuron::CoreLibrary
{

namespace
{

constexpr std::string_view DIGITS = "0123456789abcdef";

} // namespace

std::string DigitGroups(std::span<const std::uint8_t> _bytes) noexcept
{
  std::string words;
  for (std::size_t index = 0; index < _bytes.size(); ++index)
  {
    if (index != 0 && index % 2 == 0)
    {
      words += ' ';
    }
    words += DIGITS[_bytes[index] >> 4u];
    words += DIGITS[_bytes[index] & 0xFu];
  }
  return words;
}

} // namespace Neuron::CoreLibrary
