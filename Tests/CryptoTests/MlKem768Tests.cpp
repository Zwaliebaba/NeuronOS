// Tests/CryptoTests/MlKem768Tests.cpp
//
// Known answers for ML-KEM-768 (AGENTS.md R15, ADR-039). They are NIST's own, from its server for validating
// implementations (usnistgov/ACVP-Server, ML-KEM-keyGen-FIPS203 case 26 and ML-KEM-encapDecap-FIPS203 case 26). A key
// and a ciphertext have more than a thousand bytes, so what is written here is the SHA3-256 of each. ACCUMULATED is the
// answer Go's crypto/mlkem holds itself to for its short run.
#include "pch.h"
#include "Crypto/MlKem768.h"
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

  TEST_METHOD(AccumulatedRun)
  {
    // A hundred keys, each with an honest ciphertext and a random one, all from one stream of SHAKE128.
    constexpr std::array<std::uint8_t, 32> ACCUMULATED = HexBytes<32>("1114b1b6699ed191734fa339376afa7e285c9e6acf6ff0177d346696ce564415");
    Crypto::Keccak random(Crypto::KeccakFunction::Shake128);
    Crypto::Keccak accumulated(Crypto::KeccakFunction::Shake128);
    for (int step = 0; step < 100; ++step)
    {
      std::array<std::uint8_t, Crypto::MLKEM768_SEED_BYTES> seed{};
      std::array<std::uint8_t, Crypto::MLKEM768_RANDOM_BYTES> message{};
      Ciphertext randomCiphertext{};
      random.Squeeze(seed);
      random.Squeeze(message);
      random.Squeeze(randomCiphertext);

      const Crypto::MlKem768PrivateKey key(seed);
      Ciphertext ciphertext{};
      Shared shared{};
      Shared opened{};
      Assert::IsTrue(Crypto::MlKem768Encapsulate(key.PublicKey(), message, ciphertext, shared));
      key.Decapsulate(ciphertext, opened);
      Assert::IsTrue(opened == shared);
      accumulated.Add(key.PublicKey());
      accumulated.Add(ciphertext);
      accumulated.Add(shared);
      key.Decapsulate(randomCiphertext, opened);
      accumulated.Add(opened);
    }
    std::array<std::uint8_t, 32> digest{};
    accumulated.Squeeze(digest);
    Assert::IsTrue(digest == ACCUMULATED);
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
