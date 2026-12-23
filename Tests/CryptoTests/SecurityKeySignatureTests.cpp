// Tests/CryptoTests/SecurityKeySignatureTests.cpp
//
// The signature of a security key (ADR-104). No security key has been near these tests: the suite makes the signatures
// itself, in the form Web Authentication specifies. W3C's own examples are not used, because they are not among the
// sources of test vectors the owner approved.
//
// P-256 is never signed with in software here, so the tests use a key that needs no multiplying of points. With the
// private key 1 the public key is the curve's base point G, and with the nonce 1 so is the point a signature names. Then r
// is G's x, and s is the digest plus r. That is a genuine signature, by a key that everybody knows.
#include "pch.h"
#include "Crypto/SecurityKeySignature.h"
#include "Crypto/HashKind.h"
#include "Crypto/Sha256.h"
#include "Tests/CryptoTests/TestBytes.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

namespace
{

using Number = std::array<std::uint8_t, 32>;

constexpr Number BASE_X = HexBytes<32>("6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296");
constexpr Number BASE_Y = HexBytes<32>("4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5");
constexpr Number ORDER = HexBytes<32>("ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551");

constexpr std::string_view RELYING_PARTY = "neuroncore.example";
constexpr std::string_view CLIENT_DATA_END = R"(,"origin":"https://neuroncore.example","crossOrigin":false})";

constexpr unsigned TOUCHED = 0x01u;
constexpr unsigned VERIFIED = 0x04u;
constexpr unsigned COPYABLE = 0x08u;
constexpr unsigned COPIED = 0x10u;
constexpr unsigned NEW_KEY = 0x40u;
constexpr unsigned EXTENDED = 0x80u;

// The bytes 0 to 31, and the same in base64url.
constexpr std::string_view COUNTING_CHALLENGE = "AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8";
constexpr Crypto::Hash256 COUNTING_HASH = HexBytes<32>("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");

Number Sha256Of(std::span<const std::uint8_t> _bytes)
{
  Crypto::Sha256 sha;
  sha.Update(_bytes);
  Number hash{};
  sha.Finish(hash);
  return hash;
}

void Append(Bytes& _bytes, std::span<const std::uint8_t> _more)
{
  _bytes.insert(_bytes.end(), _more.begin(), _more.end());
}

// `_left` + `_right` modulo the group's order, for a right below it.
Number AddModuloOrder(const Number& _left, const Number& _right)
{
  std::array<unsigned, 33> sum{};
  for (std::size_t index = 32; index-- > 0;)
  {
    const unsigned digit = sum[index + 1] + _left[index] + _right[index];
    sum[index + 1] = digit & 0xFFu;
    sum[index] = digit >> 8u;
  }
  // The sum is below three times the order, so two subtractions are enough.
  for (int round = 0; round < 2; ++round)
  {
    std::array<unsigned, 33> difference{};
    unsigned borrow = 0;
    for (std::size_t index = 33; index-- > 0;)
    {
      const unsigned digit = sum[index] - (index == 0 ? 0u : ORDER[index - 1]) - borrow;
      difference[index] = digit & 0xFFu;
      borrow = (digit >> 8u) & 1u;
    }
    if (borrow == 0)
    {
      sum = difference;
    }
  }
  Number result{};
  std::transform(sum.begin() + 1, sum.end(), result.begin(), [](unsigned _digit) { return static_cast<std::uint8_t>(_digit); });
  return result;
}

Bytes PublicKeyFor(std::string_view _relyingParty)
{
  Bytes key{0x04};
  Append(key, BASE_X);
  Append(key, BASE_Y);
  Append(key, Sha256Of(BytesOfText(_relyingParty)));
  return key;
}

Bytes AuthenticatorData(unsigned _flags, std::span<const std::uint8_t> _extensions = {})
{
  Bytes data = ToBytes(Sha256Of(BytesOfText(RELYING_PARTY)));
  data.push_back(static_cast<std::uint8_t>(_flags));
  Append(data, std::array<std::uint8_t, 4>{0, 0, 0, 9});
  Append(data, _extensions);
  return data;
}

Bytes ClientData(std::string_view _type, std::string_view _challenge, std::string_view _end = CLIENT_DATA_END)
{
  std::string text = R"({"type":")";
  text.append(_type).append(R"(","challenge":")").append(_challenge).append("\"").append(_end);
  return BytesOfText(text);
}

