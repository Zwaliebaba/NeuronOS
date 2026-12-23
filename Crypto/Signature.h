// Crypto/Signature.h
//
// Checking a signature, whatever made it (AGENTS.md R28, ADR-030). A key and a signature each arrive as an algorithm
// and some bytes, and a signature is always over the hash of a thing, which says the thing's kind (Crypto/HashKind.h).
//
// What this answers is whether the key made the signature. Whether the key counts, and whether your devices accept its
// algorithm, is in the key-event log (Design/Identity.md, "Keys, signatures and algorithms"), and a caller asks that
// first: that this build can check an algorithm is no reason to accept it.
#pragma once

#include "Crypto/Hash256.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::Crypto
{

/// How a key signs. The number goes into every format that holds a key or a signature. One is never changed or used
/// again, zero is never an algorithm, and a change to what an algorithm accepts is a new number. A value read from
/// another machine may be none of these.
enum class SignatureAlgorithm : std::uint32_t
{
  /// RFC 8032's Ed25519, with ADR-030's choices for checking one. A public key has 32 bytes and a signature 64.
  Ed25519 = 1,
  /// FIPS 205's SLH-DSA-SHA2-128s, for the fallback key (ADR-031): slh_sign with an empty context, over the hash, not
  /// hashed first. A public key has 32 bytes and a signature 7,856.
  SlhDsaSha2Small128 = 2,
  /// FIPS 186-5's ECDSA on P-256, checked only, for keys in a TPM (ADR-102). The hash is the digest itself: nothing hashes
  /// it again. A public key is SEC 1's uncompressed point, 65 bytes, and a signature is r and s, 64 bytes (ADR-103).
  EcdsaP256 = 3,
  /// What a security key signs, checked only, for root keys: ECDSA on P-256 over WebAuthn's authenticator data and client
  /// data, which holds the hash (ADR-104). Crypto/SecurityKeySignature.h has the format, and says whether the key was
  /// touched and had checked who touched it.
  SecurityKeyP256 = 4
};

/// Whether this build can check `_algorithm`.
[[nodiscard]] bool IsKnownSignatureAlgorithm(SignatureAlgorithm _algorithm) noexcept;

// The ceilings a length from outside is checked against before anything is allocated for it (AGENTS.md R16, R28). They
// are for the largest algorithm the design allows for, not for those above: ML-DSA-87's public key has 2,592 bytes, and
// the largest signature of FIPS 205 has 49,856.
inline constexpr std::size_t PUBLIC_KEY_BYTES_MAX = 4096;
inline constexpr std::size_t SIGNATURE_BYTES_MAX = 65536;

/// A public key somebody else holds the bytes of.
struct PublicKeyView
{
  SignatureAlgorithm algorithm;
  std::span<const std::uint8_t> bytes;
};

/// A signature somebody else holds the bytes of.
struct SignatureView
{
  SignatureAlgorithm algorithm;
  std::span<const std::uint8_t> bytes;
};

enum class SignatureFault : std::uint32_t
{
  /// The key made this signature over this hash.
  None,
  /// This build does not know the algorithm of the key or of the signature, and so can't say. It is the outcome
  /// "unsupported version" (Design/Failure.md), and never a no.
  UnsupportedAlgorithm,
  /// It did not: the signature is another key's, over another hash or of another algorithm than the key, or one of the
  /// two is not a key or a signature at all. VerifySignature also refuses a security key's signature that was made without
  /// a touch or without the PIN (ADR-104).
  Refused
};

/// Whether `_signature` was made by `_publicKey` over `_hash`, and, if the key is a security key, with a touch and its PIN.
/// A caller for whom less is enough asks VerifySecurityKeySignature.
[[nodiscard]] SignatureFault VerifySignature(const PublicKeyView& _publicKey, const Hash256& _hash,
                                             const SignatureView& _signature) noexcept;

} // namespace Neuron::Crypto
