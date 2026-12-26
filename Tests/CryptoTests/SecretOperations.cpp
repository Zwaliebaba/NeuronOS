// Tests/CryptoTests/SecretOperations.cpp
#include "pch.h"
#include "Tests/CryptoTests/SecretOperations.h"

#include "Crypto/Blake2b.h"
#include "Crypto/ChaCha20Poly1305.h"
#include "Crypto/ConstantTime.h"
#include "Crypto/ContentCipher.h"
#include "Crypto/Ed25519.h"
#include "Crypto/Hkdf.h"
#include "Crypto/Keccak.h"
#include "Crypto/KeyWrap.h"
#include "Crypto/MlKem768.h"
#include "Crypto/P256Agreement.h"
#include "Crypto/Sha256.h"
#include "Crypto/Sha512.h"
#include "Crypto/X25519.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

namespace
{

constexpr std::size_t MESSAGE_BYTES = 200;

// What an operation reads and writes. It stays where it is, so the addresses are the same whatever the secret is.
template <std::size_t SecretCount, std::size_t OutputCount> struct Buffers
{
  std::array<std::uint8_t, SecretCount> secret{};
  std::array<std::uint8_t, OutputCount> output{};
  bool isDone = false;
};

// An operation whose secret is a run of bytes and nothing more.
template <std::size_t SecretCount, std::size_t OutputCount, typename Run> SecretOperation MakePlain(std::string_view _name, const Run& _run)
{
  auto buffers = std::make_shared<Buffers<SecretCount, OutputCount>>();
  return {.name = std::string(_name),
          .secretBytes = SecretCount,
          .load = [buffers](std::span<const std::uint8_t> _secret) { std::ranges::copy(_secret, buffers->secret.begin()); },
          .run = [buffers, _run] { _run(*buffers); },
          .special = {},
          .keysHkdfWithItsSecret = false};
}

SecretOperation MakeOpen()
{
  // The tag is right for every secret. Whether it is right is public, because the caller acts on it.
  struct State
  {
    std::array<std::uint8_t, Crypto::AEAD_KEY_BYTES> key{};
    std::array<std::uint8_t, Crypto::AEAD_NONCE_BYTES> nonce{};
    std::array<std::uint8_t, MESSAGE_BYTES + Crypto::AEAD_TAG_BYTES> sealed{};
    std::array<std::uint8_t, MESSAGE_BYTES> opened{};
    bool isDone = false;
  };
  auto state = std::make_shared<State>();
  return {.name = "ChaCha20-Poly1305, opening",
          .secretBytes = Crypto::AEAD_KEY_BYTES + MESSAGE_BYTES,
          .load =
            [state](std::span<const std::uint8_t> _secret)
          {
            std::ranges::copy(_secret.first<Crypto::AEAD_KEY_BYTES>(), state->key.begin());
            Assert::IsTrue(Crypto::AeadSeal(state->key, state->nonce, {}, _secret.subspan(Crypto::AEAD_KEY_BYTES), state->sealed));
          },
          .run = [state] { state->isDone = Crypto::AeadOpen(state->key, state->nonce, {}, state->sealed, state->opened); },
          .special = {},
          .keysHkdfWithItsSecret = false};
}

SecretOperation MakeContent(std::string _name, bool _isOpening)
{
  struct State
  {
    Crypto::SecretBytes<Crypto::CONTENT_KEY_BYTES> epochKey;
    std::array<std::uint8_t, MESSAGE_BYTES> content{};
    std::array<std::uint8_t, MESSAGE_BYTES + Crypto::CONTENT_TAG_BYTES> sealed{};
    bool isDone = false;
  };
  auto state = std::make_shared<State>();
  return {.name = std::move(_name),
          .secretBytes = Crypto::CONTENT_KEY_BYTES + MESSAGE_BYTES,
          .load =
            [state](std::span<const std::uint8_t> _secret)
          {
            std::ranges::copy(_secret.first<Crypto::CONTENT_KEY_BYTES>(), state->epochKey.Fill().begin());
            std::ranges::copy(_secret.subspan(Crypto::CONTENT_KEY_BYTES), state->content.begin());
            Assert::IsTrue(Crypto::WriterKey(state->epochKey, {}, {}).Seal({}, state->content, state->sealed));
          },
          .run =
            [state, _isOpening]
          {
            const Crypto::WriterKey key(state->epochKey, {}, {});
            state->isDone = _isOpening ? key.Open({}, state->sealed, state->content) : key.Seal({}, state->content, state->sealed);
          },
          .special = {},
          // The run makes a WriterKey, which is one HKDF with the epoch key as its key.
          .keysHkdfWithItsSecret = true};
}

// The secret of a decapsulation is all that the holder of the key has and the sender hasn't: the vector s, the secret z
// that is used for a ciphertext nobody made, and whether the ciphertext is one of those.
//
// s can't be chosen through the interface without the matrix, which is public, changing with it. So this writes s and z
// where a key holds them, and checks first that they are there.
SecretOperation MakeDecapsulate()
{
  constexpr std::size_t COEFFICIENT_COUNT = 768;
  constexpr std::size_t Z_BYTES = 32;
  constexpr std::size_t KEY_BYTES = COEFFICIENT_COUNT * sizeof(std::uint16_t) + Z_BYTES;
  constexpr std::uint16_t Q = 3329;
  struct State
  {
    std::array<std::uint8_t, Crypto::MLKEM768_SEED_BYTES> seed = CountingBytes<Crypto::MLKEM768_SEED_BYTES>(1);
    Crypto::MlKem768PrivateKey key{seed};
    std::array<std::uint8_t, Crypto::MLKEM768_CIPHERTEXT_BYTES> ciphertext{};
    std::array<std::uint8_t, Crypto::MLKEM768_SHARED_BYTES> shared{};
  };
  auto state = std::make_shared<State>();
  std::uint8_t* held = reinterpret_cast<std::uint8_t*>(&state->key);
  Assert::IsTrue(std::ranges::equal(std::span(held, KEY_BYTES).last<Z_BYTES>(), std::span(state->seed).last<Z_BYTES>()),
                 L"an ML-KEM key no longer begins with s and z");

  std::array<std::uint8_t, Crypto::MLKEM768_SHARED_BYTES> sent{};
  Bytes honest(Crypto::MLKEM768_CIPHERTEXT_BYTES);
  Assert::IsTrue(Crypto::MlKem768Encapsulate(state->key.PublicKey(), CountingBytes<Crypto::MLKEM768_RANDOM_BYTES>(9),
                                             std::span(honest).first<Crypto::MLKEM768_CIPHERTEXT_BYTES>(), sent));
  state->key.Decapsulate(std::span(honest).first<Crypto::MLKEM768_CIPHERTEXT_BYTES>(), state->shared);
  Assert::IsTrue(state->shared == sent);
  honest.insert(honest.end(), held, held + KEY_BYTES);
  // The same key, and a ciphertext that differs in one bit: the other answer, for the smallest reason there is.
  Bytes refused = honest;
  refused[0] ^= 1u;

  return {.name = "ML-KEM-768, decapsulating",
          .secretBytes = Crypto::MLKEM768_CIPHERTEXT_BYTES + KEY_BYTES,
          .load =
            [state, held](std::span<const std::uint8_t> _secret)
          {
            std::ranges::copy(_secret.first<Crypto::MLKEM768_CIPHERTEXT_BYTES>(), state->ciphertext.begin());
            const std::span<const std::uint8_t> key = _secret.subspan(Crypto::MLKEM768_CIPHERTEXT_BYTES);
            for (std::size_t index = 0; index < COEFFICIENT_COUNT; ++index)
            {
              std::uint16_t coefficient = 0;
              std::memcpy(&coefficient, key.data() + index * sizeof(coefficient), sizeof(coefficient));
              coefficient = static_cast<std::uint16_t>(coefficient % Q);
              std::memcpy(held + index * sizeof(coefficient), &coefficient, sizeof(coefficient));
            }
            std::ranges::copy(key.last<Z_BYTES>(), held + KEY_BYTES - Z_BYTES);
          },
          .run = [state] { state->key.Decapsulate(state->ciphertext, state->shared); },
          .special = {honest, refused},
          .keysHkdfWithItsSecret = false};
}

SecretOperation MakeUnwrap()
{
  constexpr std::size_t WRAPPED_KEY_BYTES = 32;
  struct State
  {
    Crypto::XWingPrivateKey reader{CountingBytes<Crypto::XWING_SEED_BYTES>(3)};
    std::array<std::uint8_t, Crypto::XWING_RANDOM_BYTES> random{};
    std::array<std::uint8_t, WRAPPED_KEY_BYTES> key{};
    std::array<std::uint8_t, Crypto::WRAP_OVERHEAD_BYTES + WRAPPED_KEY_BYTES> wrapped{};
    bool isDone = false;
  };
  auto state = std::make_shared<State>();
  return {.name = "Unwrapping a key",
          .secretBytes = Crypto::XWING_RANDOM_BYTES + WRAPPED_KEY_BYTES,
          .load =
            [state](std::span<const std::uint8_t> _secret)
          {
            std::ranges::copy(_secret.first<Crypto::XWING_RANDOM_BYTES>(), state->random.begin());
            std::ranges::copy(_secret.last<WRAPPED_KEY_BYTES>(), state->key.begin());
            Assert::IsTrue(Crypto::WrapFor(state->reader.PublicKey(), {}, {}, state->key, state->random, state->wrapped));
          },
          .run = [state] { state->isDone = Crypto::Unwrap(state->reader, {}, {}, state->wrapped, state->key); },
          .special = {},
          .keysHkdfWithItsSecret = false};
}

// Any 32 bytes as a scalar of P-256: themselves when they are one, and else 1. Zeros and what is not below the order
// are refused, and a refusal is allowed to show, so they are no secrets to compare the others with.
std::array<std::uint8_t, Crypto::P256_SCALAR_BYTES> P256ScalarOf(std::span<const std::uint8_t> _secret)
{
  std::array<std::uint8_t, Crypto::P256_SCALAR_BYTES> scalar{};
  std::ranges::copy(_secret.first<Crypto::P256_SCALAR_BYTES>(), scalar.begin());
  if (!Crypto::IsP256Scalar(scalar))
  {
    scalar = {};
    scalar.back() = 1;
  }
  return scalar;
}

// Any 32 bytes as a point of P-256: the public key of the scalar they make.
std::array<std::uint8_t, Crypto::P256_POINT_BYTES> P256PointOf(std::span<const std::uint8_t> _secret)
{
  std::array<std::uint8_t, Crypto::P256_POINT_BYTES> point{};
  Assert::IsTrue(Crypto::P256PublicKey(P256ScalarOf(_secret), point));
  return point;
}

struct P256State
{
  std::array<std::uint8_t, Crypto::P256_SCALAR_BYTES> scalar{};
  std::array<std::uint8_t, Crypto::P256_POINT_BYTES> point{};
  std::array<std::uint8_t, Crypto::P256_SHARED_BYTES> blindedShared{};
  std::array<std::uint8_t, Crypto::P256_POINT_BYTES> pointMade{};
  Crypto::SecretBytes<Crypto::P256_SHARED_BYTES> shared;
  bool isDone = false;
};

// Multiplying by a secret number takes millions of steps, so none of these has special secrets: each is run with
// zeros, which stand for the scalar 1, and with random ones.
void AddP256(std::vector<SecretOperation>& _operations)
{
  {
    auto state = std::make_shared<P256State>();
    _operations.push_back({.name = "P-256, the public key of a scalar",
                           .secretBytes = Crypto::P256_SCALAR_BYTES,
                           .load = [state](std::span<const std::uint8_t> _secret) { state->scalar = P256ScalarOf(_secret); },
                           .run = [state] { state->isDone = Crypto::P256PublicKey(state->scalar, state->pointMade); },
                           .special = {},
                           .keysHkdfWithItsSecret = false});
  }
  {
    auto state = std::make_shared<P256State>();
    state->point = P256PointOf(CountingBytes<Crypto::P256_SCALAR_BYTES>(2));
    _operations.push_back({.name = "P-256, agreeing",
                           .secretBytes = Crypto::P256_SCALAR_BYTES,
                           .load = [state](std::span<const std::uint8_t> _secret) { state->scalar = P256ScalarOf(_secret); },
                           .run = [state] { state->isDone = Crypto::P256Agree(state->scalar, state->point, state->shared); },
                           .special = {},
                           .keysHkdfWithItsSecret = false});
  }
  {
    // The point is the lock's, and as secret as the blinding.
    auto state = std::make_shared<P256State>();
    _operations.push_back({.name = "P-256, blinding a point",
                           .secretBytes = 2 * Crypto::P256_SCALAR_BYTES,
                           .load =
                             [state](std::span<const std::uint8_t> _secret)
                           {
                             state->scalar = P256ScalarOf(_secret);
                             state->point = P256PointOf(_secret.subspan(Crypto::P256_SCALAR_BYTES));
                           },
                           .run = [state] { state->isDone = Crypto::P256Blind(state->point, state->scalar, state->pointMade); },
                           .special = {},
                           .keysHkdfWithItsSecret = false});
  }
  {
    // What comes back is the x of some point of the curve. One that is on none is refused, which is allowed to show.
    auto state = std::make_shared<P256State>();
    _operations.push_back({.name = "P-256, unblinding",
                           .secretBytes = 2 * Crypto::P256_SCALAR_BYTES,
                           .load =
                             [state](std::span<const std::uint8_t> _secret)
                           {
                             state->scalar = P256ScalarOf(_secret);
                             const auto point = P256PointOf(_secret.subspan(Crypto::P256_SCALAR_BYTES));
                             std::copy_n(point.begin() + 1, state->blindedShared.size(), state->blindedShared.begin());
                           },
                           .run = [state] { state->isDone = Crypto::P256Unblind(state->blindedShared, state->scalar, state->shared); },
                           .special = {},
                           .keysHkdfWithItsSecret = false});
  }
}

} // namespace

