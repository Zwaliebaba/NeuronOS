// Tests/CryptoTests/TestBytes.h
//
// Bytes for the suites of keys and ciphers. Nothing in a test is a secret, so a std::vector may hold it.
#pragma once

#include "Tests/CryptoTests/HexBytes.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace Neuron::CryptoTests
{

using Bytes = std::vector<std::uint8_t>;

/// The bytes `_hex` spells in lowercase, for an answer whose size the test does not state.
inline Bytes BytesFromHex(std::string_view _hex)
{
  Bytes bytes;
  for (std::size_t index = 0; index + 1 < _hex.size(); index += 2)
  {
    bytes.push_back(static_cast<std::uint8_t>(HexDigitValue(_hex[index]) * 16 + HexDigitValue(_hex[index + 1])));
  }
  return bytes;
}

inline Bytes BytesOfText(std::string_view _text)
{
  return Bytes(_text.begin(), _text.end());
}

inline Bytes ToBytes(std::span<const std::uint8_t> _bytes)
{
  return Bytes(_bytes.begin(), _bytes.end());
}

/// Byte i is `_first` + i, modulo 256.
template <std::size_t Count> std::array<std::uint8_t, Count> CountingBytes(std::uint8_t _first)
{
  std::array<std::uint8_t, Count> bytes{};
  for (std::size_t index = 0; index < Count; ++index)
  {
    bytes[index] = static_cast<std::uint8_t>(_first + index);
  }
  return bytes;
}

/// Byte i is (i * 7 + 1) modulo 251: a message with no short period.
inline Bytes SequenceBytes(std::size_t _byteCount)
{
  Bytes bytes(_byteCount);
  for (std::size_t index = 0; index < _byteCount; ++index)
  {
    bytes[index] = static_cast<std::uint8_t>((index * 7 + 1) % 251);
  }
  return bytes;
}

} // namespace Neuron::CryptoTests
