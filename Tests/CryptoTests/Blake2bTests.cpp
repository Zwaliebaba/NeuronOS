// Tests/CryptoTests/Blake2bTests.cpp
//
// Known answers for BLAKE2b (AGENTS.md R15, ADR-003). The first is RFC 7693's own, from its appendix A. The RFC
// publishes no other answer for a message without a key, so the rest were produced by CPython's hashlib, which is
// the BLAKE2 authors' implementation and shares nothing with the one under test. They cover the sizes where the
// block handling changes: empty, one byte, and one byte either side of one, two and eight blocks.
#include "pch.h"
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

std::uint8_t HexDigit(char _digit)
{
  if (_digit >= '0' && _digit <= '9')
  {
    return static_cast<std::uint8_t>(_digit - '0');
  }
  return static_cast<std::uint8_t>(_digit - 'a' + 10);
}

std::vector<std::uint8_t> FromHex(std::string_view _hex)
{
  std::vector<std::uint8_t> bytes;
  for (std::size_t index = 0; index + 1 < _hex.size(); index += 2)
  {
    bytes.push_back(static_cast<std::uint8_t>(HexDigit(_hex[index]) * 16 + HexDigit(_hex[index + 1])));
  }
  return bytes;
}

// The message the size tests hash: byte i is (i * 7 + 1) modulo 251.
std::vector<std::uint8_t> Sequence(std::size_t _byteCount)
{
  std::vector<std::uint8_t> bytes(_byteCount);
  for (std::size_t index = 0; index < _byteCount; ++index)
  {
    bytes[index] = static_cast<std::uint8_t>((index * 7 + 1) % 251);
  }
  return bytes;
}

std::vector<std::uint8_t> HashOf(std::span<const std::uint8_t> _message, std::size_t _hashBytes)
{
  std::vector<std::uint8_t> hash(_hashBytes);
  Assert::IsTrue(Crypto::Blake2b(_message, hash));
  return hash;
}

void ExpectSequenceHash(std::size_t _byteCount, std::string_view _expectedHex)
{
  const std::vector<std::uint8_t> message = Sequence(_byteCount);
  const Crypto::Hash256 hash = Crypto::Blake2b256(message);
  const std::vector<std::uint8_t> expected = FromHex(_expectedHex);
  Assert::IsTrue(std::vector<std::uint8_t>(hash.begin(), hash.end()) == expected);
}

constexpr std::array<std::uint8_t, 3> ABC{'a', 'b', 'c'};

} // namespace

