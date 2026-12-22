// Crypto/Hkdf.cpp
//
// Written from RFC 2104 section 2 and RFC 5869 section 2. The names ipad, opad, T(n) and the counter are theirs.
#include "pch.h"
#include "Crypto/Hkdf.h"
#include "Crypto/Blake2b.h"
#include "Crypto/SecureWipe.h"

#include <algorithm>
#include <array>

namespace Neuron::Crypto
{

namespace
{

constexpr std::uint8_t IPAD = 0x36;
constexpr std::uint8_t OPAD = 0x5C;

} // namespace

void HmacBlake2b(std::span<const std::uint8_t> _key, std::span<const std::span<const std::uint8_t>> _message,
                 std::span<std::uint8_t, HMAC_BYTES> _outMac) noexcept
{
  // A key longer than a block is hashed first, and a shorter one is filled up with zeros.
  std::array<std::uint8_t, BLAKE2B_BLOCK_BYTES> innerPad{};
  if (_key.size() > innerPad.size())
  {
    Blake2bStream keyStream;
    keyStream.Add(_key);
    keyStream.Finish(std::span(innerPad).first<HMAC_BYTES>());
  }
  else
  {
    std::ranges::copy(_key, innerPad.begin());
  }
  std::array<std::uint8_t, BLAKE2B_BLOCK_BYTES> outerPad = innerPad;
  for (std::size_t index = 0; index < innerPad.size(); ++index)
  {
    innerPad[index] = static_cast<std::uint8_t>(innerPad[index] ^ IPAD);
    outerPad[index] = static_cast<std::uint8_t>(outerPad[index] ^ OPAD);
  }

  std::array<std::uint8_t, HMAC_BYTES> innerHash{};
  Blake2bStream inner;
  inner.Add(innerPad);
  for (const std::span<const std::uint8_t> piece : _message)
  {
    inner.Add(piece);
  }
  inner.Finish(innerHash);

  Blake2bStream outer;
  outer.Add(outerPad);
  outer.Add(innerHash);
  outer.Finish(_outMac);

  SecureWipeObject(innerPad);
  SecureWipeObject(outerPad);
  SecureWipeObject(innerHash);
}

void HkdfExtract(std::span<const std::uint8_t> _salt, std::span<const std::uint8_t> _inputKey, SecretBytes<HMAC_BYTES>& _outKey) noexcept
{
  // The RFC's default salt is a hash's length of zeros, which HMAC fills up to the same block as no bytes at all.
  const std::array<std::span<const std::uint8_t>, 1> message{_inputKey};
  HmacBlake2b(_salt, message, _outKey.Fill());
}

bool HkdfExpand(std::span<const std::uint8_t> _key, std::span<const std::uint8_t> _info, std::span<std::uint8_t> _out) noexcept
{
  if (_out.size() > HKDF_MAX_OUTPUT_BYTES)
  {
    return false;
  }
  // T(n) is the MAC of T(n-1), the info and the number n as one byte. T(0) is empty.
  std::array<std::uint8_t, HMAC_BYTES> previous{};
  std::span<const std::uint8_t> previousBytes;
  std::array<std::uint8_t, 1> counter{};
  while (!_out.empty())
  {
    ++counter[0];
    const std::array<std::span<const std::uint8_t>, 3> message{previousBytes, _info, counter};
    HmacBlake2b(_key, message, previous);
    previousBytes = previous;
    const std::size_t takenBytes = std::min(_out.size(), previous.size());
    std::copy_n(previous.begin(), takenBytes, _out.begin());
    _out = _out.subspan(takenBytes);
  }
  SecureWipeObject(previous);
  return true;
}

} // namespace Neuron::Crypto
