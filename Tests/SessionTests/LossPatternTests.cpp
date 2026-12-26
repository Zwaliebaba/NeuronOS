// Tests/SessionTests/LossPatternTests.cpp
//
// *Unreachable* promises that nothing was sent (Design/Failure.md, "Outcomes"). Here one request is made under every
// pattern of what can become of the first datagrams, whoever sends them, and each run is held to these:
//
//   it ends once, at its deadline at the latest
//   unreachable: not a byte of it was handed to the gate, and timed out: some of it was
//   answered: with the answer
//   the other machine is handed the request at most once, and not at all when it was unreachable
//
// From the knock to the answer there are nine messages, when nothing is lost. So nine have a fate of their own on a new
// connection that is then cut. Every pattern makes its own keys, which takes a Debug build a minute and a half for 1,000. So
// there are eight when the link stays, seven on a connection that is there, and three when there are four fates. With
// NEURON_EVERY_LOSS_PATTERN there are ten and five, which is what to run after a change to the session.
#include "pch.h"
#include "CppUnitTest.h"
#include "Session/Endpoint.h"
#include "Tests/SessionTests/SimulatedLink.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SessionTests
{
namespace
{

using Session::RequestOutcome;

#ifdef NEURON_EVERY_LOSS_PATTERN
constexpr std::uint32_t LOSSES_OF_NEW = 10;
constexpr std::uint32_t LOSSES_AND_THEN_NONE = 10;
constexpr std::uint32_t LOSSES = 10;
constexpr std::uint32_t FATES = 5;
#else
constexpr std::uint32_t LOSSES_OF_NEW = 9;
constexpr std::uint32_t LOSSES_AND_THEN_NONE = 8;
constexpr std::uint32_t LOSSES = 7;
constexpr std::uint32_t FATES = 3;
#endif

enum class Before : std::uint8_t
{
  Nothing,
  Silence, // a connection that has been silent for longer than a sign of life holds
  OldKeys  // a connection with an unanswered request, whose keys are about to be renewed
};

struct Situation
{
  std::uint64_t fateCount;    // of what may become of a datagram: arrives, lost, arrives twice, arrives late
  std::uint32_t patternCount; // how many datagrams have a fate of their own. The pieces of one handshake message share one
  bool isLinkCutAfterwards;
  Before before;
  std::size_t requestBytes;
};

constexpr std::uint8_t REQUEST_BYTE = 9;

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

/// Whether it holds a piece of a handshake message that is not the first.
[[nodiscard]] bool IsLaterPiece(const Bytes& _bytes)
{
  const auto datagram = Encoding::ReadDatagram(_bytes);
  return datagram && std::visit(
                       []<class Kind>(const Kind& _kind)
                       {
                         if constexpr (requires { _kind.place.index; })
                         {
                           return _kind.place.index != 0;
                         }
                         else
                         {
                           return false;
                         }
                       },
                       *datagram);
}

[[nodiscard]] RequestOutcome RunPattern(const Situation& _situation, std::uint64_t _pattern)
{
  static constexpr std::uint64_t TIME_LEFT = 3 * SECOND;
  SimulatedLink link;
  if (_situation.before == Before::Silence)
  {
    link.Ask(0, 1, {1}, SECOND);
    link.Run(20 * SECOND);
  }
  else if (_situation.before == Before::OldKeys)
  {
    link.onArrived = [](SimulatedLink& _link, std::uint8_t _machine, const Session::RequestArrived& _request)
    {
      if (_request.request.front() == REQUEST_BYTE)
      {
        _link.AnswerWithTheSame(_machine, _request);
      }
    };
    link.Ask(0, 1, {1}, 3 * Session::NEW_KEYS_NANOSECONDS);
    link.RunUntil(UINT64_MAX, [&link] { return !link.machines[1]->arrived.empty(); });
    // The connection was opened two or three trips ago, so the handshake begins within the next ones.
    link.Run(Session::NEW_KEYS_NANOSECONDS - 3 * ONE_WAY_NANOSECONDS);
  }
  const std::size_t arrivedBefore = link.machines[1]->arrived.size();
  std::uint32_t datagramCount = 0;
  Fate fate;
  link.fateOf = [&, rest = _pattern](std::uint8_t, std::uint8_t, const Bytes& _bytes) mutable
  {
    if (IsLaterPiece(_bytes))
    {
      return fate;
    }
    if (datagramCount >= _situation.patternCount)
    {
      fate = _situation.isLinkCutAfterwards ? Fate{} : Fate{ONE_WAY_NANOSECONDS};
      return fate;
    }
    ++datagramCount;
    fate = FateOf(rest % _situation.fateCount);
    rest /= _situation.fateCount;
    return fate;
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
  TEST_METHOD(EveryLossOfTheFirstMessagesAndThenACut)
  {
    RequireEveryOutcome(RunEveryPattern(
      {.fateCount = 2, .patternCount = LOSSES_OF_NEW, .isLinkCutAfterwards = true, .before = Before::Nothing, .requestBytes = 3}));
  }

  TEST_METHOD(EveryLossOfTheFirstMessagesAndThenNone)
  {
    const OutcomeCounts counts = RunEveryPattern(
      {.fateCount = 2, .patternCount = LOSSES_AND_THEN_NONE, .isLinkCutAfterwards = false, .before = Before::Nothing, .requestBytes = 3});
    Assert::IsTrue(counts[0] > counts[1] + counts[2]);
  }

  TEST_METHOD(EveryLossOnASilentConnectionAndThenACut)
  {
    RequireEveryOutcome(
      RunEveryPattern({.fateCount = 2, .patternCount = LOSSES, .isLinkCutAfterwards = true, .before = Before::Silence, .requestBytes = 3}));
  }

  TEST_METHOD(EveryLossOfARequestInPiecesAndThenACut)
  {
    RequireEveryOutcome(RunEveryPattern(
      {.fateCount = 2, .patternCount = LOSSES, .isLinkCutAfterwards = true, .before = Before::Silence, .requestBytes = 1200}));
  }

  TEST_METHOD(EveryLossRepeatAndDelayOfTheFirstMessagesAndThenACut)
  {
    static_cast<void>(
      RunEveryPattern({.fateCount = 4, .patternCount = FATES, .isLinkCutAfterwards = true, .before = Before::Nothing, .requestBytes = 3}));
  }

  TEST_METHOD(EveryLossRepeatAndDelayOfTheFirstMessagesAndThenNone)
  {
    static_cast<void>(RunEveryPattern(
      {.fateCount = 4, .patternCount = FATES, .isLinkCutAfterwards = false, .before = Before::Silence, .requestBytes = 3000}));
  }

  TEST_METHOD(EveryLossWhileTheKeysAreRenewedAndThenNone)
  {
    const OutcomeCounts counts = RunEveryPattern(
      {.fateCount = 2, .patternCount = LOSSES, .isLinkCutAfterwards = false, .before = Before::OldKeys, .requestBytes = 3000});
    Assert::AreEqual(std::size_t{0}, counts[2], L"a request was lost with the old keys");
  }

  TEST_METHOD(EveryLossWhileTheKeysAreRenewedAndThenACut)
  {
    const OutcomeCounts counts =
      RunEveryPattern({.fateCount = 2, .patternCount = LOSSES, .isLinkCutAfterwards = true, .before = Before::OldKeys, .requestBytes = 3});
    Assert::IsTrue(counts[1] + counts[2] != 0);
  }
};

} // namespace Neuron::SessionTests
