// Crypto/ChaCha20Poly1305.h
//
// The authenticated cipher ChaCha20-Poly1305 (RFC 8439 section 2.8). It breaks outright when one key meets one nonce
// twice, so it is for a key that lives in memory and dies with it: the wrap of an object's key, which is under a key
// used once, and the session, which numbers its datagrams. What is stored under a key that lasts goes through
// Crypto/ContentCipher.h, which has no nonce to repeat (ADR-038).
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::Crypto
{

inline constexpr std::size_t AEAD_KEY_BYTES = 32;
inline constexpr std::size_t AEAD_NONCE_BYTES = 12;
/// What sealing adds to the size: the tag, which goes behind.
inline constexpr std::size_t AEAD_TAG_BYTES = 16;

/// Encrypts `_plaintext` into `_outSealed`, which is AEAD_TAG_BYTES larger and overlaps nothing. False, with nothing
/// written, when a size is wrong.
[[nodiscard]] bool AeadSeal(std::span<const std::uint8_t, AEAD_KEY_BYTES> _key, std::span<const std::uint8_t, AEAD_NONCE_BYTES> _nonce,
                            std::span<const std::uint8_t> _associated, std::span<const std::uint8_t> _plaintext,
                            std::span<std::uint8_t> _outSealed) noexcept;

/// Decrypts `_sealed` into `_outPlaintext`, which is AEAD_TAG_BYTES smaller and overlaps nothing. False, with zeros in
/// `_outPlaintext`, when `_sealed` is not what AeadSeal gave for this key, nonce and associated data.
[[nodiscard]] bool AeadOpen(std::span<const std::uint8_t, AEAD_KEY_BYTES> _key, std::span<const std::uint8_t, AEAD_NONCE_BYTES> _nonce,
                            std::span<const std::uint8_t> _associated, std::span<const std::uint8_t> _sealed,
                            std::span<std::uint8_t> _outPlaintext) noexcept;

} // namespace Neuron::Crypto
