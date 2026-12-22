// Crypto/HashBasedSigningKey.h
//
// The fallback key: a key whose scheme rests on a hash alone, SLH-DSA-SHA2-128s (Design/Identity.md, "The fallback key";
// ADR-031). It signs the hash of a thing and nothing else (AGENTS.md R28).
//
// No device keeps one. It is made with the identity, written down, and typed in again for an event it signs, so an
// object of this class lasts for one of those moments. It may sign more than once, and signing twice gives nothing away.
#pragma once

#include "Crypto/Hash256.h"
#include "Crypto/Signature.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::Crypto
{

/// What is written down: FIPS 205's SK.seed, SK.prf and PK.seed, 16 bytes each, in that order.
inline constexpr std::size_t HASH_BASED_SECRET_BYTES = 48;
inline constexpr std::size_t HASH_BASED_PUBLIC_KEY_BYTES = 32;

class HashBasedSigningKey
{
public:
  /// The key that `_secret` is: 48 bytes from the platform's generator, through the port. The caller wipes its own copy.
  /// The same bytes are always the same key. Making one takes as long as a signature, about a second.
  explicit HashBasedSigningKey(std::span<const std::uint8_t, HASH_BASED_SECRET_BYTES> _secret) noexcept;

  /// Wipes the key.
  ~HashBasedSigningKey();

  HashBasedSigningKey(const HashBasedSigningKey&) = delete;
  HashBasedSigningKey& operator=(const HashBasedSigningKey&) = delete;

  [[nodiscard]] SignatureAlgorithm Algorithm() const noexcept;

  /// The public key. Only its hash goes into the key-event log until the key is used. Its bytes are this object's, and
  /// last as long as it does.
  [[nodiscard]] PublicKeyView PublicKey() const noexcept;

  /// How many bytes a signature by this key has.
  [[nodiscard]] std::size_t SignatureBytes() const noexcept;

  /// Signs `_hash` into `_outSignature`, which has exactly SignatureBytes() bytes. False, with nothing written, when it
  /// has not. Signing is deterministic: the same hash again gives the same signature.
  [[nodiscard]] bool Sign(const Hash256& _hash, std::span<std::uint8_t> _outSignature) const noexcept;

private:
  std::array<std::uint8_t, HASH_BASED_SECRET_BYTES> m_secret{};
  std::array<std::uint8_t, HASH_BASED_PUBLIC_KEY_BYTES> m_publicKey{};
};

} // namespace Neuron::Crypto