// The bytes of a signature on the two, put together here and not by WriteSecurityKeySignature.
Bytes Sign(std::span<const std::uint8_t> _authenticatorData, std::span<const std::uint8_t> _clientData)
{
  Bytes message = ToBytes(_authenticatorData);
  Append(message, Sha256Of(_clientData));
  Bytes signature = ToBytes(BASE_X);
  Append(signature, AddModuloOrder(Sha256Of(message), BASE_X));
  const std::size_t size = _authenticatorData.size();
  Append(signature, std::array<std::uint8_t, 4>{static_cast<std::uint8_t>(size & 0xFFu), static_cast<std::uint8_t>(size >> 8u), 0, 0});
  Append(signature, _authenticatorData);
  Append(signature, _clientData);
  return signature;
}

Bytes SignWithFlags(unsigned _flags)
{
  return Sign(AuthenticatorData(_flags), ClientData("webauthn.get", COUNTING_CHALLENGE));
}

struct Answer
{
  Crypto::SignatureFault fault;
  Crypto::SecurityKeyUse use;
};

Answer Ask(std::span<const std::uint8_t> _publicKey, const Crypto::Hash256& _hash, std::span<const std::uint8_t> _signature)
{
  Answer answer{.fault = Crypto::SignatureFault::UnsupportedAlgorithm,
                .use = {.isTouched = true, .isUserVerified = true, .isCopyable = true}};
  answer.fault =
    Crypto::VerifySecurityKeySignature({.algorithm = Crypto::SignatureAlgorithm::SecurityKeyP256, .bytes = _publicKey}, _hash,
                                       {.algorithm = Crypto::SignatureAlgorithm::SecurityKeyP256, .bytes = _signature}, answer.use);
  return answer;
}

Crypto::SignatureFault AskPlainly(std::span<const std::uint8_t> _publicKey, const Crypto::Hash256& _hash,
                                  std::span<const std::uint8_t> _signature)
{
  return Crypto::VerifySignature({.algorithm = Crypto::SignatureAlgorithm::SecurityKeyP256, .bytes = _publicKey}, _hash,
                                 {.algorithm = Crypto::SignatureAlgorithm::SecurityKeyP256, .bytes = _signature});
}

void ExpectGenuine(std::span<const std::uint8_t> _signature)
{
  Assert::IsTrue(Ask(PublicKeyFor(RELYING_PARTY), COUNTING_HASH, _signature).fault == Crypto::SignatureFault::None);
}

// Refused, and nothing said about a touch or a PIN that nobody has shown.
void ExpectRefused(std::span<const std::uint8_t> _publicKey, const Crypto::Hash256& _hash, std::span<const std::uint8_t> _signature)
{
  const Answer answer = Ask(_publicKey, _hash, _signature);
  Assert::IsTrue(answer.fault == Crypto::SignatureFault::Refused);
  Assert::IsFalse(answer.use.isTouched || answer.use.isUserVerified || answer.use.isCopyable);
  Assert::IsTrue(AskPlainly(_publicKey, _hash, _signature) == Crypto::SignatureFault::Refused);
}

void ExpectRefused(std::span<const std::uint8_t> _signature)
{
  ExpectRefused(PublicKeyFor(RELYING_PARTY), COUNTING_HASH, _signature);
}

} // namespace

