// Tests/CryptoTests/X25519Tests.cpp
//
// Known answers for X25519 (AGENTS.md R15, ADR-039): RFC 7748's own, from sections 5.2 and 6.1, and Project
// Wycheproof's (VectorLicenses.md).
#include "pch.h"
#include "Crypto/X25519.h"
#include "Tests/CryptoTests/HexBytes.h"
#include "Tests/CryptoTests/TestBytes.h"
#include "Tests/CryptoTests/WycheproofX25519.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

namespace
{

using Key = std::array<std::uint8_t, Crypto::X25519_KEY_BYTES>;

Key SharedOf(const Key& _privateKey, const Key& _publicKey)
{
  Key shared{};
  Assert::IsTrue(Crypto::X25519(_privateKey, _publicKey, shared));
  return shared;
}

} // namespace

TEST_CLASS(X25519Tests)
{
public:
  TEST_METHOD(Rfc7748Section52)
  {
    Assert::IsTrue(SharedOf(HexBytes<32>("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4"),
                            HexBytes<32>("e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c")) ==
                   HexBytes<32>("c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552"));
    // The top bit of this public key is set, and is ignored.
    Assert::IsTrue(SharedOf(HexBytes<32>("4b66e9d4d1b4673c5ad22691957d6af5c11b6421e0ea01d42ca4169e7918ba0d"),
                            HexBytes<32>("e5210f12786811d3f4b7959d0538ae2c31dbe7106fc03c3efc4cd549c715a493")) ==
                   HexBytes<32>("95cbde9476e8907d7aade45cb4b873f88b595a68799fa152e6f8f7647aac7957"));
  }

  TEST_METHOD(Rfc7748Section52Iterated)
  {
    Key k{9};
    Key u{9};
    for (int step = 0; step < 1000; ++step)
    {
      const Key next = SharedOf(k, u);
      u = k;
      k = next;
      if (step == 0)
      {
        Assert::IsTrue(k == HexBytes<32>("422c8e7a6227d7bca1350b3e2bb7279f7897b87bb6854b783c60e80311ae3079"));
      }
    }
    Assert::IsTrue(k == HexBytes<32>("684cf59ba83309552800ef566f2f4d3c1c3887c49360e3875f2eb94d99532c51"));
  }

  TEST_METHOD(Rfc7748Section61)
  {
    constexpr Key ALICE_PRIVATE = HexBytes<32>("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a");
    constexpr Key BOB_PRIVATE = HexBytes<32>("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb");
    constexpr Key SHARED = HexBytes<32>("4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742");
    Key alicePublic{};
    Key bobPublic{};
    Crypto::X25519PublicKey(ALICE_PRIVATE, alicePublic);
    Crypto::X25519PublicKey(BOB_PRIVATE, bobPublic);
    Assert::IsTrue(alicePublic == HexBytes<32>("8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a"));
    Assert::IsTrue(bobPublic == HexBytes<32>("de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f"));
    Assert::IsTrue(SharedOf(ALICE_PRIVATE, bobPublic) == SHARED);
    Assert::IsTrue(SharedOf(BOB_PRIVATE, alicePublic) == SHARED);
  }

  TEST_METHOD(EveryCaseOfWycheproof)
  {
    for (const WycheproofX25519Case& item : WYCHEPROOF_X25519)
    {
      Key privateKey{};
      Key publicKey{};
      Key expected{};
      std::ranges::copy(BytesFromHex(item.privateKey), privateKey.begin());
      std::ranges::copy(BytesFromHex(item.publicKey), publicKey.begin());
      std::ranges::copy(BytesFromHex(item.shared), expected.begin());
      const std::wstring place = L"case " + std::to_wstring(item.number);
      Key shared{};
      Assert::IsTrue(Crypto::X25519(privateKey, publicKey, shared) == (expected != Key{}), place.c_str());
      Assert::IsTrue(shared == expected, place.c_str());
    }
  }

  TEST_METHOD(APointOfSmallOrderIsReported)
  {
    // Zero, one, and the field's modulus and one more, which are zero and one again.
    for (const Key& point : {Key{}, Key{1}, HexBytes<32>("edffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f"),
                             HexBytes<32>("eeffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f")})
    {
      Key shared{};
      Assert::IsFalse(Crypto::X25519(CountingBytes<32>(1), point, shared));
      Assert::IsTrue(shared == Key{});
    }
  }
};

} // namespace Neuron::CryptoTests
