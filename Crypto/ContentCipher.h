// Crypto/ContentCipher.h
//
// How a chunk of an object is encrypted for storage (ADR-038, Design/Objects.md, "Encryption and keys").
//
// The construction is SIV: the tag is a MAC over the associated data and the plaintext, and the tag is the nonce the
// plaintext is encrypted under. The MAC is HMAC with BLAKE2b, cut to 32 bytes, and the cipher is XChaCha20. So nothing
// has to be remembered or drawn at random for a nonce, and a store that was put back to an earlier state is no danger:
// the same content under the same key gives the same ciphertext, and any other content another nonce. The tag also
// commits to the key, so that one ciphertext can't be made to open under two keys.
#pragma once

#include "Crypto/Hash256.h"
#include "Crypto/SecretBytes.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::Crypto
{

inline constexpr std::size_t CONTENT_KEY_BYTES = 32;
/// What sealing adds to the size of the content: the tag, which goes in front.
inline constexpr std::size_t CONTENT_TAG_BYTES = 32;
/// The most content one call seals: 2^32 blocks of the cipher's key stream. A chunk is far smaller, and whoever reads
/// one from outside has a ceiling of their own (AGENTS.md R16).
inline constexpr std::uint64_t CONTENT_MAX_BYTES = std::uint64_t{1} << 38u;

/// What an epoch's record says about the key it wraps, so that a reader knows the key it got out is the one every other
/// reader has. It gives nothing of the key away, which is 32 bytes from the platform's generator.
[[nodiscard]] Hash256 CommitToEpochKey(const SecretBytes<CONTENT_KEY_BYTES>& _epochKey) noexcept;

/// What one writer encrypts under, in one epoch of one object. Two writers never have the same one.
class WriterKey
{
public:
  /// Derives the key from the object's key for the epoch, the epoch's name and the writer's device identity.
  WriterKey(const SecretBytes<CONTENT_KEY_BYTES>& _epochKey, const Hash256& _epoch, const Hash256& _writer) noexcept;

  /// Encrypts `_content` into `_outSealed`, which is CONTENT_TAG_BYTES larger and overlaps nothing. `_associated` is
  /// not encrypted and not stored: opening wants the same bytes again. False, with nothing written, when a size is
  /// wrong.
  [[nodiscard]] bool Seal(std::span<const std::uint8_t> _associated, std::span<const std::uint8_t> _content,
                          std::span<std::uint8_t> _outSealed) const noexcept;

  /// Decrypts `_sealed` into `_outContent`, which is CONTENT_TAG_BYTES smaller and overlaps nothing. False when
  /// `_sealed` is not what Seal gave for this key and this associated data, and then `_outContent` is all zeros.
  [[nodiscard]] bool Open(std::span<const std::uint8_t> _associated, std::span<const std::uint8_t> _sealed,
                          std::span<std::uint8_t> _outContent) const noexcept;

private:
  SecretBytes<32> m_macKey;
  SecretBytes<32> m_cipherKey;
};

} // namespace Neuron::Crypto
