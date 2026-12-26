// Crypto/SecurityKeyAnswer.h
//
// Reading what a security key gives in forms of its own: the credential it has just made, and ECDSA's signature in DER.
// They are turned into the bytes of ADR-103 and ADR-104 here and nowhere else. A USB stick may say what it likes, so each
// reader takes one spelling, refuses every other and repairs nothing (ADR-103, ADR-146).
//
// The two readers work on a few hundred public bytes and allocate nothing. Neither is a reader of DER or of CBOR in
// general.
#pragma once

#include "Crypto/Hash256.h"
#include "Crypto/SecurityKeySignature.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace Neuron::Crypto
{

/// The longest ID of a credential that NeuronCore takes, because Windows couldn't be asked for a longer one (ADR-146).
inline constexpr std::size_t CREDENTIAL_ID_BYTES_MAX = 255;

/// r and s, as SecurityKeySignatureParts::ecdsa has them.
inline constexpr std::size_t SECURITY_KEY_ECDSA_BYTES = 64;

/// r and s, 32 bytes each, from DER's ECDSA-Sig-Value, by ADR-103's rules: lengths of one byte that cover exactly what is
/// there, and two positive INTEGERs in their shortest form, of at most 32 bytes without the sign's zero. Whether they are
/// below the group's order is for the check of the signature to say.
[[nodiscard]] std::optional<std::array<std::uint8_t, SECURITY_KEY_ECDSA_BYTES>>
ReadEcdsaSignatureFromDer(std::span<const std::uint8_t> _der) noexcept;

/// A credential that a security key says it has just made.
struct NewCredential
{
  /// ADR-104's bytes: a point that is on the curve, then the name's hash.
  std::array<std::uint8_t, SECURITY_KEY_PUBLIC_KEY_BYTES> publicKey{};
  /// 1 to CREDENTIAL_ID_BYTES_MAX bytes, inside the bytes that were read: whoever keeps the ID copies it.
  std::span<const std::uint8_t> id;
  /// Whether the key says that it asks for the PIN when it isn't shown the ID, and that it was asked for nothing else:
  /// credProtect at level 2 is the one extension, spelled as CTAP has it.
  bool isKeptBehindPin = false;
  /// Whether the key says that it never uses the credential without the PIN, also where it is shown the ID, that it gives
  /// secrets with it, and nothing else: credProtect at level 3 and hmac-secret are the two extensions, spelled as CTAP has
  /// them. A credential that gives a secret must say this: its ID lies readable in a lock, and a key of before CTAP 2.1
  /// may give the same secret with a touch alone (ADR-146).
  bool isOnlyUsedWithPin = false;
};

/// The credential in the authenticator data of a new one, made for the name whose SHA-256 is `_nameHash`. Nothing when it
/// was made for another name, is not a key for ECDSA on P-256, or has any other form. Nothing either when it was made
/// without a touch or without the PIN, or can be copied to another device: no credential of NeuronCore's may be (ADR-146).
///
/// None of this is signed, so it shows nothing until the credential has signed something fresh, with the PIN. Until then
/// it goes into no log, no lock and no backup. A hostile key may give a credential twice, so the caller compares the ID and
/// the key with all that it holds. Of what extensions say, only `isKeptBehindPin` and `isOnlyUsedWithPin` are read.
/// Whether the key does give secrets is found out by asking it for one.
[[nodiscard]] std::optional<NewCredential> ReadNewCredential(std::span<const std::uint8_t> _authenticatorData,
                                                             const Hash256& _nameHash) noexcept;

} // namespace Neuron::Crypto
