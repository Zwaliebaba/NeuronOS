// Tests/CryptoTests/HkdfTests.cpp
//
// Known answers for HMAC and HKDF over BLAKE2b with a 64-byte result (AGENTS.md R15, ADR-038). RFC 2104 and RFC 5869
// publish answers for other hashes only, so these were produced by CPython's hmac and hashlib, and the HKDF ones also by
// pyca/cryptography. The key, salt and info of the HKDF answer are those of RFC 5869's first test case.
#include "pch.h"
#include "Crypto/Hkdf.h"
#include "Crypto/Blake2b.h"
#include "Crypto/SecretBytes.h"
#include "Tests/CryptoTests/TestBytes.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <new>
#include <span>
#include <utility>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

namespace
{

Bytes MacOf(std::span<const std::uint8_t> _key, std::span<const std::uint8_t> _message)
{
  std::array<std::uint8_t, Crypto::HMAC_BYTES> mac{};
  const std::array<std::span<const std::uint8_t>, 1> pieces{_message};
  Crypto::HmacBlake2b(_key, pieces, mac);
  return ToBytes(mac);
}

} // namespace

TEST_CLASS(HkdfTests)
{
public:
  TEST_METHOD(HmacWithAShortKey)
  {
    Assert::IsTrue(MacOf(CountingBytes<32>(0), BytesOfText("abc")) ==
                   BytesFromHex("af6aef48e9a5a5e6a63b9f4703f032b5e42905477afec4d14f45d2d85e43dd193e96ba6432d7f7be"
                                "1186083a09e71894f83dcf65fcf5a88b585529ef4928833d"));
  }

  TEST_METHOD(HmacWithAKeyLongerThanABlock)
  {
    Assert::IsTrue(MacOf(SequenceBytes(200), SequenceBytes(300)) ==
                   BytesFromHex("e1784bdbe86cb228c3e535c002dcba974524eea5095f1005773a0ee3539a36eb054c0b0b2fcef9bf"
                                "940f6769c596f4c769e32c95c891d3c6f315478e957df541"));
  }

  TEST_METHOD(HmacDoesNotSeeHowTheMessageIsDivided)
  {
    const Bytes key = SequenceBytes(32);
    const Bytes message = SequenceBytes(300);
    const Bytes whole = MacOf(key, message);
    for (std::size_t divideAt = 0; divideAt <= message.size(); ++divideAt)
    {
      const std::array<std::span<const std::uint8_t>, 2> pieces{std::span(message).first(divideAt), std::span(message).subspan(divideAt)};
      std::array<std::uint8_t, Crypto::HMAC_BYTES> mac{};
      Crypto::HmacBlake2b(key, pieces, mac);
      Assert::IsTrue(ToBytes(mac) == whole);
    }
  }

  TEST_METHOD(ExtractThenExpand)
  {
    const Bytes inputKey(22, static_cast<std::uint8_t>(0x0B));
    Crypto::SecretBytes<Crypto::HMAC_BYTES> key;
    Crypto::HkdfExtract(CountingBytes<13>(0), inputKey, key);
    Bytes output(150);
    Assert::IsTrue(Crypto::HkdfExpand(key.View(), CountingBytes<10>(0xF0), output));
    const Bytes expected = BytesFromHex("8815e1a85b5e90e6174323fdd180248887a7138af6dc5c8320fde21a60a078808267d6a41b6a938d7b30b3c3a7a0a"
                                        "ef45b64cf11b2d32e47f46eb5494fbf2a85f051c1a1181469c1d6698dc722beeb3a0c5f973b29f43c79a34a5c3035"
                                        "47a151c151228e70d1fe24a43f9420ef596154e06c438ca0b209bc2eb2d752a7309aa9e99a306d901607ee4a9f659"
                                        "ea0c3d2484acafc2c699f");
    Assert::IsTrue(output == expected);

    // A shorter result is the start of a longer one, wherever it ends.
    for (const std::size_t byteCount : {0u, 1u, 63u, 64u, 65u, 128u})
    {
      Bytes shorter(byteCount);
      Assert::IsTrue(Crypto::HkdfExpand(key.View(), CountingBytes<10>(0xF0), shorter));
      Assert::IsTrue(shorter == Bytes(expected.begin(), expected.begin() + static_cast<std::ptrdiff_t>(byteCount)));
    }
  }

  TEST_METHOD(ExtractWithoutASalt)
  {
    const Bytes inputKey(22, static_cast<std::uint8_t>(0x0B));
    Crypto::SecretBytes<Crypto::HMAC_BYTES> key;
    Crypto::HkdfExtract({}, inputKey, key);
    const Bytes expected = BytesFromHex("39db468c9289015fd163c86a299ef5a95942835aed7103a2b9f30cc796e2d0586fc284a0"
                                        "24c25fb18699c78e47273346fa35f076ac315e5906fe170ba1877c63");
    Assert::IsTrue(ToBytes(key.View()) == expected);
    // RFC 5869 section 2.2: no salt is a hash's length of zeros.
    Crypto::HkdfExtract(Bytes(Crypto::HMAC_BYTES), inputKey, key);
    Assert::IsTrue(ToBytes(key.View()) == expected);
  }

  TEST_METHOD(ExpandRefusesMoreThan255Blocks)
  {
    const Bytes key = SequenceBytes(64);
    Bytes most(Crypto::HKDF_MAX_OUTPUT_BYTES);
    Assert::IsTrue(Crypto::HkdfExpand(key, {}, most));
    Bytes tooMuch(Crypto::HKDF_MAX_OUTPUT_BYTES + 1, static_cast<std::uint8_t>(0xEE));
    Assert::IsFalse(Crypto::HkdfExpand(key, {}, tooMuch));
    Assert::IsTrue(tooMuch == Bytes(tooMuch.size(), static_cast<std::uint8_t>(0xEE)));
  }

  TEST_METHOD(AStreamOfPiecesGivesTheHashOfTheWhole)
  {
    // One byte at a time, and in pieces either side of a block, against the primitive whose answers are known.
    for (const std::size_t messageBytes : {0u, 1u, 127u, 128u, 129u, 256u, 257u, 700u})
    {
      const Bytes message = SequenceBytes(messageBytes);
      Bytes expected(64);
      Assert::IsTrue(Crypto::Blake2b(message, expected));
      for (const std::size_t pieceBytes : {1u, 127u, 128u, 129u, 300u})
      {
        Crypto::Blake2bStream stream;
        std::span<const std::uint8_t> rest = message;
        while (!rest.empty())
        {
          const std::size_t takenBytes = std::min(pieceBytes, rest.size());
          stream.Add(rest.first(takenBytes));
          rest = rest.subspan(takenBytes);
        }
        Bytes hash(64);
        stream.Finish(hash);
        Assert::IsTrue(hash == expected);
      }
    }
  }
};

