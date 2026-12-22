// Tests/CryptoTests/ContentCipherTests.cpp
//
// The cipher of stored content (ADR-038). Its parts have their published answers in HkdfTests.cpp and
// ChaCha20Poly1305Tests.cpp. Nobody publishes answers for the whole, so these were produced by a Python program written
// from the ADR, on CPython's hmac and OpenSSL's ChaCha20, which share nothing with the code under test.
#include "pch.h"
#include "Crypto/ContentCipher.h"
#include "Tests/CryptoTests/TestBytes.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

namespace
{

using Crypto::CONTENT_TAG_BYTES;

Crypto::WriterKey MakeKey(std::uint8_t _epochKeyFirst, const Crypto::Hash256& _epoch, const Crypto::Hash256& _writer)
{
  Crypto::SecretBytes<Crypto::CONTENT_KEY_BYTES> epochKey;
  std::ranges::copy(CountingBytes<32>(_epochKeyFirst), epochKey.Fill().begin());
  return Crypto::WriterKey(epochKey, _epoch, _writer);
}

// The epoch is named by the first 32 bytes of the sequence, and the writer by the numbers from 100 up.
Crypto::Hash256 TestEpoch()
{
  Crypto::Hash256 epoch{};
  std::ranges::copy(SequenceBytes(epoch.size()), epoch.begin());
  return epoch;
}

Crypto::WriterKey MakeKey()
{
  return MakeKey(0, TestEpoch(), CountingBytes<32>(100));
}

Bytes Seal(const Crypto::WriterKey& _key, std::span<const std::uint8_t> _associated, std::span<const std::uint8_t> _content)
{
  Bytes sealed(_content.size() + CONTENT_TAG_BYTES);
  Assert::IsTrue(_key.Seal(_associated, _content, sealed));
  return sealed;
}

void ExpectSealed(std::span<const std::uint8_t> _associated, std::span<const std::uint8_t> _content, std::string_view _expectedHex)
{
  const Crypto::WriterKey key = MakeKey();
  const Bytes sealed = Seal(key, _associated, _content);
  Assert::IsTrue(sealed == BytesFromHex(_expectedHex));
  Bytes opened(_content.size());
  Assert::IsTrue(key.Open(_associated, sealed, opened));
  Assert::IsTrue(opened == ToBytes(_content));
}

} // namespace

