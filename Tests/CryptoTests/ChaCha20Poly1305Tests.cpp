// Tests/CryptoTests/ChaCha20Poly1305Tests.cpp
//
// Known answers for ChaCha20, Poly1305 and the two together (AGENTS.md R15, ADR-038). They are RFC 8439's own, from
// sections 2.3.2, 2.4.2, 2.5.2 and 2.8.2 and appendix A.3, and Project Wycheproof's, which also hold XChaCha20
// (VectorLicenses.md). The tags at other sizes were produced by pyca/cryptography, which is OpenSSL.
#include "pch.h"
#include "Crypto/ChaCha20Poly1305.h"
#include "Crypto/ChaCha20.h"
#include "Crypto/Poly1305.h"
#include "Tests/CryptoTests/TestBytes.h"
#include "Tests/CryptoTests/WycheproofAead.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <string_view>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

namespace
{

constexpr std::string_view SUNSCREEN = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, "
                                       "sunscreen would be it.";

std::array<std::uint8_t, 32> KeyOf(const WycheproofAeadCase& _item)
{
  std::array<std::uint8_t, 32> key{};
  std::ranges::copy(BytesFromHex(_item.key), key.begin());
  return key;
}

void CheckCase(const WycheproofAeadCase& _item, const std::array<std::uint8_t, 32>& _key, const std::array<std::uint8_t, 12>& _nonce)
{
  const std::wstring place = L"case " + std::to_wstring(_item.number);
  const Bytes associated = BytesFromHex(_item.associated);
  const Bytes plaintext = BytesFromHex(_item.plaintext);
  const Bytes expected = BytesFromHex(_item.sealed);
  Bytes sealed(expected.size());
  Assert::IsTrue(Crypto::AeadSeal(_key, _nonce, associated, plaintext, sealed), place.c_str());
  Assert::IsTrue((sealed == expected) == _item.isValid, place.c_str());
  Bytes opened(plaintext.size());
  Assert::IsTrue(Crypto::AeadOpen(_key, _nonce, associated, expected, opened) == _item.isValid, place.c_str());
  Assert::IsTrue(opened == (_item.isValid ? plaintext : Bytes(plaintext.size())), place.c_str());
}

Bytes TagOf(const std::array<std::uint8_t, 32>& _key, std::span<const std::uint8_t> _message)
{
  Crypto::Poly1305 authenticator(_key);
  authenticator.Add(_message);
  std::array<std::uint8_t, Crypto::POLY1305_TAG_BYTES> tag{};
  authenticator.Finish(tag);
  return ToBytes(tag);
}

} // namespace