TEST_CLASS(Blake2bTests)
{
public:
  TEST_METHOD(Rfc7693AppendixA)
  {
    const std::vector<std::uint8_t> expected = FromHex("ba80a53f981c4d0d6a2797b69f12f6e94c212f14685ac4b74b12bb6fdbffa2d1"
                                                       "7d87c5392aab792dc252d5de4533cc9518d38aa8dbf1925ab92386edd4009923");
    Assert::IsTrue(HashOf(ABC, 64) == expected);
  }

  TEST_METHOD(AbcWithA32ByteResult)
  {
    const std::vector<std::uint8_t> expected = FromHex("bddd813c634239723171ef3fee98579b94964e3bb1cb3e427262c8c068d52319");
    Assert::IsTrue(HashOf(ABC, 32) == expected);
    const Crypto::Hash256 hash = Crypto::Blake2b256(ABC);
    Assert::IsTrue(std::vector<std::uint8_t>(hash.begin(), hash.end()) == expected);
  }

  TEST_METHOD(TheEmptyMessage)
  {
    const std::vector<std::uint8_t> expected512 = FromHex("786a02f742015903c6c6fd852552d272912f4740e15847618a86e217f71f5419"
                                                          "d25e1031afee585313896444934eb04b903a685b1448b755d56f701afe9be2ce");
    Assert::IsTrue(HashOf({}, 64) == expected512);
    ExpectSequenceHash(0, "0e5751c026e543b2e8ab2eb06099daa1d1e5df47778f7787faab45cdf12fe3a8");
  }

  TEST_METHOD(ASizeIsADifferentFunctionNotAShorterResult)
  {
    Assert::IsTrue(HashOf(ABC, 1) == FromHex("6b"));
    Assert::IsTrue(HashOf(ABC, 20) == FromHex("384264f676f39536840523f284921cdc68b6846b"));
    Assert::IsTrue(HashOf(ABC, 48) == FromHex("6f56a82c8e7ef526dfe182eb5212f7db9df1317e57815dbda46083fc30f54ee6"
                                              "c66ba83be64b302d7cba6ce15bb556f4"));
  }

  TEST_METHOD(SizesAroundABlock)
  {
    ExpectSequenceHash(1, "ee155ace9c40292074cb6aff8c9ccdd273c81648ff1149ef36bcea6ebb8a3e25");
    ExpectSequenceHash(3, "e43d000b0a37d6fcddcd15640107181a908675e1820dd5ae307155ffff196ba5");
    ExpectSequenceHash(127, "022b6579ad32c4bec920f0694ec3ab23a3aabf12dcf6d83d4dced97a5d92d60c");
    ExpectSequenceHash(128, "c6a48bbc700a3830cdfad8ccc07e08211429b0a80bcfc99847ad167588826d29");
    ExpectSequenceHash(129, "f2032946df3ef790bac2efa93c414a426b13c2081dd3c0b705d48dbafd4a9e8b");
  }

  TEST_METHOD(SizesAroundTwoAndEightBlocks)
  {
    ExpectSequenceHash(255, "2f6b0e885e7f6a4c28c4c159bab655cfbe2b0e7f0823ce585b38e4bac958e2b0");
    ExpectSequenceHash(256, "ad0b7b7e383a42536b3456062000453998042d54e86427eca6ca43af82fa247f");
    ExpectSequenceHash(257, "d2488fe7b2bfad4cb7a28d68581eb3b7b11cdef7d4d321092d6c81a56e892d39");
    ExpectSequenceHash(1024, "1a67102743d95c7e516681432c136d040e4f6dbfc702e0f5bcdb936813378e73");
  }

  TEST_METHOD(AMillionBytes)
  {
    const std::vector<std::uint8_t> message(1000000, static_cast<std::uint8_t>('a'));
    const Crypto::Hash256 hash = Crypto::Blake2b256(message);
    Assert::IsTrue(std::vector<std::uint8_t>(hash.begin(), hash.end()) ==
                   FromHex("0741850f36cba4259628355d1073e24ddb9ca0e1bfac36fd39ae5dc2101e23a4"));
  }

  TEST_METHOD(OneChangedBitChangesTheHash)
  {
    std::vector<std::uint8_t> message = Sequence(200);
    const Crypto::Hash256 before = Crypto::Blake2b256(message);
    message[199] = static_cast<std::uint8_t>(message[199] ^ 0x01u);
    Assert::IsFalse(Crypto::Blake2b256(message) == before);
    message[199] = static_cast<std::uint8_t>(message[199] ^ 0x01u);
    message[0] = static_cast<std::uint8_t>(message[0] ^ 0x80u);
    Assert::IsFalse(Crypto::Blake2b256(message) == before);
    message[0] = static_cast<std::uint8_t>(message[0] ^ 0x80u);
    Assert::IsTrue(Crypto::Blake2b256(message) == before);
  }

  TEST_METHOD(ATrailingZeroByteChangesTheHash)
  {
    // The last block is filled up with zeros, so only the length tells these two apart.
    std::vector<std::uint8_t> message = Sequence(100);
    const Crypto::Hash256 shorter = Crypto::Blake2b256(message);
    message.push_back(0);
    Assert::IsFalse(Crypto::Blake2b256(message) == shorter);
  }

  TEST_METHOD(AMessageInTwoPartsHashesAsOneWhereverItIsDivided)
  {
    // The sizes where the handling of blocks changes, divided at every place there is: so the first part ends
    // inside a block, on the edge of one, and several blocks in, and either part is empty.
    for (const std::size_t byteCount : {std::size_t{0}, std::size_t{1}, std::size_t{3}, std::size_t{127}, std::size_t{128},
                                        std::size_t{129}, std::size_t{255}, std::size_t{256}, std::size_t{257}, std::size_t{400}})
    {
      const std::vector<std::uint8_t> message = Sequence(byteCount);
      const std::span<const std::uint8_t> whole(message);
      for (const std::size_t hashBytes : {std::size_t{1}, std::size_t{32}, std::size_t{64}})
      {
        const std::vector<std::uint8_t> expected = HashOf(whole, hashBytes);
        for (std::size_t firstBytes = 0; firstBytes <= byteCount; ++firstBytes)
        {
          std::vector<std::uint8_t> hash(hashBytes);
          Assert::IsTrue(Crypto::Blake2b(whole.first(firstBytes), whole.subspan(firstBytes), hash));
          Assert::IsTrue(hash == expected);
        }
      }
    }
  }

  TEST_METHOD(TwoPartsThatDoNotLieTogetherHashAsOne)
  {
    // Each part in storage of its own, with nothing shared and nothing in between.
    const std::vector<std::uint8_t> message = Sequence(300);
    const std::vector<std::uint8_t> first(message.begin(), message.begin() + 4);
    const std::vector<std::uint8_t> second(message.begin() + 4, message.end());
    Crypto::Hash256 hash{};
    Assert::IsTrue(Crypto::Blake2b(first, second, hash));
    Assert::IsTrue(hash == Crypto::Blake2b256(message));
    // The order of the parts is the order of the message.
    Assert::IsTrue(Crypto::Blake2b(second, first, hash));
    Assert::IsFalse(hash == Crypto::Blake2b256(message));
  }

  TEST_METHOD(RefusesAResultSizeItDoesNotHave)
  {
    std::array<std::uint8_t, 65> tooLarge{};
    tooLarge.fill(0xEE);
    Assert::IsFalse(Crypto::Blake2b(ABC, tooLarge));
    Assert::IsFalse(Crypto::Blake2b(ABC, std::span<std::uint8_t>{}));
    Assert::IsFalse(Crypto::Blake2b(ABC, ABC, tooLarge));
    Assert::IsFalse(Crypto::Blake2b(ABC, ABC, std::span<std::uint8_t>{}));
    for (const std::uint8_t byte : tooLarge)
    {
      Assert::IsTrue(byte == 0xEE);
    }
  }

  TEST_METHOD(WritesOnlyTheResult)
  {
    std::array<std::uint8_t, 34> guarded{};
    guarded.fill(0xEE);
    Assert::IsTrue(Crypto::Blake2b(ABC, std::span<std::uint8_t>(guarded).subspan(1, 32)));
    Assert::IsTrue(guarded[0] == 0xEE);
    Assert::IsTrue(guarded[33] == 0xEE);
    Assert::IsTrue(guarded[1] == 0xBD);
    Assert::IsTrue(guarded[32] == 0x19);
  }
};

} // namespace Neuron::CryptoTests
