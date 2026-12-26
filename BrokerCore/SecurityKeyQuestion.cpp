// BrokerCore/SecurityKeyQuestion.cpp
#include "pch.h"
#include "BrokerCore/SecurityKeyQuestion.h"
#include "Crypto/SecurityKeyAnswer.h"
#include "Crypto/Signature.h"

#include <algorithm>
#include <optional>
#include <utility>

namespace Neuron::BrokerCore
{

namespace
{

using Encoding::SecurityKeyAskKind;
using Encoding::SecurityKeyOutcome;

SecurityKeyFault FaultOf(SecurityKeyOutcome _outcome) noexcept
{
  switch (_outcome)
  {
  case SecurityKeyOutcome::GivenUp:
    return SecurityKeyFault::GivenUp;
  case SecurityKeyOutcome::AlreadyHeld:
    return SecurityKeyFault::AlreadyHeld;
  case SecurityKeyOutcome::NotASecurityKey:
    return SecurityKeyFault::NotASecurityKey;
  case SecurityKeyOutcome::WindowsTooOld:
    return SecurityKeyFault::WindowsTooOld;
  case SecurityKeyOutcome::KeyFull:
    return SecurityKeyFault::KeyFull;
  case SecurityKeyOutcome::Answered:
  case SecurityKeyOutcome::Refused:
    break;
  }
  return SecurityKeyFault::Refused;
}

/// Whether whoever asks knows the credentials by their public keys alone.
bool HasNoIds(const SecurityKeyQuestion& _question) noexcept
{
  return _question.kind == SecurityKeyAskKind::Sign && !_question.credentials.empty() &&
         std::ranges::all_of(_question.credentials, [](const SecurityKeyCredential& _credential) { return _credential.id.empty(); });
}

SecurityKeyResult JudgeMaking(const SecurityKeyQuestion& _question, const Encoding::SecurityKeyAnswer& _answer) noexcept
{
  const auto made = Crypto::ReadNewCredential(_answer.authenticatorData, Crypto::NameHashOf(_question.purpose));
  // Windows was told which credentials there are. A key that gives one of them again all the same is no honest key.
  const auto isThere = [&made](const SecurityKeyCredential& _held)
  { return std::ranges::equal(_held.id, made->id) || _held.publicKey == made->publicKey; };
  if (!made || !_answer.credential.empty() || !_answer.signatureInDer.empty() || !_answer.secret.empty() ||
      std::ranges::any_of(_question.credentials, isThere))
  {
    return std::unexpected(SecurityKeyFault::NotAnAnswer);
  }
  // A credential that signs is found by its ID after an ask without the PIN, so the key may use it with a touch where it is
  // shown the ID. One that gives a secret is never used without the PIN, whoever asks the key and however.
  const bool isProtected = _question.purpose == Crypto::SecurityKeyPurpose::Signing ? made->isKeptBehindPin : made->isOnlyUsedWithPin;
  if (!isProtected)
  {
    return std::unexpected(SecurityKeyFault::NotAnAnswer);
  }
  return CredentialMade{.credential = {.id = {made->id.begin(), made->id.end()}, .publicKey = made->publicKey}};
}

SecurityKeyResult JudgeSigning(const SecurityKeyQuestion& _question, const Encoding::SecurityKeyAnswer& _answer, std::size_t _index,
                               std::span<const std::uint8_t> _ecdsa) noexcept
{
  constexpr auto ALGORITHM = Crypto::SignatureAlgorithm::SecurityKeyP256;
  auto signature = Crypto::WriteSecurityKeySignature(
    {.ecdsa = _ecdsa, .authenticatorData = _answer.authenticatorData, .clientData = Crypto::SigningClientData(_question.subject)});
  if (!signature || !_answer.secret.empty())
  {
    return std::unexpected(SecurityKeyFault::NotAnAnswer);
  }
  const std::span<const std::uint8_t> publicKey = _question.credentials[_index].publicKey;
  Crypto::SecurityKeyUse use;
  const Crypto::SignatureFault fault = Crypto::VerifySecurityKeySignature({.algorithm = ALGORITHM, .bytes = publicKey}, _question.subject,
                                                                          {.algorithm = ALGORITHM, .bytes = *signature}, use);
  // The process could have left the PIN out of the question, and a key could become one that can be copied.
  if (fault != Crypto::SignatureFault::None || !use.isTouched || (_question.isPinRequired && !use.isUserVerified) || use.isCopyable ||
      !std::ranges::equal(publicKey.last(Crypto::HASH256_BYTES), Crypto::NameHashOf(_question.purpose)))
  {
    return std::unexpected(SecurityKeyFault::NotAnAnswer);
  }
  return SignedBySecurityKey{
    .credential = _index, .signature = *std::move(signature), .id = {_answer.credential.begin(), _answer.credential.end()}};
}

SecurityKeyResult JudgeSecret(const SecurityKeyQuestion& _question, const Encoding::SecurityKeyAnswer& _answer, std::size_t _index,
                              std::span<const std::uint8_t> _ecdsa) noexcept
{
  // The secret is not looked at before the signature holds.
  if (!Crypto::VerifySecretAnswer(_question.credentials[_index].publicKey, _question.purpose, _question.subject, _question.fresh, _ecdsa,
                                  _answer.authenticatorData) ||
      _answer.secret.size() != Encoding::SECURITY_KEY_SECRET_BYTES)
  {
    return std::unexpected(SecurityKeyFault::NotAnAnswer);
  }
  SecretOfSecurityKey given{.credential = _index, .secret = {}};
  std::ranges::copy(_answer.secret, given.secret.Fill().begin());
  return given;
}

} // namespace

bool WriteAsk(const SecurityKeyQuestion& _question, std::span<std::uint8_t, Encoding::SECURITY_KEY_ASK_BYTES> _outBytes) noexcept
{
  const std::size_t namedCount = HasNoIds(_question) ? 0 : _question.credentials.size();
  Encoding::SecurityKeyAsk ask{.kind = _question.kind,
                               .purpose = _question.purpose,
                               .isPinRequired = _question.isPinRequired,
                               .subject = _question.subject,
                               .fresh = _question.fresh,
                               .credentials = {},
                               .credentialCount = namedCount};
  // An answer from nobody in particular could not be judged.
  const bool isForNobody = _question.kind != SecurityKeyAskKind::MakeCredential && _question.credentials.empty();
  if (isForNobody || ask.credentialCount > ask.credentials.size())
  {
    std::ranges::fill(_outBytes, std::uint8_t{0});
    return false;
  }
  std::ranges::transform(std::span(_question.credentials).first(namedCount), ask.credentials.begin(),
                         [](const SecurityKeyCredential& _credential) -> std::span<const std::uint8_t> { return _credential.id; });
  return Encoding::WriteSecurityKeyAsk(ask, _outBytes);
}

SecurityKeyResult JudgeAnswer(const SecurityKeyQuestion& _question, std::span<const std::uint8_t> _message) noexcept
{
  const auto answer = Encoding::ReadSecurityKeyAnswer(_message);
  if (!answer)
  {
    return std::unexpected(SecurityKeyFault::NotAnAnswer);
  }
  if (answer->outcome == SecurityKeyOutcome::AlreadyHeld && _question.kind != SecurityKeyAskKind::MakeCredential)
  {
    return std::unexpected(SecurityKeyFault::NotAnAnswer);
  }
  if (answer->outcome != SecurityKeyOutcome::Answered)
  {
    return std::unexpected(FaultOf(answer->outcome));
  }
  if (_question.kind == SecurityKeyAskKind::MakeCredential)
  {
    return JudgeMaking(_question, *answer);
  }
  const auto ecdsa = Crypto::ReadEcdsaSignatureFromDer(answer->signatureInDer);
  if (!ecdsa)
  {
    return std::unexpected(SecurityKeyFault::NotAnAnswer);
  }
  if (HasNoIds(_question))
  {
    for (std::size_t index = 0; index < _question.credentials.size(); ++index)
    {
      if (SecurityKeyResult result = JudgeSigning(_question, *answer, index, *ecdsa))
      {
        return result;
      }
    }
    return std::unexpected(SecurityKeyFault::NotAnAnswer);
  }
  const auto named = std::ranges::find_if(_question.credentials, [&answer](const SecurityKeyCredential& _credential)
                                          { return std::ranges::equal(_credential.id, answer->credential); });
  if (named == _question.credentials.end())
  {
    return std::unexpected(SecurityKeyFault::NotAnAnswer);
  }
  const auto index = static_cast<std::size_t>(named - _question.credentials.begin());
  return _question.kind == SecurityKeyAskKind::Sign ? JudgeSigning(_question, *answer, index, *ecdsa)
                                                    : JudgeSecret(_question, *answer, index, *ecdsa);
}

} // namespace Neuron::BrokerCore
