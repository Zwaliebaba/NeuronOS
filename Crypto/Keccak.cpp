// Crypto/Keccak.cpp
//
// Written from FIPS 202: the steps theta, rho, pi, chi and iota of section 3.2, the sponge of section 4 and the
// suffixes of section 6. The state is 25 lanes of 64 bits, lane x + 5y holding A[x, y].
#include "pch.h"
#include "Crypto/Keccak.h"
#include "Crypto/SecureWipe.h"

#include <bit>

namespace Neuron::Crypto
{

namespace
{

constexpr std::size_t ROUND_COUNT = 24;
constexpr std::size_t LANE_COUNT = 25;
constexpr std::size_t STATE_BYTES = 200;

// Section 3.2.5: the constants of iota, from the shift register the section defines.
constexpr std::array<std::uint64_t, ROUND_COUNT> MakeRoundConstants() noexcept
{
  std::array<std::uint64_t, ROUND_COUNT> constants{};
  std::uint32_t shiftRegister = 1;
  for (std::uint64_t& constant : constants)
  {
    for (std::uint32_t power = 0; power <= 6; ++power)
    {
      constant |= std::uint64_t{shiftRegister & 1u} << ((1u << power) - 1u);
      shiftRegister <<= 1u;
      shiftRegister ^= (shiftRegister >> 8u) * 0x171u;
    }
  }
  return constants;
}

constexpr std::array<std::uint64_t, ROUND_COUNT> ROUND_CONSTANTS = MakeRoundConstants();
static_assert(ROUND_CONSTANTS[0] == 0x0000000000000001u && ROUND_CONSTANTS[23] == 0x8000000080008008u);

// Rho and pi together: the walk through the lanes that both sections describe, where each lane goes and how far it is
// rotated on the way.
constexpr std::array<std::uint8_t, LANE_COUNT - 1> PI_LANES{10, 7,  11, 17, 18, 3, 5,  16, 8,  21, 24, 4,
                                                            15, 23, 19, 13, 12, 2, 20, 14, 22, 9,  6,  1};
constexpr std::array<std::uint8_t, LANE_COUNT - 1> RHO_BITS{1,  3,  6,  10, 15, 21, 28, 36, 45, 55, 2,  14,
                                                            27, 41, 56, 8,  25, 43, 62, 18, 39, 61, 20, 44};

void Permute(std::array<std::uint64_t, LANE_COUNT>& _state) noexcept
{
  std::array<std::uint64_t, 5> row{};
  for (const std::uint64_t roundConstant : ROUND_CONSTANTS)
  {
    // Theta.
    for (std::size_t x = 0; x < 5; ++x)
    {
      row[x] = _state[x] ^ _state[x + 5] ^ _state[x + 10] ^ _state[x + 15] ^ _state[x + 20];
    }
    for (std::size_t x = 0; x < 5; ++x)
    {
      const std::uint64_t parity = row[(x + 4) % 5] ^ std::rotl(row[(x + 1) % 5], 1);
      for (std::size_t y = 0; y < LANE_COUNT; y += 5)
      {
        _state[x + y] ^= parity;
      }
    }
    // Rho and pi.
    std::uint64_t carried = _state[1];
    for (std::size_t step = 0; step < PI_LANES.size(); ++step)
    {
      const std::uint64_t replaced = _state[PI_LANES[step]];
      _state[PI_LANES[step]] = std::rotl(carried, RHO_BITS[step]);
      carried = replaced;
    }
    // Chi.
    for (std::size_t y = 0; y < LANE_COUNT; y += 5)
    {
      for (std::size_t x = 0; x < 5; ++x)
      {
        row[x] = _state[x + y];
      }
      for (std::size_t x = 0; x < 5; ++x)
      {
        _state[x + y] = row[x] ^ (~row[(x + 1) % 5] & row[(x + 2) % 5]);
      }
    }
    // Iota.
    _state[0] ^= roundConstant;
  }
  SecureWipeObject(row);
}

// Section 6: the capacity is twice the size of the hash, or 256 and 512 bits, and the rate is what is left.
constexpr std::size_t RateBytesOf(KeccakFunction _function) noexcept
{
  switch (_function)
  {
  case KeccakFunction::Sha3With512Bits:
    return STATE_BYTES - 128;
  case KeccakFunction::Shake128:
    return STATE_BYTES - 32;
  case KeccakFunction::Sha3With256Bits:
  case KeccakFunction::Shake256:
    break;
  }
  return STATE_BYTES - 64;
}

// Section 6 and appendix B.2: the suffix 01 or 1111, and the first bit of the padding behind it.
constexpr std::uint8_t SuffixOf(KeccakFunction _function) noexcept
{
  return _function == KeccakFunction::Shake128 || _function == KeccakFunction::Shake256 ? 0x1F : 0x06;
}

} // namespace

Keccak::Keccak(KeccakFunction _function) noexcept
  : m_rateBytes(RateBytesOf(_function)),
    m_suffix(SuffixOf(_function))
{
}

Keccak::~Keccak()
{
  SecureWipeObject(m_state);
}

void Keccak::AddByte(std::size_t _offset, std::uint8_t _byte) noexcept
{
  m_state[_offset / 8] ^= std::uint64_t{_byte} << (8u * (_offset % 8));
}

// A whole lane is added in one step where the bytes allow it. Adding byte by byte reads and writes the same lane eight
// times in a row, each read waiting for the write before it: that costs some processors about a thousand cycles in a
// 200-byte message, and on one of them (Intel's Xeon 8370C) the time of it was seen to follow the bytes (ADR-101).
// How many bytes there are, and so which way each one goes, is not secret; what they hold is. The lane is never a
// variable of its own, so nothing of it is left on the stack to wipe.
void Keccak::Add(std::span<const std::uint8_t> _piece) noexcept
{
  std::size_t at = 0;
  while (at < _piece.size())
  {
    if (m_offset % 8 == 0 && _piece.size() - at >= 8)
    {
      const std::span<const std::uint8_t, 8> bytes = _piece.subspan(at).first<8>();
      m_state[m_offset / 8] ^= std::uint64_t{bytes[0]} | std::uint64_t{bytes[1]} << 8u | std::uint64_t{bytes[2]} << 16u |
                               std::uint64_t{bytes[3]} << 24u | std::uint64_t{bytes[4]} << 32u | std::uint64_t{bytes[5]} << 40u |
                               std::uint64_t{bytes[6]} << 48u | std::uint64_t{bytes[7]} << 56u;
      at += 8;
      m_offset += 8;
    }
    else
    {
      AddByte(m_offset, _piece[at]);
      ++at;
      ++m_offset;
    }
    if (m_offset == m_rateBytes)
    {
      Permute(m_state);
      m_offset = 0;
    }
  }
}

void Keccak::Squeeze(std::span<std::uint8_t> _out) noexcept
{
  if (!m_isSqueezing)
  {
    AddByte(m_offset, m_suffix);
    AddByte(m_rateBytes - 1, 0x80);
    m_isSqueezing = true;
    m_offset = m_rateBytes;
  }
  for (std::uint8_t& byte : _out)
  {
    if (m_offset == m_rateBytes)
    {
      Permute(m_state);
      m_offset = 0;
    }
    byte = static_cast<std::uint8_t>((m_state[m_offset / 8] >> (8u * (m_offset % 8))) & 0xFFu);
    ++m_offset;
  }
}

} // namespace Neuron::Crypto
