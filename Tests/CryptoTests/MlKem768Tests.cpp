// Tests/CryptoTests/MlKem768Tests.cpp
//
// Known answers for ML-KEM-768 (AGENTS.md R15, ADR-039). They are NIST's own, from its server for validating
// implementations (usnistgov/ACVP-Server, ML-KEM-keyGen-FIPS203 case 26 and ML-KEM-encapDecap-FIPS203 case 26), and those
// of Project Wycheproof that aim at a known mistake (VectorLicenses.md). The generated key has more than a thousand
// bytes, so what is written here is its SHA3-256.
#include "pch.h"
#include "Crypto/MlKem768.h"
#include "Crypto/Keccak.h"
#include "Tests/CryptoTests/HexBytes.h"
#include "Tests/CryptoTests/TestBytes.h"
#include "Tests/CryptoTests/MlKem768Vectors.h"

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

using PublicKey = std::array<std::uint8_t, Crypto::MLKEM768_PUBLIC_KEY_BYTES>;
using Ciphertext = std::array<std::uint8_t, Crypto::MLKEM768_CIPHERTEXT_BYTES>;
using Shared = std::array<std::uint8_t, Crypto::MLKEM768_SHARED_BYTES>;

std::array<std::uint8_t, 32> Digest(std::span<const std::uint8_t> _bytes)
{
  std::array<std::uint8_t, 32> digest{};
  Crypto::Keccak hash(Crypto::KeccakFunction::Sha3With256Bits);
  hash.Add(_bytes);
  hash.Squeeze(digest);
  return digest;
}

PublicKey CopyOfPublicKey(const Crypto::MlKem768PrivateKey& _key)
{
  PublicKey publicKey{};
  std::ranges::copy(_key.PublicKey(), publicKey.begin());
  return publicKey;
}

void CheckEncapsulation(const EncapsulationCase& _case)
{
  PublicKey publicKey{};
  std::array<std::uint8_t, Crypto::MLKEM768_RANDOM_BYTES> random{};
  std::ranges::copy(BytesFromHex(_case.publicKey), publicKey.begin());
  std::ranges::copy(BytesFromHex(_case.random), random.begin());
  Ciphertext ciphertext{};
  Shared shared{};
  Assert::IsTrue(Crypto::MlKem768Encapsulate(publicKey, random, ciphertext, shared) == _case.isValid);
  if (_case.isValid)
  {
    Assert::IsTrue(ToBytes(ciphertext) == BytesFromHex(_case.ciphertext));
    Assert::IsTrue(ToBytes(shared) == BytesFromHex(_case.shared));
  }
}

} // namespace

