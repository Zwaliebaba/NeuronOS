// Tests/CryptoTests/HashKindTests.cpp
//
// The hash of a thing is taken over its kind followed by its bytes (AGENTS.md R28, ADR-008). The known answers here
// were produced by CPython's hashlib, as BLAKE2b with a 32-byte result over the kind's four bytes, little-endian,
// followed by the bytes: an implementation that shares nothing with the one under test.
#include "pch.h"
#include "Crypto/HashKind.h"
#include "Crypto/Blake2b.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

namespace
{

using Crypto::HashKind;

constexpr std::array<std::uint8_t, 3> ABC_BYTES{'a', 'b', 'c'};

std::uint8_t DigitOf(char _digit)
{
  if (_digit >= '0' && _digit <= '9')
  {
    return static_cast<std::uint8_t>(_digit - '0');
  }
  return static_cast<std::uint8_t>(_digit - 'a' + 10);
}

Crypto::Hash256 HashFromHex(std::string_view _hex)
{
  Crypto::Hash256 hash{};
  Assert::AreEqual(hash.size() * 2, _hex.size());
  for (std::size_t index = 0; index < hash.size(); ++index)
  {
    hash[index] = static_cast<std::uint8_t>(DigitOf(_hex[index * 2]) * 16 + DigitOf(_hex[index * 2 + 1]));
  }
  return hash;
}

constexpr std::initializer_list<HashKind> EVERY_KIND = {
  HashKind::Blob,        HashKind::Chunk,           HashKind::Change,      HashKind::Manifest,    HashKind::KeyEvent,
  HashKind::EpochRecord, HashKind::Component,       HashKind::Interface,   HashKind::KeyGroup,    HashKind::WorkingKeyCertificate,
  HashKind::Token,       HashKind::HostingDecision, HashKind::Call,        HashKind::Intent,      HashKind::Request,
  HashKind::ChainLink,   HashKind::KeyGrant,        HashKind::WrapContext, HashKind::AppManifest, HashKind::PairingCommitment,
  HashKind::PairingCode, HashKind::Approval,        HashKind::Withdrawal};

} // namespace

