// Crypto/SigningKey.h
//
// A key held in software that signs: a working key, and a device's key where a software key stands in for the hardware
// one (Design/Identity.md, ADR-030). It signs the hash of a thing and nothing else (AGENTS.md R28).
//
// Only the identity broker's process holds one (AGENTS.md R26).
#pragma once

#include "Crypto/Ed25519Secret.h"
#include "Crypto/Hash256.h"
#include "Crypto/Signature.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::Crypto
{

class SigningKey
{
public:
  /// The Ed25519 key that `_seed` is. The seed is 32 bytes from the platform's generator, through the port, and the
  /// caller wipes its own copy. The same seed is always the same key.
  explicit SigningKey(std::span<const std::uint8_t, ED25519_SEED_BYTES> _seed) noexcept;

  /// Wipes the key.
  ~SigningKey();

  // A key has one place, so that wiping it there is wiping it.
  SigningKey(const SigningKey&) = delete;
  SigningKey& operator=(const SigningKey&) = delete;

  [[nodiscard]] SignatureAlgorithm Algorithm() const noexcept;

  /// The public key. Its bytes are this object's, and last as long as it does.
  [[nodiscard]] PublicKeyView PublicKey() const noexcept;

  /// How many bytes a signature by this key has.
  [[nodiscard]] std::size_t SignatureBytes() const noexcept;

  /// Signs `_hash` into `_outSignature`, which has exactly SignatureBytes() bytes. False, with nothing written, when it
  /// has not.
  [[nodiscard]] bool Sign(const Hash256& _hash, std::span<std::uint8_t> _outSignature) const noexcept;

private:
  Ed25519Secret m_secret;
};

} // namespace Neuron::Crypto
