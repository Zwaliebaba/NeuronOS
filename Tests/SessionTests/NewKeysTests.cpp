// Tests/SessionTests/NewKeysTests.cpp
//
// What happens to a session that lasts: new keys, and a machine that changes its address (ADR-075).
#include "pch.h"
#include "CppUnitTest.h"
#include "Session/Endpoint.h"
#include "Tests/SessionTests/SimulatedLink.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SessionTests
{
namespace
{

using Session::RequestOutcome;

constexpr std::uint64_t HOUR = 3600 * SECOND;

/// The IDs that sealed datagrams went to, with when the first and the last did.
struct Traffic
{
  std::map<Encoding::ConnectionId, std::pair<std::uint64_t, std::uint64_t>> byId;

  void Note(const Bytes& _bytes, std::uint64_t _now)
  {
    const auto datagram = Encoding::ReadDatagram(_bytes);
    if (const auto* sealed = datagram ? std::get_if<Encoding::SealedDatagram>(&*datagram) : nullptr)
    {
      byId.try_emplace(sealed->receiverId, _now, _now).first->second.second = _now;
    }
  }
};

[[nodiscard]] Encoding::PeerAddress NewAddressOf(std::uint8_t _machine)
{
  Encoding::PeerAddress address = AddressOf(_machine);
  address.portNumber = 4001;
  return address;
}

void RequireAnswered(const SimulatedLink& _link, std::uint8_t _machine, Session::RequestId _id)
{
  const Session::RequestEnded* ended = _link.EndOf(_machine, _id);
  Assert::IsTrue(ended != nullptr && ended->outcome == RequestOutcome::Answered, L"the request was not answered");
}

} // namespace

TEST_CLASS(NewKeysTests)
{
public:
  TEST_METHOD(AConnectionInUseGetsNewKeysEachHourAndNobodyWaits)
  {
    SimulatedLink link;
    Traffic traffic;
    link.fateOf = [&](std::uint8_t, std::uint8_t, const Bytes& _bytes)
    {
      traffic.Note(_bytes, link.now);
      return Fate{ONE_WAY_NANOSECONDS};
    };
    link.Ask(0, 1, {1}, SECOND);
    link.Run(SECOND);
    for (std::uint32_t second = 0; second < 5 * 3600; second += 2)
    {
      const std::uint64_t start = link.now;
      const auto id = link.Ask(0, 1, {2}, SECOND);
      link.Run(2 * SECOND);
      RequireAnswered(link, 0, id);
      Assert::AreEqual(start + 2 * ONE_WAY_NANOSECONDS, link.machines[0]->endedAt[id], L"a request waited for new keys");
    }
    // Five hours take five connections or six, and each has an ID for each end.
    Assert::IsTrue(traffic.byId.size() >= 10 && traffic.byId.size() <= 12);
    for (const auto& [id, times] : traffic.byId)
    {
      Assert::IsTrue(times.second - times.first <= HOUR + 5 * SECOND, L"old keys were used on");
    }
  }

  TEST_METHOD(ARequestUnderWayEndsOnTheOldKeys)
  {
    SimulatedLink link;
    std::optional<Session::Exchange> held;
    link.onArrived = [&held](SimulatedLink& _link, std::uint8_t _machine, const Session::RequestArrived& _request)
    {
      if (_request.request.front() == 1)
      {
        held = _request.exchange;
        return;
      }
      _link.AnswerWithTheSame(_machine, _request);
    };
    const auto slow = link.Ask(0, 1, {1}, 10 * HOUR);
    link.Run(3 * HOUR);
    const auto quick = link.Ask(0, 1, {2}, SECOND);
    link.Run(SECOND);
    RequireAnswered(link, 0, quick);
    Assert::IsTrue(link.At(1).Answer(held.value_or(Session::Exchange{}), {9}, link.now + SECOND));
    link.Run(SECOND);
    RequireAnswered(link, 0, slow);
    Assert::IsTrue(link.EndOf(0, slow)->answer == Bytes{9});
    Assert::AreEqual(std::size_t{2}, link.machines[1]->arrived.size());
  }

  TEST_METHOD(NoKeysOutliveADay)
  {
    SimulatedLink link;
    link.onArrived = [](SimulatedLink&, std::uint8_t, const Session::RequestArrived&) {};
    const std::uint64_t start = link.now;
    const auto id = link.Ask(0, 1, {1}, 100 * HOUR);
    link.Run(30 * HOUR);
    const Session::RequestEnded* ended = link.EndOf(0, id);
    Assert::IsTrue(ended != nullptr && ended->outcome == RequestOutcome::TimedOut);
    Assert::IsTrue(link.machines[0]->endedAt[id] < start + Session::KEYS_NANOSECONDS_MAX + SECOND);
  }

  TEST_METHOD(TheOldKeysServeWhileNoNewOnesCanBeHad)
  {
    SimulatedLink link;
    bool isHandshakeLost = false;
    link.fateOf = [&](std::uint8_t, std::uint8_t, const Bytes& _bytes)
    { return isHandshakeLost && _bytes[2] != 6 ? Fate{} : Fate{ONE_WAY_NANOSECONDS}; };
    link.Ask(0, 1, {1}, SECOND);
    link.Run(SECOND);
    isHandshakeLost = true;
    std::optional<std::uint64_t> endedAt;
    const std::uint64_t start = link.now;
    while (!endedAt && link.now < start + 3 * HOUR)
    {
      const auto id = link.Ask(0, 1, {2}, 10 * SECOND);
      link.Run(10 * SECOND);
      const auto* ended = link.EndOf(0, id);
      Assert::IsTrue(ended != nullptr);
      if (ended->outcome != RequestOutcome::Answered)
      {
        Assert::IsTrue(ended->outcome == RequestOutcome::Unreachable);
        endedAt = link.now;
      }
    }
    Assert::IsTrue(endedAt && *endedAt >= start + Session::OLD_KEYS_NANOSECONDS - 10 * SECOND &&
                   *endedAt <= start + Session::OLD_KEYS_NANOSECONDS + 20 * SECOND);

    isHandshakeLost = false;
    const auto id = link.Ask(0, 1, {3}, 5 * SECOND);
    link.Run(5 * SECOND);
    RequireAnswered(link, 0, id);
  }

  TEST_METHOD(ALostFinishTakesNothingFromTheOldConnection)
  {
    // All that the new connection's starter says is lost, so its answerer never opens it.
    SimulatedLink link;
    std::optional<Encoding::ConnectionId> first;
    link.fateOf = [&](std::uint8_t _from, std::uint8_t, const Bytes& _bytes)
    {
      const auto datagram = Encoding::ReadDatagram(_bytes);
      if (std::holds_alternative<Encoding::FinishDatagram>(*datagram) && first)
      {
        return Fate{};
      }
      const auto* sealed = std::get_if<Encoding::SealedDatagram>(&*datagram);
      if (sealed != nullptr && _from == 0)
      {
        Assert::IsTrue(first.value_or(sealed->receiverId) == sealed->receiverId, L"a new connection was used unheard");
        first = sealed->receiverId;
      }
      return Fate{ONE_WAY_NANOSECONDS};
    };
    link.Ask(0, 1, {1}, SECOND);
    link.Run(SECOND);
    for (std::uint32_t second = 0; second < 3900; second += 3)
    {
      const auto id = link.Ask(0, 1, {2}, 2 * SECOND);
      link.Run(3 * SECOND);
      RequireAnswered(link, 0, id);
    }
  }

  TEST_METHOD(AnAnswererThatDoesNotKnowTheStarterIsNotReached)
  {
    SimulatedLink link;
    link.At(1).SetPeers(std::vector{DeviceName(1)});
    const auto reach = link.At(0).Reach(DeviceName(1), AddressOf(1), link.now + 20 * SECOND, link.now);
    const auto id = link.Ask(0, 1, {1}, 20 * SECOND);
    link.Run(20 * SECOND);
    Assert::IsTrue(reach.has_value() && link.machines[0]->reached.contains(*reach) && !link.machines[0]->reached[*reach]);
    Assert::IsTrue(link.EndOf(0, id) != nullptr && link.EndOf(0, id)->outcome == RequestOutcome::Unreachable);
    Assert::IsTrue(link.requestBytesSent.empty());
  }

  TEST_METHOD(AMachineThatMovesIsFollowed)
  {
    SimulatedLink link;
    link.onArrived = [](SimulatedLink&, std::uint8_t, const Session::RequestArrived&) {};
    Traffic traffic;
    link.fateOf = [&](std::uint8_t, std::uint8_t, const Bytes& _bytes)
    {
      traffic.Note(_bytes, link.now);
      return Fate{ONE_WAY_NANOSECONDS};
    };
    const auto open = link.Ask(0, 1, {1}, 100 * SECOND);
    link.Run(SECOND);
    link.movedTo[0] = NewAddressOf(0);
    const Session::Exchange exchange = link.machines[1]->arrived.front().exchange;
    // It says something from where it is now, and is found there.
    link.Ask(0, 1, {2}, 100 * SECOND);
    link.Run(5 * SECOND);
    Assert::IsTrue(link.At(1).Answer(exchange, {9}, link.now + 10 * SECOND));
    link.Run(SECOND);
    RequireAnswered(link, 0, open);
    Assert::AreEqual(std::size_t{2}, traffic.byId.size(), L"it was found by a new connection and not followed");
  }

  TEST_METHOD(WhoeverRepeatsADatagramFromElsewhereGetsOneSmallAnswer)
  {
    SimulatedLink link;
    Bytes copied;
    bool isHeldBack = false;
    std::size_t sentElsewhere = 0;
    link.fateOf = [&](std::uint8_t _from, std::uint8_t _to, const Bytes& _bytes)
    {
      sentElsewhere += _to == 40 ? 1 : 0;
      Assert::IsTrue(_to != 40 || _bytes.size() <= copied.size(), L"more was sent than had come");
      if (_from == 0 && isHeldBack && _bytes[2] == 6)
      {
        copied = _bytes;
        return Fate{};
      }
      return Fate{ONE_WAY_NANOSECONDS};
    };
    link.Ask(0, 1, {1}, SECOND);
    link.Run(SECOND);
    // Somebody on the way takes a datagram, and brings it from an address of their own.
    isHeldBack = true;
    link.Ask(0, 1, {2}, 20 * SECOND);
    link.Run(MILLISECOND);
    isHeldBack = false;
    Assert::IsFalse(copied.empty());
    link.At(1).Receive(AddressOf(40), std::vector<Bytes>{copied}, link.now);
    link.At(1).Receive(AddressOf(40), std::vector<Bytes>{copied}, link.now);
    link.Run(10 * SECOND);
    Assert::AreEqual(std::size_t{1}, sentElsewhere);
    // The session stays where it was, and goes on.
    const auto next = link.Ask(1, 0, {3}, SECOND);
    link.Run(SECOND);
    RequireAnswered(link, 1, next);
  }

  TEST_METHOD(ARelayThatFallsSilentLosesTheSessionAgain)
  {
    // Somebody passes on everything from an address of their own for a while, so the session goes there.
    SimulatedLink link;
    link.Ask(0, 1, {1}, SECOND);
    link.Run(SECOND);
    link.movedTo[0] = NewAddressOf(0);
    link.Ask(0, 1, {2}, 5 * SECOND);
    link.Run(3 * SECOND);
    // Then the machine is heard from its own address again.
    link.movedTo.clear();
    link.Ask(0, 1, {3}, 5 * SECOND);
    link.Run(3 * SECOND);
    const auto back = link.Ask(1, 0, {4}, SECOND);
    link.Run(SECOND);
    RequireAnswered(link, 1, back);
  }
};

} // namespace Neuron::SessionTests
