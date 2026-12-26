// Tests/BrokerCoreTests/RootKeyMakerTests.cpp
//
// The steps in which a root key is made on a security key (ADR-146). The test answers each question as the part that asks
// would after it judged the answer (SecurityKeyQuestionTests.cpp and SecurityKeyAskerTests.cpp are about that part).
#include "pch.h"

#include "BrokerCore/RootKeyMaker.h"
#include "Tests/BrokerCoreTests/SecurityKeySays.h"
#include "Tools/SimulatedPlatform/Simulation.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using BrokerCore::RootKeyNotMade;
using BrokerCore::RootKeyStep;
using BrokerCore::SecurityKeyFault;
using Crypto::SecurityKeyPurpose;
using Encoding::SecurityKeyAskKind;

const Platform::UdpAddress ADDRESS = Platform::Ipv4Address({10, 0, 0, 1}, 0);

/// Another credential for each use, as a key makes them.
BrokerCore::SecurityKeyCredential NewCredential(SecurityKeyPurpose _purpose)
{
  return SaidCredential(_purpose, static_cast<std::uint8_t>(0x20 + static_cast<unsigned>(_purpose)));
}

BrokerCore::KnownRootKey Known(std::uint8_t _number, bool _isIdKnown = true, bool _isStanding = true)
{
  BrokerCore::KnownRootKey known{.name = SaidSubject(_number),
                                 .isStanding = _isStanding,
                                 .signing = SaidCredential(SecurityKeyPurpose::Signing, _number),
                                 .recovery = std::nullopt,
                                 .unlocking = std::nullopt};
  if (!_isIdKnown)
  {
    known.signing.id.clear();
  }
  return known;
}

class Scene
{
private:
  SimulatedPlatform::SeededChoices m_choices{1};
  SimulatedPlatform::Simulation m_simulation{m_choices, {}};

public:
  std::vector<BrokerCore::SecurityKeyQuestion> questions;
  std::vector<RootKeyStep> steps;
  std::vector<std::pair<Crypto::Hash256, std::vector<std::uint8_t>>> learned;
  std::vector<BrokerCore::RootKeyMaker::Result> ends;
  bool isAskRefused = false;
  BrokerCore::RootKeyMaker maker{PortOfAMachine(), HostOf()};

  void Answer(BrokerCore::SecurityKeyResult&& _result)
  {
    Assert::IsTrue(static_cast<bool>(m_onResult));
    std::exchange(m_onResult, nullptr)(std::move(_result));
  }

  /// What an honest key says to the question that is out.
  void AnswerWell()
  {
    const BrokerCore::SecurityKeyQuestion& question = questions.back();
    switch (question.kind)
    {
    case SecurityKeyAskKind::MakeCredential:
      Answer(BrokerCore::CredentialMade{NewCredential(question.purpose)});
      return;
    case SecurityKeyAskKind::Sign:
      Answer(BrokerCore::SignedBySecurityKey{
        .credential = 0, .signature = {1}, .id = question.credentials[0].id.empty() ? SaidBytes(16, 0x77) : question.credentials[0].id});
      return;
    case SecurityKeyAskKind::GiveSecret:
      Answer(BrokerCore::SecretOfSecurityKey{});
      return;
    }
  }

  void RequireEnd(const RootKeyNotMade& _expected) const
  {
    Assert::AreEqual<std::size_t>(1, ends.size());
    Assert::IsTrue(!ends[0].has_value());
    Assert::IsTrue(ends[0].error() == _expected);
    Assert::IsFalse(maker.IsMaking());
  }

private:
  Platform::Port& PortOfAMachine()
  {
    m_simulation.AddProgram("ByHand", {});
    return m_simulation.PortOf(m_simulation.Launch(m_simulation.AddMachine({&ADDRESS, 1}), "ByHand", {}));
  }

