// Tests/CryptoTests/Ed25519Tests.cpp
//
// Known answers for Ed25519 (AGENTS.md R15, ADR-030). The first four are RFC 8032's own, from its section 7.1, and
// Project Wycheproof's cases are in WycheproofEd25519.h; the licences of both are in VectorLicenses.md. The edge
// cases are signatures no honest signer makes, on which verifiers that read the RFC differently disagree: they were made
// for this suite by a separate implementation in Python's integers, over the message "abc", with the key whose seed is
// the bytes 0 to 31. They hold ADR-030's choices, which every device has to make alike.
#include "pch.h"
#include "Crypto/Ed25519.h"
#include "Tests/CryptoTests/HexBytes.h"
#include "Tests/CryptoTests/WycheproofEd25519.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

namespace
{

using Bytes32 = std::array<std::uint8_t, 32>;
using Bytes64 = std::array<std::uint8_t, 64>;

constexpr std::array<std::uint8_t, 3> ABC{'a', 'b', 'c'};

void ExpectKnownAnswer(const Bytes32& _seed, const Bytes32& _publicKey, std::span<const std::uint8_t> _message, const Bytes64& _signature)
{
  Crypto::Ed25519Secret secret;
  Crypto::ExpandEd25519(_seed, secret);
  Assert::IsTrue(secret.publicKey == _publicKey);
  Bytes64 signature{};
  Crypto::SignEd25519(secret, _message, signature);
  Assert::IsTrue(signature == _signature);
  Assert::IsTrue(Crypto::VerifyEd25519(_publicKey, _message, signature));
}

std::vector<std::uint8_t> BytesOf(std::string_view _hex)
{
  std::vector<std::uint8_t> bytes;
  for (std::size_t index = 0; index + 1 < _hex.size(); index += 2)
  {
    bytes.push_back(static_cast<std::uint8_t>(HexDigitValue(_hex[index]) * 16 + HexDigitValue(_hex[index + 1])));
  }
  return bytes;
}

void ExpectVerdict(bool _isGenuine, const Bytes32& _publicKey, const Bytes64& _signature)
{
  Assert::AreEqual(_isGenuine, Crypto::VerifyEd25519(_publicKey, ABC, _signature));
}

} // namespace

