// CoreLibrary/LittleEndian.h
//
// Numbers as little-endian bytes, which is how every NeuronCore encoding spells them (AGENTS.md R21). The routines
// build a number from its bytes with shifts and never read one through a cast pointer, so they need no alignment
// and say the same on any machine.
//
// Each takes a pointer to the first byte and reads or writes exactly as many bytes as its name says. The caller has
// checked that they are there: CoreLibrary/ByteReader.h is the checked way in, and these are what it is made of.
#pragma once

#include <cstdint>

namespace Neuron::CoreLibrary
{

[[nodiscard]] constexpr std::uint16_t LoadLe16(const std::uint8_t* _bytes) noexcept
{
  return static_cast<std::uint16_t>(static_cast<std::uint32_t>(_bytes[0]) | (static_cast<std::uint32_t>(_bytes[1]) << 8u));
}

[[nodiscard]] constexpr std::uint32_t LoadLe32(const std::uint8_t* _bytes) noexcept
{
  return static_cast<std::uint32_t>(_bytes[0]) | (static_cast<std::uint32_t>(_bytes[1]) << 8u) |
         (static_cast<std::uint32_t>(_bytes[2]) << 16u) | (static_cast<std::uint32_t>(_bytes[3]) << 24u);
}

[[nodiscard]] constexpr std::uint64_t LoadLe64(const std::uint8_t* _bytes) noexcept
{
  return static_cast<std::uint64_t>(LoadLe32(_bytes)) | (static_cast<std::uint64_t>(LoadLe32(_bytes + 4)) << 32u);
}

constexpr void StoreLe32(std::uint8_t* _bytes, std::uint32_t _value) noexcept
{
  _bytes[0] = static_cast<std::uint8_t>(_value & 0xFFu);
  _bytes[1] = static_cast<std::uint8_t>((_value >> 8u) & 0xFFu);
  _bytes[2] = static_cast<std::uint8_t>((_value >> 16u) & 0xFFu);
  _bytes[3] = static_cast<std::uint8_t>((_value >> 24u) & 0xFFu);
}

constexpr void StoreLe16(std::uint8_t* _bytes, std::uint16_t _value) noexcept
{
  // Widened first: a 16-bit operand would be promoted to a signed int.
  const std::uint32_t value = _value;
  _bytes[0] = static_cast<std::uint8_t>(value & 0xFFu);
  _bytes[1] = static_cast<std::uint8_t>((value >> 8u) & 0xFFu);
}

constexpr void StoreLe64(std::uint8_t* _bytes, std::uint64_t _value) noexcept
{
  StoreLe32(_bytes, static_cast<std::uint32_t>(_value & 0xFFFFFFFFu));
  StoreLe32(_bytes + 4, static_cast<std::uint32_t>(_value >> 32u));
}

} // namespace Neuron::CoreLibrary
