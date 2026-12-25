// Tests/CryptoTests/KnownP256Key.h
//
// A key on P-256 that everybody knows, for signatures that the tests make themselves.
//
// P-256 is never signed with in software here, so the tests use a key that needs no multiplying of points. With the
// private key 1 the public key is the curve's base point G, and with the nonce 1 so is the point a signature names. Then r
// is G's x, and s is the digest plus r. That is a genuine signature, by a key that everybody knows.
#pragma once

#include "Crypto/Sha256.h"
#include "Tests/CryptoTests/TestBytes.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::CryptoTests
{

using Number = std::array<std::uint8_t, 32>;

inline constexpr Number KNOWN_KEY_X = HexBytes<32>("6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296");
inline constexpr Number KNOWN_KEY_Y = HexBytes<32>("4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5");
inline constexpr Number ORDER = HexBytes<32>("ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551");

inline Number Sha256Of(std::span<const std::uint8_t> _bytes)
{
  Crypto::Sha256 sha;
  sha.Update(_bytes);
  Number hash{};
  sha.Finish(hash);
  return hash;
}

inline void Append(Bytes& _bytes, std::span<const std::uint8_t> _more)
{
  _bytes.insert(_bytes.end(), _more.begin(), _more.end());
}

// `_left` + `_right` modulo the group's order, for a right below it.
inline Number AddModuloOrder(const Number& _left, const Number& _right)
{
  std::array<unsigned, 33> sum{};
  for (std::size_t index = 32; index-- > 0;)
  {
    const unsigned digit = sum[index + 1] + _left[index] + _right[index];
    sum[index + 1] = digit & 0xFFu;
    sum[index] = digit >> 8u;
  }
  // The sum is below three times the order, so two subtractions are enough.
  for (int round = 0; round < 2; ++round)
  {
    std::array<unsigned, 33> difference{};
    unsigned borrow = 0;
    for (std::size_t index = 33; index-- > 0;)
    {
      const unsigned digit = sum[index] - (index == 0 ? 0u : ORDER[index - 1]) - borrow;
      difference[index] = digit & 0xFFu;
      borrow = (digit >> 8u) & 1u;
    }
    if (borrow == 0)
    {
      sum = difference;
    }
  }
  Number result{};
  std::transform(sum.begin() + 1, sum.end(), result.begin(), [](unsigned _digit) { return static_cast<std::uint8_t>(_digit); });
  return result;
}

/// r and s of a security key's signature over the two (ADR-104).
inline Bytes SignWithKnownKey(std::span<const std::uint8_t> _authenticatorData, std::span<const std::uint8_t> _clientData)
{
  Bytes message = ToBytes(_authenticatorData);
  Append(message, Sha256Of(_clientData));
  Bytes signature = ToBytes(KNOWN_KEY_X);
  Append(signature, AddModuloOrder(Sha256Of(message), KNOWN_KEY_X));
  return signature;
}

} // namespace Neuron::CryptoTests
