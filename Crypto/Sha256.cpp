// Crypto/Sha256.cpp
//
// Written from FIPS 180-4, and the names are the standard's: the hash value H, the message schedule W, the working
// variables a to h, and the functions Ch, Maj, the two large sigmas and the two small ones (sections 4.1.2, 6.2).
#include "pch.h"
#include "Crypto/Sha256.h"
#include "Crypto/SecureWipe.h"

#include <algorithm>
#include <bit>

namespace Neuron::Crypto
{

namespace
{

constexpr std::size_t ROUND_COUNT = 64;
// The message's length in bits, big-endian, ends the last block (section 5.1.1).
constexpr std::size_t LENGTH_BYTES = 8;

// FIPS 180-4 section 5.3.3: the first 32 bits of the fractional parts of the square roots of the first 8 primes.
constexpr std::array<std::uint32_t, 8> INITIAL_HASH{0x6A09E667u, 0xBB67AE85u, 0x3C6EF372u, 0xA54FF53Au,
                                                    0x510E527Fu, 0x9B05688Cu, 0x1F83D9ABu, 0x5BE0CD19u};

// FIPS 180-4 section 4.2.2: the first 32 bits of the fractional parts of the cube roots of the first 64 primes.
constexpr std::array<std::uint32_t, ROUND_COUNT> K{
  0x428A2F98u, 0x71374491u, 0xB5C0FBCFu, 0xE9B5DBA5u, 0x3956C25Bu, 0x59F111F1u, 0x923F82A4u, 0xAB1C5ED5u, 0xD807AA98u, 0x12835B01u,
  0x243185BEu, 0x550C7DC3u, 0x72BE5D74u, 0x80DEB1FEu, 0x9BDC06A7u, 0xC19BF174u, 0xE49B69C1u, 0xEFBE4786u, 0x0FC19DC6u, 0x240CA1CCu,
  0x2DE92C6Fu, 0x4A7484AAu, 0x5CB0A9DCu, 0x76F988DAu, 0x983E5152u, 0xA831C66Du, 0xB00327C8u, 0xBF597FC7u, 0xC6E00BF3u, 0xD5A79147u,
  0x06CA6351u, 0x14292967u, 0x27B70A85u, 0x2E1B2138u, 0x4D2C6DFCu, 0x53380D13u, 0x650A7354u, 0x766A0ABBu, 0x81C2C92Eu, 0x92722C85u,
  0xA2BFE8A1u, 0xA81A664Bu, 0xC24B8B70u, 0xC76C51A3u, 0xD192E819u, 0xD6990624u, 0xF40E3585u, 0x106AA070u, 0x19A4C116u, 0x1E376C08u,
  0x2748774Cu, 0x34B0BCB5u, 0x391C0CB3u, 0x4ED8AA4Au, 0x5B9CCA4Fu, 0x682E6FF3u, 0x748F82EEu, 0x78A5636Fu, 0x84C87814u, 0x8CC70208u,
  0x90BEFFFAu, 0xA4506CEBu, 0xBEF9A3F7u, 0xC67178F2u};

std::uint32_t LoadBe32(const std::uint8_t* _bytes) noexcept
{
  std::uint32_t value = 0;
  for (std::size_t index = 0; index < 4; ++index)
  {
    value = (value << 8u) | _bytes[index];
  }
  return value;
}

void StoreBe32(std::uint8_t* _bytes, std::uint32_t _value) noexcept
{
  for (std::size_t index = 0; index < 4; ++index)
  {
    _bytes[index] = static_cast<std::uint8_t>((_value >> (24u - 8u * index)) & 0xFFu);
  }
}

} // namespace

Sha256::Sha256() noexcept
{
  Restart();
}

Sha256::~Sha256()
{
  SecureWipeObject(m_state);
  SecureWipeObject(m_pending);
}

void Sha256::ContinueFrom(const Sha256& _prefix) noexcept
{
  m_state = _prefix.m_state;
  m_pending = _prefix.m_pending;
  m_pendingBytes = _prefix.m_pendingBytes;
  m_messageBytes = _prefix.m_messageBytes;
}

void Sha256::Restart() noexcept
{
  m_state = INITIAL_HASH;
  SecureWipeObject(m_pending);
  m_pendingBytes = 0;
  m_messageBytes = 0;
}

void Sha256::Compress(const std::uint8_t* _block) noexcept
{
  std::array<std::uint32_t, ROUND_COUNT> w{};
  for (std::size_t t = 0; t < 16; ++t)
  {
    w[t] = LoadBe32(_block + t * 4);
  }
  for (std::size_t t = 16; t < ROUND_COUNT; ++t)
  {
    const std::uint32_t sigma0 = std::rotr(w[t - 15], 7) ^ std::rotr(w[t - 15], 18) ^ (w[t - 15] >> 3u);
    const std::uint32_t sigma1 = std::rotr(w[t - 2], 17) ^ std::rotr(w[t - 2], 19) ^ (w[t - 2] >> 10u);
    w[t] = sigma1 + w[t - 7] + sigma0 + w[t - 16];
  }

  // a to h are v[0] to v[7].
  std::array<std::uint32_t, 8> v = m_state;
  for (std::size_t t = 0; t < ROUND_COUNT; ++t)
  {
    const std::uint32_t largeSigma1 = std::rotr(v[4], 6) ^ std::rotr(v[4], 11) ^ std::rotr(v[4], 25);
    const std::uint32_t ch = (v[4] & v[5]) ^ (~v[4] & v[6]);
    const std::uint32_t t1 = v[7] + largeSigma1 + ch + K[t] + w[t];
    const std::uint32_t largeSigma0 = std::rotr(v[0], 2) ^ std::rotr(v[0], 13) ^ std::rotr(v[0], 22);
    const std::uint32_t maj = (v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]);
    const std::uint32_t t2 = largeSigma0 + maj;
    v[7] = v[6];
    v[6] = v[5];
    v[5] = v[4];
    v[4] = v[3] + t1;
    v[3] = v[2];
    v[2] = v[1];
    v[1] = v[0];
    v[0] = t1 + t2;
  }
  for (std::size_t index = 0; index < 8; ++index)
  {
    m_state[index] += v[index];
  }

