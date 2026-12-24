// Tests/CryptoTests/PlatformComparisonTests.cpp
//
// Ours against Windows's own, on inputs that are new in every run (ADR-100). A published answer shows that a case is
// right; this looks for the case nobody published. What Windows lacks is listed in the ADR.
#include "pch.h"
#include "Crypto/ChaCha20.h"
#include "Crypto/ChaCha20Poly1305.h"
#include "Crypto/EcdsaP256.h"
#include "Crypto/Ed25519.h"
#include "Crypto/FieldElement25519.h"
#include "Crypto/Keccak.h"
#include "Crypto/MlKem768.h"
#include "Crypto/P256Agreement.h"
#include "Crypto/Sha256.h"
#include "Crypto/Sha512.h"
#include "Crypto/X25519.h"
#include "Crypto/XWing.h"
#include "Tests/CryptoTests/PlatformCrypto.h"
#include "Tests/CryptoTests/RandomInputs.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <string_view>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

namespace
{

constexpr int FAST_ROUND_COUNT = 300;
constexpr int SLOW_ROUND_COUNT = 40;
// Several blocks of every hash here, so that the ends of a block are met from both sides.
constexpr std::size_t MESSAGE_BYTES_MAX = 700;

std::uint32_t ReadWord(std::span<const std::uint8_t> _bytes, std::size_t _index)
{
  std::uint32_t word = 0;
  for (std::size_t byte = 0; byte < 4; ++byte)
  {
    word |= std::uint32_t{_bytes[_index * 4 + byte]} << (8 * byte);
  }
  return word;
}

template <typename Hash, std::size_t HashBytes> void CompareSha2(PlatformHash _theirs)
{
  RandomInputs inputs;
  for (int round = 0; round < FAST_ROUND_COUNT; ++round)
  {
    const Bytes message = inputs.Draw(inputs.Below(MESSAGE_BYTES_MAX));
    const std::size_t split = inputs.Below(message.size() + 1);
    Hash hash;
    hash.Update(std::span(message).first(split));
    hash.Update(std::span(message).subspan(split));
    std::array<std::uint8_t, HashBytes> result{};
    hash.Finish(result);
    Assert::IsTrue(ToBytes(result) == HashOnPlatform(_theirs, message, result.size()), inputs.Describe(L"another hash").c_str());
  }
}

void CompareKeccak(Crypto::KeccakFunction _ours, PlatformHash _theirs, std::size_t _hashBytes)
{
  RandomInputs inputs;
  for (int round = 0; round < FAST_ROUND_COUNT; ++round)
  {
    const Bytes message = inputs.Draw(inputs.Below(MESSAGE_BYTES_MAX));
    const std::size_t outputBytes = _hashBytes != 0 ? _hashBytes : 1 + inputs.Below(MESSAGE_BYTES_MAX);
    const std::size_t messageSplit = inputs.Below(message.size() + 1);
    const std::size_t outputSplit = inputs.Below(outputBytes + 1);
    Crypto::Keccak hash(_ours);
    hash.Add(std::span(message).first(messageSplit));
    hash.Add(std::span(message).subspan(messageSplit));
    Bytes output(outputBytes);
    hash.Squeeze(std::span(output).first(outputSplit));
    hash.Squeeze(std::span(output).subspan(outputSplit));
    Assert::IsTrue(output == HashOnPlatform(_theirs, message, outputBytes), inputs.Describe(L"another hash").c_str());
  }
}

// HChaCha20 is ChaCha20's rounds without the addition at the end, and the first four bytes of its input stand where
// ChaCha20 has its block number. So for a small number there, a block of the platform's key stream gives it, once the
// addition is taken back.
std::array<std::uint8_t, 32> HChaCha20OnPlatform(std::span<const std::uint8_t, 32> _key, std::span<const std::uint8_t, 16> _input)
{
  const std::uint32_t blockNumber = ReadWord(_input, 0);
  const Bytes stream = SealOnPlatform(_key, _input.last<12>(), {}, Bytes(blockNumber * Crypto::CHACHA20_BLOCK_BYTES));
  const std::span<const std::uint8_t> block = std::span(stream).subspan((blockNumber - 1) * Crypto::CHACHA20_BLOCK_BYTES);
  constexpr std::array<std::uint32_t, 4> CONSTANTS{0x61707865, 0x3320646e, 0x79622d32, 0x6b206574};
  std::array<std::uint8_t, 32> result{};
  for (std::size_t index = 0; index < 8; ++index)
  {
    const std::uint32_t word =
      index < 4 ? ReadWord(block, index) - CONSTANTS[index] : ReadWord(block, 8 + index) - ReadWord(_input, index - 4);
    for (std::size_t byte = 0; byte < 4; ++byte)
    {
      result[index * 4 + byte] = static_cast<std::uint8_t>((word >> (8 * byte)) & 0xFFu);
    }
  }
  return result;
}

// draft-connolly-cfrg-xwing-kem's decapsulation, made of the platform's parts.
Bytes XWingDecapsulateOnPlatform(std::span<const std::uint8_t> _seed, std::span<const std::uint8_t> _ciphertext)
{
  const Bytes expanded = HashOnPlatform(PlatformHash::Shake256, _seed, 96);
  CurveKey privateKeyX{};
  CurveKey ciphertextX{};
  std::ranges::copy(std::span(expanded).last<32>(), privateKeyX.begin());
  std::ranges::copy(_ciphertext.last<32>(), ciphertextX.begin());
  Bytes hashed = MlKemDecapsulateOnPlatform(std::span(expanded).first(64), _ciphertext.first(Crypto::MLKEM768_CIPHERTEXT_BYTES));
  const auto append = [&hashed](const auto& _part) { hashed.insert(hashed.end(), _part.begin(), _part.end()); };
  append(X25519OnPlatform(privateKeyX, ciphertextX));
  append(ciphertextX);
  append(X25519PublicKeyOnPlatform(privateKeyX));
  append(std::string_view("\\.//^\\"));
  return HashOnPlatform(PlatformHash::Sha3With256Bits, hashed, 32);
}

} // namespace