TEST_CLASS(SecretBytesTests)
{
public:
  TEST_METHOD(MovingASecretWipesWhereItWas)
  {
    Crypto::SecretBytes<4> first;
    std::ranges::copy(CountingBytes<4>(1), first.Fill().begin());
    Crypto::SecretBytes<4> second(std::move(first));
    Assert::IsTrue(ToBytes(second.View()) == Bytes{1, 2, 3, 4});
    // Looking at what was moved from is the point of the test.
    Assert::IsTrue(ToBytes(first.View()) == Bytes(4)); // NOLINT(bugprone-use-after-move)
    Crypto::SecretBytes<4> third;
    third = std::move(second);
    Assert::IsTrue(ToBytes(third.View()) == Bytes{1, 2, 3, 4});
    Assert::IsTrue(ToBytes(second.View()) == Bytes(4)); // NOLINT(bugprone-use-after-move)
  }

  TEST_METHOD(ADestroyedSecretIsZero)
  {
    // The object lives in storage of the test's own, which is still there to look at when the object is gone.
    alignas(Crypto::SecretBytes<32>) std::array<std::uint8_t, sizeof(Crypto::SecretBytes<32>)> storage{};
    auto* const secret = new (storage.data()) Crypto::SecretBytes<32>();
    std::ranges::copy(CountingBytes<32>(1), secret->Fill().begin());
    Assert::IsTrue(ToBytes(storage) == ToBytes(CountingBytes<32>(1)));
    secret->~SecretBytes();
    Assert::IsTrue(ToBytes(storage) == Bytes(32));
  }
};

} // namespace Neuron::CryptoTests
