// Tests/CryptoTests/SlhDsaTests.cpp
//
// Known answers for SLH-DSA-SHA2-128s (AGENTS.md R15, ADR-031), NIST's own from its validation protocol: NistSlhDsa.h,
// whose terms are in VectorLicenses.md. Signing is slow, about half a second when built for speed and far longer in
// Debug, so few signatures are produced here; checking one is quick, and the cases that change a signature do so in
// each of its parts.
#include "pch.h"
#include "Crypto/Sha256.h"
#include "Crypto/SlhDsa.h"
#include "Tests/CryptoTests/HexBytes.h"
#include "Tests/CryptoTests/NistSlhDsa.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

namespace
{

using PublicKey = std::array<std::uint8_t, Crypto::SLHDSA_PUBLIC_KEY_BYTES>;
using Signature = std::array<std::uint8_t, Crypto::SLHDSA_SIGNATURE_BYTES>;

// Where the parts of a signature begin (FIPS 205, Figure 17): R, the FORS signature, then seven XMSS signatures.
constexpr std::size_t FORS_OFFSET = 16;
constexpr std::size_t HYPERTREE_OFFSET = FORS_OFFSET + std::size_t{14} * 13 * 16;
constexpr std::size_t XMSS_SIGNATURE_BYTES = std::size_t{35 + 9} * 16;
constexpr std::size_t LAYER_COUNT = 7;

std::vector<std::uint8_t> BytesOf(std::string_view _hex)
{
  std::vector<std::uint8_t> bytes;
  for (std::size_t index = 0; index + 1 < _hex.size(); index += 2)
  {
    bytes.push_back(static_cast<std::uint8_t>(HexDigitValue(_hex[index]) * 16 + HexDigitValue(_hex[index + 1])));
  }
  return bytes;
}

Crypto::SlhDsaSeeds SeedsOf(std::span<const std::uint8_t> _bytes)
{
  Crypto::SlhDsaSeeds seeds;
  std::copy_n(_bytes.begin(), 16, seeds.secretSeed.begin());
  std::copy_n(_bytes.begin() + 16, 16, seeds.secretPrf.begin());
  std::copy_n(_bytes.begin() + 32, 16, seeds.publicSeed.begin());
  return seeds;
}

std::array<std::uint8_t, 32> Sha256Of(std::span<const std::uint8_t> _bytes)
{
  Crypto::Sha256 sha;
  sha.Update(_bytes);
  std::array<std::uint8_t, 32> hash{};
  sha.Finish(hash);
  return hash;
}

bool Check(const NistSlhDsaVerifyCase& _case, std::span<const std::uint8_t, Crypto::SLHDSA_SIGNATURE_BYTES> _signature,
           std::span<const std::uint8_t> _message, std::span<const std::uint8_t> _context)
{
  const std::vector<std::uint8_t> publicKey = BytesOf(_case.publicKeyHex);
  const std::span<const std::uint8_t, Crypto::SLHDSA_PUBLIC_KEY_BYTES> key(publicKey.data(), publicKey.size());
  return _case.external ? Crypto::VerifySlhDsa(key, _message, _context, _signature)
                        : Crypto::VerifySlhDsaInternal(key, _message, _signature);
}

// The first case of NIST_SLHDSA_CHECKS is a genuine signature through slh_verify_internal.
const NistSlhDsaVerifyCase& GenuineCase()
{
  return NIST_SLHDSA_CHECKS[0];
}

} // namespace

