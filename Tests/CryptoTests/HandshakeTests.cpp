// Tests/CryptoTests/HandshakeTests.cpp
//
// Known answers and refusals for the session handshake (AGENTS.md R15, ADR-040). Nobody publishes answers for this
// pattern with BLAKE2b, so these come from a second implementation in Python, which itself gives the published answers
// of the same pattern with SHA-256 and of plain XX with BLAKE2b; ADR-040 says which and how. The two messages of more
// than a thousand bytes are held to by their SHA3-256.
#include "pch.h"
#include "Crypto/Handshake.h"
#include "Crypto/Keccak.h"
#include "Tests/CryptoTests/HexBytes.h"
#include "Tests/CryptoTests/TestBytes.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

namespace
{

using Crypto::FINISH_OVERHEAD_BYTES;
using Crypto::Handshake;
using Crypto::HandshakeRole;
using Crypto::HELLO_BYTES;
using Crypto::REPLY_OVERHEAD_BYTES;
using Crypto::SessionKeys;

constexpr std::string_view PROLOGUE = "NeuronCore session 1";
constexpr std::uint8_t STARTER_KEY = 1;
constexpr std::uint8_t ANSWERER_KEY = 65;

Crypto::SecretBytes<32> PrivateKey(std::uint8_t _first)
{
  Crypto::SecretBytes<32> key;
  std::ranges::copy(CountingBytes<32>(_first), key.Fill().begin());
  return key;
}

Crypto::SessionPublicKey PublicKey(std::uint8_t _first)
{
  Crypto::SessionPublicKey key{};
  Crypto::X25519PublicKey(CountingBytes<32>(_first), key);
  return key;
}

Bytes Digest(std::span<const std::uint8_t> _bytes)
{
  Bytes digest(32);
  Crypto::Keccak hash(Crypto::KeccakFunction::Sha3With256Bits);
  hash.Add(_bytes);
  hash.Squeeze(digest);
  return digest;
}

/// Both ends of one handshake, and the messages as they went over.
struct Pair
{
  explicit Pair(std::string_view _answererPrologue = PROLOGUE)
    : starter(HandshakeRole::Starter, PrivateKey(STARTER_KEY), BytesOfText(PROLOGUE), CountingBytes<96>(3)),
      answerer(HandshakeRole::Answerer, PrivateKey(ANSWERER_KEY), BytesOfText(_answererPrologue), CountingBytes<96>(120))
  {
  }

  void SendHello()
  {
    Assert::IsTrue(starter.WriteHello(hello));
    Assert::IsTrue(answerer.ReadHello(hello));
  }

  void WriteReply()
  {
    SendHello();
    Assert::IsTrue(answerer.WriteReply(answererPayload, reply));
  }

  void WriteFinish()
  {
    WriteReply();
    Bytes payload(answererPayload.size());
    Assert::IsTrue(starter.ReadReply(reply, payload));
    Assert::IsTrue(payload == answererPayload);
    Assert::IsTrue(starter.WriteFinish(starterPayload, finish));
  }

  Handshake starter;
  Handshake answerer;
  Bytes answererPayload = BytesOfText("who answers");
  Bytes starterPayload = BytesOfText("who starts");
  std::array<std::uint8_t, HELLO_BYTES> hello{};
  Bytes reply = Bytes(REPLY_OVERHEAD_BYTES + answererPayload.size());
  Bytes finish = Bytes(FINISH_OVERHEAD_BYTES + starterPayload.size());
};

} // namespace

