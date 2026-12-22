// Tests/CryptoTests/EcdsaP256Tests.cpp
//
// Checking ECDSA on P-256 (AGENTS.md R15, ADR-102, ADR-103). The known answers are NIST's (NistEcdsaP256.h) and Project
// Wycheproof's (WycheproofEcdsaP256.h), whose terms are in VectorLicenses.md. Both sign SHA-256 of a message, so the
// digest here is that hash. The edge cases below are this suite's own.
#include "pch.h"
#include "Crypto/EcdsaP256.h"
#include "Crypto/HashKind.h"
#include "Crypto/Sha256.h"
#include "Crypto/Signature.h"
#include "Tests/CryptoTests/HexBytes.h"
#include "Tests/CryptoTests/NistEcdsaP256.h"
#include "Tests/CryptoTests/WycheproofEcdsaP256.h"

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

using PublicKey = std::array<std::uint8_t, Crypto::ECDSA_P256_PUBLIC_KEY_BYTES>;
using Signature = std::array<std::uint8_t, Crypto::ECDSA_P256_SIGNATURE_BYTES>;
using Digest = std::array<std::uint8_t, Crypto::ECDSA_P256_DIGEST_BYTES>;

// The group's order n, and the field's prime p, big-endian.
constexpr std::array<std::uint8_t, 32> ORDER = HexBytes<32>("ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551");
constexpr std::array<std::uint8_t, 32> PRIME = HexBytes<32>("ffffffff00000001000000000000000000000000ffffffffffffffffffffffff");

std::vector<std::uint8_t> BytesOf(std::string_view _hex)
{
  std::vector<std::uint8_t> bytes;
  for (std::size_t index = 0; index + 1 < _hex.size(); index += 2)
  {
    bytes.push_back(static_cast<std::uint8_t>(HexDigitValue(_hex[index]) * 16 + HexDigitValue(_hex[index + 1])));
  }
  return bytes;
}

Digest Sha256Of(std::span<const std::uint8_t> _bytes)
{
  Crypto::Sha256 sha;
  sha.Update(_bytes);
  Digest digest{};
  sha.Finish(digest);
  return digest;
}

// Whether the bytes are a key and a signature of the right lengths, and the signature is genuine on SHA-256 of the
// message.
bool Verify(std::span<const std::uint8_t> _publicKey, std::span<const std::uint8_t> _message, std::span<const std::uint8_t> _signature)
{
  if (_publicKey.size() != Crypto::ECDSA_P256_PUBLIC_KEY_BYTES || _signature.size() != Crypto::ECDSA_P256_SIGNATURE_BYTES)
  {
    return false;
  }
  return Crypto::VerifyEcdsaP256(_publicKey.first<Crypto::ECDSA_P256_PUBLIC_KEY_BYTES>(), Sha256Of(_message),
                                 _signature.first<Crypto::ECDSA_P256_SIGNATURE_BYTES>());
}

// The genuine case of NIST's: a key, a message and a signature to change.
struct Genuine
{
  PublicKey publicKey{};
  std::vector<std::uint8_t> message;
  Signature signature{};
};

Genuine GenuineCase()
{
  const auto found = std::ranges::find_if(NIST_ECDSA_P256_SIGNATURES, [](const NistEcdsaSignatureCase& _case) { return _case.valid; });
  Genuine genuine;
  std::ranges::copy(BytesOf(found->publicKeyHex), genuine.publicKey.begin());
  genuine.message = BytesOf(found->messageHex);
  std::ranges::copy(BytesOf(found->signatureHex), genuine.signature.begin());
  return genuine;
}

// n - `_value`, for 0 < `_value` < n.
std::array<std::uint8_t, 32> OrderMinus(std::span<const std::uint8_t, 32> _value)
{
  std::array<std::uint8_t, 32> difference{};
  unsigned borrow = 0;
  for (std::size_t index = 32; index-- > 0;)
  {
    const unsigned value = static_cast<unsigned>(ORDER[index]) - _value[index] - borrow;
    difference[index] = static_cast<std::uint8_t>(value & 0xFFu);
    borrow = (value >> 8u) & 1u;
  }
  return difference;
}

} // namespace

