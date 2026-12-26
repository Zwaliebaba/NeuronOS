// Tests/CryptoTests/SecurityKeyAnswerTests.cpp
//
// Reading what a security key gives (ADR-103, ADR-146). No security key has been near these tests. The signatures are
// Project Wycheproof's (VectorLicenses.md), and the credentials were written by another program.
#include "pch.h"
#include "Crypto/EcdsaP256.h"
#include "Crypto/SecurityKeyAnswer.h"
#include "Crypto/Sha256.h"
#include "Tests/CryptoTests/TestBytes.h"
#include "Tests/CryptoTests/WycheproofEcdsaP256Der.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

namespace
{

using Signature = std::array<std::uint8_t, Crypto::SECURITY_KEY_ECDSA_BYTES>;

// SHA-256 of "neuroncore.example".
constexpr Crypto::Hash256 NAME_HASH = HexBytes<32>("0887959329404d85f79ed0e052d3b5207fa9fa62b520a2741d5839a90a02f92c");

// Made on 2026-12-24 for this suite by Yubico's python-fido2 2.3.0, with a random key that was not kept: touched and with
// the PIN, an ID of 64 bytes, without extensions.
Bytes PlainCredential()
{
  return BytesFromHex("0887959329404d85f79ed0e052d3b5207fa9fa62b520a2741d5839a90a02f92c4500000007fccaec54e0035382209faa4c81"
                      "5884680040b1477096ccc6899286febe910e4edb58d30fbf9420671efacd94b9096ee570a3bba48501132a3b04b38f8ef7b8"
                      "e1df13e800aa8d11ca781052527e70edead794a5010203262001215820dcb0f20931230583e76e4f44d20b8ae5180e481ad7"
                      "ce18b8a685cd696abe96632258207c70c7a670339a7da5b1e6a2e16c223e32d0fe9889bc5de3363f2782ec8b2f0f");
}

// Made in the same way: an ID of 48 bytes, and the extension that says the key gives secrets.
Bytes SecretCredential()
{
  return BytesFromHex("0887959329404d85f79ed0e052d3b5207fa9fa62b520a2741d5839a90a02f92cc50000000714db560e56bad4e3b7d0fc4fed"
                      "05a5b60030133606272bfb0af72ba471d461ea18ad97f73f1700ffc0b5629c3a570cab1ebf5988bbd34aafeb6fb273b24227"
                      "dc51f7a5010203262001215820dcb0f20931230583e76e4f44d20b8ae5180e481ad7ce18b8a685cd696abe96632258207c70"
                      "c7a670339a7da5b1e6a2e16c223e32d0fe9889bc5de3363f2782ec8b2f0fa16b686d61632d736563726574f5");
}

constexpr std::size_t FLAGS_OFFSET = 32;
constexpr std::size_t ID_SIZE_OFFSET = 53;
constexpr std::size_t ID_OFFSET = 55;
constexpr std::size_t COSE_KEY_BYTES = 77;

bool IsRead(std::span<const std::uint8_t> _authenticatorData)
{
  return Crypto::ReadNewCredential(_authenticatorData, NAME_HASH).has_value();
}

Bytes WithByte(Bytes _bytes, std::size_t _index, std::uint8_t _value)
{
  _bytes.at(_index) = _value;
  return _bytes;
}

// The two numbers as they stand, in DER.
Bytes DerOf(std::span<const std::uint8_t> _r, std::span<const std::uint8_t> _s)
{
  Bytes der{0x30, static_cast<std::uint8_t>(_r.size() + _s.size() + 4)};
  for (const std::span<const std::uint8_t> value : {_r, _s})
  {
    der.push_back(0x02);
    der.push_back(static_cast<std::uint8_t>(value.size()));
    der.insert(der.end(), value.begin(), value.end());
  }
  return der;
}

bool IsDerRead(std::span<const std::uint8_t> _r, std::span<const std::uint8_t> _s)
{
  // Whatever holds for r holds for s.
  const bool isRead = Crypto::ReadEcdsaSignatureFromDer(DerOf(_r, _s)).has_value();
  Assert::AreEqual(isRead, Crypto::ReadEcdsaSignatureFromDer(DerOf(_s, _r)).has_value());
  return isRead;
}

} // namespace

