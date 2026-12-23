// Crypto/SecurityKeySignature.h
//
// The signature of a security key, a root key's (ADR-104). A security key does not sign the hash it is asked about. It
// signs what it says itself, its authenticator data, followed by the hash of a text that holds the hash it was asked
// about, its client data. W3C's Web Authentication specifies both. So a signature carries the two, and the authenticator
// data says whether the key was touched and whether it had checked who touched it, by a PIN or by a fingerprint.
//
// VerifySignature takes these signatures too, and refuses one made without the touch or without the check. Whoever may
// accept less asks here, where the answer says what was done, and judges it.
#pragma once

#include "Crypto/Hash256.h"
#include "Crypto/Signature.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::Crypto
{

/// A public key is ECDSA's 65 bytes, as ADR-103 writes them, followed by SHA-256 of the name the key was made for:
/// WebAuthn's RP ID, which a security key puts into everything it signs and never changes for a key.
inline constexpr std::size_t SECURITY_KEY_PUBLIC_KEY_BYTES = 65 + HASH256_BYTES;

/// Authenticator data without extensions, and the most that it and the client data may have.
inline constexpr std::size_t AUTHENTICATOR_DATA_BYTES_MIN = 37;
inline constexpr std::size_t AUTHENTICATOR_DATA_BYTES_MAX = 1024;
inline constexpr std::size_t CLIENT_DATA_BYTES_MAX = 1024;

/// What a signature is made of, held by somebody else. Its bytes are r and s, the size of the authenticator data as four
/// bytes, little-endian, the authenticator data, and the client data to the end.
struct SecurityKeySignatureParts
{
  std::span<const std::uint8_t> ecdsa;
  std::span<const std::uint8_t> authenticatorData;
  std::span<const std::uint8_t> clientData;
};

/// The parts of `_signature`, or nothing when it is not of that form. It says nothing about whether a key made it.
[[nodiscard]] std::optional<SecurityKeySignatureParts> ReadSecurityKeySignature(std::span<const std::uint8_t> _signature) noexcept;

/// The bytes of a signature, for the port that got the parts from the hardware. Nothing when ReadSecurityKeySignature
/// would refuse them.
[[nodiscard]] std::optional<std::vector<std::uint8_t>> WriteSecurityKeySignature(const SecurityKeySignatureParts& _parts);

/// What a security key says about one use of itself. It is as true as the key is honest.
struct SecurityKeyUse
{
  /// Somebody touched it: WebAuthn's user presence.
  bool isTouched = false;
  /// It checked who that was: WebAuthn's user verification. A PIN and a key's own fingerprint reader give the same answer.
  bool isUserVerified = false;
  /// Its private key can be copied to another device, as a passkey that is synchronized can: WebAuthn's backup
  /// eligibility, which is the same in every signature of a key.
  bool isCopyable = false;
};

/// Whether `_publicKey` made `_signature` over `_hash`, as VerifySignature says it, and in `_outUse` what the key said
/// about it. It is for SignatureAlgorithm::SecurityKeyP256 and refuses every other algorithm this build knows. A
/// signature made without a touch or without the PIN is genuine here, so a caller that needs either has to look. `_outUse`
/// says no to everything unless the answer is None.
[[nodiscard]] SignatureFault VerifySecurityKeySignature(const PublicKeyView& _publicKey, const Hash256& _hash,
                                                        const SignatureView& _signature, SecurityKeyUse& _outUse) noexcept;

} // namespace Neuron::Crypto
