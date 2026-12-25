// Tests/SimulatedPlatformTests/SecurityKeyTests.cpp
//
// A question to a security key on the simulated platform (ADR-146). What makes a question or an answer one is the same
// code as the real port's, and is tested with it.
#include "pch.h"

#include "Platform/SecurityKey.h"
#include "Tests/SimulatedPlatformTests/HandDriven.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SimulatedPlatformTests
{

namespace
{

using Platform::PortFault;
using Platform::SecurityKeyOutcome;

constexpr std::array<std::uint8_t, 16> ID{};
constexpr std::array<std::span<const std::uint8_t>, 1> NAMED{ID};

Platform::SecurityKeyQuestion Question()
{
  return {.task = Platform::SecurityKeyTask::Sign,
          .name = "trial.invalid",
          .title = "A trial",
          .clientData = ID,
          .credentials = NAMED,
          .number = {},
          .isPinRequired = true};
}

/// The process that asks, at the window of another.
HandDriven::Child StartAsker(HandDriven& _driven)
{
  using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  const auto shown = _driven.Start({}, {.display = true});
  const auto started = _driven.Launcher().StartProcess({BY_HAND, {}, {}, {.securityKeys = true}, shown.id});
  Assert::IsTrue(started.has_value());
  const auto number = _driven.Simulation().Running(_driven.Machine(), BY_HAND).back();
  return {*started, number, _driven.Simulation().PortOf(number)};
}

} // namespace

TEST_CLASS(SecurityKeyTests)
{
public:
  TEST_METHOD(OnlyAProcessGrantedItAsks)
  {
    HandDriven driven;
    const auto without = driven.Start({}, {.network = true, .storage = true, .receivesChannels = true, .display = true});
    ExpectFault(without.port.AskSecurityKey(Question()), PortFault::Denied);
    ExpectFault(driven.Launcher().StartProcess({BY_HAND, {}, {}, {.securityKeys = true}}), PortFault::Invalid);
    ExpectFault(driven.Launcher().StartProcess({BY_HAND, {}, {}, {.display = true, .securityKeys = true}, without.id}), PortFault::Invalid);
    ExpectFault(driven.Launcher().StartProcess({BY_HAND, {}, {}, {}, without.id}), PortFault::Invalid);
  }

  TEST_METHOD(AnAnswerComesWithAllItsParts)
  {
    HandDriven driven;
    const auto asker = StartAsker(driven);
    ExpectFault(asker.port.AskSecurityKey({}), PortFault::Invalid);
    Assert::IsTrue(asker.port.AskSecurityKey(Question()).has_value());
    ExpectFault(asker.port.AskSecurityKey(Question()), PortFault::Exhausted);
    const auto part = [](std::uint8_t _seed) { return Pattern(10u + _seed, _seed); };
    driven.Simulation().ReplySecurityKey(asker.number,
                                         {.credential = part(1), .authenticatorData = part(2), .signature = part(3), .secret = part(4)});
    const auto answered = Next<Platform::SecurityKeyAnswered>(asker.port);
    Assert::IsTrue(answered.outcome == SecurityKeyOutcome::Answered);
    Assert::IsTrue(std::ranges::equal(answered.credential, part(1)));
    Assert::IsTrue(std::ranges::equal(answered.authenticatorData, part(2)));
    Assert::IsTrue(std::ranges::equal(answered.signature, part(3)));
    Assert::IsTrue(std::ranges::equal(answered.secret, part(4)));
    Assert::IsTrue(asker.port.AskSecurityKey(Question()).has_value());
  }

  TEST_METHOD(WhatIsGivenUpStillEnds)
  {
    HandDriven driven;
    const auto asker = StartAsker(driven);
    asker.port.GiveUpSecurityKey(); // nothing to give up
    Assert::IsTrue(asker.port.AskSecurityKey(Question()).has_value());
    ExpectQuiet(asker.port);
    asker.port.GiveUpSecurityKey();
    Assert::IsTrue(Next<Platform::SecurityKeyAnswered>(asker.port).outcome == SecurityKeyOutcome::GivenUp);
    ExpectQuiet(asker.port);
  }
};

} // namespace Neuron::SimulatedPlatformTests