TEST_CLASS(ContentCipherTests)
{
public:
  TEST_METHOD(CommitmentToAnEpochKey)
  {
    // HMAC by Python's hmac and hashlib: one block of HKDF's expansion, cut to 32 bytes.
    Crypto::SecretBytes<32> epochKey;
    std::ranges::copy(CountingBytes<32>(0), epochKey.Fill().begin());
    Assert::IsTrue(Crypto::CommitToEpochKey(epochKey) == HexBytes<32>("1d52cef5d1268cdcaa6591f5282e4724f5cf2572436fe432ad6499683ddc97d1"));
  }

  TEST_METHOD(KnownAnswers)
  {
    ExpectSealed({}, {}, "565810ac832b4d362de75e3f184772c481e4080d6232727dcec3ef27086a82ec");
    ExpectSealed(BytesOfText("head"), BytesOfText("abc"), "92bad08196645f378c29d33b31f0a6b5682b0f0a70b376fb2b3aa8636789c1a0b99867");
    ExpectSealed(SequenceBytes(20), SequenceBytes(200),
                 "9b02f11941c1c480a9ce29a62cf8d6c22efe308d28113e45b11ca78988d20e0def6fe935ac85c9a4c9cd68864e6c554"
                 "e267f1d4126157a989cc4b8344469f64e817301fab3492a7a67a6c70c5ae3145db9d907ca954c62294816cb1eb3668d"
                 "bcead316a3dd64b3cc9014ad9bb9c635c4f814a66def637e19a904bce126c51f32d790123c03c676cb2fa0ec10f3594"
                 "e75a29ebbd114111adf6061a533ded132adda8170a4ac437aa813eb2afe5d7b950baeb9243b53bbb7a4a2f21faf22e3"
                 "8f8b25244509cfb544e78e4febf038b34c6ce6eb5532cbe747683dd97af1bd3fc96b197335f2f02cc296");
  }

  TEST_METHOD(TheSameContentGivesTheSameCiphertextAndNoOtherDoes)
  {
    const Crypto::WriterKey key = MakeKey();
    const Bytes content = SequenceBytes(100);
    const Bytes sealed = Seal(key, {}, content);
    Assert::IsTrue(Seal(key, {}, content) == sealed);

    Bytes otherContent = content;
    otherContent[99] = static_cast<std::uint8_t>(otherContent[99] ^ 1u);
    const Bytes otherSealed = Seal(key, {}, otherContent);
    // Another nonce, so another key stream from the first byte on, though the first 99 bytes are the same.
    Assert::IsFalse(std::ranges::equal(std::span(sealed).first(24), std::span(otherSealed).first(24)));
    Assert::IsFalse(
      std::ranges::equal(std::span(sealed).subspan(CONTENT_TAG_BYTES, 16), std::span(otherSealed).subspan(CONTENT_TAG_BYTES, 16)));
  }

  TEST_METHOD(NoByteMovesBetweenTheAssociatedDataAndTheContent)
  {
    const Crypto::WriterKey key = MakeKey();
    const Bytes both = SequenceBytes(40);
    const Bytes first = Seal(key, std::span(both).first(10), std::span(both).subspan(10));
    const Bytes second = Seal(key, std::span(both).first(11), std::span(both).subspan(11));
    Assert::IsFalse(std::ranges::equal(std::span(first).first(CONTENT_TAG_BYTES), std::span(second).first(CONTENT_TAG_BYTES)));
  }

  TEST_METHOD(EachEpochKeyEpochAndWriterHasAKeyOfItsOwn)
  {
    const Bytes content = SequenceBytes(50);
    const Crypto::Hash256 epoch = TestEpoch();
    const Crypto::Hash256 writer = CountingBytes<32>(100);
    const Bytes sealed = Seal(MakeKey(), {}, content);
    Bytes opened(content.size());
    Assert::IsFalse(MakeKey(1, epoch, writer).Open({}, sealed, opened));
    Assert::IsFalse(MakeKey(0, CountingBytes<32>(9), writer).Open({}, sealed, opened));
    Assert::IsFalse(MakeKey(0, epoch, CountingBytes<32>(101)).Open({}, sealed, opened));
    // The two names are not interchangeable.
    Assert::IsFalse(MakeKey(0, writer, epoch).Open({}, sealed, opened));
    Assert::IsTrue(opened == Bytes(content.size()));
    Assert::IsTrue(MakeKey(0, epoch, writer).Open({}, sealed, opened));
    Assert::IsTrue(opened == content);
  }

  TEST_METHOD(WhatWasChangedDoesNotOpen)
  {
    const Crypto::WriterKey key = MakeKey();
    const Bytes associated = SequenceBytes(9);
    const Bytes content = SequenceBytes(40);
    const Bytes sealed = Seal(key, associated, content);
    const Bytes zeros(content.size());
    Bytes opened(content.size(), static_cast<std::uint8_t>(0xEE));
    for (std::size_t bit = 0; bit < sealed.size() * 8; ++bit)
    {
      Bytes changed = sealed;
      changed[bit / 8] = static_cast<std::uint8_t>(changed[bit / 8] ^ (1u << (bit % 8)));
      Assert::IsFalse(key.Open(associated, changed, opened));
      Assert::IsTrue(opened == zeros);
    }
    Assert::IsFalse(key.Open(SequenceBytes(8), sealed, opened));
  }

  TEST_METHOD(SizesThatDoNotFitAreRefused)
  {
    const Crypto::WriterKey key = MakeKey();
    const Bytes content = SequenceBytes(40);
    const Bytes sealed = Seal(key, {}, content);
    Bytes output(39);
    Assert::IsFalse(key.Open({}, sealed, output));
    Assert::IsFalse(key.Open({}, std::span(sealed).first(sealed.size() - 1), output));
    Assert::IsFalse(key.Open({}, std::span(sealed).first(CONTENT_TAG_BYTES - 1), {}));
    Assert::IsFalse(key.Seal({}, content, output));
  }
};

} // namespace Neuron::CryptoTests