  SecureWipeObject(w);
  SecureWipeObject(v);
}

void Sha256::Update(std::span<const std::uint8_t> _bytes) noexcept
{
  m_messageBytes += _bytes.size();
  while (!_bytes.empty())
  {
    if (m_pendingBytes == 0 && _bytes.size() >= SHA256_BLOCK_BYTES)
    {
      Compress(_bytes.data());
      _bytes = _bytes.subspan(SHA256_BLOCK_BYTES);
      continue;
    }
    const std::size_t takenBytes = std::min(_bytes.size(), SHA256_BLOCK_BYTES - m_pendingBytes);
    std::copy_n(_bytes.data(), takenBytes, m_pending.data() + m_pendingBytes);
    m_pendingBytes += takenBytes;
    _bytes = _bytes.subspan(takenBytes);
    if (m_pendingBytes == SHA256_BLOCK_BYTES)
    {
      Compress(m_pending.data());
      m_pendingBytes = 0;
    }
  }
}

void Sha256::Finish(std::span<std::uint8_t, SHA256_HASH_BYTES> _outHash) noexcept
{
  // Section 5.1.1: a one bit, zeros, and the length, so that the last block ends full. When the length does not fit
  // behind the one bit it goes in a block of its own.
  const std::uint64_t messageBytes = m_messageBytes;
  std::fill(m_pending.begin() + static_cast<std::ptrdiff_t>(m_pendingBytes), m_pending.end(), std::uint8_t{0});
  m_pending[m_pendingBytes] = 0x80;
  if (m_pendingBytes >= SHA256_BLOCK_BYTES - LENGTH_BYTES)
  {
    Compress(m_pending.data());
    m_pending.fill(0);
  }
  // A message here is never 2^61 bytes long, so its length in bits fits.
  StoreBe32(m_pending.data() + SHA256_BLOCK_BYTES - 8, static_cast<std::uint32_t>(messageBytes >> 29u));
  StoreBe32(m_pending.data() + SHA256_BLOCK_BYTES - 4, static_cast<std::uint32_t>((messageBytes << 3u) & 0xFFFFFFFFu));
  Compress(m_pending.data());

  for (std::size_t index = 0; index < 8; ++index)
  {
    StoreBe32(_outHash.data() + index * 4, m_state[index]);
  }
  Restart();
}

} // namespace Neuron::Crypto
