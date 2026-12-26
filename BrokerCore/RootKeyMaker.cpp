// BrokerCore/RootKeyMaker.cpp
#include "pch.h"

#include "BrokerCore/RootKeyMaker.h"

#include "Crypto/SecurityKeyQuestion.h"
#include "Crypto/Signature.h"

#include <algorithm>
#include <array>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{
namespace
{

using Crypto::SecurityKeyPurpose;
using Encoding::SecurityKeyAskKind;

/// The first half makes the credentials, and the second uses them, in the same order.
constexpr std::array<SecurityKeyPurpose, 3> PURPOSES{SecurityKeyPurpose::Signing, SecurityKeyPurpose::RecoverySecret,
                                                     SecurityKeyPurpose::UnlockingSecret};
static_assert(ROOT_KEY_MAKING_STEPS == 2 * PURPOSES.size());

[[nodiscard]] SecurityKeyCredential& CredentialFor(RootKeyCredentials& _credentials, SecurityKeyPurpose _purpose) noexcept
{
  switch (_purpose)
  {
  case SecurityKeyPurpose::RecoverySecret:
    return _credentials.recovery;
  case SecurityKeyPurpose::UnlockingSecret:
    return _credentials.unlocking;
  case SecurityKeyPurpose::Signing:
    break;
  }
  return _credentials.signing;
}

/// What a known root key has for this use, if this device knows its ID.
[[nodiscard]] const SecurityKeyCredential* KnownFor(const KnownRootKey& _known, SecurityKeyPurpose _purpose) noexcept
{
  const SecurityKeyCredential* credential = &_known.signing;
  if (_purpose != SecurityKeyPurpose::Signing)
  {
    const auto& other = _purpose == SecurityKeyPurpose::RecoverySecret ? _known.recovery : _known.unlocking;
    credential = other ? &*other : nullptr;
  }
  return credential != nullptr && !credential->id.empty() ? credential : nullptr;
}

/// Whether a question that ended so may have put a credential on a key all the same. One that was made and then refused is
/// on it, and so is one of which nobody heard. Where the answer came over another way than USB or NFC, it is elsewhere.
[[nodiscard]] bool MayHaveMade(SecurityKeyFault _fault) noexcept
{
  return _fault == SecurityKeyFault::NotAnAnswer || _fault == SecurityKeyFault::NotASecurityKey || _fault == SecurityKeyFault::NotAsked;
}

/// Whether the key that was asked is what is missing, and not the means to ask it.
[[nodiscard]] bool IsSilence(SecurityKeyFault _fault) noexcept
{
  return _fault == SecurityKeyFault::GivenUp || _fault == SecurityKeyFault::Refused || _fault == SecurityKeyFault::NotAnAnswer ||
         _fault == SecurityKeyFault::NotASecurityKey;
}

} // namespace

Encoding::KeyGroup GroupOf(const SecurityKeyCredential& _signing) noexcept
{
  return {.keys = {{.algorithm = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::SecurityKeyP256),
                    .bytes = {_signing.publicKey.begin(), _signing.publicKey.end()}}}};
}

SecurityKeyQuestion AskToSign(const SecurityKeyCredential& _signing, const Crypto::Hash256& _subject, bool _isPinRequired) noexcept
{
  return {.kind = SecurityKeyAskKind::Sign,
          .purpose = SecurityKeyPurpose::Signing,
          .isPinRequired = _isPinRequired || _signing.id.empty(),
          .subject = _subject,
          .fresh = {},
          .credentials = {_signing}};
}

RootKeyMaker::RootKeyMaker(Platform::Port& _port, Host&& _host) noexcept
  : m_port(_port),
    m_host(std::move(_host))
{
}

bool RootKeyMaker::Make(std::vector<KnownRootKey>&& _known, bool _isUnsureAllowed) noexcept
{
  if (IsMaking())
  {
    return false;
  }
  Making making{.known = std::move(_known), .unknown = {}, .made = {}, .step = 1};
  std::ranges::stable_partition(making.known, &KnownRootKey::isStanding);
  for (std::size_t index = 0; index < making.known.size() && !_isUnsureAllowed; ++index)
  {
    if (making.known[index].isStanding && (making.known[index].signing.id.empty() || !making.known[index].isIdProven))
    {
      making.unknown.push_back(index);
    }
  }
  making.stepCount = static_cast<std::uint32_t>(making.unknown.size()) + ROOT_KEY_MAKING_STEPS;
  m_making = std::move(making);
  AskStep();
  return true;
}

void RootKeyMaker::GoOn() noexcept
{
  if (m_making.isSwapping)
  {
    m_making.isSwapping = false;
    AskStep();
  }
}

void RootKeyMaker::GiveUp() noexcept
{
  if (!IsMaking())
  {
    return;
  }
  if (m_making.isSwapping)
  {
    End(SecurityKeyFault::GivenUp);
    return;
  }
  m_host.giveUp(); // the question that is out ends with GivenUp, and this with it
}

bool RootKeyMaker::IsMaking() const noexcept
{
  return m_making.step != 0;
}

std::uint32_t RootKeyMaker::MakingStep(const Making& _making) noexcept
{
  const auto askedFirst = static_cast<std::uint32_t>(_making.unknown.size());
  return _making.step > askedFirst ? _making.step - askedFirst : 0;
}

