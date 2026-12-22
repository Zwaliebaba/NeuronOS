// Tests/CryptoTests/KeyWrapTests.cpp
//
// Answers for X-Wing and for the wrap that stands on it (AGENTS.md R15, ADR-039). Its suite has published answers in
// an Internet-Draft only, which are not kept here (AGENTS.md R14). So the wrap below was made by this code and opened by
// Python's cryptography package, whose HPKE is written by others. The public key and the encapsulation are held to by
// their SHA3-256, because each has more than a thousand bytes.
#include "pch.h"
#include "Crypto/KeyWrap.h"
#include "Crypto/Keccak.h"
#include "Tests/CryptoTests/HexBytes.h"
#include "Tests/CryptoTests/TestBytes.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

namespace
{

using Crypto::WRAP_OVERHEAD_BYTES;

std::array<std::uint8_t, 32> Digest(std::span<const std::uint8_t> _bytes)
{
  std::array<std::uint8_t, 32> digest{};
  Crypto::Keccak hash(Crypto::KeccakFunction::Sha3With256Bits);
  hash.Add(_bytes);
  hash.Squeeze(digest);
  return digest;
}

} // namespace

TEST_CLASS(KeyWrapTests)
{
public:
  TEST_METHOD(XWingWithTheSameSecretAtBothEnds)
  {
    const Crypto::XWingPrivateKey key(CountingBytes<32>(1));
    std::array<std::uint8_t, Crypto::XWING_CIPHERTEXT_BYTES> ciphertext{};
    std::array<std::uint8_t, Crypto::XWING_SHARED_BYTES> shared{};
    std::array<std::uint8_t, Crypto::XWING_SHARED_BYTES> opened{};
    Assert::IsTrue(Crypto::XWingEncapsulate(key.PublicKey(), CountingBytes<64>(9), ciphertext, shared));
    key.Decapsulate(ciphertext, opened);
    Assert::IsTrue(opened == shared);
  }

  TEST_METHOD(WrapThatPythonsCryptographyOpens)
  {
    const Crypto::XWingPrivateKey key(CountingBytes<32>(1));
    Assert::IsTrue(Digest(key.PublicKey()) == HexBytes<32>("2dd1fa09b2b71a824b31f12af701afee6984f5970c42f62f56e02f442f3b1bda"));
    const Bytes info = BytesOfText("what the wrap is for");
    const std::array<std::uint8_t, 32> contentKey = CountingBytes<32>(50);
    std::array<std::uint8_t, 32 + WRAP_OVERHEAD_BYTES> wrapped{};
    Assert::IsTrue(Crypto::WrapFor(key.PublicKey(), info, {}, contentKey, CountingBytes<64>(9), wrapped));
    Assert::IsTrue(Digest(std::span(wrapped).first<Crypto::XWING_CIPHERTEXT_BYTES>()) ==
                   HexBytes<32>("5bbbe7b04ec5fe7dcf9557003601b624ecb43565ab0b1757be0e0d57da9d46be"));
    Assert::IsTrue(ToBytes(std::span(wrapped).subspan(Crypto::XWING_CIPHERTEXT_BYTES)) ==
                   BytesFromHex("69fb38c11a795f2e35c8db67d34a669858b6fefc5c4ff5efd298a6b718c7b10ba0a33f08279f1fbd0f07248df2d03228"));
  }

  TEST_METHOD(WhatWasChangedDoesNotOpen)
  {
    const Crypto::XWingPrivateKey key(CountingBytes<32>(1));
    const Bytes info = SequenceBytes(40);
    const Bytes associated = SequenceBytes(7);
    const std::array<std::uint8_t, 32> contentKey = CountingBytes<32>(50);
    std::array<std::uint8_t, 32 + WRAP_OVERHEAD_BYTES> wrapped{};
    Assert::IsTrue(Crypto::WrapFor(key.PublicKey(), info, associated, contentKey, CountingBytes<64>(9), wrapped));

    std::array<std::uint8_t, 32> opened{};
    Assert::IsTrue(Crypto::Unwrap(key, info, associated, wrapped, opened));
    Assert::IsTrue(opened == contentKey);
    // One bit in every byte: ML-KEM's ciphertext, X25519's, the wrapped key and the tag.
    for (std::size_t index = 0; index < wrapped.size(); ++index)
    {
      auto changed = wrapped;
      changed[index] = static_cast<std::uint8_t>(changed[index] ^ (1u << (index % 7)));
      Assert::IsFalse(Crypto::Unwrap(key, info, associated, changed, opened));
      Assert::IsTrue(opened == std::array<std::uint8_t, 32>{});
    }
    Assert::IsFalse(Crypto::Unwrap(Crypto::XWingPrivateKey(CountingBytes<32>(2)), info, associated, wrapped, opened));
    Assert::IsFalse(Crypto::Unwrap(key, SequenceBytes(39), associated, wrapped, opened));
    Assert::IsFalse(Crypto::Unwrap(key, info, SequenceBytes(6), wrapped, opened));
  }

  TEST_METHOD(SizesThatDoNotFitAreRefused)
  {
    const Crypto::XWingPrivateKey key(CountingBytes<32>(1));
    const std::array<std::uint8_t, 32> contentKey = CountingBytes<32>(50);
    Bytes wrapped(32 + WRAP_OVERHEAD_BYTES);
    Assert::IsFalse(
      Crypto::WrapFor(key.PublicKey(), {}, {}, contentKey, CountingBytes<64>(9), std::span(wrapped).first(wrapped.size() - 1)));
    Assert::IsFalse(Crypto::WrapFor(key.PublicKey(), {}, {}, contentKey, CountingBytes<64>(9), std::span(wrapped).first(10)));
    Assert::IsFalse(
      Crypto::WrapFor(key.PublicKey(), Bytes(Crypto::WRAP_MAX_INFO_BYTES + 1), {}, contentKey, CountingBytes<64>(9), wrapped));
    Assert::IsTrue(wrapped == Bytes(wrapped.size()));

    Assert::IsTrue(Crypto::WrapFor(key.PublicKey(), {}, {}, contentKey, CountingBytes<64>(9), wrapped));
    Bytes opened(31);
    Assert::IsFalse(Crypto::Unwrap(key, {}, {}, wrapped, opened));
    Assert::IsFalse(Crypto::Unwrap(key, {}, {}, std::span(wrapped).first(wrapped.size() - 1), opened));
    Assert::IsFalse(Crypto::Unwrap(key, {}, {}, std::span(wrapped).first(WRAP_OVERHEAD_BYTES - 1), {}));
  }

  TEST_METHOD(AReaderThatIsNotAPublicKeyIsRefused)
  {
    Bytes wrapped(32 + WRAP_OVERHEAD_BYTES);
    std::array<std::uint8_t, Crypto::XWING_PUBLIC_KEY_BYTES> notAKey{};
    notAKey.fill(0xFF);
    Assert::IsFalse(Crypto::WrapFor(notAKey, {}, {}, CountingBytes<32>(50), CountingBytes<64>(9), wrapped));
    Assert::IsTrue(wrapped == Bytes(wrapped.size()));
  }
};

} // namespace Neuron::CryptoTests
