// Crypto/X25519.cpp
//
// Written from RFC 7748 section 5: the Montgomery ladder, with the section's names. Every step does the same work
// whatever the bit of the private key: the bit only decides a swap, and the swap is made with a mask.
#include "pch.h"
#include "Crypto/X25519.h"
#include "Crypto/ConstantTime.h"
#include "Crypto/FieldElement25519.h"
#include "Crypto/SecureWipe.h"

#include <algorithm>
#include <array>

namespace Neuron::Crypto
{

namespace
{

constexpr std::size_t SCALAR_BITS = 255;
// (486662 - 2) / 4, for the curve's coefficient 486662.
constexpr std::uint32_t A24 = 121665;

} // namespace

bool X25519(std::span<const std::uint8_t, X25519_KEY_BYTES> _privateKey, std::span<const std::uint8_t, X25519_KEY_BYTES> _publicKey,
            std::span<std::uint8_t, X25519_KEY_BYTES> _outShared) noexcept
{
  // decodeScalar25519.
  std::array<std::uint8_t, X25519_KEY_BYTES> k{};
  std::ranges::copy(_privateKey, k.begin());
  k[0] = static_cast<std::uint8_t>(k[0] & 0xF8u);
  k[31] = static_cast<std::uint8_t>((k[31] & 0x7Fu) | 0x40u);

  const FieldElement25519 x1 = FieldFromBytes(_publicKey);
  FieldElement25519 x2 = FIELD_ONE;
  FieldElement25519 z2 = FIELD_ZERO;
  FieldElement25519 x3 = x1;
  FieldElement25519 z3 = FIELD_ONE;
  std::uint64_t swap = 0;
  for (std::size_t step = 0; step < SCALAR_BITS; ++step)
  {
    const std::size_t t = SCALAR_BITS - 1 - step;
    const std::uint64_t bit = (std::uint64_t{k[t / 8]} >> (t % 8)) & 1u;
    swap ^= bit;
    FieldConditionalSwap(swap, x2, x3);
    FieldConditionalSwap(swap, z2, z3);
    swap = bit;

    const FieldElement25519 a = FieldAdd(x2, z2);
    const FieldElement25519 aa = FieldSquare(a);
    const FieldElement25519 b = FieldSubtract(x2, z2);
    const FieldElement25519 bb = FieldSquare(b);
    const FieldElement25519 e = FieldSubtract(aa, bb);
    const FieldElement25519 da = FieldMultiply(FieldSubtract(x3, z3), a);
    const FieldElement25519 cb = FieldMultiply(FieldAdd(x3, z3), b);
    x3 = FieldSquare(FieldAdd(da, cb));
    z3 = FieldMultiply(x1, FieldSquare(FieldSubtract(da, cb)));
    x2 = FieldMultiply(aa, bb);
    z2 = FieldMultiply(e, FieldAdd(aa, FieldMultiplySmall(e, A24)));
  }
  FieldConditionalSwap(swap, x2, x3);
  FieldConditionalSwap(swap, z2, z3);
  std::array<std::uint8_t, X25519_KEY_BYTES> shared = FieldToBytes(FieldMultiply(x2, FieldInvert(z2)));
  std::ranges::copy(shared, _outShared.begin());

  SecureWipeObject(k);
  SecureWipeObject(x2);
  SecureWipeObject(z2);
  SecureWipeObject(x3);
  SecureWipeObject(z3);
  SecureWipeObject(swap);
  SecureWipeObject(shared);
  constexpr std::array<std::uint8_t, X25519_KEY_BYTES> ZEROS{};
  return !ConstantTimeEqual(_outShared, ZEROS);
}

void X25519PublicKey(std::span<const std::uint8_t, X25519_KEY_BYTES> _privateKey,
                     std::span<std::uint8_t, X25519_KEY_BYTES> _outPublicKey) noexcept
{
  // Section 6.1: the base point is 9. It is not of small order, so the result is never zero.
  constexpr std::array<std::uint8_t, X25519_KEY_BYTES> BASE_POINT{9};
  static_cast<void>(X25519(_privateKey, BASE_POINT, _outPublicKey));
}

} // namespace Neuron::Crypto
