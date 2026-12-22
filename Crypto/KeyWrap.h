// Crypto/KeyWrap.h
//
// Wrapping a key for a reader, so that only the reader's private key gets it out (ADR-039, Design/Objects.md, "What the
// algorithms must give"). It is HPKE (RFC 9180, and draft-ietf-hpke-hpke, which adds the one-stage derivation), base
// mode, one message to a key: X-Wing, SHAKE256 and ChaCha20-Poly1305.
//
// A wrap says nothing about who made it. Whoever reads one takes that from the signed record it is in.
#pragma once

#include "Crypto/ChaCha20Poly1305.h"
#include "Crypto/SecretBytes.h"
#include "Crypto/XWing.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::Crypto
{

/// The number of this wrap, suite and all, where a record names the algorithm of a key or of a wrap (AGENTS.md R28). Those
/// that wrap are numbered from 256 on and those that sign below it, so that no key can be taken for the other sort.
inline constexpr std::uint32_t WRAP_ALGORITHM_XWING = 257;

/// What wrapping adds to the size of what is wrapped: the encapsulation, which goes in front, and the tag, behind.
inline constexpr std::size_t WRAP_OVERHEAD_BYTES = XWING_CIPHERTEXT_BYTES + AEAD_TAG_BYTES;
/// The most `_info` may have: its size goes into the derivation as two bytes.
inline constexpr std::size_t WRAP_MAX_INFO_BYTES = 65535;

/// Encrypts `_plaintext` for whoever holds the private key of `_reader` into `_outWrapped`, which is
/// WRAP_OVERHEAD_BYTES larger and overlaps nothing. `_info` says what the wrap is for, and opening wants the same
/// bytes: the object and the epoch, for a content key. `_random` is 64 bytes of the platform's generator, used for this
/// wrap and nothing else. False, with nothing written, when `_reader` is not a public key or a size is wrong.
[[nodiscard]] bool WrapFor(std::span<const std::uint8_t, XWING_PUBLIC_KEY_BYTES> _reader, std::span<const std::uint8_t> _info,
                           std::span<const std::uint8_t> _associated, std::span<const std::uint8_t> _plaintext,
                           std::span<const std::uint8_t, XWING_RANDOM_BYTES> _random, std::span<std::uint8_t> _outWrapped) noexcept;

/// Decrypts what WrapFor made, into `_outPlaintext`, which is WRAP_OVERHEAD_BYTES smaller and overlaps nothing. False,
/// with zeros in `_outPlaintext`, when it was not made for this key, this info and this associated data.
[[nodiscard]] bool Unwrap(const XWingPrivateKey& _reader, std::span<const std::uint8_t> _info, std::span<const std::uint8_t> _associated,
                          std::span<const std::uint8_t> _wrapped, std::span<std::uint8_t> _outPlaintext) noexcept;

} // namespace Neuron::Crypto
