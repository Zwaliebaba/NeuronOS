// Crypto/EcdsaP256.h
//
// Checking ECDSA on the curve P-256, as FIPS 186-5 section 6.4.2 specifies it, given the digest (ADR-102). It is here
// for the keys that live in hardware, a TPM and a security key, which sign with it and with little else. Nothing here
// signs, and no key of P-256 that signs is ever made or held in software. The numbers that Crypto/P256Agreement.h
// multiplies a point by are a lock's and sign nothing (ADR-146).
//
// This is the primitive. Nothing outside this project and its tests calls it: a signature is checked through
// Crypto/Signature.h, over the hash of a thing (AGENTS.md R28).
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::Crypto
{

/// A public key is SEC 1's uncompressed point: 0x04, then x and y, 32 bytes each, big-endian (ADR-103).
inline constexpr std::size_t ECDSA_P256_PUBLIC_KEY_BYTES = 65;
/// A signature is r followed by s, 32 bytes each, big-endian: IEEE P1363's form, not DER (ADR-103).
inline constexpr std::size_t ECDSA_P256_SIGNATURE_BYTES = 64;
inline constexpr std::size_t ECDSA_P256_DIGEST_BYTES = 32;

/// Whether `_publicKey` is a public key: the uncompressed form, both coordinates below p, and the point on the curve.
/// P-256's cofactor is one, so a point on the curve that is not the point at infinity, which this form can't spell, is
/// in the group (SP 800-186 appendix D.1.1.2's full validation).
[[nodiscard]] bool IsEcdsaP256PublicKey(std::span<const std::uint8_t, ECDSA_P256_PUBLIC_KEY_BYTES> _publicKey) noexcept;

/// Whether `_signature` is one that `_publicKey` made on `_digest`. The digest is e of FIPS 186-5: the 32 bytes taken as
/// a number, which is what a TPM and a security key sign once they have hashed, or were handed the hash. ADR-102 fixes
/// the verifier's choices, and they never change under this algorithm's number:
///
///  - The public key passes IsEcdsaP256PublicKey.
///  - r and s are each at least 1 and below the group's order n.
///  - u1·G + u2·Q is not the point at infinity, and its x, reduced modulo n, is r.
///
/// Both (r, s) and (r, n - s) are genuine: a signature is not unique, and nothing names one by its hash. Nothing here is
/// secret, and the time taken says which check failed.
[[nodiscard]] bool VerifyEcdsaP256(std::span<const std::uint8_t, ECDSA_P256_PUBLIC_KEY_BYTES> _publicKey,
                                   std::span<const std::uint8_t, ECDSA_P256_DIGEST_BYTES> _digest,
                                   std::span<const std::uint8_t, ECDSA_P256_SIGNATURE_BYTES> _signature) noexcept;

} // namespace Neuron::Crypto