TEST_CLASS(ChaCha20Tests)
{
public:
  TEST_METHOD(Rfc8439KeyStreamBlock)
  {
    const Bytes zeros(64);
    Bytes keyStream(64);
    Assert::IsTrue(Crypto::ChaCha20Xor(CountingBytes<32>(0), HexBytes<12>("000000090000004a00000000"), 1, zeros, keyStream));
    Assert::IsTrue(keyStream == BytesFromHex("10f1e7e4d13b5915500fdd1fa32071c4c7d1f4c733c068030422aa9ac3d46c4ed28"
                                             "26446079faa0914c2d705d98b02a2b5129cd1de164eb9cbd083e8a2503c4e"));
  }

  TEST_METHOD(Rfc8439Encryption)
  {
    const Bytes plaintext = BytesOfText(SUNSCREEN);
    const std::array<std::uint8_t, 12> nonce = HexBytes<12>("000000000000004a00000000");
    Bytes ciphertext(plaintext.size());
    Assert::IsTrue(Crypto::ChaCha20Xor(CountingBytes<32>(0), nonce, 1, plaintext, ciphertext));
    Assert::IsTrue(ciphertext == BytesFromHex("6e2e359a2568f98041ba0728dd0d6981e97e7aec1d4360c20a27afccfd9fae0bf9"
                                              "1b65c5524733ab8f593dabcd62b3571639d624e65152ab8f530c359f0861d807ca"
                                              "0dbf500d6a6156a38e088a22b65e52bc514d16ccf806818ce91ab77937365af90b"
                                              "bf74a35be6b40b8eedf2785e42874d"));
    // In place, and back.
    Assert::IsTrue(Crypto::ChaCha20Xor(CountingBytes<32>(0), nonce, 1, ciphertext, ciphertext));
    Assert::IsTrue(ciphertext == plaintext);
  }

  TEST_METHOD(TheBlockCounterNeverWraps)
  {
    const std::array<std::uint8_t, 32> key{};
    const std::array<std::uint8_t, 12> nonce{};
    constexpr std::uint32_t LAST_BLOCK = std::numeric_limits<std::uint32_t>::max();
    Bytes output(65, static_cast<std::uint8_t>(0xEE));
    Assert::IsFalse(Crypto::ChaCha20Xor(key, nonce, LAST_BLOCK, Bytes(65), output));
    Assert::IsTrue(output == Bytes(65, static_cast<std::uint8_t>(0xEE)));
    output.resize(64);
    Assert::IsTrue(Crypto::ChaCha20Xor(key, nonce, LAST_BLOCK, Bytes(64), output));
    Assert::IsFalse(Crypto::ChaCha20Xor(key, nonce, 0, Bytes(63), output));
  }

  TEST_METHOD(XChaCha20UsesTheWholeNonce)
  {
    // Produced by a Python program of draft-irtf-cfrg-xchacha on OpenSSL's ChaCha20.
    const Bytes plaintext = SequenceBytes(130);
    Bytes ciphertext(plaintext.size());
    Assert::IsTrue(Crypto::XChaCha20Xor(CountingBytes<32>(0), CountingBytes<24>(0x40), 0, plaintext, ciphertext));
    Assert::IsTrue(ciphertext == BytesFromHex("84e63e002e5908f41b557312077a2e154d16f515d4a4d47e2de3afba4660c5bcde"
                                              "5feb784a6888f2509d3da601b19439f13acdb9e34d5a6f23fcb9ba05660e6712f4"
                                              "d1ab320989e18cfe96a6b0ba48a6a9f8e494440736f6194b7ccd8692be34bd4bbb"
                                              "ae925c51cc1c5805b40ed1c8e8bb4c53dd53c6fecdeea36e9967c9ceddcabc"));
    for (std::size_t index = 0; index < 24; ++index)
    {
      std::array<std::uint8_t, 24> otherNonce = CountingBytes<24>(0x40);
      otherNonce[index] = static_cast<std::uint8_t>(otherNonce[index] ^ 1u);
      Bytes other(plaintext.size());
      Assert::IsTrue(Crypto::XChaCha20Xor(CountingBytes<32>(0), otherNonce, 0, plaintext, other));
      Assert::IsFalse(other == ciphertext);
    }
  }
};

