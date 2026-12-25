// Encoding/SecurityKeyRecords.h
//
// What the broker asks of the process SecurityKey, and its answer (ADR-146). There is one of each in the life of that
// process, and each is one message of a channel, with no call around it.
//
// The process isn't confined, so what it reads is as plain as it can be: every field has its place and its room, whatever
// is in it, and what is not used is zero. Nothing is allocated for either record here, because an answer may hold a secret
// (AGENTS.md R15): its message is written into bytes that the caller wipes. The port copies every message it sends, and
// wipes its copies.
#pragma once

#include "Crypto/Hash256.h"
#include "Crypto/SecurityKeyAnswer.h"
#include "Crypto/SecurityKeyQuestion.h"
#include "Crypto/SecurityKeySignature.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t SECURITY_KEY_ASK_VERSION = 1;
inline constexpr std::uint16_t SECURITY_KEY_ANSWER_VERSION = 1;

// ── The ask ──

enum class SecurityKeyAskKind : std::uint8_t
{
  /// Make a credential for the purpose. The subject is 32 random bytes, the name of its owner. The credentials named are
  /// those that exist under the purpose's name, and a key that holds one makes no second.
  MakeCredential = 1,
  /// Sign. The subject is the hash. With no credential named, and only with the PIN, whichever the key keeps signs.
  Sign = 2,
  /// Give a secret. The subject is the salt.
  GiveSecret = 3
};

/// The credentials that an ask names.
inline constexpr std::size_t SECURITY_KEY_CREDENTIALS_MAX = 8;

/// The kind, the purpose, the PIN, the subject, the fresh bytes, the number of credentials, and for each its size and its
/// room, behind the version.
inline constexpr std::size_t SECURITY_KEY_ASK_BYTES =
  2 + 3 + Crypto::HASH256_BYTES + Crypto::SECRET_FRESH_BYTES + 1 + (SECURITY_KEY_CREDENTIALS_MAX * (1 + Crypto::CREDENTIAL_ID_BYTES_MAX));

/// An ask. Its credentials are views of bytes that somebody else holds.
struct SecurityKeyAsk
{
  SecurityKeyAskKind kind = SecurityKeyAskKind::Sign;
  /// Signing where it asks for a signature, and one of the two secrets where it asks for one.
  Crypto::SecurityKeyPurpose purpose = Crypto::SecurityKeyPurpose::Signing;
  /// Only a signature may do without (ADR-041).
  bool isPinRequired = true;
  Crypto::Hash256 subject{};
  /// For a secret alone, and otherwise zero.
  std::array<std::uint8_t, Crypto::SECRET_FRESH_BYTES> fresh{};
  /// The first `credentialCount` of these: at least one to give a secret, and to sign without the PIN.
  std::array<std::span<const std::uint8_t>, SECURITY_KEY_CREDENTIALS_MAX> credentials{};
  std::size_t credentialCount = 0;
};

/// False, with nothing but zeros written, for an ask that ReadSecurityKeyAsk would refuse.
[[nodiscard]] bool WriteSecurityKeyAsk(const SecurityKeyAsk& _ask, std::span<std::uint8_t, SECURITY_KEY_ASK_BYTES> _outBytes) noexcept;

/// The ask in `_bytes`, which its credentials are views of, or nothing for any other bytes.
[[nodiscard]] std::optional<SecurityKeyAsk> ReadSecurityKeyAsk(std::span<const std::uint8_t> _bytes) noexcept;

// ── How the process ends ──

/// A security key answered, or said that it holds a credential already. The launcher lets the broker ask again at once after
/// this, and after anything else only when it has waited (ADR-146).
inline constexpr std::uint32_t STATUS_SECURITY_KEY_ANSWERED = 0;
// 1 is what a process ends with that was ended.
inline constexpr std::uint32_t STATUS_SECURITY_KEY_NOT_ANSWERED = 2;
inline constexpr std::uint32_t STATUS_SECURITY_KEY_BAD_START = 3;
inline constexpr std::uint32_t STATUS_SECURITY_KEY_BROKEN_CONTRACT = 4;

// ── The answer ──

enum class SecurityKeyOutcome : std::uint8_t
{
  /// A security key answered. What it said is in the answer, unread.
  Answered = 1,
  /// The person cancelled, or nobody came in time.
  GivenUp = 2,
  /// The key holds a credential that was named, so it made none.
  AlreadyHeld = 3,
  /// Something answered that isn't a security key on USB or NFC, or Windows didn't say what it was (ADR-145).
  NotASecurityKey = 4,
  /// This Windows can't do what was asked (ADR-145).
  WindowsTooOld = 5,
  /// Windows or the key refused, or what came is larger than anything a security key says.
  Refused = 6,
  /// The key has no room for another credential that it keeps itself.
  KeyFull = 7
};

/// ECDSA-Sig-Value of two numbers of 32 bytes, with the zero of each sign.
inline constexpr std::size_t SECURITY_KEY_DER_BYTES_MAX = 72;
/// The secret of a security key: what its extension hmac-secret gives.
inline constexpr std::size_t SECURITY_KEY_SECRET_BYTES = 32;

/// The outcome, and then the credential's ID, the authenticator data, the signature and the secret, each with its size in
/// front of its room, behind the version. The authenticator data's size takes two bytes.
inline constexpr std::size_t SECURITY_KEY_ANSWER_BYTES = 2 + 1 + (1 + Crypto::CREDENTIAL_ID_BYTES_MAX) +
                                                         (2 + Crypto::AUTHENTICATOR_DATA_BYTES_MAX) + (1 + SECURITY_KEY_DER_BYTES_MAX) +
                                                         (1 + SECURITY_KEY_SECRET_BYTES);

/// An answer: views of bytes that somebody else holds. Only Answered has anything beside the outcome, and then always the
/// authenticator data. A new credential has nothing more, because its ID is in there. A signature comes with the ID of the
/// credential that made it, and a secret only with a signature.
struct SecurityKeyAnswer
{
  SecurityKeyOutcome outcome = SecurityKeyOutcome::Refused;
  std::span<const std::uint8_t> credential{};
  std::span<const std::uint8_t> authenticatorData{};
  std::span<const std::uint8_t> signatureInDer{};
  std::span<const std::uint8_t> secret{};
};

/// False, with nothing but zeros written, for an answer that ReadSecurityKeyAnswer would refuse.
[[nodiscard]] bool WriteSecurityKeyAnswer(const SecurityKeyAnswer& _answer,
                                          std::span<std::uint8_t, SECURITY_KEY_ANSWER_BYTES> _outBytes) noexcept;

/// The answer in `_bytes`, which it is a view of, or nothing for any other bytes. What the key said is as it came.
[[nodiscard]] std::optional<SecurityKeyAnswer> ReadSecurityKeyAnswer(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