TEST_CLASS(EcdsaP256Tests)
{
public:
  TEST_METHOD(EveryWycheproofCase)
  {
    for (const WycheproofEcdsaCase& wycheproofCase : WYCHEPROOF_ECDSA_P256)
    {
      const std::vector<std::uint8_t> publicKey = BytesOf(WYCHEPROOF_ECDSA_P256_KEYS[wycheproofCase.key]);
      Assert::AreEqual(wycheproofCase.valid, Verify(publicKey, BytesOf(wycheproofCase.messageHex), BytesOf(wycheproofCase.signatureHex)),
                       L"Wycheproof case");
    }
  }

  TEST_METHOD(NistSignatureChecks)
  {
    for (const NistEcdsaSignatureCase& nistCase : NIST_ECDSA_P256_SIGNATURES)
    {
      Assert::AreEqual(nistCase.valid, Verify(BytesOf(nistCase.publicKeyHex), BytesOf(nistCase.messageHex), BytesOf(nistCase.signatureHex)),
                       L"NIST sigVer case");
    }
  }

  TEST_METHOD(NistKeyChecks)
  {
    for (const NistEcdsaKeyCase& nistCase : NIST_ECDSA_P256_KEYS)
    {
      const std::vector<std::uint8_t> publicKey = BytesOf(nistCase.publicKeyHex);
      const bool isKey = publicKey.size() == Crypto::ECDSA_P256_PUBLIC_KEY_BYTES &&
                         Crypto::IsEcdsaP256PublicKey(std::span(publicKey).first<Crypto::ECDSA_P256_PUBLIC_KEY_BYTES>());
      Assert::AreEqual(nistCase.valid, isKey, L"NIST keyVer case");
    }
  }

  TEST_METHOD(RAndSAreBetweenOneAndTheOrder)
  {
    const Genuine genuine = GenuineCase();
    Assert::IsTrue(Verify(genuine.publicKey, genuine.message, genuine.signature));
    for (const std::size_t offset : {std::size_t{0}, std::size_t{32}})
    {
      Signature changed = genuine.signature;
      std::fill_n(changed.begin() + static_cast<std::ptrdiff_t>(offset), 32, std::uint8_t{0});
      Assert::IsFalse(Verify(genuine.publicKey, genuine.message, changed));
      std::ranges::copy(ORDER, changed.begin() + static_cast<std::ptrdiff_t>(offset));
      Assert::IsFalse(Verify(genuine.publicKey, genuine.message, changed));
      std::fill_n(changed.begin() + static_cast<std::ptrdiff_t>(offset), 32, std::uint8_t{0xFF});
      Assert::IsFalse(Verify(genuine.publicKey, genuine.message, changed));
    }
  }

  TEST_METHOD(BothSignsOfSAreGenuine)
  {
    const Genuine genuine = GenuineCase();
    Signature negated = genuine.signature;
    std::ranges::copy(OrderMinus(std::span(genuine.signature).last<32>()), negated.begin() + 32);
    Assert::IsTrue(Verify(genuine.publicKey, genuine.message, negated));
  }

  TEST_METHOD(AKeyIsTheUncompressedFormOfAPointOnTheCurve)
  {
    const Genuine genuine = GenuineCase();
    Assert::IsTrue(Crypto::IsEcdsaP256PublicKey(genuine.publicKey));

    // The compressed forms and the point at infinity's are other encodings, refused here.
    for (const std::uint8_t prefix : {std::uint8_t{0x00}, std::uint8_t{0x02}, std::uint8_t{0x03}, std::uint8_t{0x05}})
    {
      PublicKey changed = genuine.publicKey;
      changed[0] = prefix;
      Assert::IsFalse(Crypto::IsEcdsaP256PublicKey(changed));
      Assert::IsFalse(Verify(changed, genuine.message, genuine.signature));
    }

    // A coordinate at p or above, and a point off the curve.
    PublicKey changed = genuine.publicKey;
    std::ranges::copy(PRIME, changed.begin() + 1);
    Assert::IsFalse(Crypto::IsEcdsaP256PublicKey(changed));
    changed = genuine.publicKey;
    std::ranges::copy(PRIME, changed.begin() + 33);
    Assert::IsFalse(Crypto::IsEcdsaP256PublicKey(changed));
    changed = genuine.publicKey;
    changed[64] = static_cast<std::uint8_t>(changed[64] ^ 0x01u);
    Assert::IsFalse(Crypto::IsEcdsaP256PublicKey(changed));
    Assert::IsFalse(Verify(changed, genuine.message, genuine.signature));
    const PublicKey zero{0x04};
    Assert::IsFalse(Crypto::IsEcdsaP256PublicKey(zero));
  }

  TEST_METHOD(EveryChangedBitIsRefused)
  {
    const Genuine genuine = GenuineCase();
    for (std::size_t bit = 0; bit < Crypto::ECDSA_P256_SIGNATURE_BYTES * 8; bit += 7)
    {
      Signature changed = genuine.signature;
      changed[bit / 8] = static_cast<std::uint8_t>(changed[bit / 8] ^ static_cast<std::uint8_t>(1u << (bit % 8)));
      Assert::IsFalse(Verify(genuine.publicKey, genuine.message, changed));
    }
    std::vector<std::uint8_t> message = genuine.message;
    message.back() = static_cast<std::uint8_t>(message.back() ^ 0x01u);
    Assert::IsFalse(Verify(genuine.publicKey, message, genuine.signature));
  }

  TEST_METHOD(VerifySignatureTakesTheHashAsTheDigest)
  {
    const Genuine genuine = GenuineCase();
    const Crypto::Hash256 digest = Sha256Of(genuine.message);
    const Crypto::PublicKeyView publicKey{.algorithm = Crypto::SignatureAlgorithm::EcdsaP256, .bytes = genuine.publicKey};
    const Crypto::SignatureView signature{.algorithm = Crypto::SignatureAlgorithm::EcdsaP256, .bytes = genuine.signature};
    Assert::IsTrue(Crypto::VerifySignature(publicKey, digest, signature) == Crypto::SignatureFault::None);

    // Nothing hashes the hash again, so a hash of a kind is a different digest.
    Assert::IsTrue(Crypto::VerifySignature(publicKey, Crypto::HashOf(Crypto::HashKind::KeyEvent, genuine.message), signature) ==
                   Crypto::SignatureFault::Refused);
    const Crypto::SignatureView shorter{.algorithm = signature.algorithm, .bytes = std::span(genuine.signature).first(63)};
    Assert::IsTrue(Crypto::VerifySignature(publicKey, digest, shorter) == Crypto::SignatureFault::Refused);
    const Crypto::SignatureView asEd25519{.algorithm = Crypto::SignatureAlgorithm::Ed25519, .bytes = genuine.signature};
    Assert::IsTrue(Crypto::VerifySignature(publicKey, digest, asEd25519) == Crypto::SignatureFault::Refused);
  }
};

} // namespace Neuron::CryptoTests
