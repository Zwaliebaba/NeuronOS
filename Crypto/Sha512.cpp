// Crypto/Sha512.cpp
//
// Written from FIPS 180-4, and the names are the standard's: the hash value H, the message schedule W, the working
// variables a to h, and the functions Ch, Maj, the two large sigmas and the two small ones (sections 4.1.3, 6.4).
#include "pch.h"
#include "Crypto/Sha512.h"
#include "Crypto/SecureWipe.h"

#include <algorithm>
#include <bit>

namespace Neuron::Crypto
{

namespace
{

constexpr std::size_t ROUND_COUNT = 80;
// The message's length in bits, big-endian, ends the last block (section 5.1.2).
constexpr std::size_t LENGTH_BYTES = 16;

// FIPS 180-4 section 5.3.5: the first 64 bits of the fractional parts of the square roots of the first 8 primes.
constexpr std::array<std::uint64_t, 8> INITIAL_HASH{0x6A09E667F3BCC908u, 0xBB67AE8584CAA73Bu, 0x3C6EF372FE94F82Bu, 0xA54FF53A5F1D36F1u,
                                                    0x510E527FADE682D1u, 0x9B05688C2B3E6C1Fu, 0x1F83D9ABFB41BD6Bu, 0x5BE0CD19137E2179u};

// FIPS 180-4 section 4.2.3: the first 64 bits of the fractional parts of the cube roots of the first 80 primes.
constexpr std::array<std::uint64_t, ROUND_COUNT> K{
  0x428A2F98D728AE22u, 0x7137449123EF65CDu, 0xB5C0FBCFEC4D3B2Fu, 0xE9B5DBA58189DBBCu, 0x3956C25BF348B538u, 0x59F111F1B605D019u,
  0x923F82A4AF194F9Bu, 0xAB1C5ED5DA6D8118u, 0xD807AA98A3030242u, 0x12835B0145706FBEu, 0x243185BE4EE4B28Cu, 0x550C7DC3D5FFB4E2u,
  0x72BE5D74F27B896Fu, 0x80DEB1FE3B1696B1u, 0x9BDC06A725C71235u, 0xC19BF174CF692694u, 0xE49B69C19EF14AD2u, 0xEFBE4786384F25E3u,
  0x0FC19DC68B8CD5B5u, 0x240CA1CC77AC9C65u, 0x2DE92C6F592B0275u, 0x4A7484AA6EA6E483u, 0x5CB0A9DCBD41FBD4u, 0x76F988DA831153B5u,
  0x983E5152EE66DFABu, 0xA831C66D2DB43210u, 0xB00327C898FB213Fu, 0xBF597FC7BEEF0EE4u, 0xC6E00BF33DA88FC2u, 0xD5A79147930AA725u,
  0x06CA6351E003826Fu, 0x142929670A0E6E70u, 0x27B70A8546D22FFCu, 0x2E1B21385C26C926u, 0x4D2C6DFC5AC42AEDu, 0x53380D139D95B3DFu,
  0x650A73548BAF63DEu, 0x766A0ABB3C77B2A8u, 0x81C2C92E47EDAEE6u, 0x92722C851482353Bu, 0xA2BFE8A14CF10364u, 0xA81A664BBC423001u,
  0xC24B8B70D0F89791u, 0xC76C51A30654BE30u, 0xD192E819D6EF5218u, 0xD69906245565A910u, 0xF40E35855771202Au, 0x106AA07032BBD1B8u,
  0x19A4C116B8D2D0C8u, 0x1E376C085141AB53u, 0x2748774CDF8EEB99u, 0x34B0BCB5E19B48A8u, 0x391C0CB3C5C95A63u, 0x4ED8AA4AE3418ACBu,
  0x5B9CCA4F7763E373u, 0x682E6FF3D6B2B8A3u, 0x748F82EE5DEFB2FCu, 0x78A5636F43172F60u, 0x84C87814A1F0AB72u, 0x8CC702081A6439ECu,
  0x90BEFFFA23631E28u, 0xA4506CEBDE82BDE9u, 0xBEF9A3F7B2C67915u, 0xC67178F2E372532Bu, 0xCA273ECEEA26619Cu, 0xD186B8C721C0C207u,
  0xEADA7DD6CDE0EB1Eu, 0xF57D4F7FEE6ED178u, 0x06F067AA72176FBAu, 0x0A637DC5A2C898A6u, 0x113F9804BEF90DAEu, 0x1B710B35131C471Bu,
  0x28DB77F523047D84u, 0x32CAAB7B40C72493u, 0x3C9EBE0A15C9BEBCu, 0x431D67C49C100D4Cu, 0x4CC5D4BECB3E42B6u, 0x597F299CFC657E2Au,
  0x5FCB6FAB3AD6FAECu, 0x6C44198C4A475817u};

std::uint64_t LoadBe64(const std::uint8_t* _bytes) noexcept
{
  std::uint64_t value = 0;
  for (std::size_t index = 0; index < 8; ++index)
  {
    value = (value << 8u) | _bytes[index];
  }
  return value;
}

void StoreBe64(std::uint8_t* _bytes, std::uint64_t _value) noexcept
{
  for (std::size_t index = 0; index < 8; ++index)
  {
    _bytes[index] = static_cast<std::uint8_t>((_value >> (56u - 8u * index)) & 0xFFu);
  }
}

} // namespace

Sha512::Sha512() noexcept
{
  Restart();
}

Sha512::~Sha512()
{
  SecureWipeObject(m_state);
  SecureWipeObject(m_pending);
}

void Sha512::Restart() noexcept
{
  m_state = INITIAL_HASH;
  SecureWipeObject(m_pending);
  m_pendingBytes = 0;
  m_messageBytes = 0;
}

void Sha512::Compress(const std::uint8_t* _block) noexcept
{
  std::array<std::uint64_t, ROUND_COUNT> w{};
  for (std::size_t t = 0; t < 16; ++t)
  {
    w[t] = LoadBe64(_block + t * 8);
  }
  for (std::size_t t = 16; t < ROUND_COUNT; ++t)
  {
    const std::uint64_t sigma0 = std::rotr(w[t - 15], 1) ^ std::rotr(w[t - 15], 8) ^ (w[t - 15] >> 7u);
    const std::uint64_t sigma1 = std::rotr(w[t - 2], 19) ^ std::rotr(w[t - 2], 61) ^ (w[t - 2] >> 6u);
    w[t] = sigma1 + w[t - 7] + sigma0 + w[t - 16];
  }

  // a to h are v[0] to v[7].
  std::array<std::uint64_t, 8> v = m_state;
  for (std::size_t t = 0; t < ROUND_COUNT; ++t)
  {
    const std::uint64_t largeSigma1 = std::rotr(v[4], 14) ^ std::rotr(v[4], 18) ^ std::rotr(v[4], 41);
    const std::uint64_t ch = (v[4] & v[5]) ^ (~v[4] & v[6]);
    const std::uint64_t t1 = v[7] + largeSigma1 + ch + K[t] + w[t];
    const std::uint64_t largeSigma0 = std::rotr(v[0], 28) ^ std::rotr(v[0], 34) ^ std::rotr(v[0], 39);
    const std::uint64_t maj = (v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]);
    const std::uint64_t t2 = largeSigma0 + maj;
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

void Sha512::Update(std::span<const std::uint8_t> _bytes) noexcept
{
  m_messageBytes += _bytes.size();
  while (!_bytes.empty())
  {
    if (m_pendingBytes == 0 && _bytes.size() >= SHA512_BLOCK_BYTES)
    {
      Compress(_bytes.data());
      _bytes = _bytes.subspan(SHA512_BLOCK_BYTES);
      continue;
    }
    const std::size_t takenBytes = std::min(_bytes.size(), SHA512_BLOCK_BYTES - m_pendingBytes);
    std::copy_n(_bytes.data(), takenBytes, m_pending.data() + m_pendingBytes);
    m_pendingBytes += takenBytes;
    _bytes = _bytes.subspan(takenBytes);
    if (m_pendingBytes == SHA512_BLOCK_BYTES)
    {
      Compress(m_pending.data());
      m_pendingBytes = 0;
    }
  }
}

void Sha512::Finish(std::span<std::uint8_t, SHA512_HASH_BYTES> _outHash) noexcept
{
  // Section 5.1.2: a one bit, zeros, and the length, so that the last block ends full. When the length does not fit
  // behind the one bit it goes in a block of its own.
  const std::uint64_t messageBytes = m_messageBytes;
  std::fill(m_pending.begin() + static_cast<std::ptrdiff_t>(m_pendingBytes), m_pending.end(), std::uint8_t{0});
  m_pending[m_pendingBytes] = 0x80;
  if (m_pendingBytes >= SHA512_BLOCK_BYTES - LENGTH_BYTES)
  {
    Compress(m_pending.data());
    m_pending.fill(0);
  }
  // A message here is never 2^64 bytes long, so its length in bits is below 2^67.
  StoreBe64(m_pending.data() + SHA512_BLOCK_BYTES - 16, messageBytes >> 61u);
  StoreBe64(m_pending.data() + SHA512_BLOCK_BYTES - 8, messageBytes << 3u);
  Compress(m_pending.data());

  for (std::size_t index = 0; index < 8; ++index)
  {
    StoreBe64(_outHash.data() + index * 8, m_state[index]);
  }
  Restart();
}

} // namespace Neuron::Crypto