TEST_CLASS(MlKem768Tests)
{
public:
  TEST_METHOD(NistKeyGeneration)
  {
    const Crypto::MlKem768PrivateKey key(
      HexBytes<64>("662f991d44c84d2580dd89393968ec2ddd33b905195c3596ec5293cd714f78cbc843f5583d31b7593c28859da3a127764d124352b6a7cc"
                   "5b87d74ffc22894e05"));
    Assert::IsTrue(Digest(key.PublicKey()) == HexBytes<32>("fc9cb40f71a8c3d42287012fa224bba234ce4ca619b72a9a5641e610ebb871e5"));
  }

  TEST_METHOD(EncapsulationsOfNistAndWycheproof)
  {
    CheckEncapsulation(NIST_ENCAPSULATION[0]);
    for (const EncapsulationCase& item : WYCHEPROOF_ENCAPSULATION)
    {
      CheckEncapsulation(item);
    }
  }

  TEST_METHOD(DecapsulationsOfWycheproof)
  {
    for (const DecapsulationCase& item : WYCHEPROOF_DECAPSULATION)
    {
      std::array<std::uint8_t, Crypto::MLKEM768_SEED_BYTES> seed{};
      Ciphertext ciphertext{};
      std::ranges::copy(BytesFromHex(item.seed), seed.begin());
      std::ranges::copy(BytesFromHex(item.ciphertext), ciphertext.begin());
      Shared shared{};
      Crypto::MlKem768PrivateKey(seed).Decapsulate(ciphertext, shared);
      Assert::IsTrue(ToBytes(shared) == BytesFromHex(item.shared));
    }
  }

  TEST_METHOD(BothEndsGetTheSameSecret)
  {
    for (std::uint8_t first = 0; first < 100; ++first)
    {
      const Crypto::MlKem768PrivateKey key(CountingBytes<64>(first));
      Ciphertext ciphertext{};
      Shared shared{};
      Shared opened{};
      Assert::IsTrue(
        Crypto::MlKem768Encapsulate(key.PublicKey(), CountingBytes<32>(static_cast<std::uint8_t>(first + 7)), ciphertext, shared));
      key.Decapsulate(ciphertext, opened);
      Assert::IsTrue(opened == shared);
    }
  }

  TEST_METHOD(EveryPartOfACiphertextCounts)
  {
    const Crypto::MlKem768PrivateKey key(CountingBytes<64>(1));
    Ciphertext ciphertext{};
    Shared shared{};
    Assert::IsTrue(Crypto::MlKem768Encapsulate(key.PublicKey(), CountingBytes<32>(3), ciphertext, shared));
    // One bit in each byte in turn.
    for (std::size_t index = 0; index < ciphertext.size(); ++index)
    {
      Ciphertext changed = ciphertext;
      changed[index] = static_cast<std::uint8_t>(changed[index] ^ (1u << (index % 8)));
      Shared rejected{};
      key.Decapsulate(changed, rejected);
      Assert::IsFalse(rejected == shared);
      // The same wrong ciphertext gives the same wrong secret, so an answer tells nobody that it was rejected.
      Shared again{};
      key.Decapsulate(changed, again);
      Assert::IsTrue(again == rejected);
    }
  }

  TEST_METHOD(AnotherKeyGetsAnotherSecret)
  {
    const Crypto::MlKem768PrivateKey key(CountingBytes<64>(1));
    const Crypto::MlKem768PrivateKey otherKey(CountingBytes<64>(2));
    Ciphertext ciphertext{};
    Shared shared{};
    Assert::IsTrue(Crypto::MlKem768Encapsulate(key.PublicKey(), CountingBytes<32>(3), ciphertext, shared));
    Shared opened{};
    otherKey.Decapsulate(ciphertext, opened);
    Assert::IsFalse(opened == shared);
  }

  TEST_METHOD(APublicKeyWithANumberAtTheModulusIsRefused)
  {
    const Crypto::MlKem768PrivateKey key(CountingBytes<64>(1));
    // The first and the last of the 768 numbers of twelve bits, set to 3329 and to 3328.
    for (const std::size_t offset : {std::size_t{0}, std::size_t{1149}})
    {
      PublicKey publicKey = CopyOfPublicKey(key);
      const bool isFirst = offset == 0;
      if (isFirst)
      {
        publicKey[offset] = 0x01;
        publicKey[offset + 1] = static_cast<std::uint8_t>((publicKey[offset + 1] & 0xF0u) | 0x0Du);
      }
      else
      {
        publicKey[offset + 1] = static_cast<std::uint8_t>((publicKey[offset + 1] & 0x0Fu) | 0x10u);
        publicKey[offset + 2] = 0xD0;
      }
      Ciphertext ciphertext{};
      Shared shared{};
      Assert::IsFalse(Crypto::MlKem768Encapsulate(publicKey, CountingBytes<32>(3), ciphertext, shared));
      Assert::IsTrue(ciphertext == Ciphertext{});
      const std::size_t lowByte = isFirst ? offset : offset + 1;
      publicKey[lowByte] = static_cast<std::uint8_t>(publicKey[lowByte] - (isFirst ? 0x01u : 0x10u));
      Assert::IsTrue(Crypto::MlKem768Encapsulate(publicKey, CountingBytes<32>(3), ciphertext, shared));
    }
  }
};

} // namespace Neuron::CryptoTests