TEST_CLASS(PlatformComparisonTests)
{
public:
  TEST_METHOD(Sha256AndSha512)
  {
    CompareSha2<Crypto::Sha256, Crypto::SHA256_HASH_BYTES>(PlatformHash::Sha256);
    CompareSha2<Crypto::Sha512, Crypto::SHA512_HASH_BYTES>(PlatformHash::Sha512);
  }

  TEST_METHOD(Sha3AndShake)
  {
    CompareKeccak(Crypto::KeccakFunction::Sha3With256Bits, PlatformHash::Sha3With256Bits, 32);
    CompareKeccak(Crypto::KeccakFunction::Sha3With512Bits, PlatformHash::Sha3With512Bits, 64);
    CompareKeccak(Crypto::KeccakFunction::Shake128, PlatformHash::Shake128, 0);
    CompareKeccak(Crypto::KeccakFunction::Shake256, PlatformHash::Shake256, 0);
  }

  TEST_METHOD(ChaCha20Poly1305)
  {
    RandomInputs inputs;
    for (int round = 0; round < FAST_ROUND_COUNT; ++round)
    {
      const auto key = inputs.DrawArray<Crypto::AEAD_KEY_BYTES>();
      const auto nonce = inputs.DrawArray<Crypto::AEAD_NONCE_BYTES>();
      const Bytes associated = inputs.Draw(inputs.Below(100));
      const Bytes plaintext = inputs.Draw(inputs.Below(MESSAGE_BYTES_MAX));
      Bytes sealed(plaintext.size() + Crypto::AEAD_TAG_BYTES);
      Assert::IsTrue(Crypto::AeadSeal(key, nonce, associated, plaintext, sealed));
      Assert::IsTrue(sealed == SealOnPlatform(key, nonce, associated, plaintext), inputs.Describe(L"sealed differently").c_str());

      // One bit changed anywhere, and both refuse.
      Bytes changed = sealed;
      changed[inputs.Below(changed.size())] ^= static_cast<std::uint8_t>(1u << inputs.Below(8));
      Bytes opened(plaintext.size());
      Assert::IsFalse(Crypto::AeadOpen(key, nonce, associated, changed, opened), inputs.Describe(L"a changed message opened").c_str());
      Assert::IsFalse(OpenOnPlatform(key, nonce, associated, changed).has_value());
      Assert::IsTrue(OpenOnPlatform(key, nonce, associated, sealed) == plaintext);
    }
  }

  TEST_METHOD(XChaCha20)
  {
    RandomInputs inputs;
    for (int round = 0; round < FAST_ROUND_COUNT; ++round)
    {
      const auto key = inputs.DrawArray<Crypto::CHACHA20_KEY_BYTES>();
      auto nonce = inputs.DrawArray<Crypto::XCHACHA20_NONCE_BYTES>();
      nonce[0] = static_cast<std::uint8_t>(1 + inputs.Below(4));
      nonce[1] = nonce[2] = nonce[3] = 0;
      const auto subkey = HChaCha20OnPlatform(key, std::span(nonce).first<16>());
      std::array<std::uint8_t, Crypto::CHACHA20_KEY_BYTES> ours{};
      Crypto::HChaCha20(key, std::span(nonce).first<16>(), ours);
      Assert::IsTrue(ours == subkey, inputs.Describe(L"another subkey").c_str());

      std::array<std::uint8_t, Crypto::CHACHA20_NONCE_BYTES> innerNonce{};
      std::ranges::copy(std::span(nonce).last<8>(), innerNonce.begin() + 4);
      const Bytes plaintext = inputs.Draw(inputs.Below(MESSAGE_BYTES_MAX));
      Bytes ciphertext(plaintext.size());
      Assert::IsTrue(Crypto::XChaCha20Xor(key, nonce, 1, plaintext, ciphertext));
      Bytes theirs = SealOnPlatform(subkey, innerNonce, {}, plaintext);
      theirs.resize(plaintext.size());
      Assert::IsTrue(ciphertext == theirs, inputs.Describe(L"another ciphertext").c_str());
    }
  }

  TEST_METHOD(X25519)
  {
    RandomInputs inputs;
    for (int round = 0; round < SLOW_ROUND_COUNT; ++round)
    {
      const CurveKey mine = inputs.DrawArray<32>();
      const CurveKey peer = inputs.DrawArray<32>();
      CurveKey myPublicKey{};
      CurveKey peerPublicKey{};
      Crypto::X25519PublicKey(mine, myPublicKey);
      Crypto::X25519PublicKey(peer, peerPublicKey);
      Assert::IsTrue(myPublicKey == X25519PublicKeyOnPlatform(mine), inputs.Describe(L"another public key").c_str());
      CurveKey shared{};
      Assert::IsTrue(Crypto::X25519(mine, peerPublicKey, shared));
      Assert::IsTrue(shared == X25519OnPlatform(mine, peerPublicKey), inputs.Describe(L"another secret").c_str());
    }
  }

  // Windows has no Ed25519. Its curve is X25519's in other coordinates, and RFC 7748 section 4.1 gives the way from one
  // to the other, u = (1 + y) / (1 - y). So Windows can check a public key, by hashing the seed and multiplying the base
  // point of its own curve. It can't check a signature.
  TEST_METHOD(ThePublicKeyOfEd25519)
  {
    RandomInputs inputs;
    for (int round = 0; round < SLOW_ROUND_COUNT; ++round)
    {
      const auto seed = inputs.DrawArray<Crypto::ED25519_SEED_BYTES>();
      Crypto::Ed25519Secret secret;
      Crypto::ExpandEd25519(seed, secret);
      const Crypto::FieldElement25519 y = Crypto::FieldFromBytes(secret.publicKey);
      const Crypto::FieldElement25519 u =
        Crypto::FieldMultiply(Crypto::FieldAdd(Crypto::FIELD_ONE, y), Crypto::FieldInvert(Crypto::FieldSubtract(Crypto::FIELD_ONE, y)));
      CurveKey scalar{};
      const Bytes hash = HashOnPlatform(PlatformHash::Sha512, seed, 64);
      std::copy_n(hash.begin(), scalar.size(), scalar.begin());
      Assert::IsTrue(Crypto::FieldToBytes(u) == X25519PublicKeyOnPlatform(scalar), inputs.Describe(L"another public key").c_str());
    }
  }

  // Windows signs, because nothing here does (ADR-102), and both check.
  TEST_METHOD(EcdsaP256)
  {
    RandomInputs inputs;
    for (int round = 0; round < SLOW_ROUND_COUNT; ++round)
    {
      auto digest = inputs.DrawArray<Crypto::ECDSA_P256_DIGEST_BYTES>();
      const PlatformEcdsaSignature made = SignEcdsaP256OnPlatform(digest);
      std::array<std::uint8_t, Crypto::ECDSA_P256_PUBLIC_KEY_BYTES> publicKey{0x04};
      std::ranges::copy(made.publicKey, publicKey.begin() + 1);
      std::array<std::uint8_t, Crypto::ECDSA_P256_SIGNATURE_BYTES> signature{};
      std::ranges::copy(made.signature, signature.begin());
      Assert::IsTrue(Crypto::VerifyEcdsaP256(publicKey, digest, signature), L"a signature of Windows's was refused");

      // One bit changed in the digest or the signature.
      const std::size_t place = inputs.Below(digest.size() + signature.size());
      std::uint8_t& changed = place < digest.size() ? digest[place] : signature[place - digest.size()];
      changed ^= static_cast<std::uint8_t>(1u << inputs.Below(8));
      Assert::IsFalse(Crypto::VerifyEcdsaP256(publicKey, digest, signature), L"a changed signature was taken");
      Assert::IsFalse(VerifyEcdsaP256OnPlatform(made.publicKey, digest, signature));
    }
  }

  // Windows makes the keys, so its public key is held against ours, and both agree. Then Windows is the chip of
  // ADR-146: it agrees with a blinded point, and what is unblinded has to be what it would have agreed with the point.
  TEST_METHOD(P256Agreement)
  {
    using Number = std::array<std::uint8_t, Crypto::P256_SCALAR_BYTES>;
    using Point = std::array<std::uint8_t, Crypto::P256_POINT_BYTES>;
    RandomInputs inputs;
    for (int round = 0; round < SLOW_ROUND_COUNT; ++round)
    {
      const PlatformP256Key mine = MakeP256KeyOnPlatform();
      const PlatformP256Key peer = MakeP256KeyOnPlatform();
      Number myScalar{};
      std::ranges::copy(mine.privateKey, myScalar.begin());
      Point myPublicKey{};
      Assert::IsTrue(Crypto::P256PublicKey(myScalar, myPublicKey), L"a private key of Windows's was refused");
      Assert::IsTrue(myPublicKey[0] == 0x04 && std::ranges::equal(std::span(myPublicKey).subspan(1), mine.publicKey),
                     L"another public key");

      Point peerPublicKey{0x04};
      std::ranges::copy(peer.publicKey, peerPublicKey.begin() + 1);
      const Bytes theirs = P256AgreeOnPlatform(mine, peer.publicKey);
      Crypto::SecretBytes<Crypto::P256_SHARED_BYTES> shared;
      Assert::IsTrue(Crypto::P256Agree(myScalar, peerPublicKey, shared), L"a public key of Windows's was refused");
      Assert::IsTrue(std::ranges::equal(shared.View(), theirs), L"another secret");

      Number blinding = inputs.DrawArray<Crypto::P256_SCALAR_BYTES>();
      while (!Crypto::IsP256Scalar(blinding))
      {
        blinding = inputs.DrawArray<Crypto::P256_SCALAR_BYTES>();
      }
      Point blinded{};
      Assert::IsTrue(Crypto::P256Blind(peerPublicKey, blinding, blinded));
      const Bytes blindedTheirs = P256AgreeOnPlatform(mine, std::span(blinded).subspan(1));
      Number blindedShared{};
      std::ranges::copy(blindedTheirs, blindedShared.begin());
      Crypto::SecretBytes<Crypto::P256_SHARED_BYTES> unblinded;
      Assert::IsTrue(Crypto::P256Unblind(blindedShared, blinding, unblinded),
                     inputs.Describe(L"an answer of Windows's was refused").c_str());
      Assert::IsTrue(std::ranges::equal(unblinded.View(), theirs), inputs.Describe(L"another secret after unblinding").c_str());
    }
  }

  TEST_METHOD(MlKem768)
  {
    RandomInputs inputs;
    for (int round = 0; round < SLOW_ROUND_COUNT; ++round)
    {
      const auto seed = inputs.DrawArray<Crypto::MLKEM768_SEED_BYTES>();
      const Crypto::MlKem768PrivateKey key(seed);
      Assert::IsTrue(ToBytes(key.PublicKey()) == MlKemPublicKeyOnPlatform(seed), inputs.Describe(L"another public key").c_str());

      std::array<std::uint8_t, Crypto::MLKEM768_CIPHERTEXT_BYTES> ciphertext{};
      std::array<std::uint8_t, Crypto::MLKEM768_SHARED_BYTES> shared{};
      Assert::IsTrue(Crypto::MlKem768Encapsulate(key.PublicKey(), inputs.DrawArray<Crypto::MLKEM768_RANDOM_BYTES>(), ciphertext, shared));
      Assert::IsTrue(ToBytes(shared) == MlKemDecapsulateOnPlatform(seed, ciphertext),
                     inputs.Describe(L"Windows opened ours to another secret").c_str());

      const PlatformEncapsulation theirs = MlKemEncapsulateOnPlatform(key.PublicKey());
      key.Decapsulate(std::span(theirs.ciphertext).first<Crypto::MLKEM768_CIPHERTEXT_BYTES>(), shared);
      Assert::IsTrue(ToBytes(shared) == theirs.shared, inputs.Describe(L"we opened theirs to another secret").c_str());

      // A ciphertext nobody made gives a secret all the same, and the two have to give the same one.
      ciphertext[inputs.Below(ciphertext.size())] ^= static_cast<std::uint8_t>(1u << inputs.Below(8));
      key.Decapsulate(ciphertext, shared);
      Assert::IsTrue(ToBytes(shared) == MlKemDecapsulateOnPlatform(seed, ciphertext),
                     inputs.Describe(L"a changed ciphertext gave another secret").c_str());
    }
  }

  TEST_METHOD(XWing)
  {
    RandomInputs inputs;
    for (int round = 0; round < SLOW_ROUND_COUNT; ++round)
    {
      const auto seed = inputs.DrawArray<Crypto::XWING_SEED_BYTES>();
      const Crypto::XWingPrivateKey key(seed);
      std::array<std::uint8_t, Crypto::XWING_CIPHERTEXT_BYTES> ciphertext{};
      std::array<std::uint8_t, Crypto::XWING_SHARED_BYTES> sent{};
      Assert::IsTrue(Crypto::XWingEncapsulate(key.PublicKey(), inputs.DrawArray<Crypto::XWING_RANDOM_BYTES>(), ciphertext, sent));
      const Bytes theirs = XWingDecapsulateOnPlatform(seed, ciphertext);
      Assert::IsTrue(ToBytes(sent) == theirs, inputs.Describe(L"another secret").c_str());
      std::array<std::uint8_t, Crypto::XWING_SHARED_BYTES> received{};
      key.Decapsulate(ciphertext, received);
      Assert::IsTrue(ToBytes(received) == theirs, inputs.Describe(L"another secret").c_str());
    }
  }
};

} // namespace Neuron::CryptoTests
