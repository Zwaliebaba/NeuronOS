// Crypto/SlhDsa.h
//
// SLH-DSA as FIPS 205 specifies it, with the parameter set SLH-DSA-SHA2-128s (ADR-031). It rests on SHA-256 alone, and a
// key signs as often as it is asked to: its security holds for up to 2^64 signatures, and it keeps no state.
//
// This is the primitive. Nothing outside this project and its tests calls it: everything else goes through
// Crypto/HashBasedSigningKey.h and Crypto/Signature.h, over the hash of a thing (AGENTS.md R28).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::Crypto
{

// n = 16.
inline constexpr std::size_t SLHDSA_SEED_BYTES = 16;
inline constexpr std::size_t SLHDSA_PUBLIC_KEY_BYTES = 32;
inline constexpr std::size_t SLHDSA_SIGNATURE_BYTES = 7856;
// FIPS 205 section 10.2: a context string has at most 255 bytes.
inline constexpr std::size_t SLHDSA_CONTEXT_BYTES_MAX = 255;

/// The three seeds a private key is (section 9.1): SK.seed and SK.prf are secret, PK.seed is public. The rest of both
/// keys is worked out from them. Whoever holds one wipes it.
struct SlhDsaSeeds
{
  std::array<std::uint8_t, SLHDSA_SEED_BYTES> secretSeed{};
  std::array<std::uint8_t, SLHDSA_SEED_BYTES> secretPrf{};
  std::array<std::uint8_t, SLHDSA_SEED_BYTES> publicSeed{};
};

/// The public key, PK.seed followed by PK.root (Algorithm 18, slh_keygen_internal).
void MakeSlhDsaPublicKey(const SlhDsaSeeds& _seeds, std::span<std::uint8_t, SLHDSA_PUBLIC_KEY_BYTES> _outPublicKey) noexcept;

/// Signs `_message` without the prefix of section 10.2 (Algorithm 19, slh_sign_internal). `_randomness` is addrnd, or
/// empty for the deterministic variant, which uses PK.seed in its place. `_publicKey` is the key that MakeSlhDsaPublicKey
/// made from these seeds.
void SignSlhDsaInternal(const SlhDsaSeeds& _seeds, std::span<const std::uint8_t, SLHDSA_PUBLIC_KEY_BYTES> _publicKey,
                        std::span<const std::uint8_t> _message, std::span<const std::uint8_t> _randomness,
                        std::span<std::uint8_t, SLHDSA_SIGNATURE_BYTES> _outSignature) noexcept;

/// Signs `_message` under `_context` (Algorithm 22, slh_sign, without hashing first). False, with nothing written, for a
/// context longer than 255 bytes or randomness that is neither empty nor 16 bytes.
[[nodiscard]] bool SignSlhDsa(const SlhDsaSeeds& _seeds, std::span<const std::uint8_t, SLHDSA_PUBLIC_KEY_BYTES> _publicKey,
                              std::span<const std::uint8_t> _message, std::span<const std::uint8_t> _context,
                              std::span<const std::uint8_t> _randomness,
                              std::span<std::uint8_t, SLHDSA_SIGNATURE_BYTES> _outSignature) noexcept;

/// Whether `_signature` is one that `_publicKey` made on `_message` without the prefix (Algorithm 20,
/// slh_verify_internal). Nothing here is secret.
[[nodiscard]] bool VerifySlhDsaInternal(std::span<const std::uint8_t, SLHDSA_PUBLIC_KEY_BYTES> _publicKey,
                                        std::span<const std::uint8_t> _message,
                                        std::span<const std::uint8_t, SLHDSA_SIGNATURE_BYTES> _signature) noexcept;

/// Whether `_signature` is one that `_publicKey` made on `_message` under `_context` (Algorithm 24, slh_verify). False for
/// a context longer than 255 bytes.
[[nodiscard]] bool VerifySlhDsa(std::span<const std::uint8_t, SLHDSA_PUBLIC_KEY_BYTES> _publicKey, std::span<const std::uint8_t> _message,
                                std::span<const std::uint8_t> _context,
                                std::span<const std::uint8_t, SLHDSA_SIGNATURE_BYTES> _signature) noexcept;

} // namespace Neuron::Crypto