  BrokerCore::RootKeyMaker::Host HostOf()
  {
    return {.ask =
              [this](BrokerCore::SecurityKeyQuestion&& _question, std::function<void(BrokerCore::SecurityKeyResult&&)>&& _onResult)
            {
              if (isAskRefused)
              {
                return false;
              }
              questions.push_back(std::move(_question));
              m_onResult = std::move(_onResult);
              return true;
            },
            .giveUp = [this] { Answer(std::unexpected(SecurityKeyFault::GivenUp)); },
            .onStep = [this](const RootKeyStep& _step) { steps.push_back(_step); },
            .onLearned = [this](const Crypto::Hash256& _rootKey, const std::vector<std::uint8_t>& _id)
            { learned.emplace_back(_rootKey, _id); },
            .onEnd = [this](BrokerCore::RootKeyMaker::Result&& _result) { ends.push_back(std::move(_result)); }};
  }

  std::function<void(BrokerCore::SecurityKeyResult&&)> m_onResult;
};

} // namespace

TEST_CLASS(RootKeyMakerTests)
{
public:
  TEST_METHOD(ANewRootKeyIsThreeCredentialsAndEachIsUsedOnce)
  {
    Scene scene;
    BrokerCore::KnownRootKey other = Known(3);
    other.recovery = SaidCredential(SecurityKeyPurpose::RecoverySecret, 4);
    Assert::IsTrue(scene.maker.Make({Known(1), other}, false));
    Assert::IsFalse(scene.maker.Make({}, false)); // one at a time
    constexpr std::array KINDS{SecurityKeyAskKind::MakeCredential, SecurityKeyAskKind::MakeCredential, SecurityKeyAskKind::MakeCredential,
                               SecurityKeyAskKind::Sign,           SecurityKeyAskKind::GiveSecret,     SecurityKeyAskKind::GiveSecret};
    constexpr std::array PURPOSES{SecurityKeyPurpose::Signing, SecurityKeyPurpose::RecoverySecret, SecurityKeyPurpose::UnlockingSecret};
    constexpr std::array<std::size_t, 3> EXCLUDED{2, 1, 0};
    std::set<Crypto::Hash256> subjects;
    for (std::uint32_t index = 0; index < BrokerCore::ROOT_KEY_MAKING_STEPS; ++index)
    {
      Assert::IsTrue(scene.ends.empty());
      const BrokerCore::SecurityKeyQuestion& question = scene.questions.back();
      const SecurityKeyPurpose purpose = PURPOSES[index % 3];
      Assert::IsTrue(question.kind == KINDS[index] && question.purpose == purpose && question.isPinRequired);
      Assert::IsTrue(subjects.insert(question.subject).second);
      Assert::AreEqual(question.kind == SecurityKeyAskKind::GiveSecret, question.fresh != decltype(question.fresh){});
      if (index < 3)
      {
        Assert::AreEqual(EXCLUDED[index], question.credentials.size());
      }
      else
      {
        Assert::IsTrue(question.credentials == std::vector{NewCredential(purpose)});
      }
      Assert::IsTrue(scene.steps.back() ==
                     RootKeyStep{.isSwap = false, .rootKey = std::nullopt, .step = index + 1, .stepCount = 6, .mayLeaveEntry = true});
      std::array<std::uint8_t, Encoding::SECURITY_KEY_ASK_BYTES> bytes{};
      Assert::IsTrue(BrokerCore::WriteAsk(question, bytes));
      scene.AnswerWell();
    }
    Assert::AreEqual<std::size_t>(1, scene.ends.size());
    Assert::AreEqual<std::size_t>(6, scene.questions.size());
    Assert::IsTrue(scene.ends[0].has_value());
    Assert::IsTrue(*scene.ends[0] == BrokerCore::RootKeyCredentials{.signing = NewCredential(SecurityKeyPurpose::Signing),
                                                                    .recovery = NewCredential(SecurityKeyPurpose::RecoverySecret),
                                                                    .unlocking = NewCredential(SecurityKeyPurpose::UnlockingSecret)});
    Assert::IsFalse(scene.maker.IsMaking());
  }

  TEST_METHOD(ARootKeyWhoseIdNobodyKnowsIsAskedFirstAndThenTakenOut)
  {
    Scene scene;
    Assert::IsTrue(scene.maker.Make({Known(5, false, false), Known(1), Known(2, false)}, false));
    // By itself, with the PIN, and by its name to the person. The one that counts no more may be lost, and isn't asked.
    Assert::IsTrue(scene.questions[0].kind == SecurityKeyAskKind::Sign && scene.questions[0].isPinRequired);
    Assert::IsTrue(scene.questions[0].credentials == std::vector{Known(2, false).signing});
    Assert::IsTrue(scene.steps[0] ==
                   RootKeyStep{.isSwap = false, .rootKey = Known(2).name, .step = 1, .stepCount = 7, .mayLeaveEntry = false});
    scene.maker.GoOn(); // nothing was asked for that
    scene.AnswerWell();
    Assert::IsTrue(scene.learned == std::vector{std::pair{Known(2).name, SaidBytes(16, 0x77)}});
    Assert::IsTrue(scene.steps[1] ==
                   RootKeyStep{.isSwap = true, .rootKey = std::nullopt, .step = 2, .stepCount = 7, .mayLeaveEntry = false});
    Assert::AreEqual<std::size_t>(1, scene.questions.size());
    scene.maker.GoOn();
    // The ID that was learned keeps that key from becoming the new one.
    Assert::IsTrue(scene.questions[1].kind == SecurityKeyAskKind::MakeCredential);
    Assert::AreEqual<std::size_t>(2, scene.questions[1].credentials.size());
    Assert::IsTrue(std::ranges::contains(scene.questions[1].credentials, SaidBytes(16, 0x77), &BrokerCore::SecurityKeyCredential::id));
    for (int step = 0; step < 6; ++step)
    {
      scene.AnswerWell();
    }
    Assert::IsTrue(scene.ends.size() == 1 && scene.ends[0].has_value());
  }

  TEST_METHOD(ThatNobodyCanTellIsSaidAndGoneOnWithOnlyWhenAllowed)
  {
    Scene scene;
    Assert::IsTrue(scene.maker.Make({Known(2, false)}, false));
    scene.maker.GiveUp();
    scene.RequireEnd({.fault = SecurityKeyFault::GivenUp, .isOtherUnknown = true, .mayLeaveEntry = false});
    Assert::IsTrue(scene.maker.Make({Known(2, false)}, true));
    Assert::IsTrue(scene.questions.back().kind == SecurityKeyAskKind::MakeCredential);
    Assert::IsTrue(scene.questions.back().credentials.empty());
  }

  TEST_METHOD(EachEndSaysWhetherAnEntryMayBeLeftOnTheKey)
  {
    const auto end = [](int _wellAnswered, SecurityKeyFault _fault)
    {
      Scene scene;
      Assert::IsTrue(scene.maker.Make({Known(1)}, false));
      for (int step = 0; step < _wellAnswered; ++step)
      {
        scene.AnswerWell();
      }
      scene.Answer(std::unexpected(_fault));
      Assert::AreEqual<std::size_t>(1, scene.ends.size());
      Assert::IsTrue(!scene.ends[0].has_value() && scene.ends[0].error().fault == _fault && !scene.ends[0].error().isOtherUnknown);
      return scene.ends[0].error().mayLeaveEntry;
    };
    Assert::IsFalse(end(0, SecurityKeyFault::AlreadyHeld));
    Assert::IsFalse(end(0, SecurityKeyFault::KeyFull));
    Assert::IsFalse(end(0, SecurityKeyFault::GivenUp));
    Assert::IsFalse(end(0, SecurityKeyFault::NoScreen));
    Assert::IsTrue(end(0, SecurityKeyFault::NotAnAnswer));
    Assert::IsTrue(end(0, SecurityKeyFault::NotASecurityKey));
    for (int step = 1; step < 6; ++step)
    {
      Assert::IsTrue(end(step, SecurityKeyFault::GivenUp));
    }
  }

  TEST_METHOD(AnAnswerToAnotherQuestionEndsIt)
  {
    Scene scene;
    Assert::IsTrue(scene.maker.Make({}, false));
    scene.Answer(BrokerCore::SecretOfSecurityKey{});
    scene.RequireEnd({.fault = SecurityKeyFault::NotAnAnswer, .isOtherUnknown = false, .mayLeaveEntry = true});
  }

  TEST_METHOD(AskedTooOftenItAsksAgainAndNotWithoutEnd)
  {
    Scene scene;
    Assert::IsTrue(scene.maker.Make({}, false));
    for (std::uint32_t tries = 1; tries < BrokerCore::ROOT_KEY_TOO_SOON_TRIES; ++tries)
    {
      scene.Answer(std::unexpected(SecurityKeyFault::TooSoon));
      Assert::IsTrue(scene.ends.empty());
    }
    scene.AnswerWell();
    Assert::IsTrue(scene.questions.back().purpose == SecurityKeyPurpose::RecoverySecret);
    for (std::uint32_t tries = 0; tries < BrokerCore::ROOT_KEY_TOO_SOON_TRIES; ++tries)
    {
      scene.Answer(std::unexpected(SecurityKeyFault::TooSoon));
    }
    scene.RequireEnd({.fault = SecurityKeyFault::TooSoon, .isOtherUnknown = false, .mayLeaveEntry = true});
  }

  TEST_METHOD(GivenUpBetweenTwoKeysItAsksNothingMore)
  {
    Scene scene;
    Assert::IsTrue(scene.maker.Make({Known(2, false)}, false));
    scene.AnswerWell();
    scene.maker.GiveUp();
    scene.RequireEnd({.fault = SecurityKeyFault::GivenUp, .isOtherUnknown = false, .mayLeaveEntry = false});
    scene.maker.GoOn();
    scene.maker.GiveUp();
    Assert::AreEqual<std::size_t>(1, scene.questions.size());
    Assert::AreEqual<std::size_t>(1, scene.ends.size());
  }

  TEST_METHOD(AQuestionThatIsNotTakenEndsItAtOnce)
  {
    Scene scene;
    scene.isAskRefused = true;
    Assert::IsTrue(scene.maker.Make({}, false));
    scene.RequireEnd({.fault = SecurityKeyFault::NotAsked, .isOtherUnknown = false, .mayLeaveEntry = true});
  }

  TEST_METHOD(TheKeysThatStandAreAlwaysNamedAndTheOthersAsFarAsThereIsRoom)
  {
    Scene scene;
    std::vector<BrokerCore::KnownRootKey> known;
    for (std::uint8_t number = 1; number <= 10; ++number)
    {
      known.push_back(Known(number, true, number > 7));
    }
    Assert::IsTrue(scene.maker.Make(std::move(known), false));
    const auto& named = scene.questions[0].credentials;
    Assert::AreEqual(Encoding::SECURITY_KEY_CREDENTIALS_MAX, named.size());
    for (std::uint8_t number = 8; number <= 10; ++number)
    {
      Assert::IsTrue(std::ranges::contains(named, Known(number).signing));
    }
  }

  TEST_METHOD(ASignatureTakesThePinWhereTheIdIsNotKnown)
  {
    Assert::IsFalse(BrokerCore::AskToSign(Known(1).signing, SaidSubject(), false).isPinRequired);
    Assert::IsTrue(BrokerCore::AskToSign(Known(1).signing, SaidSubject(), true).isPinRequired);
    Assert::IsTrue(BrokerCore::AskToSign(Known(1, false).signing, SaidSubject(), false).isPinRequired);
    const Encoding::KeyGroup group = BrokerCore::GroupOf(Known(1).signing);
    Assert::IsTrue(group.keys.size() == 1 && group.keys[0].algorithm == 4 && group.keys[0].bytes.size() == 97);
    Assert::IsTrue(Encoding::NameOf(group).has_value());
  }
};

} // namespace Neuron::BrokerCoreTests