std::vector<SecretOperation> MakeSecretOperations()
{
  std::vector<SecretOperation> operations;
  operations.push_back(MakePlain<64, 1>("Comparing 32 bytes",
                                        [](auto& _buffers)
                                        {
                                          _buffers.isDone = Crypto::ConstantTimeEqual(std::span(_buffers.secret).template first<32>(),
                                                                                      std::span(_buffers.secret).template last<32>());
                                        }));
  operations.push_back(MakePlain<MESSAGE_BYTES, 64>("BLAKE2b-512", [](auto& _buffers)
                                                    { _buffers.isDone = Crypto::Blake2b(_buffers.secret, _buffers.output); }));
  operations.push_back(MakePlain<MESSAGE_BYTES, Crypto::SHA256_HASH_BYTES>("SHA-256",
                                                                           [](auto& _buffers)
                                                                           {
                                                                             Crypto::Sha256 hash;
                                                                             hash.Update(_buffers.secret);
                                                                             hash.Finish(_buffers.output);
                                                                           }));
  operations.push_back(MakePlain<MESSAGE_BYTES, Crypto::SHA512_HASH_BYTES>("SHA-512",
                                                                           [](auto& _buffers)
                                                                           {
                                                                             Crypto::Sha512 hash;
                                                                             hash.Update(_buffers.secret);
                                                                             hash.Finish(_buffers.output);
                                                                           }));
  operations.push_back(MakePlain<MESSAGE_BYTES, 32>("SHA3-256",
                                                    [](auto& _buffers)
                                                    {
                                                      Crypto::Keccak hash(Crypto::KeccakFunction::Sha3With256Bits);
                                                      hash.Add(_buffers.secret);
                                                      hash.Squeeze(_buffers.output);
                                                    }));
  operations.push_back(MakePlain<MESSAGE_BYTES, 200>("SHAKE256",
                                                     [](auto& _buffers)
                                                     {
                                                       Crypto::Keccak hash(Crypto::KeccakFunction::Shake256);
                                                       hash.Add(_buffers.secret);
                                                       hash.Squeeze(_buffers.output);
                                                     }));
  operations.push_back(
    MakePlain<64, 200>("HKDF", [](auto& _buffers) { _buffers.isDone = Crypto::HkdfExpand(_buffers.secret, {}, _buffers.output); }));
  operations.back().keysHkdfWithItsSecret = true;
  operations.push_back(MakePlain<Crypto::AEAD_KEY_BYTES + MESSAGE_BYTES, MESSAGE_BYTES + Crypto::AEAD_TAG_BYTES>(
    "ChaCha20-Poly1305, sealing",
    [](auto& _buffers)
    {
      const std::span<const std::uint8_t, Crypto::AEAD_KEY_BYTES + MESSAGE_BYTES> secret = _buffers.secret;
      constexpr std::array<std::uint8_t, Crypto::AEAD_NONCE_BYTES> NONCE{};
      _buffers.isDone = Crypto::AeadSeal(secret.template first<Crypto::AEAD_KEY_BYTES>(), NONCE, {}, secret.template last<MESSAGE_BYTES>(),
                                         _buffers.output);
    }));
  operations.push_back(MakeOpen());
  operations.push_back(MakeContent("Content cipher, sealing", false));
  operations.push_back(MakeContent("Content cipher, opening", true));
  operations.push_back(MakePlain<Crypto::X25519_KEY_BYTES, Crypto::X25519_KEY_BYTES>(
    "X25519", [peer = CountingBytes<Crypto::X25519_KEY_BYTES>(2)](auto& _buffers)
    { _buffers.isDone = Crypto::X25519(_buffers.secret, peer, _buffers.output); }));
  operations.push_back(
    MakePlain<Crypto::ED25519_SEED_BYTES, Crypto::ED25519_SIGNATURE_BYTES>("Ed25519, making a key and signing",
                                                                           [message = CountingBytes<32>(4)](auto& _buffers)
                                                                           {
                                                                             Crypto::Ed25519Secret secret;
                                                                             Crypto::ExpandEd25519(_buffers.secret, secret);
                                                                             Crypto::SignEd25519(secret, message, _buffers.output);
                                                                             Crypto::SecureWipeObject(secret);
                                                                           }));
  operations.push_back(MakePlain<Crypto::MLKEM768_RANDOM_BYTES, Crypto::MLKEM768_CIPHERTEXT_BYTES + Crypto::MLKEM768_SHARED_BYTES>(
    "ML-KEM-768, encapsulating",
    [publicKey = ToBytes(Crypto::MlKem768PrivateKey(CountingBytes<Crypto::MLKEM768_SEED_BYTES>(1)).PublicKey())](auto& _buffers)
    {
      const std::span<std::uint8_t, Crypto::MLKEM768_CIPHERTEXT_BYTES + Crypto::MLKEM768_SHARED_BYTES> output = _buffers.output;
      _buffers.isDone = Crypto::MlKem768Encapsulate(std::span(publicKey).template first<Crypto::MLKEM768_PUBLIC_KEY_BYTES>(),
                                                    _buffers.secret, output.template first<Crypto::MLKEM768_CIPHERTEXT_BYTES>(),
                                                    output.template last<Crypto::MLKEM768_SHARED_BYTES>());
    }));
  operations.push_back(MakeDecapsulate());
  AddP256(operations);
  // Wrapping is not here: it is encapsulating, X25519, SHAKE256 and sealing, joined by the code that unwrapping also uses.
  operations.push_back(MakeUnwrap());
  return operations;
}

} // namespace Neuron::CryptoTests