TEST_CLASS(HashKindTests)
{
public:
  TEST_METHOD(TheKindsHaveTheNumbersTheDesignGivesThem)
  {
    // Design/Objects.md, "What an object is". A number here is in every hash ever taken and never changes.
    Assert::AreEqual(std::size_t{4}, Crypto::HASH_KIND_BYTES);
    Assert::AreEqual(std::uint32_t{1}, static_cast<std::uint32_t>(HashKind::Blob));
    Assert::AreEqual(std::uint32_t{2}, static_cast<std::uint32_t>(HashKind::Chunk));
    Assert::AreEqual(std::uint32_t{3}, static_cast<std::uint32_t>(HashKind::Change));
    Assert::AreEqual(std::uint32_t{4}, static_cast<std::uint32_t>(HashKind::Manifest));
    Assert::AreEqual(std::uint32_t{5}, static_cast<std::uint32_t>(HashKind::KeyEvent));
    Assert::AreEqual(std::uint32_t{6}, static_cast<std::uint32_t>(HashKind::EpochRecord));
    Assert::AreEqual(std::uint32_t{7}, static_cast<std::uint32_t>(HashKind::Component));
    Assert::AreEqual(std::uint32_t{8}, static_cast<std::uint32_t>(HashKind::Interface));
    Assert::AreEqual(std::uint32_t{9}, static_cast<std::uint32_t>(HashKind::KeyGroup));
    Assert::AreEqual(std::uint32_t{10}, static_cast<std::uint32_t>(HashKind::WorkingKeyCertificate));
    Assert::AreEqual(std::uint32_t{11}, static_cast<std::uint32_t>(HashKind::Token));
    Assert::AreEqual(std::uint32_t{12}, static_cast<std::uint32_t>(HashKind::HostingDecision));
    Assert::AreEqual(std::uint32_t{13}, static_cast<std::uint32_t>(HashKind::Call));
    Assert::AreEqual(std::uint32_t{14}, static_cast<std::uint32_t>(HashKind::Intent));
    Assert::AreEqual(std::uint32_t{15}, static_cast<std::uint32_t>(HashKind::Request));
    Assert::AreEqual(std::uint32_t{16}, static_cast<std::uint32_t>(HashKind::ChainLink));
    Assert::AreEqual(std::uint32_t{20}, static_cast<std::uint32_t>(HashKind::KeyGrant));
    Assert::AreEqual(std::uint32_t{21}, static_cast<std::uint32_t>(HashKind::WrapContext));
    Assert::AreEqual(std::uint32_t{23}, static_cast<std::uint32_t>(HashKind::AppManifest));
    Assert::AreEqual(std::uint32_t{24}, static_cast<std::uint32_t>(HashKind::PairingCommitment));
    Assert::AreEqual(std::uint32_t{25}, static_cast<std::uint32_t>(HashKind::PairingCode));
    Assert::AreEqual(std::uint32_t{28}, static_cast<std::uint32_t>(HashKind::Approval));
    Assert::AreEqual(std::uint32_t{29}, static_cast<std::uint32_t>(HashKind::Withdrawal));
  }

  TEST_METHOD(KnownAnswers)
  {
    Assert::IsTrue(Crypto::HashOf(HashKind::Interface, ABC_BYTES) ==
                   HashFromHex("0eee0f94cdd7e6a756d3ea8a54bd94b4ff0cafb19888f0bd7e0d258dce807bda"));
    Assert::IsTrue(Crypto::HashOf(HashKind::Blob, ABC_BYTES) ==
                   HashFromHex("4d3f84308a8a26b7c9a3542d0477aab00bcd7eb2c702d39820d54254b6d32948"));
    // A thing of no bytes still has a hash, and it is its kind's alone.
    Assert::IsTrue(Crypto::HashOf(HashKind::Component, std::span<const std::uint8_t>()) ==
                   HashFromHex("5b8f29db76cf4e676e4fc9b17040312debedafcd5637fb3c7badd2cddce6a445"));
    // 300 bytes, byte i being (i * 7 + 3) modulo 256: more than two blocks, so the kind and the bytes share the
    // first one.
    std::vector<std::uint8_t> bytes(300);
    for (std::size_t index = 0; index < bytes.size(); ++index)
    {
      bytes[index] = static_cast<std::uint8_t>((index * 7 + 3) & 0xFFu);
    }
    Assert::IsTrue(Crypto::HashOf(HashKind::KeyEvent, bytes) ==
                   HashFromHex("ea2c4ab1300a347dfbb40ec3be2866a931ab49b93615e00466b4f7490153c86e"));
  }

  TEST_METHOD(TheKindGoesInFrontAsFourBytesLittleEndian)
  {
    // So the function is the primitive over those bytes and nothing more, for every kind and several sizes.
    for (const std::size_t byteCount :
         {std::size_t{0}, std::size_t{1}, std::size_t{123}, std::size_t{124}, std::size_t{125}, std::size_t{700}})
    {
      std::vector<std::uint8_t> withKind(Crypto::HASH_KIND_BYTES + byteCount);
      for (std::size_t index = 0; index < byteCount; ++index)
      {
        withKind[Crypto::HASH_KIND_BYTES + index] = static_cast<std::uint8_t>((index * 13 + 5) & 0xFFu);
      }
      for (const HashKind kind : EVERY_KIND)
      {
        withKind[0] = static_cast<std::uint8_t>(kind);
        withKind[1] = 0;
        withKind[2] = 0;
        withKind[3] = 0;
        const std::span<const std::uint8_t> bytes = std::span<const std::uint8_t>(withKind).subspan(Crypto::HASH_KIND_BYTES);
        Assert::IsTrue(Crypto::HashOf(kind, bytes) == Crypto::Blake2b256(withKind));
      }
    }
  }

  TEST_METHOD(TheSameBytesHaveADifferentHashAsEachKindAndAsNone)
  {
    for (const std::size_t byteCount : {std::size_t{0}, std::size_t{3}, std::size_t{200}})
    {
      const std::vector<std::uint8_t> bytes(byteCount, 0x5A);
      std::vector<Crypto::Hash256> hashes = {Crypto::Blake2b256(bytes)};
      for (const HashKind kind : EVERY_KIND)
      {
        hashes.push_back(Crypto::HashOf(kind, bytes));
      }
      for (std::size_t left = 0; left < hashes.size(); ++left)
      {
        for (std::size_t right = left + 1; right < hashes.size(); ++right)
        {
          Assert::IsFalse(hashes[left] == hashes[right]);
        }
      }
    }
  }

  TEST_METHOD(BytesThatBeginWithAKindAreNotThatKind)
  {
    // A chunk whose bytes read as "interface, then abc" is still hashed as a chunk.
    const std::array<std::uint8_t, 7> looksLikeAnInterface{8, 0, 0, 0, 'a', 'b', 'c'};
    Assert::IsFalse(Crypto::HashOf(HashKind::Chunk, looksLikeAnInterface) == Crypto::HashOf(HashKind::Interface, ABC_BYTES));
    // And one changed bit, in the bytes or in the kind, changes the hash.
    std::array<std::uint8_t, 3> changed = ABC_BYTES;
    changed[2] = static_cast<std::uint8_t>(changed[2] ^ 0x01u);
    Assert::IsFalse(Crypto::HashOf(HashKind::Interface, changed) == Crypto::HashOf(HashKind::Interface, ABC_BYTES));
  }
};

} // namespace Neuron::CryptoTests
