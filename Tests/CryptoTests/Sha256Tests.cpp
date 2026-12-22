// Tests/CryptoTests/Sha256Tests.cpp
//
// Known answers for SHA-256 (AGENTS.md R15, ADR-031), all produced by CPython's hashlib, which is OpenSSL's
// implementation and shares nothing with the one under test. They cover the sizes where the last block changes: the
// length no longer fits behind the message from 56 bytes on.
#include "pch.h"
#include "Crypto/Sha256.h"
#include "Tests/CryptoTests/HexBytes.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

namespace
{

using Hash256Bytes = std::array<std::uint8_t, Crypto::SHA256_HASH_BYTES>;

// Byte i is (i * 7 + 1) modulo 251, as in Blake2bTests.
std::vector<std::uint8_t> Sequence(std::size_t _byteCount)
{
  std::vector<std::uint8_t> bytes(_byteCount);
  for (std::size_t index = 0; index < _byteCount; ++index)
  {
    bytes[index] = static_cast<std::uint8_t>((index * 7 + 1) % 251);
  }
  return bytes;
}

Hash256Bytes HashOf(std::span<const std::uint8_t> _message)
{
  Crypto::Sha256 sha;
  sha.Update(_message);
  Hash256Bytes hash{};
  sha.Finish(hash);
  return hash;
}

void ExpectSequenceHash(std::size_t _byteCount, const Hash256Bytes& _expected)
{
  Assert::IsTrue(HashOf(Sequence(_byteCount)) == _expected);
}

} // namespace

TEST_CLASS(Sha256Tests)
{
public:
  TEST_METHOD(Abc)
  {
    constexpr std::array<std::uint8_t, 3> ABC{'a', 'b', 'c'};
    constexpr Hash256Bytes EXPECTED = HexBytes<32>("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    Assert::IsTrue(HashOf(ABC) == EXPECTED);
  }

  TEST_METHOD(SizesWhereTheLastBlockChanges)
  {
    ExpectSequenceHash(0, HexBytes<32>("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    ExpectSequenceHash(1, HexBytes<32>("4bf5122f344554c53bde2ebb8cd2b7e3d1600ad631c385a5d7cce23c7785459a"));
    ExpectSequenceHash(55, HexBytes<32>("0e1fd909ef91754af38bceea27478ef6ca3427023f13bf590b34b205e5e1c0fb"));
    ExpectSequenceHash(56, HexBytes<32>("d914564b0890ba0507547d978021457d00970416582fcfae4746bd6f15e1dbbe"));
    ExpectSequenceHash(57, HexBytes<32>("9426554132d853a57ab49378df07702f566a61ce25ed5d17f035459883467f33"));
    ExpectSequenceHash(63, HexBytes<32>("cf0c1d27f3afc26f75784d0eb19c153f67106833b6e4d38ed5a02cf3826f7fab"));
    ExpectSequenceHash(64, HexBytes<32>("a70bbf04e9d6b13f21dae6ee3119e2fefb8bbad9c34a142738f09089ae07bdef"));
    ExpectSequenceHash(65, HexBytes<32>("f368e8174761b102b4175797f967faffa0783bc72d5d32513b5c5dd895d0ea57"));
    ExpectSequenceHash(119, HexBytes<32>("5c413bb5eb7ba9c71811382fea17a008dcbc6ea2ad9401698d552e201d148bb8"));
    ExpectSequenceHash(120, HexBytes<32>("06e55c382ffed163d9d1c9daf4eaf73a17fb299140d535c48f87b1c4b65f61c1"));
    ExpectSequenceHash(121, HexBytes<32>("954f734dadbb99da26c6a0ccefc4abcc940f62623dae4cb76a8e889acc008bff"));
    ExpectSequenceHash(128, HexBytes<32>("3a864621ed20a0943dee9a213f4b02c281d7efe598ab555e88d4d32961acd32f"));
    ExpectSequenceHash(1000, HexBytes<32>("67a8f5c74b034d617fec2807aa1d5591a50459cd923b577614ad725226c4b092"));
  }

  TEST_METHOD(AMessageInPiecesHasTheSameHash)
  {
    const std::vector<std::uint8_t> message = Sequence(300);
    const Hash256Bytes expected = HashOf(message);
    for (std::size_t pieceBytes = 1; pieceBytes <= message.size(); ++pieceBytes)
    {
      Crypto::Sha256 sha;
      for (std::size_t offset = 0; offset < message.size(); offset += pieceBytes)
      {
        sha.Update(std::span(message).subspan(offset, std::min(pieceBytes, message.size() - offset)));
      }
      Hash256Bytes hash{};
      sha.Finish(hash);
      Assert::IsTrue(hash == expected);
    }
  }

  TEST_METHOD(FinishStartsANewMessage)
  {
    const std::vector<std::uint8_t> message = Sequence(200);
    Crypto::Sha256 sha;
    sha.Update(message);
    Hash256Bytes first{};
    sha.Finish(first);
    sha.Update(message);
    Hash256Bytes second{};
    sha.Finish(second);
    Assert::IsTrue(first == second);
  }
};

} // namespace Neuron::CryptoTests
