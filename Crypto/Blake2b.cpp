// Crypto/Blake2b.cpp
//
// Written from RFC 7693. The names below are the RFC's: the state h, the working vector v, the message words m, the
// offset counter t, the mixing function G and the compression function F (sections 2.1, 3.1 and 3.2).
#include "pch.h"
#include "Crypto/Blake2b.h"
#include "CoreLibrary/LittleEndian.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>

namespace Neuron::Crypto
{

namespace
{

constexpr std::size_t BLOCK_BYTES = 128;
constexpr std::size_t ROUND_COUNT = 12;

// RFC 7693 section 2.6: the same initialization vector as SHA-512.
constexpr std::array<std::uint64_t, 8> INITIALIZATION_VECTOR{0x6A09E667F3BCC908u, 0xBB67AE8584CAA73Bu, 0x3C6EF372FE94F82Bu,
                                                             0xA54FF53A5F1D36F1u, 0x510E527FADE682D1u, 0x9B05688C2B3E6C1Fu,
                                                             0x1F83D9ABFB41BD6Bu, 0x5BE0CD19137E2179u};

// RFC 7693 section 2.7: the message word schedule. Rounds 10 and 11 use rows 0 and 1 again.
constexpr std::array<std::array<std::uint8_t, 16>, 10> SIGMA{{
  {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15},
  {14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3},
  {11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4},
  {7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8},
  {9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13},
  {2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9},
  {12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11},
  {13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10},
  {6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5},
  {10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0},
}};

// RFC 7693 section 3.1, with the rotation counts of BLAKE2b: 32, 24, 16 and 63.
void Mix(std::array<std::uint64_t, 16>& _v, std::size_t _a, std::size_t _b, std::size_t _c, std::size_t _d, std::uint64_t _x,
         std::uint64_t _y) noexcept
{
  _v[_a] = _v[_a] + _v[_b] + _x;
  _v[_d] = std::rotr(_v[_d] ^ _v[_a], 32);
  _v[_c] = _v[_c] + _v[_d];
  _v[_b] = std::rotr(_v[_b] ^ _v[_c], 24);
  _v[_a] = _v[_a] + _v[_b] + _y;
  _v[_d] = std::rotr(_v[_d] ^ _v[_a], 16);
  _v[_c] = _v[_c] + _v[_d];
  _v[_b] = std::rotr(_v[_b] ^ _v[_c], 63);
}

// RFC 7693 section 3.2. `_block` is 128 bytes, and `_offsetBytes` is how many bytes of the message have been fed in,
// this block's included. A message here is never 2^64 bytes long, so the upper half of the RFC's 128-bit counter is
// always zero.
void Compress(std::array<std::uint64_t, 8>& _h, const std::uint8_t* _block, std::uint64_t _offsetBytes, bool _isLastBlock) noexcept
{
  std::array<std::uint64_t, 16> m{};
  for (std::size_t index = 0; index < 16; ++index)
  {
    m[index] = CoreLibrary::LoadLe64(_block + index * 8);
  }

  std::array<std::uint64_t, 16> v{};
  for (std::size_t index = 0; index < 8; ++index)
  {
    v[index] = _h[index];
    v[index + 8] = INITIALIZATION_VECTOR[index];
  }
  v[12] ^= _offsetBytes;
  if (_isLastBlock)
  {
    v[14] = ~v[14];
  }

  for (std::size_t round = 0; round < ROUND_COUNT; ++round)
  {
    const std::array<std::uint8_t, 16>& s = SIGMA[round % SIGMA.size()];
    Mix(v, 0, 4, 8, 12, m[s[0]], m[s[1]]);
    Mix(v, 1, 5, 9, 13, m[s[2]], m[s[3]]);
    Mix(v, 2, 6, 10, 14, m[s[4]], m[s[5]]);
    Mix(v, 3, 7, 11, 15, m[s[6]], m[s[7]]);
    Mix(v, 0, 5, 10, 15, m[s[8]], m[s[9]]);
    Mix(v, 1, 6, 11, 12, m[s[10]], m[s[11]]);
    Mix(v, 2, 7, 8, 13, m[s[12]], m[s[13]]);
    Mix(v, 3, 4, 9, 14, m[s[14]], m[s[15]]);
  }

  for (std::size_t index = 0; index < 8; ++index)
  {
    _h[index] ^= v[index] ^ v[index + 8];
  }
}

// Copies `_byteCount` bytes of the message that is `_first` followed by `_second`, from `_offsetBytes` on. The caller
// asks for no more than the message has.
void CopyFromBoth(std::span<const std::uint8_t> _first, std::span<const std::uint8_t> _second, std::size_t _offsetBytes,
                  std::size_t _byteCount, std::uint8_t* _out) noexcept
{
  std::size_t copiedBytes = 0;
  if (_offsetBytes < _first.size())
  {
    copiedBytes = std::min(_byteCount, _first.size() - _offsetBytes);
    if (copiedBytes != 0)
    {
      std::memcpy(_out, _first.data() + _offsetBytes, copiedBytes);
    }
  }
  if (copiedBytes < _byteCount)
  {
    std::memcpy(_out + copiedBytes, _second.data() + (_offsetBytes + copiedBytes - _first.size()), _byteCount - copiedBytes);
  }
}

} // namespace

bool Blake2b(std::span<const std::uint8_t> _message, std::span<std::uint8_t> _outHash) noexcept
{
  return Blake2b(std::span<const std::uint8_t>(), _message, _outHash);
}

bool Blake2b(std::span<const std::uint8_t> _first, std::span<const std::uint8_t> _second, std::span<std::uint8_t> _outHash) noexcept
{
  if (_outHash.empty() || _outHash.size() > BLAKE2B_MAX_HASH_BYTES)
  {
    return false;
  }

  // RFC 7693 section 2.5: the parameter block, for no key: 0x0101kknn with kk zero and nn the size of the result.
  std::array<std::uint64_t, 8> h = INITIALIZATION_VECTOR;
  h[0] ^= 0x01010000u ^ static_cast<std::uint64_t>(_outHash.size());

  // Every block but the last is compressed as it stands. The last is whatever remains, 1 to 128 bytes, or none at all
  // for an empty message, filled up with zeros: a message that ends on a block boundary still ends with a full block
  // and not with an empty one. A block that lies in one part is read where it is; the one block that can lie across
  // both is put together first.
  const std::size_t messageBytes = _first.size() + _second.size();
  std::array<std::uint8_t, BLOCK_BYTES> block{};
  std::size_t offsetBytes = 0;
  while (messageBytes - offsetBytes > BLOCK_BYTES)
  {
    const std::uint8_t* whole = block.data();
    if (offsetBytes >= _first.size())
    {
      whole = _second.data() + (offsetBytes - _first.size());
    }
    else if (_first.size() - offsetBytes >= BLOCK_BYTES)
    {
      whole = _first.data() + offsetBytes;
    }
    else
    {
      CopyFromBoth(_first, _second, offsetBytes, BLOCK_BYTES, block.data());
    }
    offsetBytes += BLOCK_BYTES;
    Compress(h, whole, offsetBytes, false);
  }

  std::array<std::uint8_t, BLOCK_BYTES> lastBlock{};
  CopyFromBoth(_first, _second, offsetBytes, messageBytes - offsetBytes, lastBlock.data());
  Compress(h, lastBlock.data(), messageBytes, true);

  std::array<std::uint8_t, BLAKE2B_MAX_HASH_BYTES> wholeHash{};
  for (std::size_t index = 0; index < 8; ++index)
  {
    CoreLibrary::StoreLe64(wholeHash.data() + index * 8, h[index]);
  }
  std::memcpy(_outHash.data(), wholeHash.data(), _outHash.size());
  return true;
}

Hash256 Blake2b256(std::span<const std::uint8_t> _message) noexcept
{
  Hash256 hash{};
  // The size is one Blake2b accepts, so it can't refuse.
  static_cast<void>(Blake2b(_message, hash));
  return hash;
}

} // namespace Neuron::Crypto