TEST_CLASS(SlhDsaTests)
{
public:
  TEST_METHOD(NistKeyGeneration)
  {
    for (const NistSlhDsaKeyCase& keyCase : NIST_SLHDSA_KEYS)
    {
      const std::vector<std::uint8_t> seeds = BytesOf(keyCase.seedsHex);
      PublicKey publicKey{};
      Crypto::MakeSlhDsaPublicKey(SeedsOf(seeds), publicKey);
      Assert::IsTrue(std::ranges::equal(publicKey, BytesOf(keyCase.publicKeyHex)), L"NIST keyGen case");
    }
  }

  TEST_METHOD(NistSignatureGeneration)
  {
    for (const NistSlhDsaSignCase& signCase : NIST_SLHDSA_SIGNATURES)
    {
      const std::vector<std::uint8_t> privateKey = BytesOf(signCase.privateKeyHex);
      const std::vector<std::uint8_t> message = BytesOf(signCase.messageHex);
      const std::vector<std::uint8_t> context = BytesOf(signCase.contextHex);
      const std::vector<std::uint8_t> randomness = BytesOf(signCase.randomnessHex);
      const std::span<const std::uint8_t, Crypto::SLHDSA_PUBLIC_KEY_BYTES> publicKey(privateKey.data() + 32, 32);
      Signature signature{};
      if (signCase.external)
      {
        Assert::IsTrue(Crypto::SignSlhDsa(SeedsOf(privateKey), publicKey, message, context, randomness, signature));
        Assert::IsTrue(Crypto::VerifySlhDsa(publicKey, message, context, signature));
      }
      else
      {
        Crypto::SignSlhDsaInternal(SeedsOf(privateKey), publicKey, message, randomness, signature);
        Assert::IsTrue(Crypto::VerifySlhDsaInternal(publicKey, message, signature));
      }
      Assert::IsTrue(std::ranges::equal(Sha256Of(signature), BytesOf(signCase.signatureSha256Hex)), L"NIST sigGen case");
    }
  }

  TEST_METHOD(NistSignatureChecks)
  {
    for (const NistSlhDsaVerifyCase& checkCase : NIST_SLHDSA_CHECKS)
    {
      const std::vector<std::uint8_t> signature = BytesOf(checkCase.signatureHex);
      // A signature of another length is refused before anything else: the span below can't be made from it.
      if (signature.size() != Crypto::SLHDSA_SIGNATURE_BYTES)
      {
        Assert::IsFalse(checkCase.valid);
        continue;
      }
      const std::span<const std::uint8_t, Crypto::SLHDSA_SIGNATURE_BYTES> bytes(signature.data(), signature.size());
      Assert::AreEqual(checkCase.valid, Check(checkCase, bytes, BytesOf(checkCase.messageHex), BytesOf(checkCase.contextHex)),
                       L"NIST sigVer case");
    }
  }

  TEST_METHOD(AChangedBitInAnyPartIsRefused)
  {
    const NistSlhDsaVerifyCase& genuine = GenuineCase();
    Assert::IsTrue(genuine.valid && !genuine.external);
    const std::vector<std::uint8_t> message = BytesOf(genuine.messageHex);
    std::vector<std::uint8_t> signature = BytesOf(genuine.signatureHex);
    const std::span<const std::uint8_t, Crypto::SLHDSA_SIGNATURE_BYTES> bytes(signature.data(), signature.size());
    Assert::IsTrue(Check(genuine, bytes, message, {}));

    std::vector<std::size_t> places{0, FORS_OFFSET, FORS_OFFSET + 16, HYPERTREE_OFFSET - 1};
    for (std::size_t layer = 0; layer < LAYER_COUNT; ++layer)
    {
      // A chain's value and the last node of the authentication path.
      places.push_back(HYPERTREE_OFFSET + layer * XMSS_SIGNATURE_BYTES);
      places.push_back(HYPERTREE_OFFSET + (layer + 1) * XMSS_SIGNATURE_BYTES - 1);
    }
    for (const std::size_t place : places)
    {
      signature[place] = static_cast<std::uint8_t>(signature[place] ^ 0x01u);
      Assert::IsFalse(Check(genuine, bytes, message, {}));
      signature[place] = static_cast<std::uint8_t>(signature[place] ^ 0x01u);
    }

    std::vector<std::uint8_t> otherMessage = message;
    otherMessage.back() = static_cast<std::uint8_t>(otherMessage.back() ^ 0x80u);
    Assert::IsFalse(Check(genuine, bytes, otherMessage, {}));
    otherMessage.pop_back();
    Assert::IsFalse(Check(genuine, bytes, otherMessage, {}));
  }

  TEST_METHOD(TheContextIsPartOfWhatIsSigned)
  {
    const NistSlhDsaVerifyCase& genuine = NIST_SLHDSA_CHECKS[1];
    Assert::IsTrue(genuine.valid && genuine.external);
    const std::vector<std::uint8_t> message = BytesOf(genuine.messageHex);
    const std::vector<std::uint8_t> context = BytesOf(genuine.contextHex);
    const std::vector<std::uint8_t> signature = BytesOf(genuine.signatureHex);
    const std::span<const std::uint8_t, Crypto::SLHDSA_SIGNATURE_BYTES> bytes(signature.data(), signature.size());
    Assert::IsTrue(Check(genuine, bytes, message, context));
    Assert::IsFalse(Check(genuine, bytes, message, {}));
    Assert::IsFalse(Check(genuine, bytes, message, std::span(context).first(context.size() - 1)));

    // The internal function signs the message alone, so the same signature is no signature there.
    NistSlhDsaVerifyCase internal = genuine;
    internal.external = false;
    Assert::IsFalse(Check(internal, bytes, message, {}));

    const std::vector<std::uint8_t> tooLong(Crypto::SLHDSA_CONTEXT_BYTES_MAX + 1);
    Assert::IsFalse(Check(genuine, bytes, message, tooLong));
  }

  TEST_METHOD(SigningRefusesWhatSection10Refuses)
  {
    const std::vector<std::uint8_t> privateKey = BytesOf(NIST_SLHDSA_SIGNATURES[0].privateKeyHex);
    const std::span<const std::uint8_t, Crypto::SLHDSA_PUBLIC_KEY_BYTES> publicKey(privateKey.data() + 32, 32);
    const std::vector<std::uint8_t> tooLong(Crypto::SLHDSA_CONTEXT_BYTES_MAX + 1);
    const std::array<std::uint8_t, 15> shortRandomness{};
    Signature signature{};
    Assert::IsFalse(Crypto::SignSlhDsa(SeedsOf(privateKey), publicKey, {}, tooLong, {}, signature));
    Assert::IsFalse(Crypto::SignSlhDsa(SeedsOf(privateKey), publicKey, {}, {}, shortRandomness, signature));
    Assert::IsTrue(std::ranges::all_of(signature, [](std::uint8_t _byte) { return _byte == 0; }));
  }
};

} // namespace Neuron::CryptoTests
