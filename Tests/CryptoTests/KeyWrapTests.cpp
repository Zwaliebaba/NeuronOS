// Tests/CryptoTests/KeyWrapTests.cpp
//
// Known answers for X-Wing and for the wrap that stands on it (AGENTS.md R15, ADR-039). They are those of
// draft-ietf-hpke-pq, for base mode with X-Wing, SHAKE256 and ChaCha20-Poly1305, and its first message. The public key
// and the encapsulation are held to by their SHA3-256, because each has more than a thousand bytes.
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

constexpr std::array<std::uint8_t, 32> READER_SEED = HexBytes<32>("ade62d76461f5fb35b5de3419f10b4ab4cfd81512da8e8a094d51ad9746d9868");
constexpr std::array<std::uint8_t, 64> WRAP_RANDOM =
  HexBytes<64>("ac9639cf4581ac270569ed0fd1f4ab0feb59db2956c91c38fd1744768102f69d29ad8d4e9fda6043676fa808d148fd448397fce724141d"
               "d9b8e9827d274a9fa5");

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
  TEST_METHOD(XWingOfTheDraft)
  {
    const Crypto::XWingPrivateKey key(READER_SEED);
    Assert::IsTrue(Digest(key.PublicKey()) == HexBytes<32>("d5806d029868bb685981ab052a4ad6e8b39e0289a7dd0ae4b56044e47d8d27c1"));
    std::array<std::uint8_t, Crypto::XWING_CIPHERTEXT_BYTES> ciphertext{};
    std::array<std::uint8_t, Crypto::XWING_SHARED_BYTES> shared{};
    Assert::IsTrue(Crypto::XWingEncapsulate(key.PublicKey(), WRAP_RANDOM, ciphertext, shared));
    Assert::IsTrue(Digest(ciphertext) == HexBytes<32>("0684bfa3889d1cbb944d3eecf94ae946be4247d2cebc3057dadda4306873759c"));
    Assert::IsTrue(shared == HexBytes<32>("c3b302f7ad7e13ab4713facdd0d8058507133e966519acca3af01ab2d5c96549"));
    std::array<std::uint8_t, Crypto::XWING_SHARED_BYTES> opened{};
    key.Decapsulate(ciphertext, opened);
    Assert::IsTrue(opened == shared);
  }

  TEST_METHOD(WrapOfTheDraft)
  {
    // The draft spells the info and the plaintext as text that is itself hexadecimal.
    const Crypto::XWingPrivateKey key(READER_SEED);
    const Bytes info = BytesOfText("4f6465206f6e2061204772656369616e2055726e");
    const Bytes associated = BytesOfText("Count-0");
    const Bytes plaintext = BytesOfText("4265617574792069732074727574682c20747275746820626561757479");
    Bytes wrapped(plaintext.size() + WRAP_OVERHEAD_BYTES);
    Assert::IsTrue(Crypto::WrapFor(key.PublicKey(), info, associated, plaintext, WRAP_RANDOM, wrapped));
    Assert::IsTrue(
      ToBytes(std::span(wrapped).subspan(Crypto::XWING_CIPHERTEXT_BYTES)) ==
      BytesFromHex("b6fc2a492f5c22a6ce272b8cec7bb643f3ce657fbd58eff2d689666bd7c67fd1fc9d8626b56be90dba0277a794220f8cbce54dfcfa0757"
                   "2c7c88266a9608ea257a8fbbebacd960d7804e"));
    Bytes opened(plaintext.size());
    Assert::IsTrue(Crypto::Unwrap(key, info, associated, wrapped, opened));
    Assert::IsTrue(opened == plaintext);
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
