// Crypto/Ed25519.h
//
// Ed25519 as RFC 8032 section 5.1 specifies it: the plain variant, without a context and without hashing first
// (ADR-030). This is the primitive, which signs the bytes it is given. Nothing outside this project and its tests
// calls it: a signature is made over the hash of a thing, which says the thing's kind (AGENTS.md R28), through
// Crypto/SigningKey.h, and checked through Crypto/Signature.h.
#pragma once

#include "Crypto/Ed25519Secret.h"

#include <cstdint>
#include <span>

namespace Neuron::Crypto
{

/// Works out the private and the public key from the 32 random bytes that are the key (section 5.1.5).
void ExpandEd25519(std::span<const std::uint8_t, ED25519_SEED_BYTES> _seed, Ed25519Secret& _outSecret) noexcept;

/// Signs `_message` (section 5.1.6). One key and one message have one signature: no randomness is used.
void SignEd25519(const Ed25519Secret& _secret, std::span<const std::uint8_t> _message,
                 std::span<std::uint8_t, ED25519_SIGNATURE_BYTES> _outSignature) noexcept;

/// Whether `_signature` is one that `_publicKey` made on `_message`. RFC 8032 leaves a verifier choices, and two that
/// choose differently disagree about signatures made to be disagreed about. Every device has to give the same answer
/// (AGENTS.md R21), so ADR-030 fixes them, and they never change under this algorithm's number:
///
///  - S is below the group's order L.
///  - The public key and R are each the one encoding of a point on the curve.
///  - The public key is not one of the eight points of small order.
///  - [8][S]B = [8]R + [8][k]A: the equation with the cofactor, which is the one RFC 8032 and FIPS 186-5 give.
///
/// Nothing here is secret, and the time taken says which check failed.
[[nodiscard]] bool VerifyEd25519(std::span<const std::uint8_t, ED25519_PUBLIC_KEY_BYTES> _publicKey, std::span<const std::uint8_t> _message,
                                 std::span<const std::uint8_t, ED25519_SIGNATURE_BYTES> _signature) noexcept;

} // namespace Neuron::Crypto
