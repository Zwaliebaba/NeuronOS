// Tests/CryptoTests/PlatformCrypto.h
//
// Windows's own cryptography, to hold ours against (ADR-100). It is for this suite alone: nothing that ships calls it,
// which is what AGENTS.md R14 and R15 ask.
//
// A primitive this Windows doesn't have fails the test that asked for it. Skipping it would leave a comparison that
// looks as if it had been made. All of them are there from Windows 11, version 24H2, and Windows Server 2025, with the
// updates that brought ML-KEM.
#pragma once

#include "Tests/CryptoTests/TestBytes.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace Neuron::CryptoTests
{

enum class PlatformHash
{
  Sha256,
  Sha512,
  Sha3With256Bits,
  Sha3With512Bits,
  // cSHAKE with neither a name nor a customization, which SP 800-185 section 3.3 defines to be SHAKE.
  Shake128,
  Shake256
};

/// `_hashBytes` is the length of the hash, or for SHAKE as much as is wanted.
[[nodiscard]] Bytes HashOnPlatform(PlatformHash _hash, std::span<const std::uint8_t> _message, std::size_t _hashBytes);

/// ChaCha20-Poly1305: the ciphertext followed by the tag.
[[nodiscard]] Bytes SealOnPlatform(std::span<const std::uint8_t> _key, std::span<const std::uint8_t> _nonce,
                                   std::span<const std::uint8_t> _associated, std::span<const std::uint8_t> _plaintext);

/// Nothing when the tag is refused.
[[nodiscard]] std::optional<Bytes> OpenOnPlatform(std::span<const std::uint8_t> _key, std::span<const std::uint8_t> _nonce,
                                                  std::span<const std::uint8_t> _associated, std::span<const std::uint8_t> _sealed);

using CurveKey = std::array<std::uint8_t, 32>;

[[nodiscard]] CurveKey X25519PublicKeyOnPlatform(const CurveKey& _privateKey);
[[nodiscard]] CurveKey X25519OnPlatform(const CurveKey& _privateKey, const CurveKey& _publicKey);

struct PlatformEncapsulation
{
  Bytes ciphertext;
  Bytes shared;
};

/// ML-KEM-768. A private key is its seed, d followed by z.
[[nodiscard]] Bytes MlKemPublicKeyOnPlatform(std::span<const std::uint8_t> _seed);
[[nodiscard]] PlatformEncapsulation MlKemEncapsulateOnPlatform(std::span<const std::uint8_t> _publicKey);
[[nodiscard]] Bytes MlKemDecapsulateOnPlatform(std::span<const std::uint8_t> _seed, std::span<const std::uint8_t> _ciphertext);

/// A new key on P-256 and its signature on `_digest`: x and y, then r and s, each 32 bytes, big-endian.
struct PlatformEcdsaSignature
{
  Bytes publicKey;
  Bytes signature;
};
[[nodiscard]] PlatformEcdsaSignature SignEcdsaP256OnPlatform(std::span<const std::uint8_t> _digest);
[[nodiscard]] bool VerifyEcdsaP256OnPlatform(std::span<const std::uint8_t> _publicKey, std::span<const std::uint8_t> _digest,
                                             std::span<const std::uint8_t> _signature);

/// A key on P-256 for agreeing: the private number, and the public key's x and y, 32 bytes each, big-endian.
struct PlatformP256Key
{
  Bytes privateKey;
  Bytes publicKey;
};
/// A new one, which Windows made.
[[nodiscard]] PlatformP256Key MakeP256KeyOnPlatform();
/// The x that `_key` and the point `_peerPublicKey`, an x and a y, agree on.
[[nodiscard]] Bytes P256AgreeOnPlatform(const PlatformP256Key& _key, std::span<const std::uint8_t> _peerPublicKey);

} // namespace Neuron::CryptoTests
