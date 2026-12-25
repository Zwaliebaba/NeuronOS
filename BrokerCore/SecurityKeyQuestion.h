// BrokerCore/SecurityKeyQuestion.h
//
// A question to a security key and what came of it, in one place (ADR-146). The process that asks isn't confined and the
// key may be hostile, so neither is believed: an answer counts only as an answer to this question, from a credential that
// was meant by it, and signed.
#pragma once

#include "Crypto/Hash256.h"
#include "Crypto/SecretBytes.h"
#include "Crypto/SecurityKeyQuestion.h"
#include "Crypto/SecurityKeySignature.h"
#include "Encoding/SecurityKeyRecords.h"

#include <array>
#include <cstdint>
#include <expected>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::BrokerCore
{

/// A credential on a security key, as whoever wants to ask for it keeps it: nothing here is secret.
struct SecurityKeyCredential
{
  std::vector<std::uint8_t> id; // 1 to CREDENTIAL_ID_BYTES_MAX bytes, or none: see SecurityKeyQuestion
  std::array<std::uint8_t, Crypto::SECURITY_KEY_PUBLIC_KEY_BYTES> publicKey{};

  bool operator==(const SecurityKeyCredential&) const = default;
};

/// R8: a public aggregate, so plain fields. The numbers that have to be new are the caller's to draw, for each question.
struct SecurityKeyQuestion
{
  Encoding::SecurityKeyAskKind kind = Encoding::SecurityKeyAskKind::Sign;
  Crypto::SecurityKeyPurpose purpose = Crypto::SecurityKeyPurpose::Signing;
  /// Only a signature may do without (ADR-041).
  bool isPinRequired = true;
  /// The hash to sign, the salt of a secret, or 32 random bytes for a new credential.
  Crypto::Hash256 subject{};
  /// Random, for a secret alone.
  std::array<std::uint8_t, Crypto::SECRET_FRESH_BYTES> fresh{};
  /// Those that may answer. For a new credential those there are, whose security keys may not make another.
  ///
  /// After a total loss nobody has an ID. Then a signature is asked for with the PIN from credentials that all come without
  /// one, as many as there are: the security key looks for its own, and the one that the signature fits is found by trying.
  std::vector<SecurityKeyCredential> credentials;
};

enum class SecurityKeyFault : std::uint8_t
{
  GivenUp = 1,
  /// The security key holds one of the credentials that were named, so it made none.
  AlreadyHeld = 2,
  NotASecurityKey = 3,
  WindowsTooOld = 4,
  /// Windows or the key refused.
  Refused = 5,
  /// What came is no answer to this question: the key, or the process that asked it, is broken or lies.
  NotAnAnswer = 6,
  /// Nobody sits here: there is no screen.
  NoScreen = 7,
  /// Security keys were asked too often, or questions weren't answered. Later it works again.
  TooSoon = 8,
  /// The process that asks could not be started, or ended without an answer.
  NotAsked = 9,
  /// The security key has no room for another credential that it keeps itself.
  KeyFull = 10
};

/// A new credential. NOTHING ABOUT IT IS SIGNED: until it has signed something fresh with the PIN it goes into no log, no
/// lock and no backup, and is no root key.
/// One that signs asks for the PIN when it isn't shown its ID, by its own word.
struct CredentialMade
{
  SecurityKeyCredential credential;
};

/// A signature for a SignatureRecord, which holds under the credential's public key.
struct SignedBySecurityKey
{
  std::size_t credential = 0; // which of the question's
  std::vector<std::uint8_t> signature;
  std::vector<std::uint8_t> id; // as the key gave it, for whoever asked without. Kept only once a judged log names the key
};

/// The credential answered this very question. That the secret is right, no signature says (ADR-146).
struct SecretOfSecurityKey
{
  std::size_t credential = 0; // which of the question's
  Crypto::SecretBytes<Encoding::SECURITY_KEY_SECRET_BYTES> secret;
};

using SecurityKeyResult = std::expected<std::variant<CredentialMade, SignedBySecurityKey, SecretOfSecurityKey>, SecurityKeyFault>;

/// False, with nothing but zeros written, for a question that the process would refuse.
[[nodiscard]] bool WriteAsk(const SecurityKeyQuestion& _question,
                            std::span<std::uint8_t, Encoding::SECURITY_KEY_ASK_BYTES> _outBytes) noexcept;

/// What came of the question, from the message that the process sent. The message may hold a secret, so whoever has its
/// bytes wipes them, whatever this says.
[[nodiscard]] SecurityKeyResult JudgeAnswer(const SecurityKeyQuestion& _question, std::span<const std::uint8_t> _message) noexcept;

} // namespace Neuron::BrokerCore
