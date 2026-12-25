// Crypto/SecurityKeyQuestion.h
//
// What NeuronCore asks a security key (ADR-146): the name each use of a key has, and the text a key is made to sign. The
// process that asks and the broker that checks the answer both write the text themselves, so neither takes the other's
// word for it, and it is never sent between them.
#pragma once

#include "Crypto/Hash256.h"
#include "Crypto/SecurityKeySignature.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace Neuron::Crypto
{

/// A root key is one security key with a credential for each of these, and each has a name of its own. So a touch for one
/// can't be turned into an answer for another. The numbers and the names never change: a credential is bound to its name.
enum class SecurityKeyPurpose : std::uint8_t
{
  Signing = 1,
  RecoverySecret = 2,
  UnlockingSecret = 3
};

/// WebAuthn's RP ID. All end in "invalid", which RFC 6761 keeps from ever being a name on the network, so no web site can
/// ask a security key under one of them. Empty for a number that is no purpose.
[[nodiscard]] std::string_view NameOf(SecurityKeyPurpose _purpose) noexcept;

/// SHA-256 of the name, which ends a credential's public key (ADR-104).
[[nodiscard]] Hash256 NameHashOf(SecurityKeyPurpose _purpose) noexcept;

inline constexpr std::size_t SECRET_SALT_BYTES = 32;
inline constexpr std::size_t SECRET_FRESH_BYTES = 32;

/// The client data of a question for a new credential. Its type is another than a signature's, so whatever a key signs over
/// it is never a signature on anything. `_owner` is the random name of the credential's owner.
[[nodiscard]] std::vector<std::uint8_t> MakingClientData(SecurityKeyPurpose _purpose, const Hash256& _owner);

/// The client data of a question for a signature on `_hash`: what VerifySecurityKeySignature looks for.
[[nodiscard]] std::vector<std::uint8_t> SigningClientData(const Hash256& _hash);

/// The client data of a question for a secret. Its challenge is a fixed text, the salt and `_fresh`, together longer than a
/// hash, so what a key signs with a secret is never a signature on anything. The purpose is one of the two for a secret.
[[nodiscard]] std::vector<std::uint8_t> SecretClientData(SecurityKeyPurpose _purpose,
                                                         std::span<const std::uint8_t, SECRET_SALT_BYTES> _salt,
                                                         std::span<const std::uint8_t, SECRET_FRESH_BYTES> _fresh);

/// Whether `_publicKey` signed a question for a secret with this salt and these fresh bytes, touched and with the PIN, and
/// can't be copied. `_ecdsa` is r and s, by ReadEcdsaSignatureFromDer. It shows that the credential answered this question.
/// It says nothing about whether the secret that came with it is right, because no security key signs a secret.
[[nodiscard]] bool VerifySecretAnswer(std::span<const std::uint8_t> _publicKey, SecurityKeyPurpose _purpose,
                                      std::span<const std::uint8_t, SECRET_SALT_BYTES> _salt,
                                      std::span<const std::uint8_t, SECRET_FRESH_BYTES> _fresh, std::span<const std::uint8_t> _ecdsa,
                                      std::span<const std::uint8_t> _authenticatorData);

} // namespace Neuron::Crypto
