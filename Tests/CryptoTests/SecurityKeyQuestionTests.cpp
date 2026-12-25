// Tests/CryptoTests/SecurityKeyQuestionTests.cpp
//
// What a security key is asked, and the check of an answer that comes with a secret (ADR-146). The expected texts and
// hashes were worked out with Python's hashlib and base64. The key that signs is the one of KnownP256Key.h.
#include "pch.h"
#include "Crypto/SecurityKeyQuestion.h"
#include "Crypto/SecurityKeySignature.h"
#include "Tests/CryptoTests/KnownP256Key.h"
#include "Tests/CryptoTests/TestBytes.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

namespace
{

using Crypto::SecurityKeyPurpose;

constexpr std::uint8_t USED = 0x05; // touched, and with the PIN

constexpr Number SALT = HexBytes<32>("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
constexpr Number FRESH = HexBytes<32>("e0e1e2e3e4e5e6e7e8e9eaebecedeeeff0f1f2f3f4f5f6f7f8f9fafbfcfdfeff");

Bytes PublicKeyFor(SecurityKeyPurpose _purpose)
{
  Bytes key{0x04};
  Append(key, KNOWN_KEY_X);
  Append(key, KNOWN_KEY_Y);
  Append(key, Crypto::NameHashOf(_purpose));
  return key;
}

Bytes AuthenticatorData(SecurityKeyPurpose _purpose, std::uint8_t _flags)
{
  Bytes data = ToBytes(Crypto::NameHashOf(_purpose));
  data.push_back(_flags);
  Append(data, std::array<std::uint8_t, 4>{0, 0, 0, 9});
  return data;
}

// An honest answer for the recovery secret, of which a test changes one thing.
struct SecretAnswer
{
  Bytes publicKey = PublicKeyFor(SecurityKeyPurpose::RecoverySecret);
  SecurityKeyPurpose purpose = SecurityKeyPurpose::RecoverySecret;
  Number salt = SALT;
  Number fresh = FRESH;
  Bytes authenticatorData = AuthenticatorData(SecurityKeyPurpose::RecoverySecret, USED);
  Bytes signedText = Crypto::SecretClientData(SecurityKeyPurpose::RecoverySecret, SALT, FRESH);

  [[nodiscard]] bool IsTaken() const
  {
    return Crypto::VerifySecretAnswer(publicKey, purpose, salt, fresh, SignWithKnownKey(authenticatorData, signedText), authenticatorData);
  }
};

} // namespace

TEST_CLASS(SecurityKeyQuestionTests)
{
public:
  TEST_METHOD(EachPurposeHasANameThatNeverChanges)
  {
    Assert::IsTrue(Crypto::NameOf(SecurityKeyPurpose::Signing) == "signing.neuroncore.invalid");
    Assert::IsTrue(Crypto::NameOf(SecurityKeyPurpose::RecoverySecret) == "recovery.neuroncore.invalid");
    Assert::IsTrue(Crypto::NameOf(SecurityKeyPurpose::UnlockingSecret) == "unlocking.neuroncore.invalid");
    Assert::IsTrue(Crypto::NameOf(static_cast<SecurityKeyPurpose>(4)).empty());
    Assert::IsTrue(Crypto::NameHashOf(SecurityKeyPurpose::Signing) ==
                   HexBytes<32>("6367b1091532af4b8193c16b5ce87526daf4561351956f8f03ea5205859b1524"));
    Assert::IsTrue(Crypto::NameHashOf(SecurityKeyPurpose::RecoverySecret) ==
                   HexBytes<32>("8ff529151e6ecb666e17ccb14de3c913488140330c0403de476b80f67dd36e59"));
    Assert::IsTrue(Crypto::NameHashOf(SecurityKeyPurpose::UnlockingSecret) ==
                   HexBytes<32>("5dab438968785822308a90511ad09f7a2dea5797b420bda9cb05d07ee2c16530"));
  }

  TEST_METHOD(TheTextsAreTheseBytes)
  {
    Assert::IsTrue(Crypto::SigningClientData(SALT) ==
                   BytesOfText(R"({"type":"webauthn.get","challenge":"AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8",)"
                               R"("origin":"https://signing.neuroncore.invalid","crossOrigin":false})"));
    Assert::IsTrue(Crypto::MakingClientData(SecurityKeyPurpose::RecoverySecret, SALT) ==
                   BytesOfText(R"({"type":"webauthn.create","challenge":"AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8",)"
                               R"("origin":"https://recovery.neuroncore.invalid","crossOrigin":false})"));
    Assert::IsTrue(Crypto::SecretClientData(SecurityKeyPurpose::UnlockingSecret, SALT, FRESH) ==
                   BytesOfText(R"({"type":"webauthn.get","challenge":"TmV1cm9uQ29yZSBhc2tzIGZvciBhIHNlY3JldAABAgMEBQYHCAkKCwwNDg8QERIT)"
                               R"(FBUWFxgZGhscHR4f4OHi4-Tl5ufo6err7O3u7_Dx8vP09fb3-Pn6-_z9_v8",)"
                               R"("origin":"https://unlocking.neuroncore.invalid","crossOrigin":false})"));
  }

  TEST_METHOD(ASignatureOnTheTextIsTheAlgorithms)
  {
    const Bytes data = AuthenticatorData(SecurityKeyPurpose::Signing, USED);
    const Bytes clientData = Crypto::SigningClientData(SALT);
    const Bytes ecdsa = SignWithKnownKey(data, clientData);
    const std::optional<std::vector<std::uint8_t>> signature =
      Crypto::WriteSecurityKeySignature({.ecdsa = ecdsa, .authenticatorData = data, .clientData = clientData});
    Assert::IsTrue(signature.has_value());
    if (signature)
    {
      const Bytes publicKey = PublicKeyFor(SecurityKeyPurpose::Signing);
      Assert::IsTrue(Crypto::VerifySignature({.algorithm = Crypto::SignatureAlgorithm::SecurityKeyP256, .bytes = publicKey}, SALT,
                                             {.algorithm = Crypto::SignatureAlgorithm::SecurityKeyP256, .bytes = *signature}) ==
                     Crypto::SignatureFault::None);
    }
  }

  TEST_METHOD(AnHonestSecretAnswerIsTaken)
  {
    Assert::IsTrue(SecretAnswer{}.IsTaken());
    // As a security key gives it: with an extension, which is not read.
    SecretAnswer extended;
    extended.authenticatorData = AuthenticatorData(SecurityKeyPurpose::RecoverySecret, 0x85);
    Append(extended.authenticatorData, BytesOfText("anything"));
    Assert::IsTrue(extended.IsTaken());
  }

  TEST_METHOD(ASecretAnswerIsForOneQuestion)
  {
    SecretAnswer anotherSalt;
    anotherSalt.salt[31] ^= 0x01u;
    Assert::IsFalse(anotherSalt.IsTaken());
    // Yesterday's answer.
    SecretAnswer notFresh;
    notFresh.fresh[0] ^= 0x01u;
    Assert::IsFalse(notFresh.IsTaken());

    SecretAnswer anotherPurpose;
    anotherPurpose.purpose = SecurityKeyPurpose::UnlockingSecret;
    Assert::IsFalse(anotherPurpose.IsTaken());
    anotherPurpose.publicKey = PublicKeyFor(SecurityKeyPurpose::UnlockingSecret);
    Assert::IsFalse(anotherPurpose.IsTaken());

    SecretAnswer signedAnEvent;
    signedAnEvent.signedText = Crypto::SigningClientData(SALT);
    Assert::IsFalse(signedAnEvent.IsTaken());
  }

  TEST_METHOD(ASigningKeyNeverAnswersForASecret)
  {
    SecretAnswer answer;
    answer.purpose = SecurityKeyPurpose::Signing;
    answer.publicKey = PublicKeyFor(SecurityKeyPurpose::Signing);
    answer.authenticatorData = AuthenticatorData(SecurityKeyPurpose::Signing, USED);
    answer.signedText = Crypto::SecretClientData(SecurityKeyPurpose::Signing, SALT, FRESH);
    Assert::IsFalse(answer.IsTaken());
  }

  TEST_METHOD(ASecretAnswerNeedsTheTouchAndThePinAndNoCopy)
  {
    for (const unsigned flags : {0x00u, 0x01u, 0x04u, 0x0Du, 0x1Du, 0x45u})
    {
      SecretAnswer answer;
      answer.authenticatorData = AuthenticatorData(SecurityKeyPurpose::RecoverySecret, static_cast<std::uint8_t>(flags));
      Assert::IsFalse(answer.IsTaken());
    }
  }

  // The signature that comes with a secret must never pass for one on a hash, whatever the hash is.
  TEST_METHOD(TheTextForASecretIsNoTextForAHash)
  {
    const Bytes text = Crypto::SecretClientData(SecurityKeyPurpose::RecoverySecret, SALT, FRESH);
    const Bytes data = AuthenticatorData(SecurityKeyPurpose::RecoverySecret, USED);
    const Bytes ecdsa = SignWithKnownKey(data, text);
    const std::optional<std::vector<std::uint8_t>> signature =
      Crypto::WriteSecurityKeySignature({.ecdsa = ecdsa, .authenticatorData = data, .clientData = text});
    Assert::IsTrue(signature.has_value());
    if (signature)
    {
      // The hash that the challenge begins with is the nearest there is.
      Crypto::Hash256 hash{};
      std::ranges::copy(BytesOfText("NeuronCore asks for a secret"), hash.begin());
      std::ranges::copy(std::span(SALT).first(4), hash.begin() + 28);
      const Bytes publicKey = PublicKeyFor(SecurityKeyPurpose::RecoverySecret);
      Crypto::SecurityKeyUse use;
      Assert::IsTrue(Crypto::VerifySecurityKeySignature({.algorithm = Crypto::SignatureAlgorithm::SecurityKeyP256, .bytes = publicKey},
                                                        hash,
                                                        {.algorithm = Crypto::SignatureAlgorithm::SecurityKeyP256, .bytes = *signature},
                                                        use) == Crypto::SignatureFault::Refused);
      Assert::IsTrue(Crypto::ReadSecurityKeySignature(*signature).has_value());
    }
  }
};

} // namespace Neuron::CryptoTests