TEST_CLASS(SecurityKeyAnswerTests)
{
public:
  TEST_METHOD(EveryWycheproofSignatureInDer)
  {
    std::array<std::uint8_t, Crypto::ECDSA_P256_PUBLIC_KEY_BYTES> publicKey{};
    std::ranges::copy(BytesFromHex(WYCHEPROOF_DER_KEY), publicKey.begin());
    std::array<std::uint8_t, Crypto::ECDSA_P256_DIGEST_BYTES> digest{};
    Crypto::Sha256 sha;
    sha.Update(BytesFromHex(WYCHEPROOF_DER_MESSAGE));
    sha.Finish(digest);
    int genuineCount = 0;
    for (const WycheproofDerCase& item : WYCHEPROOF_ECDSA_P256_DER)
    {
      const std::optional<Signature> signature = Crypto::ReadEcdsaSignatureFromDer(BytesFromHex(item.signatureHex));
      const bool isGenuine = signature && Crypto::VerifyEcdsaP256(publicKey, digest, *signature);
      Assert::AreEqual(item.valid, isGenuine, (L"case " + std::to_wstring(item.id)).c_str());
      genuineCount += isGenuine ? 1 : 0;
    }
    Assert::AreEqual(2, genuineCount);
  }

  TEST_METHOD(ASmallNumberIsPaddedAndALargeOneLosesItsZero)
  {
    const Bytes large = BytesFromHex("00ff0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    const std::optional<Signature> read = Crypto::ReadEcdsaSignatureFromDer(DerOf(Bytes{0x01}, large));
    Signature expected{};
    expected[31] = 0x01;
    std::copy(large.begin() + 1, large.end(), expected.begin() + 32);
    Assert::IsTrue(read == expected);
  }

  TEST_METHOD(ANumberHasOneSpelling)
  {
    const Bytes one{0x01};
    Assert::IsTrue(IsDerRead(one, one));
    Assert::IsTrue(IsDerRead(one, Bytes{0x7F}));
    Assert::IsTrue(IsDerRead(one, Bytes{0x00, 0x80}));
    Assert::IsTrue(IsDerRead(one, Bytes(32, 0x7F)));

    Assert::IsFalse(IsDerRead(one, {}), L"nothing");
    Assert::IsFalse(IsDerRead(one, Bytes{0x00}), L"zero");
    Assert::IsFalse(IsDerRead(one, Bytes{0x80}), L"a negative number");
    Assert::IsFalse(IsDerRead(one, Bytes{0x00, 0x7F}), L"a zero too many");
    Assert::IsFalse(IsDerRead(one, Bytes{0x00, 0x00, 0x80}), L"two zeros");
    Assert::IsFalse(IsDerRead(one, Bytes(33, 0x7F)), L"33 bytes");
    Bytes tooLarge(34, 0xFF);
    tooLarge[0] = 0x00;
    Assert::IsFalse(IsDerRead(one, tooLarge), L"33 bytes and a zero");
  }

  TEST_METHOD(EveryShorterAndLongerSignatureInDerIsRefused)
  {
    const Bytes der = DerOf(Bytes(32, 0x11), Bytes(32, 0x22));
    Assert::IsTrue(Crypto::ReadEcdsaSignatureFromDer(der).has_value());
    for (std::size_t size = 0; size < der.size(); ++size)
    {
      Bytes shorter = ToBytes(std::span(der).first(size));
      Assert::IsFalse(Crypto::ReadEcdsaSignatureFromDer(shorter).has_value());
      // The same with the outer size made to fit.
      if (size >= 2)
      {
        shorter[1] = static_cast<std::uint8_t>(size - 2);
        Assert::IsFalse(Crypto::ReadEcdsaSignatureFromDer(shorter).has_value());
      }
    }
    Bytes longer = der;
    longer.push_back(0);
    Assert::IsFalse(Crypto::ReadEcdsaSignatureFromDer(longer).has_value());
    longer[1] = static_cast<std::uint8_t>(longer.size() - 2);
    Assert::IsFalse(Crypto::ReadEcdsaSignatureFromDer(longer).has_value());
  }

  TEST_METHOD(AnotherProgramsCredentialIsRead)
  {
    for (const Bytes& data : {PlainCredential(), SecretCredential()})
    {
      const std::optional<Crypto::NewCredential> credential = Crypto::ReadNewCredential(data, NAME_HASH);
      Assert::IsTrue(credential.has_value());
      if (credential)
      {
        const std::size_t idBytes = data[ID_SIZE_OFFSET + 1];
        const std::span<const std::uint8_t> cose = std::span(data).subspan(ID_OFFSET + idBytes, COSE_KEY_BYTES);
        Bytes publicKey{0x04};
        publicKey.insert(publicKey.end(), cose.begin() + 10, cose.begin() + 42);
        publicKey.insert(publicKey.end(), cose.begin() + 45, cose.end());
        publicKey.insert(publicKey.end(), NAME_HASH.begin(), NAME_HASH.end());
        Assert::IsTrue(ToBytes(credential->publicKey) == publicKey);
        Assert::IsTrue(ToBytes(credential->id) == ToBytes(std::span(data).subspan(ID_OFFSET, idBytes)));
      }
    }
  }

  TEST_METHOD(ATouchAndThePinAreNeededAndACopyableKeyIsRefused)
  {
    const auto isReadWithFlags = [](std::uint8_t _flags) { return IsRead(WithByte(PlainCredential(), FLAGS_OFFSET, _flags)); };
    Assert::IsTrue(isReadWithFlags(0x45));
    // Bits WebAuthn keeps for later are not judged.
    Assert::IsTrue(isReadWithFlags(0x67));

    Assert::IsFalse(isReadWithFlags(0x40), L"neither");
    Assert::IsFalse(isReadWithFlags(0x41), L"no PIN");
    Assert::IsFalse(isReadWithFlags(0x44), L"no touch");
    Assert::IsFalse(isReadWithFlags(0x4D), L"can be copied");
    Assert::IsFalse(isReadWithFlags(0x5D), L"is copied");
  }

  TEST_METHOD(FlagsThatDoNotFitAreRefused)
  {
    Assert::IsFalse(IsRead(WithByte(PlainCredential(), FLAGS_OFFSET, 0x05)), L"no new key");
    Assert::IsFalse(IsRead(WithByte(PlainCredential(), FLAGS_OFFSET, 0x55)), L"copied, and can't be");
    Assert::IsFalse(IsRead(WithByte(PlainCredential(), FLAGS_OFFSET, 0xC5)), L"an extension that isn't there");
    Assert::IsFalse(IsRead(WithByte(SecretCredential(), FLAGS_OFFSET, 0x45)), L"bytes that nothing announces");
  }

  TEST_METHOD(ACredentialForAnotherNameIsRefused)
  {
    Crypto::Hash256 anotherName = NAME_HASH;
    anotherName[31] ^= 0x01u;
    Assert::IsFalse(Crypto::ReadNewCredential(PlainCredential(), anotherName).has_value());
  }

  TEST_METHOD(EveryShorterCredentialIsRefused)
  {
    const Bytes data = PlainCredential();
    for (std::size_t size = 0; size < data.size(); ++size)
    {
      Assert::IsFalse(IsRead(std::span(data).first(size)));
    }
    // With an extension, every size from the one without it on is taken, because an extension isn't read.
    const Bytes withExtension = SecretCredential();
    const std::size_t keyEnd = ID_OFFSET + withExtension[ID_SIZE_OFFSET + 1] + COSE_KEY_BYTES;
    Assert::IsFalse(IsRead(std::span(withExtension).first(keyEnd)));
    Assert::IsTrue(IsRead(std::span(withExtension).first(keyEnd + 1)));
  }

  /// Written by hand from CTAP's text, and never said by a real key.
  TEST_METHOD(OneExtensionInOneSpellingKeepsACredentialBehindThePin)
  {
    const auto isKept = [](const std::string& _extensionsInHex)
    {
      Bytes data = PlainCredential();
      const Bytes extensions = BytesFromHex(_extensionsInHex);
      data.insert(data.end(), extensions.begin(), extensions.end());
      data[FLAGS_OFFSET] = extensions.empty() ? 0x45 : 0xC5;
      const auto credential = Crypto::ReadNewCredential(data, NAME_HASH);
      Assert::IsTrue(credential.has_value());
      return credential && credential->isKeptBehindPin;
    };
    Assert::IsTrue(isKept("a16b6372656450726f7465637402"));
    Assert::IsFalse(isKept(""), L"no extension");
    Assert::IsFalse(isKept("a16b6372656450726f7465637401"), L"a touch alone");
    Assert::IsFalse(isKept("a16b6372656450726f7465637403"), L"the PIN always");
    Assert::IsFalse(isKept("a16b6372656450726f746563741802"), L"another spelling of 2");
    Assert::IsFalse(isKept("a16b6372656450726f746563740200"), L"something behind it");
    Assert::IsFalse(isKept("a26b6372656450726f74656374026b686d61632d736563726574f5"), L"a second extension");
    Assert::IsFalse(isKept("a16b686d61632d736563726574f5"), L"another extension");
  }

  /// Written by hand from CTAP's text, and never said by a real key.
  TEST_METHOD(TwoExtensionsInOneSpellingSayThatACredentialIsOnlyUsedWithThePin)
  {
    const auto isOnlyWithPin = [](const std::string& _extensionsInHex)
    {
      Bytes data = PlainCredential();
      const Bytes extensions = BytesFromHex(_extensionsInHex);
      data.insert(data.end(), extensions.begin(), extensions.end());
      data[FLAGS_OFFSET] = extensions.empty() ? 0x45 : 0xC5;
      const auto credential = Crypto::ReadNewCredential(data, NAME_HASH);
      Assert::IsTrue(credential.has_value());
      Assert::IsFalse(credential && credential->isKeptBehindPin && credential->isOnlyUsedWithPin, L"both at once");
      return credential && credential->isOnlyUsedWithPin;
    };
    Assert::IsTrue(isOnlyWithPin("a26b6372656450726f74656374036b686d61632d736563726574f5"));
    Assert::IsFalse(isOnlyWithPin(""), L"no extension");
    Assert::IsFalse(isOnlyWithPin("a16b686d61632d736563726574f5"), L"secrets, and no word on the PIN");
    Assert::IsFalse(isOnlyWithPin("a26b6372656450726f74656374026b686d61632d736563726574f5"), L"the PIN only where the ID isn't shown");
    Assert::IsFalse(isOnlyWithPin("a26b6372656450726f74656374016b686d61632d736563726574f5"), L"a touch alone");
    Assert::IsFalse(isOnlyWithPin("a16b6372656450726f7465637403"), L"the PIN always, and no secrets");
    Assert::IsFalse(isOnlyWithPin("a26b6372656450726f74656374036b686d61632d736563726574f4"), L"it says that it gives no secrets");
    Assert::IsFalse(isOnlyWithPin("a26b686d61632d736563726574f56b6372656450726f7465637403"), L"the other order");
    Assert::IsFalse(isOnlyWithPin("a26b6372656450726f7465637418036b686d61632d736563726574f5"), L"another spelling of 3");
    Assert::IsFalse(isOnlyWithPin("a26b6372656450726f74656374036b686d61632d736563726574f500"), L"something behind it");
    Assert::IsFalse(isOnlyWithPin("a36b6372656450726f74656374036b686d61632d736563726574f5616101"), L"a third extension");
  }

  TEST_METHOD(AnIdHasACeiling)
  {
    const auto withId = [](std::size_t _idBytes)
    {
      const Bytes data = PlainCredential();
      Bytes changed(data.begin(), data.begin() + ID_SIZE_OFFSET);
      changed.push_back(static_cast<std::uint8_t>(_idBytes >> 8u));
      changed.push_back(static_cast<std::uint8_t>(_idBytes & 0xFFu));
      changed.insert(changed.end(), _idBytes, 0x5A);
      changed.insert(changed.end(), data.end() - COSE_KEY_BYTES, data.end());
      return changed;
    };
    Assert::IsTrue(IsRead(withId(1)));
    Assert::IsTrue(IsRead(withId(Crypto::CREDENTIAL_ID_BYTES_MAX)));
    Assert::IsFalse(IsRead(withId(0)));
    Assert::IsFalse(IsRead(withId(Crypto::CREDENTIAL_ID_BYTES_MAX + 1)));
    // A size that is far beyond what is there.
    Assert::IsFalse(IsRead(WithByte(PlainCredential(), ID_SIZE_OFFSET, 0xFF)));
  }

  TEST_METHOD(AuthenticatorDataHasACeiling)
  {
    Bytes data = SecretCredential();
    data.resize(Crypto::AUTHENTICATOR_DATA_BYTES_MAX);
    Assert::IsTrue(IsRead(data));
    data.push_back(0);
    Assert::IsFalse(IsRead(data));
  }

  // Every byte of the key counts: a changed label, algorithm, curve or size is another form, and a changed coordinate is a
  // point that isn't on the curve.
  TEST_METHOD(AKeyWithAnyByteChangedIsRefused)
  {
    const Bytes data = PlainCredential();
    for (std::size_t index = data.size() - COSE_KEY_BYTES; index < data.size(); ++index)
    {
      Assert::IsFalse(IsRead(WithByte(data, index, static_cast<std::uint8_t>(data[index] ^ 0x01u))));
    }
  }

  TEST_METHOD(TheSameKeyInAnotherSpellingIsRefused)
  {
    const Bytes data = PlainCredential();
    const std::ptrdiff_t cose = static_cast<std::ptrdiff_t>(data.size() - COSE_KEY_BYTES);
    // crv before alg: the same map, and not CTAP's canonical order.
    Bytes reordered = data;
    std::ranges::copy(std::array<std::uint8_t, 4>{0x20, 0x01, 0x03, 0x26}, reordered.begin() + cose + 3);
    Assert::IsFalse(IsRead(reordered));
    // kty 2 written with a byte more than it needs, and one byte less for the ID so that the sizes still fit.
    Bytes longer(data.begin(), data.begin() + cose - 1);
    longer[ID_SIZE_OFFSET + 1] = static_cast<std::uint8_t>(longer[ID_SIZE_OFFSET + 1] - 1);
    longer.insert(longer.end(), {0xA5, 0x01, 0x18, 0x02});
    longer.insert(longer.end(), data.begin() + cose + 3, data.end());
    Assert::AreEqual(data.size(), longer.size());
    Assert::IsFalse(IsRead(longer));
  }
};

} // namespace Neuron::CryptoTests