TEST_CLASS(HandshakeTests)
{
public:
  TEST_METHOD(MessagesAndKeysOfTheSecondImplementation)
  {
    Pair pair;
    pair.WriteFinish();
    Assert::IsTrue(Digest(pair.hello) == BytesFromHex("644f06ad990e2961b8035b8e757d4187ac76b7ba9f121a46586a4fd453802355"));
    Assert::IsTrue(Digest(pair.reply) == BytesFromHex("49bde682a76bd377f60b9de8688b57a9493e9b85707a061346bbea00dc1e7127"));
    Assert::IsTrue(pair.finish ==
                   BytesFromHex("d03ab6ecbebcc5dd4d1094af82a5816f73b9880003bc01f2aa47798f751bd3673753f86bf030ed749b7c8f2987c9b2b794c0"
                                "c8b25a326ecdede2275a5f0b098899c4c701d84e284f6f30"));

    Bytes payload(pair.starterPayload.size());
    Assert::IsTrue(pair.answerer.ReadFinish(pair.finish, payload));
    Assert::IsTrue(payload == pair.starterPayload);
    Assert::IsTrue(pair.starter.PeerKey() == PublicKey(ANSWERER_KEY));
    Assert::IsTrue(pair.answerer.PeerKey() == PublicKey(STARTER_KEY));

    const std::optional<SessionKeys> starterKeys = pair.starter.TakeKeys();
    const std::optional<SessionKeys> answererKeys = pair.answerer.TakeKeys();
    if (!starterKeys || !answererKeys)
    {
      Assert::Fail(L"a finished handshake gave no keys");
      return;
    }
    const Bytes starterToAnswerer = BytesFromHex("1e38c01fbf872757a8326988ad4372d705e63c3dfb3acae4fe569b6bc08818eb");
    const Bytes answererToStarter = BytesFromHex("2b0df35d92c691b7260164d7dda92cbc0128085c0cdf9e2341f3081d4e292628");
    Assert::IsTrue(ToBytes(starterKeys->sendKey.View()) == starterToAnswerer);
    Assert::IsTrue(ToBytes(starterKeys->receiveKey.View()) == answererToStarter);
    Assert::IsTrue(ToBytes(answererKeys->sendKey.View()) == answererToStarter);
    Assert::IsTrue(ToBytes(answererKeys->receiveKey.View()) == starterToAnswerer);
    Assert::IsTrue(starterKeys->sessionHash == HexBytes<64>("0a83fd477fc31fbb3b54d9214db4212834bebe519b68a987b103625e5c1997af2ae4f154"
                                                            "c0b0a4436b72407ae9e169f1e7dffdcfacae9e6fb880ed89588bbc5f"));
    Assert::IsTrue(answererKeys->sessionHash == starterKeys->sessionHash);
  }

  TEST_METHOD(KeysAreTakenOnce)
  {
    Pair pair;
    pair.WriteFinish();
    Assert::IsTrue(pair.starter.TakeKeys().has_value());
    Assert::IsFalse(pair.starter.TakeKeys().has_value());
  }

  TEST_METHOD(NoKeysBeforeTheEnd)
  {
    Pair pair;
    pair.WriteReply();
    Assert::IsFalse(pair.answerer.TakeKeys().has_value());
    // Asking too early ended the handshake.
    Bytes payload(pair.answererPayload.size());
    Assert::IsTrue(pair.starter.ReadReply(pair.reply, payload));
    Assert::IsTrue(pair.starter.WriteFinish(pair.starterPayload, pair.finish));
    Bytes starterPayload(pair.starterPayload.size());
    Assert::IsFalse(pair.answerer.ReadFinish(pair.finish, starterPayload));
  }

  TEST_METHOD(OtherProloguesDoNotMeet)
  {
    Pair pair("NeuronCore session 2");
    pair.WriteReply();
    Bytes payload(pair.answererPayload.size());
    Assert::IsFalse(pair.starter.ReadReply(pair.reply, payload));
    Assert::IsFalse(pair.starter.PeerKey().has_value());
  }

  TEST_METHOD(ChangedHelloDoesNotMeet)
  {
    // One byte of each key. The answerer can't tell; the starter can.
    for (const std::size_t place : {std::size_t{0}, std::size_t{40}, HELLO_BYTES - 1})
    {
      Pair pair;
      Assert::IsTrue(pair.starter.WriteHello(pair.hello));
      pair.hello[place] ^= 1u;
      Assert::IsTrue(pair.answerer.ReadHello(pair.hello));
      if (pair.answerer.WriteReply(pair.answererPayload, pair.reply))
      {
        Bytes payload(pair.answererPayload.size());
        Assert::IsFalse(pair.starter.ReadReply(pair.reply, payload));
      }
    }
  }

  TEST_METHOD(ChangedReplyIsRefusedAndEndsTheHandshake)
  {
    Pair original;
    original.WriteReply();
    // Every 37th byte reaches each part, and the last byte is one of the payload's tag.
    for (std::size_t place = 0; place < original.reply.size(); place += place + 37 < original.reply.size() ? 37 : 1)
    {
      Pair pair;
      pair.WriteReply();
      Bytes changed = pair.reply;
      changed[place] ^= 1u;
      Bytes payload(pair.answererPayload.size());
      Assert::IsFalse(pair.starter.ReadReply(changed, payload));
      Assert::IsTrue(payload == Bytes(payload.size()));
      Assert::IsFalse(pair.starter.PeerKey().has_value());
      Assert::IsFalse(pair.starter.ReadReply(pair.reply, payload));
      Assert::IsFalse(pair.starter.WriteFinish(pair.starterPayload, pair.finish));
      Assert::IsFalse(pair.starter.TakeKeys().has_value());
    }
  }

  TEST_METHOD(ChangedFinishIsRefused)
  {
    Pair original;
    original.WriteFinish();
    for (std::size_t place = 0; place < original.finish.size(); ++place)
    {
      Pair pair;
      pair.WriteFinish();
      pair.finish[place] ^= 0x80u;
      Bytes payload(pair.starterPayload.size());
      Assert::IsFalse(pair.answerer.ReadFinish(pair.finish, payload));
      Assert::IsFalse(pair.answerer.PeerKey().has_value());
      Assert::IsFalse(pair.answerer.TakeKeys().has_value());
    }
  }

  TEST_METHOD(ACopyThatFailsLeavesTheFirstAsItWas)
  {
    Pair pair;
    pair.WriteFinish();
    Bytes changed = pair.finish;
    changed.back() ^= 1u;
    Bytes payload(pair.starterPayload.size());
    Handshake attempt(pair.answerer);
    Assert::IsFalse(attempt.ReadFinish(changed, payload));
    Assert::IsFalse(attempt.ReadFinish(pair.finish, payload));

    Handshake copy(pair.answerer);
    Assert::IsTrue(copy.ReadFinish(pair.finish, payload));
    Assert::IsTrue(pair.answerer.ReadFinish(pair.finish, payload));
    Assert::IsTrue(payload == pair.starterPayload);
    const auto ofCopy = copy.TakeKeys();
    const auto ofFirst = pair.answerer.TakeKeys();
    Assert::IsTrue(ofCopy && ofFirst && std::ranges::equal(ofCopy->sendKey.View(), ofFirst->sendKey.View()));
  }

  TEST_METHOD(PointOfSmallOrderIsRefused)
  {
    Pair fromStarter;
    Assert::IsTrue(fromStarter.starter.WriteHello(fromStarter.hello));
    std::ranges::fill(std::span(fromStarter.hello).first<32>(), std::uint8_t{0});
    Assert::IsTrue(fromStarter.answerer.ReadHello(fromStarter.hello));
    Assert::IsFalse(fromStarter.answerer.WriteReply(fromStarter.answererPayload, fromStarter.reply));

    Pair fromAnswerer;
    fromAnswerer.WriteReply();
    std::ranges::fill(std::span(fromAnswerer.reply).first<32>(), std::uint8_t{0});
    Bytes payload(fromAnswerer.answererPayload.size());
    Assert::IsFalse(fromAnswerer.starter.ReadReply(fromAnswerer.reply, payload));
  }

  TEST_METHOD(KemKeyOutOfRangeIsRefused)
  {
    // A coefficient of 4095 is above the modulus, which FIPS 203 has the sender of a secret refuse.
    Pair pair;
    Assert::IsTrue(pair.starter.WriteHello(pair.hello));
    pair.hello[32] = 0xff;
    pair.hello[33] |= 0x0fu;
    Assert::IsTrue(pair.answerer.ReadHello(pair.hello));
    Assert::IsFalse(pair.answerer.WriteReply(pair.answererPayload, pair.reply));
  }

  TEST_METHOD(WrongSizesAreRefused)
  {
    for (const std::size_t byteCount : {std::size_t{0}, REPLY_OVERHEAD_BYTES - 1, REPLY_OVERHEAD_BYTES + 1})
    {
      Pair writing;
      writing.SendHello();
      Bytes reply(byteCount);
      Assert::IsFalse(writing.answerer.WriteReply({}, reply));

      Pair reading;
      reading.SendHello();
      Assert::IsFalse(reading.starter.ReadReply(reply, {}));
    }
    for (const std::size_t byteCount : {std::size_t{0}, FINISH_OVERHEAD_BYTES - 1, FINISH_OVERHEAD_BYTES + 1})
    {
      Pair pair;
      pair.WriteReply();
      Bytes payload(pair.answererPayload.size());
      Assert::IsTrue(pair.starter.ReadReply(pair.reply, payload));
      Bytes finish(byteCount);
      Assert::IsFalse(pair.starter.WriteFinish({}, finish));
      Assert::IsFalse(pair.answerer.ReadFinish(finish, {}));
    }
  }

  TEST_METHOD(StepsOutOfOrderAreRefused)
  {
    Pair answererStarts;
    Assert::IsFalse(answererStarts.answerer.WriteHello(answererStarts.hello));
    // Even the right step is refused after that.
    Assert::IsTrue(answererStarts.starter.WriteHello(answererStarts.hello));
    Assert::IsFalse(answererStarts.answerer.ReadHello(answererStarts.hello));

    Pair helloTwice;
    helloTwice.SendHello();
    Assert::IsFalse(helloTwice.starter.WriteHello(helloTwice.hello));

    Pair finishFirst;
    finishFirst.SendHello();
    Assert::IsFalse(finishFirst.starter.WriteFinish(finishFirst.starterPayload, finishFirst.finish));
  }

  TEST_METHOD(OwnMessageSentBackIsRefused)
  {
    Pair pair;
    pair.WriteFinish();
    Bytes payload(pair.starterPayload.size());
    Assert::IsFalse(pair.starter.ReadFinish(pair.finish, payload));
  }
};

} // namespace Neuron::CryptoTests
