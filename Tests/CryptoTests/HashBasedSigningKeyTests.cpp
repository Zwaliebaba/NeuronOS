// Tests/CryptoTests/HashBasedSigningKeyTests.cpp
//
// The fallback key (ADR-031), checked through VerifySignature as everything else checks it. One key signs here, once
// only, because a signature takes long in Debug.
#include "pch.h"
#include "Crypto/HashBasedSigningKey.h"
#include "Crypto/HashKind.h"
#include "Crypto/SlhDsa.h"

#include <algorithm>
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

constexpr std::array<std::uint8_t, Crypto::HASH_BASED_SECRET_BYTES> SECRET{9, 8, 7};
constexpr std::array<std::uint8_t, 4> THING{'t', 'h', 'i', 's'};
constexpr std::array<std::uint8_t, 4> OTHER_THING{'t', 'h', 'a', 't'};

Crypto::Hash256 EventHash(std::span<const std::uint8_t> _bytes)
{
  return Crypto::HashOf(Crypto::HashKind::KeyEvent, _bytes);
}

Crypto::SignatureFault Verify(const Crypto::PublicKeyView& _key, std::span<const std::uint8_t> _thing,
                              const Crypto::SignatureView& _signature)
{
  return Crypto::VerifySignature(_key, EventHash(_thing), _signature);
}

} // namespace

TEST_CLASS(HashBasedSigningKeyTests)
{
public:
  TEST_METHOD(ItCannotBeCopied)
  {
    static_assert(!std::is_copy_constructible_v<Crypto::HashBasedSigningKey>);
    static_assert(!std::is_copy_assignable_v<Crypto::HashBasedSigningKey>);
  }

  TEST_METHOD(ASignatureIsGenuineOnItsHashAloneAndTheSameAgain)
  {
    const Crypto::HashBasedSigningKey key(SECRET);
    Assert::IsTrue(key.Algorithm() == Crypto::SignatureAlgorithm::SlhDsaSha2Small128);
    Assert::AreEqual(Crypto::HASH_BASED_PUBLIC_KEY_BYTES, key.PublicKey().bytes.size());
    Assert::AreEqual(Crypto::SLHDSA_SIGNATURE_BYTES, key.SignatureBytes());

    std::vector<std::uint8_t> bytes(key.SignatureBytes());
    Assert::IsTrue(key.Sign(EventHash(THING), bytes));
    const Crypto::SignatureView signature{.algorithm = key.Algorithm(), .bytes = bytes};
    Assert::IsTrue(Verify(key.PublicKey(), THING, signature) == Crypto::SignatureFault::None);
    Assert::IsTrue(Verify(key.PublicKey(), OTHER_THING, signature) == Crypto::SignatureFault::Refused);

    // Typed in again from paper, it is the same key. That the same event then gives the same bytes is the deterministic
    // variant's, which SlhDsaTests holds to NIST's answers.
    const Crypto::HashBasedSigningKey again(SECRET);
    Assert::IsTrue(std::ranges::equal(again.PublicKey().bytes, key.PublicKey().bytes));

    // Another algorithm number, a length off by one or another key is refused.
    const Crypto::SignatureView asEd25519{.algorithm = Crypto::SignatureAlgorithm::Ed25519, .bytes = bytes};
    Assert::IsTrue(Verify(key.PublicKey(), THING, asEd25519) == Crypto::SignatureFault::Refused);
    const Crypto::SignatureView shorter{.algorithm = key.Algorithm(), .bytes = std::span(bytes).first(bytes.size() - 1)};
    Assert::IsTrue(Verify(key.PublicKey(), THING, shorter) == Crypto::SignatureFault::Refused);
    std::array<std::uint8_t, Crypto::HASH_BASED_SECRET_BYTES> otherSecret = SECRET;
    otherSecret[47] = 1;
    const Crypto::HashBasedSigningKey otherKey(otherSecret);
    Assert::IsTrue(Verify(otherKey.PublicKey(), THING, signature) == Crypto::SignatureFault::Refused);
  }

  TEST_METHOD(ABufferOfAnotherSizeIsRefused)
  {
    const Crypto::HashBasedSigningKey key(SECRET);
    std::vector<std::uint8_t> tooSmall(key.SignatureBytes() - 1);
    Assert::IsFalse(key.Sign(EventHash(THING), tooSmall));
    std::vector<std::uint8_t> tooLarge(key.SignatureBytes() + 1);
    Assert::IsFalse(key.Sign(EventHash(THING), tooLarge));
    Assert::IsTrue(std::ranges::all_of(tooLarge, [](std::uint8_t _byte) { return _byte == 0; }));
  }
};

} // namespace Neuron::CryptoTests
