// Crypto/Hkdf.h
//
// Deriving keys from a key: HMAC (RFC 2104) and HKDF (RFC 5869) over BLAKE2b with a 64-byte result (ADR-038). HMAC is
// also what authenticates stored content (Crypto/ContentCipher.h), and HKDF with these parts is the one the session's
// handshake prescribes.
//
// Neither names or signs a thing, so what they hash has no kind in front of it (AGENTS.md R28): each result is under a
// key, and says what it is for through `_info`.
#pragma once

#include "Crypto/SecretBytes.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::Crypto
{

inline constexpr std::size_t HMAC_BYTES = 64;
// RFC 5869 section 2.3: a result has at most 255 blocks.
inline constexpr std::size_t HKDF_MAX_OUTPUT_BYTES = 255 * HMAC_BYTES;

/// HMAC over a message that is the pieces of `_message`, one after another. Whoever calls it makes sure that the
/// division can be told from the bytes, where the division matters.
void HmacBlake2b(std::span<const std::uint8_t> _key, std::span<const std::span<const std::uint8_t>> _message,
                 std::span<std::uint8_t, HMAC_BYTES> _outMac) noexcept;

/// RFC 5869 section 2.2: gathers what is secret in `_inputKey` into one key. An empty salt is the RFC's default.
void HkdfExtract(std::span<const std::uint8_t> _salt, std::span<const std::uint8_t> _inputKey, SecretBytes<HMAC_BYTES>& _outKey) noexcept;

/// RFC 5869 section 2.3: as many bytes as `_out` has, bound to `_info`. `_key` is a key already: from HkdfExtract, or
/// at least 32 bytes that nobody can guess. False, with nothing written, when more than HKDF_MAX_OUTPUT_BYTES are asked.
[[nodiscard]] bool HkdfExpand(std::span<const std::uint8_t> _key, std::span<const std::uint8_t> _info,
                              std::span<std::uint8_t> _out) noexcept;

} // namespace Neuron::Crypto
