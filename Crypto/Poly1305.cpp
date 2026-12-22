// Crypto/Poly1305.cpp
//
// Written from RFC 8439 section 2.5. The names r, s and the accumulator are the RFC's. The modulus is 2^130 - 5, so
// what lies above bit 130 comes back in at the bottom times five.
#include "pch.h"
#include "Crypto/Poly1305.h"
#include "Crypto/SecureWipe.h"
#include "CoreLibrary/LittleEndian.h"

#include <algorithm>
#include <cstring>

namespace Neuron::Crypto
{

namespace
{

constexpr std::uint32_t LIMB_BITS = 26;
constexpr std::uint32_t LIMB_MASK = 0x03FFFFFFu;

// Sixteen bytes and what lies above them, as five limbs of 26 bits.
std::array<std::uint32_t, 5> LimbsOf(const std::uint8_t* _bytes, std::uint32_t _topBit) noexcept
{
  const std::uint32_t word0 = CoreLibrary::LoadLe32(_bytes);
  const std::uint32_t word1 = CoreLibrary::LoadLe32(_bytes + 4);
  const std::uint32_t word2 = CoreLibrary::LoadLe32(_bytes + 8);
  const std::uint32_t word3 = CoreLibrary::LoadLe32(_bytes + 12);
  return {word0 & LIMB_MASK, ((word0 >> 26u) | (word1 << 6u)) & LIMB_MASK, ((word1 >> 20u) | (word2 << 12u)) & LIMB_MASK,
          ((word2 >> 14u) | (word3 << 18u)) & LIMB_MASK, (word3 >> 8u) | (_topBit << 24u)};
}

} // namespace

Poly1305::Poly1305(std::span<const std::uint8_t, POLY1305_KEY_BYTES> _key) noexcept
{
  // Section 2.5: some bits of r are always clear.
  std::array<std::uint8_t, BLOCK_BYTES> clamped{};
  std::copy_n(_key.begin(), BLOCK_BYTES, clamped.begin());
  for (const std::size_t index : {3u, 7u, 11u, 15u})
  {
    clamped[index] = static_cast<std::uint8_t>(clamped[index] & 0x0Fu);
  }
  for (const std::size_t index : {4u, 8u, 12u})
  {
    clamped[index] = static_cast<std::uint8_t>(clamped[index] & 0xFCu);
  }
  m_r = LimbsOf(clamped.data(), 0);
  SecureWipeObject(clamped);
  for (std::size_t index = 0; index < m_s.size(); ++index)
  {
    m_s[index] = CoreLibrary::LoadLe32(_key.data() + BLOCK_BYTES + index * 4);
  }
}

Poly1305::~Poly1305()
{
  SecureWipeObject(m_r);
  SecureWipeObject(m_accumulator);
  SecureWipeObject(m_s);
  SecureWipeObject(m_block);
}

// accumulator = (accumulator + block) * r, modulo 2^130 - 5.
void Poly1305::AddBlock(const std::uint8_t* _block, std::uint32_t _topBit) noexcept
{
  const std::array<std::uint32_t, LIMB_COUNT> block = LimbsOf(_block, _topBit);
  for (std::size_t index = 0; index < LIMB_COUNT; ++index)
  {
    m_accumulator[index] += block[index];
  }

  // Each limb of the accumulator is below 2^28 and each of r below 2^26, times five at most: five such products stay
  // far below 2^64. A product that lies above bit 130 comes back in with r times five.
  const std::uint64_t a0 = m_accumulator[0];
  const std::uint64_t a1 = m_accumulator[1];
  const std::uint64_t a2 = m_accumulator[2];
  const std::uint64_t a3 = m_accumulator[3];
  const std::uint64_t a4 = m_accumulator[4];
  const std::uint64_t r0 = m_r[0];
  const std::uint64_t r1 = m_r[1];
  const std::uint64_t r2 = m_r[2];
  const std::uint64_t r3 = m_r[3];
  const std::uint64_t r4 = m_r[4];
  std::array<std::uint64_t, LIMB_COUNT> product{
    a0 * r0 + 5u * (a1 * r4 + a2 * r3 + a3 * r2 + a4 * r1), a0 * r1 + a1 * r0 + 5u * (a2 * r4 + a3 * r3 + a4 * r2),
    a0 * r2 + a1 * r1 + a2 * r0 + 5u * (a3 * r4 + a4 * r3), a0 * r3 + a1 * r2 + a2 * r1 + a3 * r0 + 5u * (a4 * r4),
    a0 * r4 + a1 * r3 + a2 * r2 + a3 * r1 + a4 * r0};

  std::uint64_t carry = 0;
  for (std::size_t index = 0; index < LIMB_COUNT; ++index)
  {
    product[index] += carry;
    m_accumulator[index] = static_cast<std::uint32_t>(product[index] & LIMB_MASK);
    carry = product[index] >> LIMB_BITS;
  }
  // The carry out of the top can exceed 32 bits once it is multiplied by five, so it is added in 64.
  const std::uint64_t lowest = m_accumulator[0] + carry * 5u;
  m_accumulator[0] = static_cast<std::uint32_t>(lowest & LIMB_MASK);
  m_accumulator[1] += static_cast<std::uint32_t>(lowest >> LIMB_BITS);

  SecureWipeObject(product);
}

void Poly1305::Add(std::span<const std::uint8_t> _piece) noexcept
{
  while (!_piece.empty())
  {
    if (m_blockBytes == 0 && _piece.size() >= BLOCK_BYTES)
    {
      AddBlock(_piece.data(), 1);
      _piece = _piece.subspan(BLOCK_BYTES);
      continue;
    }
    const std::size_t takenBytes = std::min(_piece.size(), BLOCK_BYTES - m_blockBytes);
    std::memcpy(m_block.data() + m_blockBytes, _piece.data(), takenBytes);
    m_blockBytes += takenBytes;
    _piece = _piece.subspan(takenBytes);
    if (m_blockBytes == BLOCK_BYTES)
    {
      AddBlock(m_block.data(), 1);
      m_blockBytes = 0;
    }
  }
}

void Poly1305::Finish(std::span<std::uint8_t, POLY1305_TAG_BYTES> _outTag) noexcept
{
  if (m_blockBytes != 0)
  {
    // A short block has its top bit right behind its last byte, and zeros behind that.
    m_block[m_blockBytes] = 1;
    std::fill(m_block.begin() + static_cast<std::ptrdiff_t>(m_blockBytes) + 1, m_block.end(), static_cast<std::uint8_t>(0));
    AddBlock(m_block.data(), 0);
  }

  // Twice around brings every limb below 2^26.
  std::uint32_t carry = 0;
  for (std::size_t step = 0; step < 2 * LIMB_COUNT; ++step)
  {
    const std::size_t index = step % LIMB_COUNT;
    m_accumulator[index] += carry;
    carry = m_accumulator[index] >> LIMB_BITS;
    m_accumulator[index] &= LIMB_MASK;
    if (index == LIMB_COUNT - 1)
    {
      carry *= 5u;
    }
  }
  m_accumulator[0] += carry;

  // The accumulator may still be the modulus or a little above it. Subtracting the modulus is adding five and dropping
  // bit 130: if that bit came out, the difference is the answer. Both are worked out, and a mask picks one.
  std::array<std::uint32_t, LIMB_COUNT> reduced{};
  carry = 5;
  for (std::size_t index = 0; index < LIMB_COUNT; ++index)
  {
    reduced[index] = m_accumulator[index] + carry;
    carry = reduced[index] >> LIMB_BITS;
    reduced[index] &= LIMB_MASK;
  }
  const std::uint32_t takeReduced = 0u - carry;
  for (std::size_t index = 0; index < LIMB_COUNT; ++index)
  {
    m_accumulator[index] = (m_accumulator[index] & ~takeReduced) | (reduced[index] & takeReduced);
  }

  // Back to four words of 32 bits, plus s, modulo 2^128.
  std::array<std::uint32_t, 4> words{m_accumulator[0] | (m_accumulator[1] << 26u), (m_accumulator[1] >> 6u) | (m_accumulator[2] << 20u),
                                     (m_accumulator[2] >> 12u) | (m_accumulator[3] << 14u),
                                     (m_accumulator[3] >> 18u) | (m_accumulator[4] << 8u)};
  std::uint64_t sum = 0;
  for (std::size_t index = 0; index < words.size(); ++index)
  {
    sum += std::uint64_t{words[index]} + m_s[index];
    CoreLibrary::StoreLe32(_outTag.data() + index * 4, static_cast<std::uint32_t>(sum & 0xFFFFFFFFu));
    sum >>= 32u;
  }
  SecureWipeObject(reduced);
  SecureWipeObject(words);
}

} // namespace Neuron::Crypto
