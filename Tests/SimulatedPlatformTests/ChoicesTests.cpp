// Tests/SimulatedPlatformTests/ChoicesTests.cpp
#include "pch.h"

#include "Tools/SimulatedPlatform/Choices.h"

#include <array>
#include <cstdint>
#include <set>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SimulatedPlatformTests
{

TEST_CLASS(ChoicesTests)
{
public:
  TEST_METHOD(SeededNumbersAreSplitMix64)
  {
    // The generator's published numbers for this seed.
    SimulatedPlatform::SeededNumbers numbers(1234567);
    for (const std::uint64_t expected : std::array<std::uint64_t, 5>{6457827717110365317u, 3203168211198807973u, 9817491932198370423u,
                                                                     4593380528125082431u, 16408922859458223821u})
      Assert::AreEqual<std::uint64_t>(expected, numbers.Next());
  }

  TEST_METHOD(OneSeedGivesOneSequence)
  {
    SimulatedPlatform::SeededChoices first(9);
    SimulatedPlatform::SeededChoices second(9);
    for (int draw = 0; draw < 1000; ++draw)
    {
      const std::uint64_t picked = first.Pick(7);
      Assert::IsTrue(picked < 7 && picked == second.Pick(7));
      const std::uint64_t between = first.Between(10, 20);
      Assert::IsTrue(between >= 10 && between <= 20 && between == second.Between(10, 20));
      Assert::IsTrue(first.Happens(500'000) == second.Happens(500'000));
    }
  }

  TEST_METHOD(WhatIsCertainIsNoDecision)
  {
    SimulatedPlatform::ExploredChoices choices(10);
    Assert::AreEqual<std::uint64_t>(0, choices.Pick(1));
    Assert::IsFalse(choices.Happens(0));
    Assert::IsTrue(choices.Happens(SimulatedPlatform::CERTAIN_PER_MILLION));
    Assert::AreEqual<std::uint64_t>(5, choices.Between(5, 5));
    Assert::IsFalse(choices.NextRun());
  }

  TEST_METHOD(EveryCombinationIsExploredOnce)
  {
    SimulatedPlatform::ExploredChoices choices(10);
    std::set<std::vector<std::uint64_t>> seen;
    do
    {
      // What the first answer is decides how much is asked after it.
      std::vector<std::uint64_t> answers{choices.Pick(3)};
      if (answers.front() == 1)
        answers.push_back(choices.Between(100, 200));
      if (answers.front() == 2)
      {
        answers.push_back(choices.Happens(1) ? 1u : 0u);
        answers.push_back(choices.Pick(4));
      }
      Assert::IsTrue(seen.insert(answers).second);
    } while (choices.NextRun());
    Assert::AreEqual<std::size_t>(1 + 2 + 8, seen.size());
    Assert::AreEqual<std::uint64_t>(11, choices.RunCount());
    Assert::IsTrue(seen.contains({1, 100}) && seen.contains({1, 200}));
    Assert::IsFalse(choices.Truncated() || choices.Diverged());
  }

  TEST_METHOD(DecisionsPastTheBoundAreSaidToBeLeftOut)
  {
    SimulatedPlatform::ExploredChoices choices(2);
    do
    {
      static_cast<void>(choices.Pick(2));
      static_cast<void>(choices.Pick(2));
      Assert::AreEqual<std::uint64_t>(0, choices.Pick(2));
    } while (choices.NextRun());
    Assert::AreEqual<std::uint64_t>(4, choices.RunCount());
    Assert::IsTrue(choices.Truncated());
  }

  TEST_METHOD(ARunThatDoesNotRepeatItselfIsFound)
  {
    SimulatedPlatform::ExploredChoices choices(4);
    std::uint64_t outside = 2;
    do
      static_cast<void>(choices.Pick(outside++));
    while (choices.NextRun() && outside < 5);
    Assert::IsTrue(choices.Diverged());
  }
};

} // namespace Neuron::SimulatedPlatformTests
