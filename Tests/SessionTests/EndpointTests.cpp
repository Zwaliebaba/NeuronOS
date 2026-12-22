// Tests/SessionTests/EndpointTests.cpp
//
// What a session promises, one situation at a time. LossPatternTests tries the first promise on every pattern of loss.
#include "pch.h"
#include "CppUnitTest.h"
#include "Session/Endpoint.h"
#include "Tests/SessionTests/SimulatedLink.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SessionTests
{
namespace
{

using Session::RequestOutcome;

constexpr std::uint8_t ASKER = 0;
constexpr std::uint8_t OTHER = 1;

void RequireOutcome(const SimulatedLink& _link, Session::RequestId _id, RequestOutcome _outcome)
{
  const Session::RequestEnded* ended = _link.EndOf(ASKER, _id);
  Assert::IsTrue(ended != nullptr, L"the request has not ended");
  Assert::AreEqual(static_cast<int>(_outcome), static_cast<int>(ended->outcome));
}

[[nodiscard]] Bytes Pattern(std::size_t _byteCount)
{
  Bytes bytes(_byteCount);
  for (std::size_t index = 0; index < _byteCount; ++index)
  {
    bytes[index] = static_cast<std::uint8_t>((index * 31 + index / 251) & 0xFFu);
  }
  return bytes;
}

/// Loses one datagram in `_oneIn`, and delays each of the others by up to `_spread` more.
[[nodiscard]] auto LossyFate(std::uint64_t _oneIn, std::uint64_t _spread)
{
  return [random = SeededNumbers(7), _oneIn, _spread](std::uint8_t, std::uint8_t, const Bytes&) mutable
  { return random.Next() % _oneIn == 0 ? Fate{} : Fate{ONE_WAY_NANOSECONDS + random.Next() % _spread}; };
}

[[nodiscard]] Fate Lost(std::uint8_t /*_from*/, std::uint8_t /*_to*/, const Bytes& /*_bytes*/)
{
  return {};
}

[[nodiscard]] Fate Arrives(std::uint8_t /*_from*/, std::uint8_t /*_to*/, const Bytes& /*_bytes*/)
{
  return {ONE_WAY_NANOSECONDS};
}

} // namespace

TEST_CLASS(EndpointTests)
{
public:
  TEST_METHOD(ARequestIsAnsweredAfterTheCookieAndTheHandshake)
  {
    SimulatedLink link;
    const std::uint64_t start = link.now;
    const auto id = link.Ask(ASKER, OTHER, {1, 2, 3}, 2 * SECOND);
    link.Run(SECOND);
    RequireOutcome(link, id, RequestOutcome::Answered);
    Assert::IsTrue(link.EndOf(ASKER, id)->answer == Bytes{1, 2, 3});
    // Knock and cookie, hello and reply, finish and ping, request and answer: four round trips, and one for the next. The
    // ping is what shows that the other machine took this one for a device of the owner's.
    Assert::AreEqual(start + 8 * ONE_WAY_NANOSECONDS, link.machines[ASKER]->endedAt[id]);
    Assert::IsTrue(link.machines[OTHER]->arrived.front().device == DeviceName(ASKER));

    const std::uint64_t again = link.now;
    const auto second = link.Ask(ASKER, OTHER, {4}, 2 * SECOND);
    link.Run(SECOND);
    RequireOutcome(link, second, RequestOutcome::Answered);
    Assert::AreEqual(again + 2 * ONE_WAY_NANOSECONDS, link.machines[ASKER]->endedAt[second]);
  }

  TEST_METHOD(TheOtherEndAsksOverTheSameConnection)
  {
    SimulatedLink link;
    link.Ask(ASKER, OTHER, {1}, 2 * SECOND);
    link.Run(SECOND);
    const std::uint64_t start = link.now;
    const auto back = link.Ask(OTHER, ASKER, {2}, 2 * SECOND);
    link.Run(SECOND);
    Assert::IsTrue(link.EndOf(OTHER, back) != nullptr && link.EndOf(OTHER, back)->outcome == RequestOutcome::Answered);
    Assert::AreEqual(start + 2 * ONE_WAY_NANOSECONDS, link.machines[OTHER]->endedAt[back]);
  }

  TEST_METHOD(BothMayBeginAtOnce)
  {
    SimulatedLink link;
    const auto one = link.Ask(ASKER, OTHER, {1}, 2 * SECOND);
    const auto other = link.Ask(OTHER, ASKER, {2}, 2 * SECOND);
    link.Run(2 * SECOND);
    RequireOutcome(link, one, RequestOutcome::Answered);
    Assert::IsTrue(link.EndOf(OTHER, other)->outcome == RequestOutcome::Answered);
  }

  TEST_METHOD(AMachineThatIsNotThereIsUnreachable)
  {
    SimulatedLink link;
    link.machines[OTHER]->isOff = true;
    const std::uint64_t start = link.now;
    const auto patient = link.Ask(ASKER, OTHER, {1}, 60 * SECOND);
    const auto hurried = link.Ask(ASKER, OTHER, {2}, SECOND);
    link.Run(60 * SECOND);
    RequireOutcome(link, patient, RequestOutcome::Unreachable);
    RequireOutcome(link, hurried, RequestOutcome::Unreachable);
    Assert::AreEqual(start + Session::REACH_NANOSECONDS, link.machines[ASKER]->endedAt[patient]);
    Assert::AreEqual(start + SECOND, link.machines[ASKER]->endedAt[hurried]);
    Assert::IsTrue(link.requestBytesSent.empty());
    Assert::IsTrue(link.sentCount <= 12, L"a machine that does not answer is asked a few times and no more");
  }

  TEST_METHOD(AMachineThatFellSilentIsAskedForASignOfLifeFirst)
  {
    SimulatedLink link;
    link.Ask(ASKER, OTHER, {1}, 2 * SECOND);
    link.Run(10 * SECOND);
    link.fateOf = Lost;
    const auto id = link.Ask(ASKER, OTHER, {2}, 60 * SECOND);
    link.Run(60 * SECOND);
    RequireOutcome(link, id, RequestOutcome::Unreachable);
    Assert::IsFalse(link.requestBytesSent.contains({ASKER, std::uint8_t{2}}));

    link.fateOf = Arrives;
    const auto next = link.Ask(ASKER, OTHER, {3}, 5 * SECOND);
    link.Run(5 * SECOND);
    RequireOutcome(link, next, RequestOutcome::Answered);
  }

  TEST_METHOD(ACutThatNobodyHasNoticedEndsAsTimedOut)
  {
    SimulatedLink link;
    link.Ask(ASKER, OTHER, {1}, 2 * SECOND);
    link.Run(SECOND);
    link.fateOf = Lost;
    const std::uint64_t start = link.now;
    const auto id = link.Ask(ASKER, OTHER, {2}, 20 * SECOND);
    link.Run(30 * SECOND);
    RequireOutcome(link, id, RequestOutcome::TimedOut);
    Assert::AreEqual(start + 20 * SECOND, link.machines[ASKER]->endedAt[id]);
  }

  TEST_METHOD(ARequestSurvivesACutShorterThanItsDeadline)
  {
    SimulatedLink link;
    link.Ask(ASKER, OTHER, {1}, 2 * SECOND);
    link.Run(SECOND);
    link.fateOf = Lost;
    const auto id = link.Ask(ASKER, OTHER, Pattern(20'000), 60 * SECOND);
    link.Run(30 * SECOND);
    link.fateOf = Arrives;
    const std::uint64_t back = link.now;
    link.Run(10 * SECOND);
    RequireOutcome(link, id, RequestOutcome::Answered);
    Assert::IsTrue(link.machines[ASKER]->endedAt[id] < back + 3 * SECOND, L"the link's return was noticed late");
    Assert::IsTrue(link.EndOf(ASKER, id)->answer == Pattern(20'000));
  }

  TEST_METHOD(AMachineThatRestartedIsReachedAgain)
  {
    SimulatedLink link;
    link.onArrived = [](SimulatedLink&, std::uint8_t, const Session::RequestArrived&) {};
    const auto unanswered = link.Ask(ASKER, OTHER, {1}, 20 * SECOND);
    link.Run(SECOND);
    link.Restart(OTHER);
    link.onArrived = [](SimulatedLink& _link, std::uint8_t _machine, const Session::RequestArrived& _request)
    { _link.AnswerWithTheSame(_machine, _request); };
    link.Run(6 * SECOND);
    const auto id = link.Ask(ASKER, OTHER, {2}, 5 * SECOND);
    link.Run(20 * SECOND);
    RequireOutcome(link, id, RequestOutcome::Answered);
    // The one that had left stays with its connection. The restarted machine never sees it.
    RequireOutcome(link, unanswered, RequestOutcome::TimedOut);
    Assert::AreEqual(std::size_t{1}, link.machines[OTHER]->arrived.size());
  }

  TEST_METHOD(ALargeMessageComesWholeThroughLossAndDisorder)
  {
    SimulatedLink link;
    link.fateOf = LossyFate(10, 5 * MILLISECOND);
    const Bytes request = Pattern(1'000'000);
    const std::uint64_t start = link.now;
    const auto id = link.Ask(ASKER, OTHER, request, 600 * SECOND);
    link.RunUntil(link.now + 600 * SECOND, [&] { return link.EndOf(ASKER, id) != nullptr; });
    RequireOutcome(link, id, RequestOutcome::Answered);
    Assert::IsTrue(link.machines[OTHER]->arrived.front().request == request);
    Assert::IsTrue(link.EndOf(ASKER, id)->answer == request);
    Logger::WriteMessage((std::to_string(link.sentBytes) + " bytes sent, in " + std::to_string((link.now - start) / MILLISECOND) +
                          " ms, for two messages of 1,000,000")
                           .c_str());
    Assert::IsTrue(link.sentBytes < 4 * request.size(), L"much more was sent than was lost");
  }

  TEST_METHOD(TheLargestMessageFitsAndOneByteMoreDoesNot)
  {
    SimulatedLink link;
    link.isObserved = false;
    link.onArrived = [](SimulatedLink& _link, std::uint8_t _machine, const Session::RequestArrived& _request)
    {
      Assert::AreEqual(Encoding::SESSION_MESSAGE_BYTES_MAX, _request.request.size());
      Assert::IsTrue(_link.At(_machine).Answer(_request.exchange, {7}, _link.now + SECOND));
    };
    const auto id = link.Ask(ASKER, OTHER, Bytes(Encoding::SESSION_MESSAGE_BYTES_MAX, std::uint8_t{1}), 600 * SECOND);
    link.RunUntil(link.now + 600 * SECOND, [&] { return link.EndOf(ASKER, id) != nullptr; });
    RequireOutcome(link, id, RequestOutcome::Answered);
    const auto tooLarge =
      link.At(ASKER).Ask(DeviceName(OTHER), AddressOf(OTHER), Bytes(Encoding::SESSION_MESSAGE_BYTES_MAX + 1), link.now + SECOND, link.now);
    Assert::IsTrue(!tooLarge && tooLarge.error() == Session::AskFault::SizeOutOfRange);
  }

  TEST_METHOD(ASmallRequestDoesNotWaitForALargeOne)
  {
    SimulatedLink link;
    const auto large = link.Ask(ASKER, OTHER, Bytes(8'000'000, std::uint8_t{1}), 600 * SECOND);
    const auto small = link.Ask(ASKER, OTHER, {2}, 600 * SECOND);
    link.RunUntil(link.now + 600 * SECOND, [&] { return link.EndOf(ASKER, large) != nullptr; });
    RequireOutcome(link, small, RequestOutcome::Answered);
    Assert::IsTrue(link.machines[OTHER]->arrived.front().request.size() == 1);
  }

  TEST_METHOD(NoRequestIsHandedOverTwice)
  {
    SimulatedLink link;
    link.fateOf = [random = SeededNumbers(3)](std::uint8_t, std::uint8_t, const Bytes&) mutable
    {
      Fate fate;
      for (std::uint64_t copy = random.Next() % 4; copy > 0; --copy)
      {
        fate.push_back(ONE_WAY_NANOSECONDS + random.Next() % (400 * MILLISECOND));
      }
      return fate;
    };
    std::vector<Session::RequestId> ids;
    for (std::uint8_t request = 0; request < 100; ++request)
    {
      ids.push_back(link.Ask(ASKER, OTHER, Bytes(1 + request * 13u, request), 120 * SECOND));
      link.Run(500 * MILLISECOND);
    }
    link.Run(200 * SECOND);
    std::vector<std::uint8_t> seen;
    for (const Session::RequestArrived& arrived : link.machines[OTHER]->arrived)
    {
      seen.push_back(arrived.request.front());
    }
    std::ranges::sort(seen);
    Assert::IsTrue(std::ranges::adjacent_find(seen) == seen.end(), L"a request was handed over twice");
    // A quarter is lost and most of the rest comes late and more than once, so now and then the machine seems gone.
    const auto answeredCount =
      std::ranges::count_if(ids, [&link](Session::RequestId _id) { return link.EndOf(ASKER, _id)->outcome == RequestOutcome::Answered; });
    Assert::IsTrue(answeredCount >= 95);
  }

  TEST_METHOD(AMachineWithAnotherNameIsNotTheOneThatWasAskedFor)
  {
    SimulatedLink link(3);
    // The third device is asked for at the second one's address.
    const auto id = link.At(ASKER).Ask(DeviceName(2), AddressOf(OTHER), {1}, link.now + 20 * SECOND, link.now);
    link.Run(20 * SECOND);
    RequireOutcome(link, id.value_or(0), RequestOutcome::Unreachable);
    Assert::IsTrue(link.requestBytesSent.empty());
    Assert::IsTrue(link.machines[OTHER]->arrived.empty());
  }

  TEST_METHOD(OnlyADeviceOfTheLogIsHeardOrAsked)
  {
    SimulatedLink link(3);
    link.At(OTHER).SetPeers(std::vector{DeviceName(OTHER), DeviceName(2)});
    const auto id = link.Ask(ASKER, OTHER, {1}, 20 * SECOND);
    link.Run(20 * SECOND);
    RequireOutcome(link, id, RequestOutcome::Unreachable);

    const auto refused = link.At(OTHER).Ask(DeviceName(ASKER), AddressOf(ASKER), {1}, link.now + SECOND, link.now);
    Assert::IsTrue(!refused && refused.error() == Session::AskFault::NotAPeer);
  }

  TEST_METHOD(ADeviceThatLeavesTheLogIsCutOff)
  {
    SimulatedLink link;
    link.onArrived = [](SimulatedLink&, std::uint8_t, const Session::RequestArrived&) {};
    const auto sent = link.Ask(ASKER, OTHER, {1}, 20 * SECOND);
    link.Run(SECOND);
    link.At(ASKER).SetPeers(std::vector{DeviceName(ASKER)});
    link.Run(MILLISECOND);
    RequireOutcome(link, sent, RequestOutcome::TimedOut);
    link.Ask(OTHER, ASKER, {2}, 20 * SECOND);
    link.Run(20 * SECOND);
    Assert::IsTrue(link.machines[ASKER]->arrived.empty());
  }

  TEST_METHOD(ACookieThatRanOutIsReplaced)
  {
    SimulatedLink link;
    bool isFirstHello = true;
    link.fateOf = [&](std::uint8_t, std::uint8_t, const Bytes& _bytes)
    {
      if (_bytes[2] == 3 && isFirstHello)
      {
        isFirstHello = false;
        link.machines[OTHER]->cookieFill = 0xC1;
      }
      return Fate{ONE_WAY_NANOSECONDS};
    };
    const auto id = link.Ask(ASKER, OTHER, {1}, 4 * SECOND);
    link.Run(4 * SECOND);
    RequireOutcome(link, id, RequestOutcome::Answered);
    Assert::IsFalse(isFirstHello);
  }

  TEST_METHOD(ACanceledRequestEndsOnceAndAtOnce)
  {
    SimulatedLink link;
    link.onArrived = [](SimulatedLink&, std::uint8_t, const Session::RequestArrived&) {};
    const auto early = link.Ask(ASKER, OTHER, {1}, 20 * SECOND);
    link.At(ASKER).Cancel(early);
    link.At(ASKER).Cancel(early);
    link.Run(MILLISECOND);
    RequireOutcome(link, early, RequestOutcome::Unreachable);

    const auto late = link.Ask(ASKER, OTHER, {2}, 20 * SECOND);
    link.Run(SECOND);
    link.At(ASKER).Cancel(late);
    link.Run(30 * SECOND);
    RequireOutcome(link, late, RequestOutcome::TimedOut);
  }

  TEST_METHOD(AnAnswerIsGivenOnce)
  {
    SimulatedLink link;
    std::optional<Session::Exchange> exchange;
    link.onArrived = [&exchange](SimulatedLink&, std::uint8_t, const Session::RequestArrived& _request) { exchange = _request.exchange; };
    const auto id = link.Ask(ASKER, OTHER, {1}, 20 * SECOND);
    link.Run(SECOND);
    Assert::IsTrue(exchange.has_value());
    const Session::Exchange given = exchange.value_or(Session::Exchange{});
    Assert::IsFalse(link.At(OTHER).Answer(given, {}, link.now + SECOND));
    Assert::IsTrue(link.At(OTHER).Answer(given, {9}, link.now + SECOND));
    Assert::IsFalse(link.At(OTHER).Answer(given, {8}, link.now + SECOND));
    Assert::IsFalse(link.At(OTHER).Answer({.connection = given.connection, .number = 77}, {8}, link.now + SECOND));
    Assert::IsFalse(link.At(OTHER).Answer({.connection = 12345, .number = 0}, {8}, link.now + SECOND));
    link.Run(SECOND);
    RequireOutcome(link, id, RequestOutcome::Answered);
    Assert::IsTrue(link.EndOf(ASKER, id)->answer == Bytes{9});
  }

  TEST_METHOD(AnAnswerMayTakeLongerThanASilentConnectionIsKept)
  {
    SimulatedLink link;
    std::optional<Session::Exchange> exchange;
    link.onArrived = [&exchange](SimulatedLink&, std::uint8_t, const Session::RequestArrived& _request) { exchange = _request.exchange; };
    const auto id = link.Ask(ASKER, OTHER, {1}, 3600 * SECOND);
    link.Run(1000 * SECOND);
    Assert::IsTrue(link.At(OTHER).Answer(exchange.value_or(Session::Exchange{}), {9}, link.now + SECOND));
    link.Run(SECOND);
    RequireOutcome(link, id, RequestOutcome::Answered);
  }

  TEST_METHOD(AnIdleConnectionIsForgottenAndCostsNothingMeanwhile)
  {
    SimulatedLink link;
    link.Ask(ASKER, OTHER, {1}, 2 * SECOND);
    link.Run(SECOND);
    const std::size_t sentCount = link.sentCount;
    link.Run(400 * SECOND);
    Assert::AreEqual(sentCount, link.sentCount);
    Assert::AreEqual(UINT64_MAX, link.At(ASKER).NextWakeNanoseconds());
    Assert::AreEqual(UINT64_MAX, link.At(OTHER).NextWakeNanoseconds());
  }

  TEST_METHOD(TheNumberOfOpenRequestsHasABound)
  {
    SimulatedLink link;
    link.onArrived = [](SimulatedLink&, std::uint8_t, const Session::RequestArrived&) {};
    for (std::size_t request = 0; request < Session::REQUESTS_PER_DEVICE_MAX; ++request)
    {
      link.Ask(ASKER, OTHER, {1}, 5 * SECOND);
    }
    const auto ask = [&link] { return link.At(ASKER).Ask(DeviceName(OTHER), AddressOf(OTHER), {1}, link.now + SECOND, link.now); };
    Assert::IsTrue(ask().error_or(Session::AskFault::NotAPeer) == Session::AskFault::Full);
    link.Run(SECOND);
    Assert::IsTrue(ask().error_or(Session::AskFault::NotAPeer) == Session::AskFault::Full, L"a sent request is still open");
    link.Run(5 * SECOND);
    Assert::IsTrue(ask().has_value());
  }

  TEST_METHOD(MoreThanThereIsRoomForWaitsAndArrives)
  {
    // Seven devices send messages that together need more room than one endpoint gives.
    static constexpr std::uint8_t SENDERS = 7;
    SimulatedLink link(SENDERS + 1);
    link.isObserved = false;
    link.onArrived = [](SimulatedLink& _link, std::uint8_t _machine, const Session::RequestArrived& _request)
    { Assert::IsTrue(_link.At(_machine).Answer(_request.exchange, {1}, _link.now + 60 * SECOND)); };
    std::vector<Session::RequestId> ids;
    for (std::uint8_t sender = 1; sender <= SENDERS; ++sender)
    {
      ids.push_back(link.Ask(sender, 0, Bytes(Encoding::SESSION_MESSAGE_BYTES_MAX, sender), 600 * SECOND));
    }
    link.Run(120 * SECOND);
    for (std::uint8_t sender = 1; sender <= SENDERS; ++sender)
    {
      const auto* ended = link.EndOf(sender, ids[sender - 1u]);
      Assert::IsTrue(ended != nullptr && ended->outcome == RequestOutcome::Answered);
    }
  }

  TEST_METHOD(ADeviceIsReachedWithoutARequest)
  {
    SimulatedLink link;
    const auto reach = [&link](std::uint64_t _timeLeft)
    { return link.At(ASKER).Reach(DeviceName(OTHER), AddressOf(OTHER), link.now + _timeLeft, link.now).value_or(0); };
    const auto endOf = [&link](Session::RequestId _id) -> std::optional<bool>
    {
      const auto entry = link.machines[ASKER]->reached.find(_id);
      return entry != link.machines[ASKER]->reached.end() ? std::optional(entry->second) : std::nullopt;
    };
    const auto first = reach(2 * SECOND);
    link.Run(6 * ONE_WAY_NANOSECONDS - 1);
    Assert::IsFalse(endOf(first).has_value());
    link.Run(1);
    Assert::IsTrue(endOf(first) == true);
    Assert::IsTrue(link.requestBytesSent.empty());

    // The connection is there, so the request leaves at once.
    const std::uint64_t start = link.now;
    const auto id = link.Ask(ASKER, OTHER, {1}, 2 * SECOND);
    link.Run(SECOND);
    Assert::AreEqual(start + 2 * ONE_WAY_NANOSECONDS, link.machines[ASKER]->endedAt[id]);

    // After a silence it takes a ping, and says so in time for a request that leaves at once.
    link.Run(4 * SECOND);
    const auto second = reach(2 * SECOND);
    link.Run(ONE_WAY_NANOSECONDS);
    Assert::IsFalse(endOf(second).has_value());
    link.Run(ONE_WAY_NANOSECONDS);
    Assert::IsTrue(endOf(second) == true);

    link.Run(10 * SECOND);
    link.fateOf = Lost;
    const auto third = reach(60 * SECOND);
    const auto canceled = reach(60 * SECOND);
    link.At(ASKER).Cancel(canceled);
    link.Run(Session::REACH_NANOSECONDS - 1);
    Assert::IsTrue(endOf(canceled) == false);
    Assert::IsFalse(endOf(third).has_value());
    link.Run(1);
    Assert::IsTrue(endOf(third) == false);
    link.Run(20 * SECOND);

    // The other machine starts again and has forgotten the connection.
    link.fateOf = Arrives;
    link.Restart(OTHER);
    const auto fourth = reach(5 * SECOND);
    link.Run(2 * SECOND);
    Assert::IsTrue(endOf(fourth) == true);
  }

  TEST_METHOD(WithoutRandomnessNothingIsSent)
  {
    SimulatedLink link;
    link.machines[ASKER]->randomness.isBroken = true;
    const auto id = link.Ask(ASKER, OTHER, {1}, 20 * SECOND);
    link.Run(20 * SECOND);
    RequireOutcome(link, id, RequestOutcome::Unreachable);
    Assert::AreEqual(std::size_t{0}, link.sentCount);
  }
};

} // namespace Neuron::SessionTests
