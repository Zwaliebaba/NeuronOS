// Tests/CryptoTests/SignatureTests.cpp
//
// A signature with its algorithm, made by a SigningKey and checked by VerifySignature (AGENTS.md R28, ADR-030).
#include "pch.h"
#include "Crypto/Signature.h"
#include "Crypto/HashKind.h"
#include "Crypto/SigningKey.h"

#include <array>
#include <cstdint>
#include <span>
#include <type_traits>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

namespace
{

constexpr std::array<std::uint8_t, 32> SEED{1, 2, 3, 4};
constexpr std::array<std::uint8_t, 32> OTHER_SEED{4, 3, 2, 1};
constexpr std::array<std::uint8_t, 5> THING{'t', 'h', 'i', 'n', 'g'};

// An algorithm no build has: a number read from another machine can be any.
constexpr auto UNKNOWN_ALGORITHM = static_cast<Crypto::SignatureAlgorithm>(0xFFFFFFFFu);
// Zero is never an algorithm.
constexpr auto NO_ALGORITHM = static_cast<Crypto::SignatureAlgorithm>(0u);

std::vector<std::uint8_t> SignatureOf(const Crypto::SigningKey& _key, const Crypto::Hash256& _hash)
{
  std::vector<std::uint8_t> signature(_key.SignatureBytes());
  Assert::IsTrue(_key.Sign(_hash, signature));
  return signature;
}

void ExpectFault(Crypto::SignatureFault _expected, const Crypto::PublicKeyView& _key, const Crypto::Hash256& _hash,
                 const Crypto::SignatureView& _signature)
{
  Assert::IsTrue(Crypto::VerifySignature(_key, _hash, _signature) == _expected);
}

} // namespace

TEST_CLASS(SignatureTests)
{
public:
  TEST_METHOD(TheNumbersAreFixed)
  {
    Assert::AreEqual(1u, static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519));
    Assert::AreEqual(2u, static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::SlhDsaSha2Small128));
    Assert::AreEqual(3u, static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::EcdsaP256));
    Assert::AreEqual(4u, static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::SecurityKeyP256));
  }

  TEST_METHOD(AKeysSignatureIsItsOwn)
  {
    const Crypto::SigningKey key(SEED);
    const Crypto::SigningKey otherKey(OTHER_SEED);
    const Crypto::Hash256 hash = Crypto::HashOf(Crypto::HashKind::Change, THING);
    const std::vector<std::uint8_t> bytes = SignatureOf(key, hash);
    const Crypto::SignatureView signature{.algorithm = key.Algorithm(), .bytes = bytes};
    ExpectFault(Crypto::SignatureFault::None, key.PublicKey(), hash, signature);
    ExpectFault(Crypto::SignatureFault::Refused, otherKey.PublicKey(), hash, signature);
  }

  TEST_METHOD(ASignatureOnOneKindIsNoneOnAnother)
  {
    const Crypto::SigningKey key(SEED);
    const std::vector<std::uint8_t> bytes = SignatureOf(key, Crypto::HashOf(Crypto::HashKind::Change, THING));
    ExpectFault(Crypto::SignatureFault::Refused, key.PublicKey(), Crypto::HashOf(Crypto::HashKind::KeyEvent, THING),
                {.algorithm = key.Algorithm(), .bytes = bytes});
  }

  TEST_METHOD(AnUnknownAlgorithmIsNotANo)
  {
    const Crypto::SigningKey key(SEED);
    const Crypto::Hash256 hash = Crypto::HashOf(Crypto::HashKind::Change, THING);
    const std::vector<std::uint8_t> bytes = SignatureOf(key, hash);
    const Crypto::PublicKeyView unknownKey{.algorithm = UNKNOWN_ALGORITHM, .bytes = key.PublicKey().bytes};
    const Crypto::SignatureView unknownSignature{.algorithm = UNKNOWN_ALGORITHM, .bytes = bytes};
    ExpectFault(Crypto::SignatureFault::UnsupportedAlgorithm, unknownKey, hash, {.algorithm = key.Algorithm(), .bytes = bytes});
    ExpectFault(Crypto::SignatureFault::UnsupportedAlgorithm, key.PublicKey(), hash, unknownSignature);
    ExpectFault(Crypto::SignatureFault::UnsupportedAlgorithm, {.algorithm = NO_ALGORITHM, .bytes = {}}, hash,
                {.algorithm = NO_ALGORITHM, .bytes = {}});
  }

  TEST_METHOD(AnotherLengthIsRefused)
  {
    const Crypto::SigningKey key(SEED);
    const Crypto::Hash256 hash = Crypto::HashOf(Crypto::HashKind::Change, THING);
    std::vector<std::uint8_t> bytes = SignatureOf(key, hash);
    const std::span<const std::uint8_t> publicKey = key.PublicKey().bytes;
    ExpectFault(Crypto::SignatureFault::Refused, key.PublicKey(), hash,
                {.algorithm = key.Algorithm(), .bytes = std::span(bytes).first(bytes.size() - 1)});
    ExpectFault(Crypto::SignatureFault::Refused, key.PublicKey(), hash, {.algorithm = key.Algorithm(), .bytes = {}});
    ExpectFault(Crypto::SignatureFault::Refused, {.algorithm = key.Algorithm(), .bytes = publicKey.first(publicKey.size() - 1)}, hash,
                {.algorithm = key.Algorithm(), .bytes = bytes});
    bytes.push_back(0);
    ExpectFault(Crypto::SignatureFault::Refused, key.PublicKey(), hash, {.algorithm = key.Algorithm(), .bytes = bytes});
  }

  TEST_METHOD(ABufferOfAnotherSizeIsNotWritten)
  {
    const Crypto::SigningKey key(SEED);
    const Crypto::Hash256 hash = Crypto::HashOf(Crypto::HashKind::Change, THING);
    std::vector<std::uint8_t> tooLarge(key.SignatureBytes() + 1, 0xAA);
    Assert::IsFalse(key.Sign(hash, tooLarge));
    Assert::IsTrue(tooLarge == std::vector<std::uint8_t>(key.SignatureBytes() + 1, 0xAA));
    Assert::IsFalse(key.Sign(hash, {}));
  }

  TEST_METHOD(AKeyHasOnePlace)
  {
    static_assert(!std::is_copy_constructible_v<Crypto::SigningKey> && !std::is_move_constructible_v<Crypto::SigningKey>);
    static_assert(!std::is_copy_assignable_v<Crypto::SigningKey> && !std::is_move_assignable_v<Crypto::SigningKey>);
  }
};

} // namespace Neuron::CryptoTests