TEST_CLASS(Poly1305Tests)
{
public:
  TEST_METHOD(Rfc8439Section252)
  {
    Assert::IsTrue(TagOf(HexBytes<32>("85d6be7857556d337f4452fe42d506a80103808afb0db2fd4abff6af4149f51b"),
                         BytesOfText("Cryptographic Forum Research Group")) == BytesFromHex("a8061dc1305136c6c22b8baf0c0127a9"));
  }

  TEST_METHOD(Rfc8439AppendixA3EdgesOfTheArithmetic)
  {
    // Vectors 7 to 11: the accumulator at the modulus, just above it, and carries that run through every limb.
    Assert::IsTrue(TagOf(HexBytes<32>("0200000000000000000000000000000000000000000000000000000000000000"),
                         Bytes(16, static_cast<std::uint8_t>(0xFF))) == BytesFromHex("03000000000000000000000000000000"));
    Assert::IsTrue(TagOf(HexBytes<32>("02000000000000000000000000000000ffffffffffffffffffffffffffffffff"),
                         BytesFromHex("02000000000000000000000000000000")) == BytesFromHex("03000000000000000000000000000000"));
    Assert::IsTrue(
      TagOf(HexBytes<32>("0100000000000000000000000000000000000000000000000000000000000000"),
            BytesFromHex("fffffffffffffffffffffffffffffffff0ffffffffffffffffffffffffffffff11000000000000000000000000000000")) ==
      BytesFromHex("05000000000000000000000000000000"));
    Assert::IsTrue(
      TagOf(HexBytes<32>("0100000000000000000000000000000000000000000000000000000000000000"),
            BytesFromHex("fffffffffffffffffffffffffffffffffbfefefefefefefefefefefefefefefe01010101010101010101010101010101")) == Bytes(16));
    Assert::IsTrue(TagOf(HexBytes<32>("0200000000000000000000000000000000000000000000000000000000000000"),
                         BytesFromHex("fdffffffffffffffffffffffffffffff")) == BytesFromHex("faffffffffffffffffffffffffffffff"));
  }

  TEST_METHOD(TheTagDoesNotSeeHowTheMessageIsDivided)
  {
    const Bytes message = SequenceBytes(70);
    const std::array<std::uint8_t, 32> key = CountingBytes<32>(3);
    std::array<std::uint8_t, 16> whole{};
    Crypto::Poly1305 wholeAuthenticator(key);
    wholeAuthenticator.Add(message);
    wholeAuthenticator.Finish(whole);
    for (std::size_t divideAt = 0; divideAt <= message.size(); ++divideAt)
    {
      std::array<std::uint8_t, 16> divided{};
      Crypto::Poly1305 authenticator(key);
      authenticator.Add(std::span(message).first(divideAt));
      authenticator.Add(std::span(message).subspan(divideAt));
      authenticator.Finish(divided);
      Assert::IsTrue(divided == whole);
    }
  }
};

