// Tests/CryptoTests/SessionCipherTests.cpp
//
// Known answers for the datagrams of a session, and what its receiver refuses (AGENTS.md R15, ADR-040). The answers are
// those of the ChaCha20-Poly1305 of Python's cryptography package, which is OpenSSL's.
#include "pch.h"
#include "Crypto/SessionCipher.h"
#include "Tests/CryptoTests/HexBytes.h"
#include "Tests/CryptoTests/TestBytes.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <set>
#include <span>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

namespace
{

using Crypto::AEAD_TAG_BYTES;
using Crypto::REPLAY_WINDOW_DATAGRAMS;
using Crypto::SessionReceiver;
using Crypto::SessionSender;

constexpr std::array<std::uint8_t, 32> KEY = HexBytes<32>("1e38c01fbf872757a8326988ad4372d705e63c3dfb3acae4fe569b6bc08818eb");

Crypto::SecretBytes<32> SessionKey()
{
  Crypto::SecretBytes<32> key;
  std::ranges::copy(KEY, key.Fill().begin());
  return key;
}

/// An empty datagram with any number, which the sender would take years to reach.
std::array<std::uint8_t, AEAD_TAG_BYTES> SealedAs(std::uint64_t _number)
{
  std::array<std::uint8_t, Crypto::AEAD_NONCE_BYTES> nonce{};
  for (std::size_t index = 0; index < 8; ++index)
  {
    nonce[4 + index] = static_cast<std::uint8_t>(_number >> (8 * index));
  }
  std::array<std::uint8_t, AEAD_TAG_BYTES> sealed{};
  Assert::IsTrue(Crypto::AeadSeal(KEY, nonce, {}, {}, sealed));
  return sealed;
}

bool Receives(SessionReceiver& _receiver, std::uint64_t _number)
{
  return _receiver.Open(_number, {}, SealedAs(_number), {});
}

} // namespace

TEST_CLASS(SessionCipherTests)
{
public:
  TEST_METHOD(DatagramsOfOpenSsl)
  {
    SessionSender sender(SessionKey());
    SessionReceiver receiver(SessionKey());
    const Bytes header = BytesOfText("header");
    const Bytes plaintext = BytesOfText("a datagram");
    const std::array<Bytes, 2> answers{BytesFromHex("c3d76affd8a41ddb0555ee67c64ef399d45381fa4c48aa869a6f"),
                                       BytesFromHex("253b6e5ad36759fdc7b65ebb3291edc7cde98b47f281861b9a64")};
    for (std::uint64_t number = 0; number < answers.size(); ++number)
    {
      Assert::IsTrue(sender.NextNumber() == number);
      Bytes sealed(plaintext.size() + AEAD_TAG_BYTES);
      Assert::IsTrue(sender.Seal(header, plaintext, sealed));
      Assert::IsTrue(sealed == answers[number]);
      Bytes opened(plaintext.size());
      Assert::IsTrue(receiver.Open(number, header, sealed, opened));
      Assert::IsTrue(opened == plaintext);
    }
    Bytes opened(plaintext.size());
    Assert::IsTrue(
      receiver.Open((std::uint64_t{1} << 40u) + 5, header, BytesFromHex("0d9d60cc9574292ee24fd26ad7fa13b62f9a4d65823c25e5c326"), opened));
    Assert::IsTrue(opened == plaintext);
  }

  TEST_METHOD(WrongSizeUsesNoNumber)
  {
    SessionSender sender(SessionKey());
    Bytes tooSmall(AEAD_TAG_BYTES);
    Assert::IsFalse(sender.Seal({}, BytesOfText("x"), tooSmall));
    Assert::IsTrue(sender.NextNumber() == std::uint64_t{0});
  }

  TEST_METHOD(DatagramIsReceivedOnce)
  {
    SessionReceiver receiver(SessionKey());
    for (const std::uint64_t number : {5u, 3u, 4u, 0u, 200u, 64u, 63u, 199u})
    {
      Assert::IsTrue(Receives(receiver, number));
      Assert::IsFalse(Receives(receiver, number));
    }
  }

  TEST_METHOD(EdgeOfTheWindow)
  {
    SessionReceiver receiver(SessionKey());
    const std::uint64_t newest = 10 * REPLAY_WINDOW_DATAGRAMS + 17;
    Assert::IsTrue(Receives(receiver, newest));
    Assert::IsTrue(Receives(receiver, newest + 1 - REPLAY_WINDOW_DATAGRAMS));
    Assert::IsFalse(Receives(receiver, newest - REPLAY_WINDOW_DATAGRAMS));
  }

  TEST_METHOD(ForgeryChangesNothing)
  {
    SessionReceiver receiver(SessionKey());
    Assert::IsTrue(Receives(receiver, 7));
    std::array<std::uint8_t, AEAD_TAG_BYTES> forged = SealedAs(100'000);
    forged[3] ^= 1u;
    Assert::IsFalse(receiver.Open(100'000, {}, forged, {}));
    // The window did not move, and the number is still free.
    Assert::IsTrue(Receives(receiver, 6));
    Assert::IsTrue(Receives(receiver, 100'000));
  }

  TEST_METHOD(OtherNumberOrHeaderIsRefused)
  {
    SessionReceiver receiver(SessionKey());
    Assert::IsFalse(receiver.Open(9, {}, SealedAs(8), {}));
    Assert::IsFalse(receiver.Open(8, BytesOfText("header"), SealedAs(8), {}));
    Assert::IsTrue(Receives(receiver, 8));
  }

  TEST_METHOD(NumberPastTheLimitIsRefused)
  {
    SessionReceiver receiver(SessionKey());
    Assert::IsFalse(Receives(receiver, Crypto::SESSION_MAX_DATAGRAMS));
    Assert::IsFalse(Receives(receiver, ~std::uint64_t{0}));
    Assert::IsTrue(Receives(receiver, Crypto::SESSION_MAX_DATAGRAMS - 1));
  }

  TEST_METHOD(WindowAgreesWithASet)
  {
    // Jumps of every size around a word and around the window, against a set that forgets nothing.
    SessionReceiver receiver(SessionKey());
    std::set<std::uint64_t> seen;
    std::uint64_t newest = 0;
    std::uint64_t state = 1;
    for (int step = 0; step < 20'000; ++step)
    {
      state = state * 6364136223846793005u + 1442695040888963407u;
      const std::uint64_t random = state >> 33u;
      const std::uint64_t reach =
        std::array<std::uint64_t, 4>{3, 130, REPLAY_WINDOW_DATAGRAMS + 70, 3 * REPLAY_WINDOW_DATAGRAMS}[random % 4];
      const std::uint64_t distance = (random / 8) % reach;
      const std::uint64_t number = random % 8 < 4 ? newest + distance : newest - std::min(newest, distance);
      const bool isExpected = !seen.contains(number) && (seen.empty() || number + REPLAY_WINDOW_DATAGRAMS > newest);
      Assert::IsTrue(Receives(receiver, number) == isExpected);
      if (isExpected)
      {
        seen.insert(number);
        newest = std::max(newest, number);
      }
    }
  }
};

} // namespace Neuron::CryptoTests
