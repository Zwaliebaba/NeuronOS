// Tests/CryptoTests/Sha512Tests.cpp
//
// Known answers for SHA-512 (AGENTS.md R15, ADR-030). The answer for "abc" is the message of RFC 8032's test
// SHA(abc), in its section 7.1 (VectorLicenses.md). The rest were produced by CPython's hashlib, which is OpenSSL's implementation and
// shares nothing with the one under test. They cover the sizes where the last block changes: the length no longer fits
// behind the message from 112 bytes on.
#include "pch.h"
#include "Crypto/Sha512.h"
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

using Hash512 = std::array<std::uint8_t, Crypto::SHA512_HASH_BYTES>;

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

Hash512 HashOf(std::span<const std::uint8_t> _message)
{
  Crypto::Sha512 sha;
  sha.Update(_message);
  Hash512 hash{};
  sha.Finish(hash);
  return hash;
}

void ExpectSequenceHash(std::size_t _byteCount, const Hash512& _expected)
{
  Assert::IsTrue(HashOf(Sequence(_byteCount)) == _expected);
}

} // namespace

TEST_CLASS(Sha512Tests)
{
public:
  TEST_METHOD(Abc)
  {
    constexpr std::array<std::uint8_t, 3> ABC{'a', 'b', 'c'};
    constexpr Hash512 EXPECTED = HexBytes<64>("ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
                                              "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f");
    Assert::IsTrue(HashOf(ABC) == EXPECTED);
  }

  TEST_METHOD(SizesWhereTheLastBlockChanges)
  {
    ExpectSequenceHash(0, HexBytes<64>("cf83e1357eefb8bdf1542850d66d8007d620e4050b5715dc83f4a921d36ce9ce"
                                       "47d0d13c5d85f2b0ff8318d2877eec2f63b931bd47417a81a538327af927da3e"));
    ExpectSequenceHash(1, HexBytes<64>("7b54b66836c1fbdd13d2441d9e1434dc62ca677fb68f5fe66a464baadecdbd00"
                                       "576f8d6b5ac3bcc80844b7d50b1cc6603444bbe7cfcf8fc0aa1ee3c636d9e339"));
    ExpectSequenceHash(111, HexBytes<64>("aa0420626a0be42404f2ef55892889e936104d57c4b8a1de170e10677867cb80"
                                         "2cfc21e20822fa33e98204428a5ccb15351ead1ee4feebf964186df9720dcf40"));
    ExpectSequenceHash(112, HexBytes<64>("c1bd29dcad93d55ce774f13afa6e3e418f8203578db4fb69a46f459178185a24"
                                         "f9630696486d32dc6e1e0385a16b7d8ced9f43c8f5bc6c0b57ebfb0d0c94bfea"));
    ExpectSequenceHash(113, HexBytes<64>("48328b1f95556c9834456160cde4a32128241bc7de71bc32a60cc24bd6a574f6"
                                         "7daa48901dda02143c498b39bbb61ef092b664349d26a4166dd591b854645c35"));
    ExpectSequenceHash(127, HexBytes<64>("4e9f621beb8ecb4b9ea17b7377d6ddd80d342ea5925486449aade100b13cff45"
                                         "6840bf6d9d7add807aff4ff2fef14d8ef920df9a3df80331da5e42449d7a6a7d"));
    ExpectSequenceHash(128, HexBytes<64>("e8227ea8491cd687cc01aacf5608754bf17a079a767c6c5194754d333b1ed53d"
                                         "7a7add8a6f0220badfc216883646045e78f75912138ea8861d61be3c8c6946fc"));
    ExpectSequenceHash(129, HexBytes<64>("fdc9ba95b64e766f6242dcb73688c67d166f2c05717269801405ad35d0958366"
                                         "54a178ced70a2f55d2bd6163be2b52e70814b13a10dc3370529ea788bf976d92"));
    ExpectSequenceHash(239, HexBytes<64>("2eb11b56d38b17d0f47dc0c9efff3604eaa522e6e3a0c82e04987d1f61be41be"
                                         "f3d4e01861cbc4adf694231c4e444d66f4461253c137ba0254103b2fa8719cba"));
    ExpectSequenceHash(240, HexBytes<64>("5e14ace309d80a38054f6d14b7011e43f0c8d4459e575450e0b5346cb5cbf9c3"
                                         "8832901fdba96d3408c4c18ba76ebdea716fb2fb86c3741ad7f63f5bc62cd4d9"));
    ExpectSequenceHash(241, HexBytes<64>("5992d8b368b7647086274afea65f53329d97541bf5a2fe9c6998b77ca49af853"
                                         "80f6e23593c9ffea08d8a2324179afbfe07f29349e36a96d3cc9668962da6358"));
    ExpectSequenceHash(256, HexBytes<64>("e19b4fd66c37f80f1ea112b22fe851863d3b681e67b3b1c56eb83f4ae630f602"
                                         "f9a3d4f849f617af7e117b1d24aba4b06bfe98e8fc8ae85ccfaeb72a8ba86d26"));
    ExpectSequenceHash(1000, HexBytes<64>("1e88d9649404544d17e30cad169fab7278f466fbd5f023318dd73512cec32644"
                                          "f1a27fbf4c15019564fcf8730e4842295b7fe95e9933275db8b6f909f79d110e"));
  }

  TEST_METHOD(AMessageInPiecesHasTheSameHash)
  {
    const std::vector<std::uint8_t> message = Sequence(300);
    const Hash512 expected = HashOf(message);
    for (std::size_t pieceBytes = 1; pieceBytes <= message.size(); ++pieceBytes)
    {
      Crypto::Sha512 sha;
      for (std::size_t offset = 0; offset < message.size(); offset += pieceBytes)
      {
        sha.Update(std::span(message).subspan(offset, std::min(pieceBytes, message.size() - offset)));
      }
      Hash512 hash{};
      sha.Finish(hash);
      Assert::IsTrue(hash == expected);
    }
  }

  TEST_METHOD(FinishStartsANewMessage)
  {
    const std::vector<std::uint8_t> message = Sequence(200);
    Crypto::Sha512 sha;
    sha.Update(message);
    Hash512 first{};
    sha.Finish(first);
    sha.Update(message);
    Hash512 second{};
    sha.Finish(second);
    Assert::IsTrue(first == second);
  }
};

} // namespace Neuron::CryptoTests