TEST_CLASS(ChaCha20Poly1305Tests)
{
public:
  TEST_METHOD(Rfc8439Section282)
  {
    const std::array<std::uint8_t, 32> key = CountingBytes<32>(0x80);
    const std::array<std::uint8_t, 12> nonce = HexBytes<12>("070000004041424344454647");
    const Bytes associated = BytesFromHex("50515253c0c1c2c3c4c5c6c7");
    const Bytes plaintext = BytesOfText(SUNSCREEN);
    Bytes sealed(plaintext.size() + Crypto::AEAD_TAG_BYTES);
    Assert::IsTrue(Crypto::AeadSeal(key, nonce, associated, plaintext, sealed));
    Assert::IsTrue(sealed == BytesFromHex("d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d63dbea4"
                                          "5e8ca9671282fafb69da92728b1a71de0a9e060b2905d6a5b67ecd3b3692ddbd7f2d77"
                                          "8b8c9803aee328091b58fab324e4fad675945585808b4831d7bc3ff4def08e4b7a9de5"
                                          "76d26586cec64b61161ae10b594f09e26a7e902ecbd0600691"));
    Bytes opened(plaintext.size());
    Assert::IsTrue(Crypto::AeadOpen(key, nonce, associated, sealed, opened));
    Assert::IsTrue(opened == plaintext);
  }

  TEST_METHOD(SizesAroundABlock)
  {
    struct Answer
    {
      std::size_t associatedBytes;
      std::size_t plaintextBytes;
      std::string_view tagHex;
    };
    constexpr Answer ANSWERS[] = {
      {0, 0, "923e3f4657b5afb4a83fc9ebd7b0a048"},   {0, 1, "79c48562314de7a841c211d3eecd2238"},
      {1, 0, "30fcd2689cd95df67671e3990b484882"},   {16, 16, "9b3183d55068dcee7d8d315bc9212d14"},
      {15, 17, "6bf953942e007db9c9e6666c92529b45"}, {17, 64, "94375eee98663ea64cab133843ce793a"},
      {32, 65, "c9c2f5497ad0eb40be104913f2a7ca17"}, {5, 300, "bda2c83c32f6172c7a2eb28097754fc6"},
    };
    for (const Answer& answer : ANSWERS)
    {
      const Bytes plaintext = SequenceBytes(answer.plaintextBytes);
      Bytes sealed(plaintext.size() + Crypto::AEAD_TAG_BYTES);
      Assert::IsTrue(Crypto::AeadSeal(CountingBytes<32>(0x80), HexBytes<12>("000000000001020304050607"),
                                      SequenceBytes(answer.associatedBytes), plaintext, sealed));
      Assert::IsTrue(ToBytes(std::span(sealed).last(Crypto::AEAD_TAG_BYTES)) == BytesFromHex(answer.tagHex));
    }
  }

  TEST_METHOD(EveryCaseOfWycheproof)
  {
    for (const WycheproofAeadCase& item : WYCHEPROOF_CHACHA20_POLY1305)
    {
      std::array<std::uint8_t, 12> nonce{};
      std::ranges::copy(BytesFromHex(item.nonce), nonce.begin());
      CheckCase(item, KeyOf(item), nonce);
    }
    // XChaCha20-Poly1305 is the same cipher, under the key HChaCha20 gives for the first 16 bytes of the nonce.
    for (const WycheproofAeadCase& item : WYCHEPROOF_XCHACHA20_POLY1305)
    {
      const Bytes longNonce = BytesFromHex(item.nonce);
      std::array<std::uint8_t, 32> key{};
      Crypto::HChaCha20(KeyOf(item), std::span(longNonce).first<16>(), key);
      std::array<std::uint8_t, 12> nonce{};
      std::ranges::copy(std::span(longNonce).last<8>(), nonce.begin() + 4);
      CheckCase(item, key, nonce);
    }
  }

  TEST_METHOD(WhatWasChangedDoesNotOpen)
  {
    const std::array<std::uint8_t, 32> key = CountingBytes<32>(1);
    const std::array<std::uint8_t, 12> nonce = CountingBytes<12>(7);
    const Bytes associated = SequenceBytes(9);
    const Bytes plaintext = SequenceBytes(40);
    Bytes sealed(plaintext.size() + Crypto::AEAD_TAG_BYTES);
    Assert::IsTrue(Crypto::AeadSeal(key, nonce, associated, plaintext, sealed));

    const Bytes zeros(plaintext.size());
    Bytes opened(plaintext.size(), static_cast<std::uint8_t>(0xEE));
    for (std::size_t bit = 0; bit < sealed.size() * 8; ++bit)
    {
      Bytes changed = sealed;
      changed[bit / 8] = static_cast<std::uint8_t>(changed[bit / 8] ^ (1u << (bit % 8)));
      Assert::IsFalse(Crypto::AeadOpen(key, nonce, associated, changed, opened));
      Assert::IsTrue(opened == zeros);
    }
    Assert::IsFalse(Crypto::AeadOpen(CountingBytes<32>(2), nonce, associated, sealed, opened));
    Assert::IsFalse(Crypto::AeadOpen(key, CountingBytes<12>(8), associated, sealed, opened));
    Assert::IsFalse(Crypto::AeadOpen(key, nonce, SequenceBytes(8), sealed, opened));
    // A tag that was cut short, and buffers of the wrong size.
    Bytes shorter(plaintext.size() - 1);
    Assert::IsFalse(Crypto::AeadOpen(key, nonce, associated, std::span(sealed).first(sealed.size() - 1), shorter));
    Assert::IsFalse(Crypto::AeadOpen(key, nonce, associated, std::span(sealed).first(15), {}));
    Assert::IsFalse(Crypto::AeadOpen(key, nonce, associated, sealed, shorter));
    Assert::IsFalse(Crypto::AeadSeal(key, nonce, associated, plaintext, shorter));
  }
};

} // namespace Neuron::CryptoTests
