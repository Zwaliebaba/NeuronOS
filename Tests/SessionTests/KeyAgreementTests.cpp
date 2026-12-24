// Tests/SessionTests/KeyAgreementTests.cpp
//
// One handshake as the session speaks it, without a network: who gets keys, and who must not (ADR-074).
#include "pch.h"
#include "CppUnitTest.h"
#include "Encoding/SessionCertificate.h"
#include "Session/KeyAgreement.h"
#include "Tests/SessionTests/SimulatedLink.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SessionTests
{
namespace
{

using Session::Agreed;
using Session::KeyAgreement;

constexpr std::uint64_t STARTER_ID = 11;
constexpr std::uint64_t ANSWERER_ID = 22;

/// Two machines, and the handshake between them up to the reply.
struct Meeting
{
  Meeting()
    : starter(KeyAgreement::Start(starterIdentity, starterRandomness, STARTER_ID))
  {
    Assert::IsTrue(starter != nullptr);
    answerer = KeyAgreement::Answer(answererIdentity, answererRandomness, starter->Message(), STARTER_ID, ANSWERER_ID);
    Assert::IsTrue(answerer != nullptr);
  }

  [[nodiscard]] std::optional<Agreed> TakeReply(const Bytes& _reply) const
  {
    std::optional<Session::PeerName> another;
    return starter->TakeReply(_reply, ANSWERER_ID, DeviceName(1), another);
  }

  PlainIdentity starterIdentity{0};
  PlainIdentity answererIdentity{1};
  SeededRandomness starterRandomness{1};
  SeededRandomness answererRandomness{2};
  std::unique_ptr<KeyAgreement> starter;
  std::unique_ptr<KeyAgreement> answerer;
};

[[nodiscard]] bool AreSame(std::span<const std::uint8_t> _one, std::span<const std::uint8_t> _other)
{
  return std::ranges::equal(_one, _other);
}

} // namespace

TEST_CLASS(KeyAgreementTests)
{
public:
  TEST_METHOD(BothEndsKnowEachOtherAndHaveTheSameKeys)
  {
    const Meeting meeting;
    const auto taken = meeting.TakeReply(meeting.answerer->Message());
    const Agreed& starters = Held(taken);
    Assert::IsTrue(starters.peer == DeviceName(1));
    const auto finished = meeting.answerer->TakeFinish(starters.finish);
    const Agreed& answerers = Held(finished);
    Assert::IsTrue(answerers.peer == DeviceName(0) && answerers.finish.empty());
    Assert::IsTrue(AreSame(starters.keys.sendKey.View(), answerers.keys.receiveKey.View()));
    Assert::IsTrue(AreSame(starters.keys.receiveKey.View(), answerers.keys.sendKey.View()));
    Assert::IsFalse(AreSame(starters.keys.sendKey.View(), starters.keys.receiveKey.View()));
  }

  TEST_METHOD(AForgedReplyIsRefusedAndTheRealOneStillTaken)
  {
    const Meeting meeting;
    const Bytes reply = meeting.answerer->Message();
    const Bytes hello = meeting.starter->Message();
    for (std::size_t place = 0; place < reply.size(); place += 37)
    {
      Bytes forged = reply;
      forged[place] ^= 1u;
      Assert::IsFalse(meeting.TakeReply(forged).has_value());
    }
    for (const std::size_t byteCount : {std::size_t{0}, std::size_t{1}, std::size_t{2}, std::size_t{1201}, reply.size() - 1})
    {
      Assert::IsFalse(meeting.TakeReply(Bytes(reply.begin(), reply.begin() + static_cast<std::ptrdiff_t>(byteCount))).has_value());
    }
    Assert::IsTrue(meeting.starter->Message() == hello, L"the hello has to stay the same for as long as it is sent again");
    Assert::IsTrue(meeting.TakeReply(reply).has_value());
  }

  TEST_METHOD(AForgedFinishIsRefusedAndTheRealOneStillTaken)
  {
    const Meeting meeting;
    const Bytes reply = meeting.answerer->Message();
    const auto taken = meeting.TakeReply(reply);
    const Agreed& starters = Held(taken);
    for (std::size_t place = 0; place < starters.finish.size(); place += 7)
    {
      Bytes forged = starters.finish;
      forged[place] ^= 1u;
      Assert::IsFalse(meeting.answerer->TakeFinish(forged).has_value());
    }
    Assert::IsFalse(meeting.answerer->TakeFinish({}).has_value());
    Assert::IsTrue(meeting.answerer->Message() == reply, L"the reply has to stay the same for as long as it is sent again");
    Assert::IsTrue(meeting.answerer->TakeFinish(starters.finish).has_value());
  }

  TEST_METHOD(AReplyFromAnotherDeviceGetsNoFinish)
  {
    const Meeting meeting;
    std::optional<Session::PeerName> another;
    Assert::IsFalse(meeting.starter->TakeReply(meeting.answerer->Message(), ANSWERER_ID, DeviceName(2), another).has_value());
    Assert::IsTrue(another == DeviceName(1), L"the starter is not told who answered instead");
    Assert::IsTrue(meeting.TakeReply(meeting.answerer->Message()).has_value());
  }

  TEST_METHOD(TheConnectionsIdsAreAuthenticated)
  {
    const Meeting meeting;
    std::optional<Session::PeerName> another;
    Assert::IsFalse(meeting.starter->TakeReply(meeting.answerer->Message(), ANSWERER_ID + 1, DeviceName(1), another).has_value());
    Assert::IsFalse(another.has_value());

    // A hello whose ID was changed on the way: the reply says to whom the answerer thinks it speaks.
    PlainIdentity identity(1);
    SeededRandomness randomness(3);
    const auto misled = KeyAgreement::Answer(identity, randomness, meeting.starter->Message(), STARTER_ID + 1, ANSWERER_ID);
    Assert::IsTrue(misled != nullptr);
    Assert::IsFalse(meeting.TakeReply(misled->Message()).has_value());
  }

  TEST_METHOD(AProofIsForOneSessionKey)
  {
    // The answerer shows a proof that belongs to another key, as somebody who copied a certificate would.
    Meeting meeting;
    PlainIdentity thief(1);
    auto stolen = std::make_shared<Session::OwnSessionKey>();
    std::ranges::fill(stolen->privateKey.Fill(), std::uint8_t{99});
    stolen->proof = thief.ownKey->proof;
    thief.ownKey = std::move(stolen);
    SeededRandomness randomness(4);
    const auto answerer = KeyAgreement::Answer(thief, randomness, meeting.starter->Message(), STARTER_ID, ANSWERER_ID);
    Assert::IsTrue(answerer != nullptr);
    Assert::IsFalse(meeting.TakeReply(answerer->Message()).has_value());
  }

  TEST_METHOD(AnotherVersionIsRefused)
  {
    const Meeting meeting;
    Bytes hello = meeting.starter->Message();
    PlainIdentity identity(1);
    SeededRandomness randomness(3);
    for (const std::uint8_t version : {std::uint8_t{0}, std::uint8_t{1}, std::uint8_t{3}})
    {
      hello[0] = version;
      Assert::IsTrue(KeyAgreement::Answer(identity, randomness, hello, STARTER_ID, ANSWERER_ID) == nullptr);
    }
    Assert::IsTrue(KeyAgreement::Answer(identity, randomness, {}, STARTER_ID, ANSWERER_ID) == nullptr);
    hello[0] = 2;
    hello.push_back(0);
    Assert::IsTrue(KeyAgreement::Answer(identity, randomness, hello, STARTER_ID, ANSWERER_ID) == nullptr);
  }

  TEST_METHOD(AKeyThatChangesMeanwhileDoesNotStopAHandshake)
  {
    Meeting meeting;
    meeting.starterIdentity.ChangeKey(1);
    meeting.answererIdentity.ChangeKey(1);
    const auto taken = meeting.TakeReply(meeting.answerer->Message());
    const Agreed& starters = Held(taken);
    Assert::IsTrue(meeting.answerer->TakeFinish(starters.finish).has_value());
  }

  TEST_METHOD(WithoutAKeyOrRandomnessThereIsNoHandshake)
  {
    PlainIdentity identity(0);
    SeededRandomness randomness(1);
    randomness.isBroken = true;
    Assert::IsTrue(KeyAgreement::Start(identity, randomness, STARTER_ID) == nullptr);
    randomness.isBroken = false;
    identity.ownKey = nullptr;
    Assert::IsTrue(KeyAgreement::Start(identity, randomness, STARTER_ID) == nullptr);
  }
};

} // namespace Neuron::SessionTests
