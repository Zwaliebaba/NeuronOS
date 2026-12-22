// Tests/CryptoTests/HexBytes.h
//
// Bytes written as hex, as known answers are.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string_view>

namespace Neuron::CryptoTests
{

constexpr std::uint8_t HexDigitValue(char _digit)
{
  return static_cast<std::uint8_t>((_digit >= '0' && _digit <= '9') ? _digit - '0' : _digit - 'a' + 10);
}

/// The bytes `_hex` spells in lowercase. A string of another length than the array asked for is not a constant, so the
/// test does not compile.
template <std::size_t ByteCount> consteval std::array<std::uint8_t, ByteCount> HexBytes(std::string_view _hex)
{
  if (_hex.size() != ByteCount * 2)
  {
    throw std::invalid_argument("the string has another length");
  }
  std::array<std::uint8_t, ByteCount> bytes{};
  for (std::size_t index = 0; index < ByteCount; ++index)
  {
    bytes[index] = static_cast<std::uint8_t>(HexDigitValue(_hex[index * 2]) * 16 + HexDigitValue(_hex[index * 2 + 1]));
  }
  return bytes;
}

} // namespace Neuron::CryptoTests
