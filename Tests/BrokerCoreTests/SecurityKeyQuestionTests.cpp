// Tests/BrokerCoreTests/SecurityKeyQuestionTests.cpp
//
// Which answer of a security key counts for which question (ADR-146): what the reviewer of the records asked of whoever
// calls them.
#include "pch.h"
#include "BrokerCore/SecurityKeyQuestion.h"
#include "Crypto/Signature.h"
#include "Tests/BrokerCoreTests/SecurityKeySays.h"

#include <algorithm>
#include <cstdint>
#include <utility>
#include <variant>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using BrokerCore::JudgeAnswer;
using BrokerCore::SecurityKeyFault;
using BrokerCore::SecurityKeyQuestion;
using Crypto::SecurityKeyPurpose;

[[nodiscard]] bool IsNoAnswer(const SecurityKeyQuestion& _question, const Said& _said)
{
  const auto result = JudgeAnswer(_question, _said.Message());
  return !result && result.error() == SecurityKeyFault::NotAnAnswer;
}

template <typename T> const T* Got(const BrokerCore::SecurityKeyResult& _result)
{
  return _result.has_value() ? std::get_if<T>(&_result.value()) : nullptr;
}

} // namespace

TEST_CLASS(SecurityKeyQuestionTests)
{
public:
  TEST_METHOD(ASignatureIsTheAlgorithmsOwnAndSaysWhoseItIs)
  {
    const SecurityKeyQuestion question = SigningQuestion();
    const auto result = JudgeAnswer(question, SignedSaid().Message());
    const auto* const made = Got<BrokerCore::SignedBySecurityKey>(result);
    Assert::IsNotNull(made);
    Assert::AreEqual<std::size_t>(1, made->credential);
    constexpr auto ALGORITHM = Crypto::SignatureAlgorithm::SecurityKeyP256;
    Assert::IsTrue(Crypto::VerifySignature({.algorithm = ALGORITHM, .bytes = question.credentials[1].publicKey}, question.subject,
                                           {.algorithm = ALGORITHM, .bytes = made->signature}) == Crypto::SignatureFault::None);
  }

  TEST_METHOD(ThePinIsThereWhereItWasAskedForAndTheTouchAlways)
  {
    SecurityKeyQuestion question = SigningQuestion();
    Assert::IsTrue(IsNoAnswer(question, SignedSaid(SIGNED_BY_TOUCH)));
    Assert::IsTrue(IsNoAnswer(question, SignedSaid(SIGNED_UNTOUCHED)));
    Assert::IsTrue(IsNoAnswer(question, SignedSaid(SIGNED_COPYABLE)));
    question.isPinRequired = false;
    Assert::IsNotNull(Got<BrokerCore::SignedBySecurityKey>(JudgeAnswer(question, SignedSaid(SIGNED_BY_TOUCH).Message())));
    Assert::IsTrue(IsNoAnswer(question, SignedSaid(SIGNED_UNTOUCHED)));
    Assert::IsTrue(IsNoAnswer(question, SignedSaid(SIGNED_COPYABLE)));
  }

  TEST_METHOD(ASignatureCountsForItsOwnQuestionAlone)
  {
    SecurityKeyQuestion otherHash = SigningQuestion();
    otherHash.subject[31] ^= 1u;
    Assert::IsTrue(IsNoAnswer(otherHash, SignedSaid()));
    SecurityKeyQuestion notNamed = SigningQuestion();
    notNamed.credentials.pop_back();
    Assert::IsTrue(IsNoAnswer(notNamed, SignedSaid()));
    // Under the ID of the other one that was named.
    Said underAnother = SignedSaid();
    underAnother.credential = SigningQuestion().credentials[0].id;
    Assert::IsTrue(IsNoAnswer(SigningQuestion(), underAnother));
    Said broken = SignedSaid();
    broken.signatureInDer.pop_back();
    Assert::IsTrue(IsNoAnswer(SigningQuestion(), broken));
  }

  TEST_METHOD(ASecretComesOnlyWhereOneWasAskedFor)
  {
    const auto result = JudgeAnswer(SecretQuestion(), SecretSaid().Message());
    const auto* const given = Got<BrokerCore::SecretOfSecurityKey>(result);
    Assert::IsNotNull(given);
    Assert::IsTrue(std::ranges::equal(given->secret.View(), SaidBytes(32, 0x5A)));

    Said without = SecretSaid();
    without.secret.clear();
    Assert::IsTrue(IsNoAnswer(SecretQuestion(), without));
    Said withOne = SignedSaid();
    withOne.secret = SaidBytes(32, 0x5A);
    Assert::IsTrue(IsNoAnswer(SigningQuestion(), withOne));
    Assert::IsTrue(IsNoAnswer(SecretQuestion(), SignedSaid()));
    Assert::IsTrue(IsNoAnswer(SigningQuestion(), SecretSaid()));
  }

  TEST_METHOD(ASecretIsForItsSaltItsMomentAndItsUse)
  {
    SecurityKeyQuestion otherSalt = SecretQuestion();
    otherSalt.subject[0] ^= 1u;
    Assert::IsTrue(IsNoAnswer(otherSalt, SecretSaid()));
    SecurityKeyQuestion later = SecretQuestion();
    later.fresh[0] ^= 1u;
    Assert::IsTrue(IsNoAnswer(later, SecretSaid()));
    SecurityKeyQuestion otherUse = SecretQuestion();
    otherUse.purpose = SecurityKeyPurpose::UnlockingSecret;
    Assert::IsTrue(IsNoAnswer(otherUse, SecretSaid()));
  }

  TEST_METHOD(ANewCredentialIsNewAndForTheUseThatWasAskedFor)
  {
    const auto result = JudgeAnswer(MakingQuestion(), MadeSaid().Message());
    const auto* const made = Got<BrokerCore::CredentialMade>(result);
    Assert::IsNotNull(made);
    Assert::IsTrue(made->credential == SaidCredential(SecurityKeyPurpose::Signing));

    SecurityKeyQuestion otherUse = MakingQuestion();
    otherUse.purpose = SecurityKeyPurpose::RecoverySecret;
    Assert::IsTrue(IsNoAnswer(otherUse, MadeSaid()));
    // One there is already, by its ID or by its key alone.
    SecurityKeyQuestion sameId = MakingQuestion();
    sameId.credentials = {SaidCredential(SecurityKeyPurpose::Signing)};
    sameId.credentials[0].publicKey[1] ^= 1u;
    Assert::IsTrue(IsNoAnswer(sameId, MadeSaid()));
    SecurityKeyQuestion sameKey = MakingQuestion();
    sameKey.credentials = {SaidCredential(SecurityKeyPurpose::Signing, 9)};
    Assert::IsTrue(IsNoAnswer(sameKey, MadeSaid()));
    // What was not asked for comes with it.
    Said withSecret = MadeSaid();
    withSecret.secret = SaidBytes(32, 0x5A);
    withSecret.credential = SaidCredential(SecurityKeyPurpose::Signing).id;
    withSecret.signatureInDer = SignedSaid().signatureInDer;
    Assert::IsTrue(IsNoAnswer(MakingQuestion(), withSecret));
    // A signature is no new credential, and a new credential no signature.
    Assert::IsTrue(IsNoAnswer(MakingQuestion(), SignedSaid()));
    Assert::IsTrue(IsNoAnswer(SigningQuestion(), MadeSaid()));
  }

  TEST_METHOD(ANewCredentialForSigningIsKeptBehindThePin)
  {
    Said atLevelOne = MadeSaid();
    atLevelOne.authenticatorData.back() = 1;
    Assert::IsTrue(IsNoAnswer(MakingQuestion(), atLevelOne));
    Said unprotected = MadeSaid();
    unprotected.authenticatorData.resize(unprotected.authenticatorData.size() - 14);
    unprotected.authenticatorData[32] = 0x45; // no extensions
    Assert::IsTrue(IsNoAnswer(MakingQuestion(), unprotected));
  }

  /// Its ID lies readable in a lock. So the key must say that it never uses it without the PIN, or whoever has the key and
  /// the machine could get the secret with a touch from a key of before CTAP 2.1.
  TEST_METHOD(ANewCredentialForASecretIsOnlyUsedWithThePin)
  {
    constexpr std::size_t FLAGS_OFFSET = 32;
    constexpr std::size_t SIGNING_EXTENSION_BYTES = 14;
    for (const SecurityKeyPurpose purpose : {SecurityKeyPurpose::RecoverySecret, SecurityKeyPurpose::UnlockingSecret})
    {
      SecurityKeyQuestion forSecrets = MakingQuestion();
      forSecrets.purpose = purpose;
      // What stands before the extensions, as a key says it for this use.
      Said bare = MadeSaid();
      bare.authenticatorData.resize(bare.authenticatorData.size() - SIGNING_EXTENSION_BYTES);
      std::ranges::copy(Crypto::NameHashOf(purpose), bare.authenticatorData.begin());
      const auto with = [&bare](std::initializer_list<std::uint8_t> _extensions)
      {
        Said said = bare;
        said.authenticatorData.insert(said.authenticatorData.end(), _extensions);
        said.authenticatorData[FLAGS_OFFSET] = _extensions.size() == 0 ? 0x45 : 0xC5;
        return said;
      };
      const auto protectedAt = [&with](std::uint8_t _level)
      {
        return with({0xA2, 0x6B, 'c', 'r', 'e', 'd', 'P', 'r', 'o', 't', 'e', 'c', 't', _level,
                     0x6B, 'h',  'm', 'a', 'c', '-', 's', 'e', 'c', 'r', 'e', 't', 0xF5});
      };
      Assert::IsNotNull(Got<BrokerCore::CredentialMade>(JudgeAnswer(forSecrets, protectedAt(3).Message())));
      Assert::IsTrue(IsNoAnswer(forSecrets, protectedAt(2)), L"the PIN only where the ID isn't shown");
      Assert::IsTrue(IsNoAnswer(forSecrets, protectedAt(1)), L"a touch alone");
      Assert::IsTrue(IsNoAnswer(forSecrets, with({})), L"no word on the PIN");
      Assert::IsTrue(IsNoAnswer(forSecrets, with({0xA1, 0x6B, 'h', 'm', 'a', 'c', '-', 's', 'e', 'c', 'r', 'e', 't', 0xF5})),
                     L"secrets, and no word on the PIN");
      Assert::IsTrue(IsNoAnswer(forSecrets, with({0xA1, 0x6B, 'c', 'r', 'e', 'd', 'P', 'r', 'o', 't', 'e', 'c', 't', 2})),
                     L"what a credential that signs says");
      // And one that signs is not taken with what a secret's says: it has to be found without the PIN.
      Assert::IsTrue(IsNoAnswer(MakingQuestion(),
                                [&]
                                {
                                  Said said = protectedAt(3);
                                  std::ranges::copy(Crypto::NameHashOf(SecurityKeyPurpose::Signing), said.authenticatorData.begin());
                                  return said;
                                }()));
    }
  }

  /// After a total loss: the root keys are known, and no ID.
  TEST_METHOD(WithoutAnIdTheSignatureShowsWhichKeyItWas)
  {
    SecurityKeyQuestion question = SigningQuestion();
    question.credentials.resize(12, question.credentials[0]);
    std::swap(question.credentials[1], question.credentials[11]);
    for (BrokerCore::SecurityKeyCredential& credential : question.credentials)
    {
      credential.id.clear();
    }
    std::array<std::uint8_t, Encoding::SECURITY_KEY_ASK_BYTES> bytes{};
    Assert::IsTrue(BrokerCore::WriteAsk(question, bytes));
    const auto ask = Encoding::ReadSecurityKeyAsk(bytes);
    Assert::IsTrue(ask && ask->credentialCount == 0 && ask->isPinRequired);

    const auto result = JudgeAnswer(question, SignedSaid().Message());
    const auto* const made = Got<BrokerCore::SignedBySecurityKey>(result);
    Assert::IsNotNull(made);
    Assert::AreEqual<std::size_t>(11, made->credential);
    Assert::IsTrue(made->id == SignedSaid().credential);
    Assert::IsTrue(IsNoAnswer(question, SignedSaid(SIGNED_BY_TOUCH)));

    question.isPinRequired = false;
    Assert::IsFalse(BrokerCore::WriteAsk(question, bytes));
    question.isPinRequired = true;
    question.credentials[3].id = {1};
    Assert::IsFalse(BrokerCore::WriteAsk(question, bytes));
    question.credentials[3].id.clear();
    question.credentials.pop_back();
    Assert::IsTrue(IsNoAnswer(question, SignedSaid())); // a key that is none of them
    SecurityKeyQuestion secret = SecretQuestion();
    secret.credentials[0].id.clear();
    Assert::IsFalse(BrokerCore::WriteAsk(secret, bytes));
  }

  TEST_METHOD(WhatIsNoAnswerSaysWhy)
  {
    using Encoding::SecurityKeyOutcome;
    const auto fault = [](const SecurityKeyQuestion& _question, SecurityKeyOutcome _outcome)
    { return JudgeAnswer(_question, OutcomeMessage(_outcome)).error(); };
    Assert::IsTrue(fault(MakingQuestion(), SecurityKeyOutcome::GivenUp) == SecurityKeyFault::GivenUp);
    Assert::IsTrue(fault(MakingQuestion(), SecurityKeyOutcome::AlreadyHeld) == SecurityKeyFault::AlreadyHeld);
    Assert::IsTrue(fault(SigningQuestion(), SecurityKeyOutcome::AlreadyHeld) == SecurityKeyFault::NotAnAnswer);
    Assert::IsTrue(fault(SigningQuestion(), SecurityKeyOutcome::NotASecurityKey) == SecurityKeyFault::NotASecurityKey);
    Assert::IsTrue(fault(SigningQuestion(), SecurityKeyOutcome::WindowsTooOld) == SecurityKeyFault::WindowsTooOld);
    Assert::IsTrue(fault(MakingQuestion(), SecurityKeyOutcome::KeyFull) == SecurityKeyFault::KeyFull);
    Assert::IsTrue(fault(SigningQuestion(), SecurityKeyOutcome::Refused) == SecurityKeyFault::Refused);
    Assert::IsTrue(JudgeAnswer(SigningQuestion(), {}).error() == SecurityKeyFault::NotAnAnswer);
    Assert::IsTrue(JudgeAnswer(SigningQuestion(), SaidBytes(Encoding::SECURITY_KEY_ANSWER_BYTES)).error() == SecurityKeyFault::NotAnAnswer);
  }

  TEST_METHOD(OnlyWhatTheProcessTakesIsWritten)
  {
    std::array<std::uint8_t, Encoding::SECURITY_KEY_ASK_BYTES> bytes{};
    for (const SecurityKeyQuestion& question : {SigningQuestion(), SecretQuestion(), MakingQuestion()})
    {
      Assert::IsTrue(BrokerCore::WriteAsk(question, bytes));
      const auto ask = Encoding::ReadSecurityKeyAsk(bytes);
      Assert::IsTrue(ask && ask->kind == question.kind && ask->credentialCount == question.credentials.size());
    }
    SecurityKeyQuestion nobody = SigningQuestion();
    nobody.credentials.clear();
    Assert::IsFalse(BrokerCore::WriteAsk(nobody, bytes));
    SecurityKeyQuestion tooMany = SigningQuestion();
    tooMany.credentials.resize(Encoding::SECURITY_KEY_CREDENTIALS_MAX + 1, tooMany.credentials[0]);
    Assert::IsFalse(BrokerCore::WriteAsk(tooMany, bytes));
  }
};

} // namespace Neuron::BrokerCoreTests
