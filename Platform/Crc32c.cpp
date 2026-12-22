// Platform/Crc32c.cpp
#include "pch.h"

#include "Platform/Crc32c.h"

#include <array>

namespace Neuron::Platform
{

namespace
{

// The Castagnoli polynomial, 0x1EDC6F41, with its bits reversed: the CRC takes each byte's lowest bit first.
constexpr std::uint32_t POLYNOMIAL_REVERSED = 0x82F6'3B78u;

constexpr std::array<std::uint32_t, 256> MakeTable() noexcept
{
  std::array<std::uint32_t, 256> table{};
  for (std::uint32_t byte = 0; byte < table.size(); ++byte)
  {
    std::uint32_t remainder = byte;
    for (int bit = 0; bit < 8; ++bit)
      remainder = (remainder >> 1u) ^ ((remainder & 1u) != 0 ? POLYNOMIAL_REVERSED : 0u);
    table[byte] = remainder;
  }
  return table;
}

constexpr std::array<std::uint32_t, 256> TABLE = MakeTable();

} // namespace

std::uint32_t Crc32c(std::uint32_t _crc, std::span<const std::uint8_t> _bytes) noexcept
{
  std::uint32_t remainder = ~_crc;
  for (const std::uint8_t byte : _bytes)
    remainder = (remainder >> 8u) ^ TABLE[(remainder ^ byte) & 0xFFu];
  return ~remainder;
}

} // namespace Neuron::Platform