TEST_CLASS(Ed25519Tests)
{
public:
  TEST_METHOD(Rfc8032Test1EmptyMessage)
  {
    ExpectKnownAnswer(HexBytes<32>("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60"),
                      HexBytes<32>("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a"), HexBytes<0>(""),
                      HexBytes<64>("e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e06522490155"
                                   "5fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b"));
  }

  TEST_METHOD(Rfc8032Test2OneByte)
  {
    ExpectKnownAnswer(HexBytes<32>("4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb"),
                      HexBytes<32>("3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c"), HexBytes<1>("72"),
                      HexBytes<64>("92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da"
                                   "085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00"));
  }

  TEST_METHOD(Rfc8032Test3TwoBytes)
  {
    ExpectKnownAnswer(HexBytes<32>("c5aa8df43f9f837bedb7442f31dcb7b166d38535076f094b85ce3a2e0b4458f7"),
                      HexBytes<32>("fc51cd8e6218a1a38da47ed00230f0580816ed13ba3303ac5deb911548908025"), HexBytes<2>("af82"),
                      HexBytes<64>("6291d657deec24024827e69c3abe01a30ce548a284743a445e3680d7db5ac3ac"
                                   "18ff9b538d16f290ae67f760984dc6594a7c15e9716ed28dc027beceea1ec40a"));
  }

  TEST_METHOD(Rfc8032TestShaOfAbc)
  {
    ExpectKnownAnswer(HexBytes<32>("833fe62409237b9d62ec77587520911e9a759cec1d19755b7da901b96dca3d42"),
                      HexBytes<32>("ec172b93ad5e563bf4932c70e1245034c35467ef2efd4d64ebf819683467e2bf"),
                      HexBytes<64>("ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
                                   "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f"),
                      HexBytes<64>("dc2a4459e7369633a52b1bf277839a00201009a3efbf3ecb69bea2186c26b589"
                                   "09351fc9ac90b3ecfdfbc7c66431e0303dca179c138ac17ad9bef1177331a704"));
  }

  TEST_METHOD(TheKeyOfTheEdgeCasesSigns)
  {
    ExpectVerdict(true, HexBytes<32>("03a107bff3ce10be1d70dd18e74bc09967e4d6309ba50d5f1ddc8664125531b8"),
                  HexBytes<64>("7767a3242dc9b58bbc68488c1265cc6cc5f26c6f3c88a5d55e901b0734dca572"
                               "a9c612f7568a5c2297a368c3aede5d5a77dc17c3793c57718674b460b066ab0b"));
  }

  TEST_METHOD(AnSOfLOrMoreIsRefused)
  {
    // The genuine signature with L added to S, which satisfies the equation: a second signature nobody signed.
    ExpectVerdict(false, HexBytes<32>("03a107bff3ce10be1d70dd18e74bc09967e4d6309ba50d5f1ddc8664125531b8"),
                  HexBytes<64>("7767a3242dc9b58bbc68488c1265cc6cc5f26c6f3c88a5d55e901b0734dca572"
                               "969a085471ed6e7a6d4060668dd83c6f77dc17c3793c57718674b460b066ab1b"));
  }

  TEST_METHOD(AKeyWithASmallOrderPartIsJudgedWithTheCofactor)
  {
    // Without the cofactor this one is refused.
    ExpectVerdict(true, HexBytes<32>("b502ff3d92e31d8190b4aa4ea0414005167fad089c4de9dac8a2fc850fed4f58"),
                  HexBytes<64>("7767a3242dc9b58bbc68488c1265cc6cc5f26c6f3c88a5d55e901b0734dca572"
                               "b4f35a8ff8de3270c4e38747bdcc025766b351b33e0210a286b34c880e2fd00e"));
  }

  TEST_METHOD(AnRWithASmallOrderPartIsJudgedWithTheCofactor)
  {
    ExpectVerdict(true, HexBytes<32>("03a107bff3ce10be1d70dd18e74bc09967e4d6309ba50d5f1ddc8664125531b8"),
                  HexBytes<64>("6a84d583f06569edb3f5ed77df65544b27d6948b4f0b2cb76f33dd8413b20719"
                               "3a5fc6fddb7cd04304fccb4a4d6bea32d3ce5db54126fb3d7dd67ff8301e2803"));
    ExpectVerdict(true, HexBytes<32>("03a107bff3ce10be1d70dd18e74bc09967e4d6309ba50d5f1ddc8664125531b8"),
                  HexBytes<64>("c7176a703d4dd84fba3c0b760d10670f2a2053fa2c39ccc64ec7fd7792ac037a"
                               "6fa9cadb61f6f42f7aa1be22aecbe96f86e08194d2f9cdff9771a5a48d4d5000"));
    ExpectVerdict(true, HexBytes<32>("03a107bff3ce10be1d70dd18e74bc09967e4d6309ba50d5f1ddc8664125531b8"),
                  HexBytes<64>("0100000000000000000000000000000000000000000000000000000000000000"
                               "7ff25e229991f5bda4584a0479d823350068b8e738dd85a2f18d136eec691405"));
  }

  TEST_METHOD(AKeyOfSmallOrderIsRefused)
  {
    // Each of the eight satisfies the equation for any message at all.
    ExpectVerdict(false, HexBytes<32>("0100000000000000000000000000000000000000000000000000000000000000"),
                  HexBytes<64>("7767a3242dc9b58bbc68488c1265cc6cc5f26c6f3c88a5d55e901b0734dca572"
                               "d20a1feb8ca954ab000000000000000000000000000000000000000000000000"));
    ExpectVerdict(false, HexBytes<32>("c7176a703d4dd84fba3c0b760d10670f2a2053fa2c39ccc64ec7fd7792ac037a"),
                  HexBytes<64>("7767a3242dc9b58bbc68488c1265cc6cc5f26c6f3c88a5d55e901b0734dca572"
                               "d20a1feb8ca954ab000000000000000000000000000000000000000000000000"));
    ExpectVerdict(false, HexBytes<32>("0000000000000000000000000000000000000000000000000000000000000080"),
                  HexBytes<64>("7767a3242dc9b58bbc68488c1265cc6cc5f26c6f3c88a5d55e901b0734dca572"
                               "d20a1feb8ca954ab000000000000000000000000000000000000000000000000"));
    ExpectVerdict(false, HexBytes<32>("26e8958fc2b227b045c3f489f2ef98f0d5dfac05d3c63339b13802886d53fc05"),
                  HexBytes<64>("7767a3242dc9b58bbc68488c1265cc6cc5f26c6f3c88a5d55e901b0734dca572"
                               "d20a1feb8ca954ab000000000000000000000000000000000000000000000000"));
    ExpectVerdict(false, HexBytes<32>("ecffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f"),
                  HexBytes<64>("7767a3242dc9b58bbc68488c1265cc6cc5f26c6f3c88a5d55e901b0734dca572"
                               "d20a1feb8ca954ab000000000000000000000000000000000000000000000000"));
    ExpectVerdict(false, HexBytes<32>("26e8958fc2b227b045c3f489f2ef98f0d5dfac05d3c63339b13802886d53fc85"),
                  HexBytes<64>("7767a3242dc9b58bbc68488c1265cc6cc5f26c6f3c88a5d55e901b0734dca572"
                               "d20a1feb8ca954ab000000000000000000000000000000000000000000000000"));
    ExpectVerdict(false, HexBytes<32>("0000000000000000000000000000000000000000000000000000000000000000"),
                  HexBytes<64>("7767a3242dc9b58bbc68488c1265cc6cc5f26c6f3c88a5d55e901b0734dca572"
                               "d20a1feb8ca954ab000000000000000000000000000000000000000000000000"));
    ExpectVerdict(false, HexBytes<32>("c7176a703d4dd84fba3c0b760d10670f2a2053fa2c39ccc64ec7fd7792ac03fa"),
                  HexBytes<64>("7767a3242dc9b58bbc68488c1265cc6cc5f26c6f3c88a5d55e901b0734dca572"
                               "d20a1feb8ca954ab000000000000000000000000000000000000000000000000"));
  }

  TEST_METHOD(AnotherEncodingOfAPointIsRefused)
  {
    // R is the neutral point, with y written as p + 1 and then with a sign for its x of zero: both satisfy the equation.
    // The key's y is written as p + 3.
    ExpectVerdict(false, HexBytes<32>("03a107bff3ce10be1d70dd18e74bc09967e4d6309ba50d5f1ddc8664125531b8"),
                  HexBytes<64>("eeffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f"
                               "d7268e7047d59aa1861952e61b5ef95dad7501bde84daf4ae97fd0422c435902"));
    ExpectVerdict(false, HexBytes<32>("03a107bff3ce10be1d70dd18e74bc09967e4d6309ba50d5f1ddc8664125531b8"),
                  HexBytes<64>("0100000000000000000000000000000000000000000000000000000000000080"
                               "8e48a0121cad9d753c00dcdc6b6d6a1f8076e3b73266a1c2039f9063eef13b0b"));
    ExpectVerdict(false, HexBytes<32>("f0ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f"),
                  HexBytes<64>("7767a3242dc9b58bbc68488c1265cc6cc5f26c6f3c88a5d55e901b0734dca572"
                               "a9c612f7568a5c2297a368c3aede5d5a77dc17c3793c57718674b460b066ab0b"));
  }

  TEST_METHOD(BytesThatAreNoPointAreRefused)
  {
    ExpectVerdict(false, HexBytes<32>("0200000000000000000000000000000000000000000000000000000000000000"),
                  HexBytes<64>("7767a3242dc9b58bbc68488c1265cc6cc5f26c6f3c88a5d55e901b0734dca572"
                               "a9c612f7568a5c2297a368c3aede5d5a77dc17c3793c57718674b460b066ab0b"));
    ExpectVerdict(false, HexBytes<32>("03a107bff3ce10be1d70dd18e74bc09967e4d6309ba50d5f1ddc8664125531b8"),
                  HexBytes<64>("0200000000000000000000000000000000000000000000000000000000000000"
                               "a9c612f7568a5c2297a368c3aede5d5a77dc17c3793c57718674b460b066ab0b"));
  }

  TEST_METHOD(EveryWycheproofCase)
  {
    for (const WycheproofCase& testCase : WYCHEPROOF_ED25519)
    {
      const std::vector<std::uint8_t> publicKey = BytesOf(testCase.publicKeyHex);
      const std::vector<std::uint8_t> message = BytesOf(testCase.messageHex);
      const std::vector<std::uint8_t> signature = BytesOf(testCase.signatureHex);
      Assert::AreEqual(std::size_t{32}, publicKey.size());
      // A signature of another length never reaches the primitive: VerifySignature refuses it (SignatureTests).
      if (signature.size() != 64)
      {
        Assert::IsTrue(testCase.result == WycheproofResult::Invalid);
        continue;
      }
      // Where Wycheproof leaves the answer open, ADR-030's third and fourth rules give it.
      const bool isGenuine = testCase.result == WycheproofResult::Valid || testCase.result == WycheproofResult::MixedOrderKey;
      const std::wstring name = L"case " + std::to_wstring(testCase.id);
      Assert::AreEqual(isGenuine, Crypto::VerifyEd25519(std::span(publicKey).first<32>(), message, std::span(signature).first<64>()),
                       name.c_str());
    }
  }

  TEST_METHOD(ATamperedMessageKeyOrSignatureIsRefused)
  {
    Bytes32 seed{};
    seed[0] = 7;
    Crypto::Ed25519Secret secret;
    Crypto::ExpandEd25519(seed, secret);
    const std::array<std::uint8_t, 32> message{1, 2, 3};
    Bytes64 signature{};
    Crypto::SignEd25519(secret, message, signature);
    Assert::IsTrue(Crypto::VerifyEd25519(secret.publicKey, message, signature));

    // A bit in every fifth byte: each check costs two multiplications of a point, and Debug is slow at them.
    for (std::size_t index = 0; index < signature.size(); index += 5)
    {
      Bytes64 tampered = signature;
      tampered[index] = static_cast<std::uint8_t>(tampered[index] ^ 1u);
      Assert::IsFalse(Crypto::VerifyEd25519(secret.publicKey, message, tampered));
    }
    for (std::size_t index = 0; index < message.size(); index += 5)
    {
      std::array<std::uint8_t, 32> tampered = message;
      tampered[index] = static_cast<std::uint8_t>(tampered[index] ^ 0x80u);
      Assert::IsFalse(Crypto::VerifyEd25519(secret.publicKey, tampered, signature));
      Bytes32 otherKey = secret.publicKey;
      otherKey[index] = static_cast<std::uint8_t>(otherKey[index] ^ 1u);
      Assert::IsFalse(Crypto::VerifyEd25519(otherKey, message, signature));
    }
    Assert::IsFalse(Crypto::VerifyEd25519(secret.publicKey, std::span(message).first(31), signature));
  }

  TEST_METHOD(TheScalarIsClampedAndTheSignatureHasOneForm)
  {
    Bytes32 seed{};
    Crypto::Ed25519Secret secret;
    Crypto::ExpandEd25519(seed, secret);
    Assert::AreEqual(0u, secret.scalar[0] & 7u);
    Assert::AreEqual(0x40u, secret.scalar[31] & 0xC0u);
    Bytes64 first{};
    Bytes64 second{};
    Crypto::SignEd25519(secret, ABC, first);
    Crypto::SignEd25519(secret, ABC, second);
    Assert::IsTrue(first == second);
  }
};

} // namespace Neuron::CryptoTests
