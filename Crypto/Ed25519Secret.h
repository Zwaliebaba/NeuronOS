// Crypto/Ed25519Secret.h
//
// What an Ed25519 private key is once it has been worked out from its seed. It has a header of its own so that a type
// can hold one without the primitive's header coming along (ADR-030).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace Neuron::Crypto
{

inline constexpr std::size_t ED25519_SEED_BYTES = 32;
inline constexpr std::size_t ED25519_PUBLIC_KEY_BYTES = 32;
inline constexpr std::size_t ED25519_SIGNATURE_BYTES = 64;

/// RFC 8032 section 5.1.5's scalar s and section 5.1.6's prefix, both secret, and the public key they belong to. The
/// public key is kept with them, and never taken from a caller: signing one message under two public keys gives the
/// private key away. Whoever holds one wipes it.
struct Ed25519Secret
{
  std::array<std::uint8_t, 32> scalar{};
  std::array<std::uint8_t, 32> prefix{};
  std::array<std::uint8_t, ED25519_PUBLIC_KEY_BYTES> publicKey{};
};

} // namespace Neuron::Crypto