TEST_CLASS(SecurityKeySignatureTests)
{
public:
  // Made on 2026-12-23 for this suite by Yubico's python-fido2 2.3.0, which wrote the two texts, and OpenSSL, which signed
  // with a random key that was not kept. Neither shares a line with this tree.
  TEST_METHOD(AnotherProgramsSignatureIsGenuine)
  {
    const Bytes publicKey =
      BytesFromHex("0441abe72ecb146d2206043470788a69cc38edf97848f96729fc7329fe9cf2f28f6dfc9f9a963fb8662ec152067d9f718702"
                   "dfb5201982540a3f5f0b0802f09c1b0887959329404d85f79ed0e052d3b5207fa9fa62b520a2741d5839a90a02f92c");
    constexpr Crypto::Hash256 HASH = HexBytes<32>("1330f345fdcfd57746284729bc0ca528dd2eeb5dce8c5a088be2a99dacdb5ae8");
    const Bytes signature = BytesFromHex(
      "bfd533e0bd92e048c7c6478f64eca4ed500c264373d5be00cf5137e1e9ee3fbbd1da2dbf69fc32ad583463d9501106babc8c580abce500439a4acc4bc9e3"
      "4a8f250000000887959329404d85f79ed0e052d3b5207fa9fa62b520a2741d5839a90a02f92c05059149a07b2274797065223a22776562617574686e2e67"
      "6574222c226368616c6c656e6765223a22457a447a52663350315864474b4563707641796c4b4e30753631334f6a466f49692d4b706e617a62577567222c"
      "226f726967696e223a2268747470733a2f2f6e6575726f6e636f72652e6578616d706c65222c2263726f73734f726967696e223a66616c73657d");
    const Answer answer = Ask(publicKey, HASH, signature);
    Assert::IsTrue(answer.fault == Crypto::SignatureFault::None);
    Assert::IsTrue(answer.use.isTouched && answer.use.isUserVerified && !answer.use.isCopyable);
    Assert::IsTrue(AskPlainly(publicKey, HASH, signature) == Crypto::SignatureFault::None);
    ExpectRefused(publicKey, COUNTING_HASH, signature);
  }

  TEST_METHOD(WhatTheKeySaysIsReportedAndNotJudged)
  {
    const Bytes publicKey = PublicKeyFor(RELYING_PARTY);
    for (const unsigned flags : {0x00u, 0x01u, 0x04u, 0x05u, 0x0Du, 0x1Du})
    {
      const Answer answer = Ask(publicKey, COUNTING_HASH, SignWithFlags(flags));
      Assert::IsTrue(answer.fault == Crypto::SignatureFault::None);
      Assert::AreEqual((flags & TOUCHED) != 0, answer.use.isTouched);
      Assert::AreEqual((flags & VERIFIED) != 0, answer.use.isUserVerified);
      Assert::AreEqual((flags & COPYABLE) != 0, answer.use.isCopyable);
    }
  }

  TEST_METHOD(VerifySignatureWantsTheTouchAndThePin)
  {
    const Bytes publicKey = PublicKeyFor(RELYING_PARTY);
    Assert::IsTrue(AskPlainly(publicKey, COUNTING_HASH, SignWithFlags(TOUCHED | VERIFIED)) == Crypto::SignatureFault::None);
    for (const unsigned flags : {0u, TOUCHED, VERIFIED})
    {
      Assert::IsTrue(AskPlainly(publicKey, COUNTING_HASH, SignWithFlags(flags)) == Crypto::SignatureFault::Refused);
    }
  }

  TEST_METHOD(AFlagChangedAfterwardsIsRefused)
  {
    // A touch without the PIN can't be made to look like more.
    Bytes signature = SignWithFlags(TOUCHED);
    constexpr std::size_t FLAGS_OFFSET = 64 + 4 + 32;
    Assert::IsTrue(signature[FLAGS_OFFSET] == TOUCHED);
    signature[FLAGS_OFFSET] = static_cast<std::uint8_t>(TOUCHED | VERIFIED);
    ExpectRefused(signature);
  }

  TEST_METHOD(ASignatureIsForOneHashAndOneKey)
  {
    const Bytes signature = SignWithFlags(TOUCHED | VERIFIED);
    ExpectGenuine(signature);
    ExpectRefused(PublicKeyFor(RELYING_PARTY), Crypto::HashOf(Crypto::HashKind::KeyEvent, COUNTING_HASH), signature);
    Crypto::Hash256 lastBitChanged = COUNTING_HASH;
    lastBitChanged[31] = static_cast<std::uint8_t>(lastBitChanged[31] ^ 0x01u);
    ExpectRefused(PublicKeyFor(RELYING_PARTY), lastBitChanged, signature);
    // The same key made for another name, as a web site's would be.
    ExpectRefused(PublicKeyFor("another.example"), COUNTING_HASH, signature);
    Bytes shorter = PublicKeyFor(RELYING_PARTY);
    shorter.pop_back();
    ExpectRefused(shorter, COUNTING_HASH, signature);
    Bytes longer = PublicKeyFor(RELYING_PARTY);
    longer.push_back(0);
    ExpectRefused(longer, COUNTING_HASH, signature);
    ExpectRefused({}, COUNTING_HASH, signature);
  }

  TEST_METHOD(OnlyClientDataThatAsksForThisHashCounts)
  {
    const Bytes data = AuthenticatorData(TOUCHED | VERIFIED);
    const auto refused = [&data](std::string_view _clientData) { ExpectRefused(Sign(data, BytesOfText(_clientData))); };
    // Each of these is signed by the key, and says something else.
    ExpectRefused(Sign(data, ClientData("webauthn.create", COUNTING_CHALLENGE)));
    ExpectRefused(Sign(data, ClientData("webauthn.get", "AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8=")));
    ExpectRefused(Sign(data, ClientData("webauthn.get", "AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh9")));
    ExpectRefused(Sign(data, ClientData("webauthn.get", "AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh")));
    refused(R"({"challenge":"AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8","type":"webauthn.get"})");
    refused(R"({ "type":"webauthn.get","challenge":"AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8"})");
    refused(R"({"type":"webauthn.get","challenge":"AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8)");
    refused("{");
  }

  TEST_METHOD(BothOfBase64urlsOwnCharactersAreWritten)
  {
    // 0xFB 0xFF 0xBF is "-_-_" three bytes at a time, and the last two bytes, 0xFB 0xFF, are "-_8".
    Crypto::Hash256 hash{};
    std::string challenge;
    for (std::size_t index = 0; index < hash.size(); ++index)
    {
      hash[index] = std::array<std::uint8_t, 3>{0xFB, 0xFF, 0xBF}[index % 3];
    }
    for (int group = 0; group < 10; ++group)
    {
      challenge.append("-_-_");
    }
    challenge.append("-_8");
    const Bytes signature = Sign(AuthenticatorData(TOUCHED), ClientData("webauthn.get", challenge));
    Assert::IsTrue(Ask(PublicKeyFor(RELYING_PARTY), hash, signature).fault == Crypto::SignatureFault::None);
  }

  TEST_METHOD(WhatFollowsTheChallengeIsSignedAndNotRead)
  {
    const Bytes data = AuthenticatorData(TOUCHED | VERIFIED);
    ExpectGenuine(Sign(data, ClientData("webauthn.get", COUNTING_CHALLENGE, R"(,"origin":"another","crossOrigin":true,"new":[1]})")));
    Bytes changed = Sign(data, ClientData("webauthn.get", COUNTING_CHALLENGE));
    changed[changed.size() - 10] = static_cast<std::uint8_t>(changed[changed.size() - 10] ^ 0x01u);
    ExpectRefused(changed);
  }

  TEST_METHOD(AuthenticatorDataHasItsFlagsForm)
  {
    const Bytes clientData = ClientData("webauthn.get", COUNTING_CHALLENGE);
    constexpr std::array<std::uint8_t, 5> EXTENSION{0xA1, 0x61, 'x', 0x01, 0x00};
    const unsigned used = TOUCHED | VERIFIED;
    ExpectGenuine(Sign(AuthenticatorData(used | EXTENDED, EXTENSION), clientData));
    // Bits WebAuthn keeps for later are not judged.
    ExpectGenuine(Sign(AuthenticatorData(used | 0x22u), clientData));

    ExpectRefused(Sign(AuthenticatorData(used, EXTENSION), clientData));
    ExpectRefused(Sign(AuthenticatorData(used | EXTENDED), clientData));
    ExpectRefused(Sign(AuthenticatorData(used | NEW_KEY), clientData));
    ExpectRefused(Sign(AuthenticatorData(used | NEW_KEY | EXTENDED, EXTENSION), clientData));
    ExpectRefused(Sign(AuthenticatorData(used | COPIED), clientData));
    Bytes tooShort = AuthenticatorData(used);
    tooShort.pop_back();
    ExpectRefused(Sign(tooShort, clientData));
  }

  TEST_METHOD(ThePartsHaveCeilings)
  {
    const unsigned used = TOUCHED | VERIFIED | EXTENDED;
    const Bytes clientData = ClientData("webauthn.get", COUNTING_CHALLENGE);
    const Bytes extensions(Crypto::AUTHENTICATOR_DATA_BYTES_MAX - Crypto::AUTHENTICATOR_DATA_BYTES_MIN, 0x11);
    ExpectGenuine(Sign(AuthenticatorData(used, extensions), clientData));
    Bytes oneMore = extensions;
    oneMore.push_back(0x11);
    ExpectRefused(Sign(AuthenticatorData(used, oneMore), clientData));

    const Bytes data = AuthenticatorData(TOUCHED | VERIFIED);
    Bytes longest = clientData;
    longest.resize(Crypto::CLIENT_DATA_BYTES_MAX, ' ');
    ExpectGenuine(Sign(data, longest));
    longest.push_back(' ');
    ExpectRefused(Sign(data, longest));
    ExpectRefused(Sign(data, {}));
  }

  TEST_METHOD(EveryShorterSignatureIsRefused)
  {
    const Bytes signature = SignWithFlags(TOUCHED | VERIFIED);
    // Up to the end of the challenge nothing gets as far as the curve, so this is quick. Behind it a few are enough.
    for (std::size_t size = 0; size < signature.size(); size += size < signature.size() - CLIENT_DATA_END.size() ? 1 : 20)
    {
      ExpectRefused(std::span(signature).first(size));
    }
  }

  TEST_METHOD(TheSizeIsReadWhole)
  {
    // The size of the authenticator data at its largest, one beyond what is there, and with only its highest byte set.
    const Bytes signature = SignWithFlags(TOUCHED | VERIFIED);
    for (const auto& size : std::initializer_list<std::array<std::uint8_t, 4>>{{0xFF, 0xFF, 0xFF, 0xFF},
                                                                               {0x00, 0x00, 0x00, 0x00},
                                                                               {0x25, 0x00, 0x00, 0x01},
                                                                               {0x25, 0x01, 0x00, 0x00},
                                                                               {0x24, 0x00, 0x00, 0x00}})
    {
      Bytes changed = signature;
      std::ranges::copy(size, changed.begin() + 64);
      Assert::IsFalse(Crypto::ReadSecurityKeySignature(changed).has_value());
      ExpectRefused(changed);
    }
  }

  TEST_METHOD(WhatIsWrittenIsWhatIsRead)
  {
    const Bytes data = AuthenticatorData(TOUCHED);
    const Bytes clientData = ClientData("webauthn.get", COUNTING_CHALLENGE);
    const Bytes signature = Sign(data, clientData);
    const std::optional<Crypto::SecurityKeySignatureParts> parts = Crypto::ReadSecurityKeySignature(signature);
    Assert::IsTrue(parts.has_value());
    if (parts)
    {
      Assert::IsTrue(ToBytes(parts->authenticatorData) == data && ToBytes(parts->clientData) == clientData);
      Assert::IsTrue(Crypto::WriteSecurityKeySignature(*parts) == signature);
      // What could not be read back is not written.
      Assert::IsFalse(Crypto::WriteSecurityKeySignature(
                        {.ecdsa = parts->ecdsa.first(63), .authenticatorData = parts->authenticatorData, .clientData = parts->clientData})
                        .has_value());
      Assert::IsFalse(
        Crypto::WriteSecurityKeySignature({.ecdsa = parts->ecdsa, .authenticatorData = parts->authenticatorData, .clientData = {}})
          .has_value());
    }
  }

  TEST_METHOD(AnotherAlgorithmIsAnswered)
  {
    const Bytes publicKey = PublicKeyFor(RELYING_PARTY);
    const Bytes signature = SignWithFlags(TOUCHED | VERIFIED);
    const Crypto::PublicKeyView key{.algorithm = Crypto::SignatureAlgorithm::SecurityKeyP256, .bytes = publicKey};
    const Crypto::SignatureView made{.algorithm = Crypto::SignatureAlgorithm::SecurityKeyP256, .bytes = signature};
    // The same point is a TPM's key under number 3, and neither number takes the other's signature.
    const Crypto::PublicKeyView tpmKey{.algorithm = Crypto::SignatureAlgorithm::EcdsaP256, .bytes = std::span(publicKey).first(65)};
    const Crypto::SignatureView tpmSignature{.algorithm = Crypto::SignatureAlgorithm::EcdsaP256, .bytes = std::span(signature).first(64)};
    constexpr auto UNKNOWN_ALGORITHM = static_cast<Crypto::SignatureAlgorithm>(0xFFFFFFFFu);
    Crypto::SecurityKeyUse use{.isTouched = true};
    const auto ask = [&use](const Crypto::PublicKeyView& _key, const Crypto::SignatureView& _signature)
    { return Crypto::VerifySecurityKeySignature(_key, COUNTING_HASH, _signature, use); };
    Assert::IsTrue(ask(key, tpmSignature) == Crypto::SignatureFault::Refused);
    Assert::IsFalse(use.isTouched);
    Assert::IsTrue(ask(tpmKey, made) == Crypto::SignatureFault::Refused);
    Assert::IsTrue(ask(tpmKey, tpmSignature) == Crypto::SignatureFault::Refused);
    Assert::IsTrue(Crypto::VerifySignature(tpmKey, COUNTING_HASH, made) == Crypto::SignatureFault::Refused);
    Assert::IsTrue(ask({.algorithm = UNKNOWN_ALGORITHM, .bytes = publicKey}, made) == Crypto::SignatureFault::UnsupportedAlgorithm);
    Assert::IsTrue(ask(key, {.algorithm = UNKNOWN_ALGORITHM, .bytes = signature}) == Crypto::SignatureFault::UnsupportedAlgorithm);
  }
};

} // namespace Neuron::CryptoTests
