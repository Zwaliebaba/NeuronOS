// Tests/BrokerCoreTests/SecurityKeySays.h
//
// What a security key says to one fixed question of each kind (ADR-146). No security key has been near this. The key is
// one that everybody knows, as in Tests/CryptoTests/KnownP256Key.h: with the private key 1 and the nonce 1, r is the x of
// the curve's base point. The second halves of the signatures were worked out with Python's hashlib and integers.
#pragma once

#include "CppUnitTest.h"

#include "BrokerCore/SecurityKeyQuestion.h"
#include "Crypto/SecurityKeyQuestion.h"
#include "Encoding/SecurityKeyRecords.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace Neuron::BrokerCoreTests
{

using SaidBytes = std::vector<std::uint8_t>;
using SaidNumber = std::array<std::uint8_t, 32>;

inline constexpr SaidNumber SAID_X{0x6B, 0x17, 0xD1, 0xF2, 0xE1, 0x2C, 0x42, 0x47, 0xF8, 0xBC, 0xE6, 0xE5, 0x63, 0xA4, 0x40, 0xF2,
                                   0x77, 0x03, 0x7D, 0x81, 0x2D, 0xEB, 0x33, 0xA0, 0xF4, 0xA1, 0x39, 0x45, 0xD8, 0x98, 0xC2, 0x96};
inline constexpr SaidNumber SAID_Y{0x4F, 0xE3, 0x42, 0xE2, 0xFE, 0x1A, 0x7F, 0x9B, 0x8E, 0xE7, 0xEB, 0x4A, 0x7C, 0x0F, 0x9E, 0x16,
                                   0x2B, 0xCE, 0x33, 0x57, 0x6B, 0x31, 0x5E, 0xCE, 0xCB, 0xB6, 0x40, 0x68, 0x37, 0xBF, 0x51, 0xF5};

/// One use of the key: its flags, 1 for a touch, 4 for the PIN and 8 for a key that can be copied, and the signature's
/// second half.
struct SaidUse
{
  std::uint8_t flags;
  SaidNumber secondHalf;
};
inline constexpr SaidUse SIGNED_WITH_PIN{5,
                                         {0x28, 0x85, 0xED, 0x7C, 0x72, 0xA6, 0x03, 0x1E, 0x78, 0xDF, 0x04, 0x26, 0xD7, 0xB7, 0xA7, 0x2F,
                                          0x0C, 0x25, 0xD6, 0xE2, 0x06, 0x41, 0x15, 0x6A, 0xC2, 0x78, 0xF4, 0x87, 0x27, 0x7B, 0x38, 0xF7}};
inline constexpr SaidUse SIGNED_BY_TOUCH{1,
                                         {0xC1, 0xB7, 0x3F, 0xD7, 0xEC, 0x6E, 0xAC, 0x90, 0x81, 0x2B, 0xBA, 0x3D, 0x5C, 0x3E, 0x4E, 0xB1,
                                          0x2C, 0x92, 0x83, 0x69, 0x8B, 0x59, 0xAA, 0x55, 0xCA, 0x7D, 0x2C, 0xED, 0x15, 0xB7, 0xC5, 0x36}};
inline constexpr SaidUse SIGNED_UNTOUCHED{4,
                                          {0x19, 0xE9, 0xB6, 0x9C, 0x32, 0x9D, 0xDC, 0x12, 0xE8, 0x78, 0x8D, 0x52, 0x90, 0x57, 0xB5, 0x6D,
                                           0xB4, 0xFA, 0x76, 0xDF, 0x85, 0x14, 0xC4, 0x14, 0x08, 0xC5, 0xA5, 0x85, 0x03, 0xD4, 0xE1, 0x36}};
inline constexpr SaidUse SIGNED_COPYABLE{13,
                                         {0x2F, 0x84, 0x0E, 0x2D, 0xC4, 0x8F, 0x4C, 0x7F, 0x16, 0xC9, 0x5D, 0xB6, 0x99, 0x5A, 0x73, 0x4F,
                                          0x78, 0x81, 0x0E, 0xCE, 0x7A, 0x86, 0x15, 0xBA, 0x9C, 0x50, 0xF3, 0x6D, 0x68, 0x66, 0xD6, 0xA5}};
inline constexpr SaidUse GAVE_SECRET{5, {0x87, 0x12, 0x83, 0x10, 0xCA, 0x59, 0x3A, 0x8B, 0xA9, 0x5F, 0xAA, 0x99, 0x71, 0xF6, 0x48, 0xF4,
                                         0x15, 0x15, 0x1F, 0x37, 0x1E, 0x0F, 0x28, 0xA1, 0x61, 0x4B, 0xF1, 0xCD, 0x83, 0x5E, 0x42, 0xAF}};

inline void AppendTo(SaidBytes& _bytes, std::span<const std::uint8_t> _more)
{
  _bytes.insert(_bytes.end(), _more.begin(), _more.end());
}

/// 0, 1, 2 and so on: what each question is about.
inline SaidNumber SaidSubject(std::uint8_t _first = 0)
{
  SaidNumber subject{};
  for (std::size_t index = 0; index < subject.size(); ++index)
  {
    subject[index] = static_cast<std::uint8_t>(_first + index);
  }
  return subject;
}

inline BrokerCore::SecurityKeyCredential SaidCredential(Crypto::SecurityKeyPurpose _purpose, std::uint8_t _id = 7)
{
  SaidBytes key{0x04};
  AppendTo(key, SAID_X);
  AppendTo(key, SAID_Y);
  AppendTo(key, Crypto::NameHashOf(_purpose));
  BrokerCore::SecurityKeyCredential credential{.id = SaidBytes(16, _id), .publicKey = {}};
  std::ranges::copy(key, credential.publicKey.begin());
  return credential;
}

/// One security key's credential is the second that is named.
inline BrokerCore::SecurityKeyQuestion SigningQuestion()
{
  BrokerCore::SecurityKeyCredential other = SaidCredential(Crypto::SecurityKeyPurpose::Signing, 8);
  other.publicKey[1] ^= 1u;
  return {.kind = Encoding::SecurityKeyAskKind::Sign,
          .purpose = Crypto::SecurityKeyPurpose::Signing,
          .isPinRequired = true,
          .subject = SaidSubject(),
          .fresh = {},
          .credentials = {other, SaidCredential(Crypto::SecurityKeyPurpose::Signing)}};
}

inline BrokerCore::SecurityKeyQuestion SecretQuestion()
{
  return {.kind = Encoding::SecurityKeyAskKind::GiveSecret,
          .purpose = Crypto::SecurityKeyPurpose::RecoverySecret,
          .isPinRequired = true,
          .subject = SaidSubject(),
          .fresh = SaidSubject(0xE0),
          .credentials = {SaidCredential(Crypto::SecurityKeyPurpose::RecoverySecret)}};
}

inline BrokerCore::SecurityKeyQuestion MakingQuestion()
{
  return {.kind = Encoding::SecurityKeyAskKind::MakeCredential,
          .purpose = Crypto::SecurityKeyPurpose::Signing,
          .isPinRequired = true,
          .subject = SaidSubject(),
          .fresh = {},
          .credentials = {}};
}

/// What the key says to one of them, of which a test changes a part.
struct Said
{
  SaidBytes credential;
  SaidBytes authenticatorData;
  SaidBytes signatureInDer;
  SaidBytes secret;

  [[nodiscard]] SaidBytes Message() const
  {
    SaidBytes message(Encoding::SECURITY_KEY_ANSWER_BYTES);
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(
      Encoding::WriteSecurityKeyAnswer({.outcome = Encoding::SecurityKeyOutcome::Answered,
                                        .credential = credential,
                                        .authenticatorData = authenticatorData,
                                        .signatureInDer = signatureInDer,
                                        .secret = secret},
                                       std::span(message).first<Encoding::SECURITY_KEY_ANSWER_BYTES>()));
    return message;
  }
};

inline SaidBytes OutcomeMessage(Encoding::SecurityKeyOutcome _outcome)
{
  SaidBytes message(Encoding::SECURITY_KEY_ANSWER_BYTES);
  Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(
    Encoding::WriteSecurityKeyAnswer({.outcome = _outcome}, std::span(message).first<Encoding::SECURITY_KEY_ANSWER_BYTES>()));
  return message;
}

inline Said SaidWithUse(Crypto::SecurityKeyPurpose _purpose, const SaidUse& _use)
{
  Said said;
  said.credential = SaidCredential(_purpose).id;
  AppendTo(said.authenticatorData, Crypto::NameHashOf(_purpose));
  AppendTo(said.authenticatorData, std::array<std::uint8_t, 5>{_use.flags, 0, 0, 0, 9});
  const bool isLong = _use.secondHalf[0] >= 0x80; // a zero for the sign
  said.signatureInDer = {0x30, static_cast<std::uint8_t>(isLong ? 69 : 68), 0x02, 32};
  AppendTo(said.signatureInDer, SAID_X);
  AppendTo(said.signatureInDer, std::array<std::uint8_t, 2>{0x02, static_cast<std::uint8_t>(isLong ? 33 : 32)});
  if (isLong)
  {
    said.signatureInDer.push_back(0);
  }
  AppendTo(said.signatureInDer, _use.secondHalf);
  return said;
}

inline Said SignedSaid(const SaidUse& _use = SIGNED_WITH_PIN)
{
  return SaidWithUse(Crypto::SecurityKeyPurpose::Signing, _use);
}

inline Said SecretSaid()
{
  Said said = SaidWithUse(Crypto::SecurityKeyPurpose::RecoverySecret, GAVE_SECRET);
  said.secret = SaidBytes(32, 0x5A);
  return said;
}

inline Said MadeSaid()
{
  Said said;
  AppendTo(said.authenticatorData, Crypto::NameHashOf(Crypto::SecurityKeyPurpose::Signing));
  AppendTo(said.authenticatorData, std::array<std::uint8_t, 5>{0xC5, 0, 0, 0, 0});
  AppendTo(said.authenticatorData, SaidBytes(16, 0x11)); // the model
  const BrokerCore::SecurityKeyCredential credential = SaidCredential(Crypto::SecurityKeyPurpose::Signing);
  AppendTo(said.authenticatorData, std::array<std::uint8_t, 2>{0, static_cast<std::uint8_t>(credential.id.size())});
  AppendTo(said.authenticatorData, credential.id);
  // ES256 on P-256, as COSE has it.
  AppendTo(said.authenticatorData, std::array<std::uint8_t, 10>{0xA5, 0x01, 0x02, 0x03, 0x26, 0x20, 0x01, 0x21, 0x58, 0x20});
  AppendTo(said.authenticatorData, SAID_X);
  AppendTo(said.authenticatorData, std::array<std::uint8_t, 3>{0x22, 0x58, 0x20});
  AppendTo(said.authenticatorData, SAID_Y);
  // {"credProtect": 2}
  AppendTo(said.authenticatorData, std::array<std::uint8_t, 14>{0xA1, 0x6B, 'c', 'r', 'e', 'd', 'P', 'r', 'o', 't', 'e', 'c', 't', 2});
  return said;
}

} // namespace Neuron::BrokerCoreTests
