// Tests/SessionTests/LossPatternTests.cpp
//
// *Unreachable* promises that nothing was sent (Design/Failure.md, "Outcomes"). Here one request is made under every
// pattern of what can become of the first datagrams, whoever sends them, and each run is held to these:
//
//   it ends once, at its deadline at the latest
//   unreachable: not a byte of it was handed to the gate, and timed out: some of it was
//   answered: with the answer
//   the other machine is handed the request at most once, and not at all when it was unreachable
#include "pch.h"
#include "CppUnitTest.h"
#include "Session/Endpoint.h"
#include "Tests/SessionTests/SimulatedLink.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SessionTests
{
namespace
{

using Session::RequestOutcome;

struct Situation
{
  std::uint64_t fateCount;    // of what may become of a datagram: arrives, lost, arrives twice, arrives late
  std::uint32_t patternCount; // how many datagrams have a fate of their own
  bool isLinkCutAfterwards;
  bool isConnectedBefore; // and has been silent for longer than a sign of life holds
  std::size_t requestBytes;
};

using OutcomeCounts = std::array<std::size_t, 3>;

[[nodiscard]] Fate FateOf(std::uint64_t _choice)
{
  switch (_choice)
  {
  case 0:
    return {ONE_WAY_NANOSECONDS};
  case 1:
    return {};
  case 2:
    return {ONE_WAY_NANOSECONDS, 900 * MILLISECOND};
  default:
    return {700 * MILLISECOND};
  }
}

[[nodiscard]] RequestOutcome RunPattern(const Situation& _situation, std::uint64_t _pattern)
{
  static constexpr std::uint64_t TIME_LEFT = 3 * SECOND;
  static constexpr std::uint8_t REQUEST_BYTE = 9;

  SimulatedLink link;
  if (_situation.isConnectedBefore)
  {
    link.Ask(0, 1, {1}, SECOND);
    link.Run(20 * SECOND);
  }
  const std::size_t arrivedBefore = link.machines[1]->arrived.size();
  std::uint32_t datagramCount = 0;
  link.fateOf = [&, rest = _pattern](std::uint8_t, std::uint8_t, const Bytes&) mutable
  {
    if (datagramCount >= _situation.patternCount)
    {
      return _situation.isLinkCutAfterwards ? Fate{} : Fate{ONE_WAY_NANOSECONDS};
    }
    ++datagramCount;
    const std::uint64_t choice = rest % _situation.fateCount;
    rest /= _situation.fateCount;
    return FateOf(choice);
  };

  const std::uint64_t deadline = link.now + TIME_LEFT;
  const Bytes request(_situation.requestBytes, REQUEST_BYTE);
  const auto id = link.Ask(0, 1, request, TIME_LEFT);
  link.Run(2 * TIME_LEFT);

  const Session::RequestEnded* ended = link.EndOf(0, id);
  Assert::IsTrue(ended != nullptr && link.machines[0]->endedAt[id] <= deadline, L"the request did not end in time");
  const bool hasLeft = link.requestBytesSent.contains({std::uint8_t{0}, REQUEST_BYTE});
  const std::size_t arrivedCount = link.machines[1]->arrived.size() - arrivedBefore;
  Assert::IsTrue(arrivedCount <= 1, L"the request was handed over twice");
  Assert::AreEqual(ended->outcome != RequestOutcome::Unreachable, hasLeft, L"unreachable has to mean that nothing was sent");
  Assert::IsTrue(ended->outcome != RequestOutcome::Answered || (arrivedCount == 1 && ended->answer == request));
  return ended->outcome;
}

[[nodiscard]] OutcomeCounts RunEveryPattern(const Situation& _situation)
{
  std::uint64_t patternCount = 1;
  for (std::uint32_t datagram = 0; datagram < _situation.patternCount; ++datagram)
  {
    patternCount *= _situation.fateCount;
  }
  OutcomeCounts counts{};
  for (std::uint64_t pattern = 0; pattern < patternCount; ++pattern)
  {
    ++counts[static_cast<std::size_t>(RunPattern(_situation, pattern))];
  }
  const std::string message = std::to_string(patternCount) + " patterns: " + std::to_string(counts[0]) + " answered, " +
                              std::to_string(counts[1]) + " unreachable, " + std::to_string(counts[2]) + " timed out";
  Logger::WriteMessage(message.c_str());
  return counts;
}

/// Every outcome has to come up, or the patterns did not reach what they are there for.
void RequireEveryOutcome(const OutcomeCounts& _counts)
{
  Assert::IsTrue(_counts[0] != 0 && _counts[1] != 0 && _counts[2] != 0, L"an outcome never came up");
}

} // namespace

TEST_CLASS(LossPatternTests)
{
public:
  TEST_METHOD(EveryLossOfTheFirstTenAndThenACut)
  {
    RequireEveryOutcome(
      RunEveryPattern({.fateCount = 2, .patternCount = 10, .isLinkCutAfterwards = true, .isConnectedBefore = false, .requestBytes = 3}));
  }

  TEST_METHOD(EveryLossOfTheFirstTenAndThenNone)
  {
    const OutcomeCounts counts =
      RunEveryPattern({.fateCount = 2, .patternCount = 10, .isLinkCutAfterwards = false, .isConnectedBefore = false, .requestBytes = 3});
    Assert::IsTrue(counts[0] > counts[1] + counts[2]);
  }

  TEST_METHOD(EveryLossOnASilentConnectionAndThenACut)
  {
    RequireEveryOutcome(
      RunEveryPattern({.fateCount = 2, .patternCount = 10, .isLinkCutAfterwards = true, .isConnectedBefore = true, .requestBytes = 3}));
  }

  TEST_METHOD(EveryLossOfARequestInPiecesAndThenACut)
  {
    RequireEveryOutcome(
      RunEveryPattern({.fateCount = 2, .patternCount = 10, .isLinkCutAfterwards = true, .isConnectedBefore = true, .requestBytes = 3000}));
  }

  TEST_METHOD(EveryLossRepeatAndDelayOfTheFirstFiveAndThenACut)
  {
    static_cast<void>(
      RunEveryPattern({.fateCount = 4, .patternCount = 5, .isLinkCutAfterwards = true, .isConnectedBefore = false, .requestBytes = 3}));
  }

  TEST_METHOD(EveryLossRepeatAndDelayOfTheFirstFiveAndThenNone)
  {
    static_cast<void>(
      RunEveryPattern({.fateCount = 4, .patternCount = 5, .isLinkCutAfterwards = false, .isConnectedBefore = true, .requestBytes = 3000}));
  }
};

} // namespace Neuron::SessionTests