std::optional<SecurityKeyQuestion> RootKeyMaker::QuestionOf(const Making& _making) noexcept
{
  // A hash that nobody has seen, a salt, or the number of a credential's owner: each is new for each question.
  Crypto::Hash256 subject{};
  if (!m_port.FillRandom(subject))
  {
    return std::nullopt;
  }
  const std::uint32_t step = MakingStep(_making);
  if (step == 0)
  {
    // Without an ID, also where one is kept that nothing proved: the answer says the true one.
    SecurityKeyCredential asked = _making.known[_making.unknown[_making.step - 1]].signing;
    asked.id.clear();
    return AskToSign(asked, subject, true);
  }
  const SecurityKeyPurpose purpose = PURPOSES[(step - 1) % PURPOSES.size()];
  SecurityKeyQuestion question{.kind = SecurityKeyAskKind::MakeCredential,
                               .purpose = purpose,
                               .isPinRequired = true,
                               .subject = subject,
                               .fresh = {},
                               .credentials = {}};
  if (step <= PURPOSES.size())
  {
    for (const KnownRootKey& known : _making.known)
    {
      // Those that stand come first and always have room. Of the others the last ones may have none.
      if (const auto* const credential = KnownFor(known, purpose);
          credential != nullptr && question.credentials.size() < Encoding::SECURITY_KEY_CREDENTIALS_MAX)
      {
        question.credentials.push_back(*credential);
      }
    }
    return question;
  }
  RootKeyCredentials made = _making.made;
  question.credentials = {std::move(CredentialFor(made, purpose))};
  question.kind = purpose == SecurityKeyPurpose::Signing ? SecurityKeyAskKind::Sign : SecurityKeyAskKind::GiveSecret;
  if (question.kind == SecurityKeyAskKind::GiveSecret && !m_port.FillRandom(question.fresh))
  {
    return std::nullopt;
  }
  return question;
}

void RootKeyMaker::AskStep() noexcept
{
  auto question = QuestionOf(m_making);
  if (!question || !m_host.ask(*std::move(question), [this](SecurityKeyResult&& _result) { OnResult(std::move(_result)); }))
  {
    End(SecurityKeyFault::NotAsked);
    return;
  }
  RootKeyStep step{.isSwap = false,
                   .rootKey = std::nullopt,
                   .step = m_making.step,
                   .stepCount = m_making.stepCount,
                   .mayLeaveEntry = MakingStep(m_making) != 0};
  if (MakingStep(m_making) == 0)
  {
    step.rootKey = m_making.known[m_making.unknown[m_making.step - 1]].name;
  }
  m_host.onStep(step);
}

void RootKeyMaker::OnResult(SecurityKeyResult&& _result) noexcept
{
  if (!IsMaking())
  {
    return;
  }
  if (!_result && _result.error() == SecurityKeyFault::TooSoon && ++m_making.tooSoonCount < ROOT_KEY_TOO_SOON_TRIES)
  {
    AskStep();
    return;
  }
  if (!Take(m_making, _result))
  {
    End(_result ? SecurityKeyFault::NotAnAnswer : _result.error());
    return;
  }
  if (m_making.step == m_making.stepCount)
  {
    // The host may want the next one at once.
    const Making done = std::exchange(m_making, {});
    m_host.onEnd(done.made);
    return;
  }
  const bool wasKnown = MakingStep(m_making) == 0;
  ++m_making.step;
  m_making.tooSoonCount = 0;
  if (wasKnown && MakingStep(m_making) != 0)
  {
    m_making.isSwapping = true;
    m_host.onStep(
      {.isSwap = true, .rootKey = std::nullopt, .step = m_making.step, .stepCount = m_making.stepCount, .mayLeaveEntry = false});
    return;
  }
  AskStep();
}

bool RootKeyMaker::Take(Making& _making, SecurityKeyResult& _result) noexcept
{
  if (!_result)
  {
    return false;
  }
  const std::uint32_t step = MakingStep(_making);
  if (step == 0)
  {
    const auto* const signedBy = std::get_if<SignedBySecurityKey>(&*_result);
    if (signedBy == nullptr || signedBy->id.empty())
    {
      return false;
    }
    KnownRootKey& known = _making.known[_making.unknown[_making.step - 1]];
    known.signing.id = signedBy->id;
    m_host.onLearned(known.name, known.signing.id);
    return true;
  }
  const SecurityKeyPurpose purpose = PURPOSES[(step - 1) % PURPOSES.size()];
  if (step <= PURPOSES.size())
  {
    auto* const made = std::get_if<CredentialMade>(&*_result);
    if (made == nullptr)
    {
      return false;
    }
    CredentialFor(_making.made, purpose) = std::move(made->credential);
    return true;
  }
  // That it answered is all that counts. The secret is of a salt that is forgotten, and is wiped with the answer.
  return purpose == SecurityKeyPurpose::Signing ? std::holds_alternative<SignedBySecurityKey>(*_result)
                                                : std::holds_alternative<SecretOfSecurityKey>(*_result);
}

void RootKeyMaker::End(SecurityKeyFault _fault) noexcept
{
  const Making ended = std::exchange(m_making, {});
  const std::uint32_t step = MakingStep(ended);
  m_host.onEnd(std::unexpected(RootKeyNotMade{
    .fault = _fault, .isOtherUnknown = step == 0 && IsSilence(_fault), .mayLeaveEntry = step > 1 || (step == 1 && MayHaveMade(_fault))}));
}

} // namespace Neuron::BrokerCore
