// Tests/SessionTests/InterferenceTests.cpp
//
// What somebody can do to a session who has none of its keys: a stranger who sends whatever they like, somebody on the way
// who copies datagrams and sends them on from elsewhere, and a device of yours that was taken over. And what a slow link, a
// short cut and a sleeping machine do to it, which look much the same from inside.
#include "pch.h"
#include "CppUnitTest.h"
#include "Session/Endpoint.h"
#include "Session/HandshakeBudget.h"
#include "Session/KeyAgreement.h"
#include "Tests/SessionTests/SimulatedLink.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SessionTests
{
namespace
{

using Session::RequestOutcome;

constexpr std::uint64_t HOUR = 3600 * SECOND;
constexpr std::uint8_t NOBODY = 200; // the last byte of an address where no machine is

[[nodiscard]] Encoding::PeerAddress Elsewhere()
{
  Encoding::PeerAddress address = AddressOf(0);
  address.ipv6[15] = NOBODY;
  return address;
}

/// An address of its own for each number, in a network of its own, so that each is another sender.
[[nodiscard]] Encoding::PeerAddress StrangersAddress(std::size_t _number)
{
  Encoding::PeerAddress address = AddressOf(0);
  address.ipv6[5] = 77;
  address.ipv6[6] = static_cast<std::uint8_t>(_number / 256);
  address.ipv6[7] = static_cast<std::uint8_t>(_number % 256);
  return address;
}

[[nodiscard]] std::vector<Bytes> HelloDatagrams(const Session::KeyAgreement& _agreement, Encoding::ConnectionId _starterId)
{
  const std::span<const std::uint8_t> message = _agreement.Message();
  const std::size_t count = (message.size() + Encoding::HELLO_PIECE_BYTES - 1) / Encoding::HELLO_PIECE_BYTES;
  std::vector<Bytes> datagrams;
  for (std::size_t index = 0; index < count; ++index)
  {
    const std::span<const std::uint8_t> rest = message.subspan(index * Encoding::HELLO_PIECE_BYTES);
    const auto datagram = Encoding::WriteDatagram(
      Encoding::HelloDatagram{.starterId = _starterId,
                              .cookie = {},
                              .place = {.index = static_cast<std::uint8_t>(index), .count = static_cast<std::uint8_t>(count)},
                              .piece = rest.first(std::min(rest.size(), Encoding::HELLO_PIECE_BYTES))});
    datagrams.push_back(datagram.value_or(Bytes{}));
  }
  return datagrams;
}

[[nodiscard]] Bytes FinishDatagramOf(Encoding::ConnectionId _answererId, std::span<const std::uint8_t> _finish)
{
  return Encoding::WriteDatagram(Encoding::FinishDatagram{.answererId = _answererId, .place = {.index = 0, .count = 1}, .piece = _finish})
    .value_or(Bytes{});
}

struct Reply
{
  Encoding::ConnectionId answererId = 0;
  Bytes message;
};

/// The replies among what an endpoint wants to send, by the starter's ID.
[[nodiscard]] std::map<Encoding::ConnectionId, Reply> TakeReplies(Session::Endpoint& _endpoint)
{
  std::map<Encoding::ConnectionId, Reply> replies;
  for (const Session::OutgoingDatagram& outgoing : _endpoint.TakeDatagrams())
  {
    const auto datagram = Encoding::ReadDatagram(outgoing.bytes);
    if (const auto* piece = datagram ? std::get_if<Encoding::ReplyDatagram>(&*datagram) : nullptr; piece != nullptr)
    {
      Reply& reply = replies[piece->starterId];
      reply.answererId = piece->answererId;
      reply.message.insert(reply.message.end(), piece->piece.begin(), piece->piece.end());
    }
  }
  return replies;
}

/// How many of these hellos get a reply, each sent from the address that `_addressOf` gives for its number.
template <class Fn> [[nodiscard]] std::size_t RepliesTo(SimulatedLink& _link, std::size_t _count, const Fn& _addressOf)
{
  PlainIdentity stranger(9);
  SeededRandomness randomness(77);
  for (std::size_t index = 0; index < _count; ++index)
  {
    const Encoding::ConnectionId id = 1000 + index;
    const auto agreement = Session::KeyAgreement::Start(stranger, randomness, id);
    Assert::IsTrue(agreement != nullptr);
    _link.At(1).Receive(_addressOf(index), HelloDatagrams(*agreement, id), _link.now);
  }
  return TakeReplies(_link.At(1)).size();
}

/// Datagrams that somebody on the way sends a little ahead of the real ones.
class Copies
{
public:
  void Add(std::uint64_t _atNanoseconds, std::uint8_t _to, const Encoding::PeerAddress& _from, const Bytes& _bytes)
  {
    m_waiting.emplace(_atNanoseconds, Copy{.to = _to, .from = _from, .bytes = _bytes});
  }

  void RunUntilEnded(SimulatedLink& _link, std::uint8_t _machine, Session::RequestId _id)
  {
    while (_link.EndOf(_machine, _id) == nullptr)
    {
      const std::uint64_t next = m_waiting.empty() ? UINT64_MAX : m_waiting.begin()->first;
      _link.RunUntil(std::min(_link.now + MILLISECOND / 4, next), [] { return false; });
      while (!m_waiting.empty() && m_waiting.begin()->first <= _link.now)
      {
        const Copy copy = std::move(m_waiting.extract(m_waiting.begin()).mapped());
        _link.At(copy.to).Receive(copy.from, std::vector<Bytes>{copy.bytes}, _link.now);
      }
    }
  }

private:
  struct Copy
  {
    std::uint8_t to;
    Encoding::PeerAddress from;
    Bytes bytes;
  };

  std::multimap<std::uint64_t, Copy> m_waiting;
};

[[nodiscard]] bool IsSealed(const Bytes& _bytes)
{
  const auto datagram = Encoding::ReadDatagram(_bytes);
  return datagram && std::holds_alternative<Encoding::SealedDatagram>(*datagram);
}

/// How long a large message takes there and back.
[[nodiscard]] std::uint64_t TransferNanoseconds(bool _isCopied)
{
  SimulatedLink link;
  link.isObserved = false;
  link.Ask(0, 1, {1}, SECOND);
  link.Run(SECOND);
  Copies copies;
  link.fateOf = [&](std::uint8_t, std::uint8_t _to, const Bytes& _bytes)
  {
    if (_isCopied && _to < 2 && IsSealed(_bytes))
    {
      copies.Add(link.now + ONE_WAY_NANOSECONDS - MILLISECOND, _to, Elsewhere(), _bytes);
    }
    return Fate{ONE_WAY_NANOSECONDS};
  };
  const std::uint64_t start = link.now;
  const auto id = link.Ask(0, 1, Bytes(1'000'000, 5), 600 * SECOND);
  copies.RunUntilEnded(link, 0, id);
  return link.now - start;
}

} // namespace

TEST_CLASS(InterferenceTests)
{
public:
  TEST_METHOD(TheBudgetComesBackWithTime)
  {
    Session::HandshakeBudget budget;
    const std::uint64_t now = 1000 * SECOND;
    for (std::uint64_t count = 0; count < Session::HANDSHAKES_AT_ONCE_PER_SENDER; ++count)
    {
      Assert::IsTrue(budget.Take(AddressOf(0), false, now));
    }
    Assert::IsFalse(budget.Take(AddressOf(0), false, now));
    Assert::IsFalse(budget.Take(AddressOf(1), false, now), L"it is in the same network");
    for (std::uint64_t count = 0; count < Session::HANDSHAKES_AT_ONCE_PER_SENDER; ++count)
    {
      Assert::IsTrue(budget.Take(AddressOf(1), true, now), L"a machine that is known has a rate of its own");
    }
    Assert::IsFalse(budget.Take(AddressOf(1), true, now));
    Assert::IsTrue(budget.Take(AddressOf(2), true, now));
    Assert::IsTrue(budget.Take(StrangersAddress(1), false, now));
    Assert::IsTrue(budget.Take(AddressOf(0), false, now + Session::HANDSHAKE_INTERVAL_PER_SENDER_NANOSECONDS));
    Assert::IsFalse(budget.Take(AddressOf(0), false, now + Session::HANDSHAKE_INTERVAL_PER_SENDER_NANOSECONDS));
  }

  TEST_METHOD(OneStrangerGetsFewHandshakes)
  {
    SimulatedLink link;
    Assert::AreEqual(static_cast<std::size_t>(Session::HANDSHAKES_AT_ONCE_PER_SENDER),
                     RepliesTo(link, 100, [](std::size_t) { return AddressOf(8); }));
  }

  TEST_METHOD(ManyStrangersDoNotKeepOutAMachineThatIsKnown)
  {
    SimulatedLink link;
    link.Ask(1, 0, {1}, SECOND);
    link.Run(SECOND);
    Assert::AreEqual(static_cast<std::size_t>(Session::HANDSHAKES_AT_ONCE), RepliesTo(link, 200, StrangersAddress));
    // The other machine has forgotten everything and has to begin again, and strangers have just used up what is theirs.
    link.Restart(0);
    const auto id = link.Ask(0, 1, {2}, SECOND);
    link.Run(SECOND);
    Assert::IsTrue(link.EndOf(0, id) != nullptr && link.EndOf(0, id)->outcome == RequestOutcome::Answered);
  }

  TEST_METHOD(ANeighborDoesNotKeepOutAMachineThatIsKnown)
  {
    // Somebody in the same network sends a new hello every 10 ms, before the other machine starts again and after.
    SimulatedLink link;
    link.isObserved = false;
    link.Ask(1, 0, {1}, SECOND);
    link.Run(SECOND);
    PlainIdentity stranger(9);
    SeededRandomness randomness(77);
    std::vector<std::vector<Bytes>> hellos;
    for (Encoding::ConnectionId id = 100'000; id < 100'050; ++id)
    {
      const auto agreement = Session::KeyAgreement::Start(stranger, randomness, id);
      Assert::IsTrue(agreement != nullptr);
      hellos.push_back(HelloDatagrams(*agreement, id));
    }
    Encoding::PeerAddress neighbor = AddressOf(8);
    const auto flood = [&](std::size_t _count)
    {
      for (std::size_t index = 0; index < _count; ++index)
      {
        link.Run(10 * MILLISECOND);
        ++neighbor.portNumber; // so that each is a hello that was not there before
        link.At(1).Receive(neighbor, hellos[index % hellos.size()], link.now);
      }
    };
    flood(300);
    link.Restart(0);
    const auto id = link.Ask(0, 1, {2}, 5 * SECOND);
    flood(500);
    Assert::IsTrue(link.EndOf(0, id) != nullptr && link.EndOf(0, id)->outcome == RequestOutcome::Answered);
  }

  TEST_METHOD(AForgedFinishLeavesTheHandshakeAsItWas)
  {
    SimulatedLink link;
    PlainIdentity starter(0);
    SeededRandomness randomness(3);
    const auto agreement = Session::KeyAgreement::Start(starter, randomness, 1000);
    Assert::IsTrue(agreement != nullptr);
    link.At(1).Receive(AddressOf(0), HelloDatagrams(*agreement, 1000), link.now);
    const Reply reply = TakeReplies(link.At(1))[1000];
    std::optional<Session::PeerName> another;
    std::optional<Session::Agreed> agreed = agreement->TakeReply(reply.message, reply.answererId, DeviceName(1), another);
    Assert::IsTrue(agreed.has_value() && agreement->IsOver());
    // The first half of the real one with something else behind it goes through more of the checks than any other forgery.
    Bytes forged = std::move(agreed).value_or(Session::Agreed{}).finish;
    const Bytes finish = forged;
    forged.back() ^= 1u;
    link.At(1).Receive(AddressOf(0), std::vector<Bytes>{FinishDatagramOf(reply.answererId, forged)}, link.now);
    link.At(1).Receive(AddressOf(0), std::vector<Bytes>{FinishDatagramOf(reply.answererId, Bytes(200, std::uint8_t{2}))}, link.now);
    link.At(1).Advance(link.now);
    Assert::IsTrue(link.At(1).TakeDatagrams().empty());
    link.At(1).Receive(AddressOf(0), std::vector<Bytes>{FinishDatagramOf(reply.answererId, finish)}, link.now);
    link.At(1).Advance(link.now);
    Assert::IsFalse(link.At(1).TakeDatagrams().empty(), L"the real finish made no connection");
  }

  TEST_METHOD(ADatagramThatComesAfterADayIsNotTaken)
  {
    // The machine slept for three days, and what was held back all that time is the first thing it gets.
    SimulatedLink link;
    link.Ask(0, 1, {1}, SECOND);
    link.Run(SECOND);
    Bytes held;
    link.fateOf = [&held](std::uint8_t _from, std::uint8_t, const Bytes& _bytes)
    {
      if (_from == 0)
      {
        held = _bytes;
      }
      return Fate{};
    };
    link.Ask(0, 1, {2}, 4 * SECOND);
    link.Run(10 * MILLISECOND);
    Assert::IsFalse(held.empty());
    link.At(1).Receive(AddressOf(0), std::vector<Bytes>{held}, link.now + 72 * HOUR);
    Assert::IsTrue(link.At(1).TakeEvents().empty(), L"a request arrived on keys three days old");
  }

  TEST_METHOD(AFinishThatComesTooLateIsNotTaken)
  {
    SimulatedLink link;
    link.isObserved = false;
    Bytes held;
    link.fateOf = [&held](std::uint8_t, std::uint8_t, const Bytes& _bytes)
    {
      const auto datagram = Encoding::ReadDatagram(_bytes);
      if (datagram && std::holds_alternative<Encoding::FinishDatagram>(*datagram))
      {
        held = _bytes;
        return Fate{};
      }
      return Fate{ONE_WAY_NANOSECONDS};
    };
    link.Ask(0, 1, {1}, SECOND);
    link.RunUntil(link.now + SECOND, [&held] { return !held.empty(); });
    Assert::IsFalse(held.empty());
    const std::uint64_t later = link.now + 72 * HOUR;
    link.At(1).Receive(AddressOf(0), std::vector<Bytes>{held}, later);
    link.At(1).Advance(later);
    Assert::IsTrue(link.At(1).TakeDatagrams().empty(), L"a handshake three days old made a connection");
  }

  TEST_METHOD(AnAnswerersRequestSurvivesACutAfterTheHandshake)
  {
    SimulatedLink link;
    std::uint64_t cutFrom = UINT64_MAX;
    link.fateOf = [&](std::uint8_t, std::uint8_t, const Bytes& _bytes)
    {
      const auto datagram = Encoding::ReadDatagram(_bytes);
      if (cutFrom == UINT64_MAX && datagram && std::holds_alternative<Encoding::FinishDatagram>(*datagram))
      {
        cutFrom = link.now + 1;
        return Fate{ONE_WAY_NANOSECONDS};
      }
      return link.now >= cutFrom && link.now < cutFrom + 1500 * MILLISECOND ? Fate{} : Fate{ONE_WAY_NANOSECONDS};
    };
    link.Ask(0, 1, {1}, 20 * SECOND);
    link.RunUntil(link.now + SECOND, [&] { return cutFrom != UINT64_MAX; });
    link.Run(ONE_WAY_NANOSECONDS);
    const auto id = link.Ask(1, 0, {2}, 30 * SECOND);
    link.Run(40 * SECOND);
    Assert::IsTrue(link.EndOf(1, id) != nullptr && link.EndOf(1, id)->outcome == RequestOutcome::Answered);
  }

  TEST_METHOD(ASlowLinkStillMakesASession)
  {
    for (const std::uint64_t oneWay : {300u, 550u, 600u})
    {
      SimulatedLink link;
      link.fateOf = [oneWay](std::uint8_t, std::uint8_t, const Bytes&) { return Fate{oneWay * MILLISECOND}; };
      for (int turn = 0; turn < 5; ++turn)
      {
        const auto id = link.Ask(0, 1, {1}, 20 * SECOND);
        link.Run(20 * SECOND);
        Assert::IsTrue(link.EndOf(0, id) != nullptr && link.EndOf(0, id)->outcome == RequestOutcome::Answered);
      }
    }
  }

  TEST_METHOD(OneDeviceDoesNotTakeEveryPlace)
  {
    // The third device makes as many connections as it can, and leaves an answer unconfirmed on each, so none is idle.
    SimulatedLink link(3);
    link.isObserved = false;
    PlainIdentity taken(2);
    SeededRandomness randomness(5);
    std::size_t openedCount = 0;
    for (Encoding::ConnectionId id = 5000; id < 5000 + Session::CONNECTIONS_MAX; ++id)
    {
      link.now += Session::HANDSHAKE_INTERVAL_PER_SENDER_NANOSECONDS;
      const auto agreement = Session::KeyAgreement::Start(taken, randomness, id);
      Assert::IsTrue(agreement != nullptr);
      link.At(1).Receive(AddressOf(2), HelloDatagrams(*agreement, id), link.now);
      const Reply reply = TakeReplies(link.At(1))[id];
      std::optional<Session::PeerName> another;
      std::optional<Session::Agreed> agreed = agreement->TakeReply(reply.message, reply.answererId, DeviceName(1), another);
      Assert::IsTrue(agreed.has_value());
      Session::Agreed made = std::move(agreed).value_or(Session::Agreed{});
      link.At(1).Receive(AddressOf(2), std::vector<Bytes>{FinishDatagramOf(reply.answererId, made.finish)}, link.now);

      Crypto::SessionSender sender(std::move(made.keys.sendKey));
      const Bytes content =
        Encoding::WriteSessionContent(
          {.items = {Encoding::MessagePiece{.message = {.isAnswer = false, .number = 0}, .index = 0, .count = 1, .bytes = {1}}}})
          .value_or(Bytes{});
      Bytes sealed(content.size() + Crypto::AEAD_TAG_BYTES);
      const Encoding::SealedDatagram datagram{.receiverId = reply.answererId, .keyPhase = 0, .number = 0, .sealed = sealed};
      Assert::IsTrue(sender.Seal(Encoding::SealedHeader(datagram), content, sealed));
      link.At(1).Receive(AddressOf(2), std::vector<Bytes>{Encoding::WriteDatagram(datagram).value_or(Bytes{})}, link.now);
      for (const Session::SessionEvent& event : link.At(1).TakeEvents())
      {
        if (const auto* arrived = std::get_if<Session::RequestArrived>(&event); arrived != nullptr)
        {
          ++openedCount;
          Assert::IsTrue(link.At(1).Answer(arrived->exchange, {1}, link.now + 60 * SECOND));
        }
      }
    }
    Assert::AreEqual(Session::CONNECTIONS_MAX, openedCount);
    link.machines[2]->isOff = true;
    const auto id = link.Ask(0, 1, {7}, 10 * SECOND);
    link.Run(10 * SECOND);
    Assert::IsTrue(link.EndOf(0, id) != nullptr && link.EndOf(0, id)->outcome == RequestOutcome::Answered,
                   L"another device was locked out");
  }

  TEST_METHOD(AProofThatNoLongerStandsEndsItsConnection)
  {
    // The device is still in the log, and the key that spoke for it is not good any more.
    SimulatedLink link;
    link.onArrived = [](SimulatedLink&, std::uint8_t, const Session::RequestArrived&) {};
    const auto open = link.Ask(0, 1, {1}, 100 * SECOND);
    link.Run(SECOND);
    PlainIdentity& identity = link.machines[0]->identity;
    link.At(0).SetPeers(link.EveryDevice());
    Assert::AreEqual(std::size_t{1}, link.machines[1]->arrived.size());
    const Session::Exchange exchange = link.machines[1]->arrived.front().exchange;
    identity.withdrawn = link.machines[1]->identity.ownKey->proof;
    link.At(0).SetPeers(link.EveryDevice());
    link.Run(MILLISECOND);
    Assert::IsTrue(link.EndOf(0, open) != nullptr && link.EndOf(0, open)->outcome == RequestOutcome::TimedOut);
    // The other end does not know, and what it sends is not taken.
    Assert::IsTrue(link.At(1).Answer(exchange, {9}, link.now + SECOND));
    link.Run(SECOND);
    // With another key it is as before.
    link.machines[1]->identity.ChangeKey(1);
    link.onArrived = [](SimulatedLink& _link, std::uint8_t _machine, const Session::RequestArrived& _request)
    { _link.AnswerWithTheSame(_machine, _request); };
    const auto next = link.Ask(0, 1, {2}, 5 * SECOND);
    link.Run(5 * SECOND);
    Assert::IsTrue(link.EndOf(0, next) != nullptr && link.EndOf(0, next)->outcome == RequestOutcome::Answered);
  }

  TEST_METHOD(CopiedDatagramsDoNotSlowASession)
  {
    Assert::IsTrue(TransferNanoseconds(true) < 2 * TransferNanoseconds(false));
  }

  TEST_METHOD(WhoeverOnlyCopiesCannotTakeASessionAway)
  {
    // They bring every datagram of the second machine first, and send on what the first machine asks of their address, but
    // not its messages. The real way is whole all the time.
    SimulatedLink link;
    link.isObserved = false;
    link.Ask(0, 1, {1}, SECOND);
    link.Run(SECOND);
    Copies copies;
    std::size_t swallowedCount = 0;
    link.fateOf = [&](std::uint8_t _from, std::uint8_t _to, const Bytes& _bytes)
    {
      const std::uint64_t arrival = link.now + ONE_WAY_NANOSECONDS - MILLISECOND;
      if (_from == 1 && _to == 0 && IsSealed(_bytes))
      {
        copies.Add(arrival, 0, Elsewhere(), _bytes);
      }
      if (_to == NOBODY - 1 && _bytes.size() < 100)
      {
        copies.Add(arrival, 1, AddressOf(0), _bytes);
      }
      else if (_to == NOBODY - 1)
      {
        ++swallowedCount;
      }
      return Fate{ONE_WAY_NANOSECONDS};
    };
    for (int turn = 0; turn < 20; ++turn)
    {
      const auto id = link.Ask(0, 1, Bytes(500, 5), 10 * SECOND);
      copies.RunUntilEnded(link, 0, id);
      Assert::IsTrue(link.EndOf(0, id)->outcome == RequestOutcome::Answered);
    }
    Assert::AreEqual(std::size_t{0}, swallowedCount, L"the session went where the copies came from");
  }

  TEST_METHOD(ADialDoesNotKeepItsKeysForDays)
  {
    // The other machine gives cookies and nothing else, and something wants to reach it all the time.
    SimulatedLink link;
    link.isObserved = false;
    std::set<Encoding::ConnectionId> starterIds;
    link.fateOf = [&](std::uint8_t _from, std::uint8_t, const Bytes& _bytes)
    {
      const auto datagram = Encoding::ReadDatagram(_bytes);
      if (const auto* hello = datagram ? std::get_if<Encoding::HelloDatagram>(&*datagram) : nullptr; hello != nullptr)
      {
        starterIds.insert(hello->starterId);
      }
      const bool isCookie = datagram && std::holds_alternative<Encoding::CookieDatagram>(*datagram);
      return _from == 1 && !isCookie ? Fate{} : Fate{ONE_WAY_NANOSECONDS};
    };
    for (int turn = 0; turn < 300; ++turn)
    {
      link.Ask(0, 1, {1}, 5 * SECOND);
      link.Run(2 * SECOND);
    }
    Assert::IsTrue(starterIds.size() >= 9 && starterIds.size() <= 11, L"it is a new handshake each minute");
  }

  TEST_METHOD(ReflectedAndMisdirectedDatagramsDoNothing)
  {
    // Whatever passes is sent again to any of three machines, from the address of any of them.
    for (std::uint64_t seed = 1; seed <= 10; ++seed)
    {
      SimulatedLink link(3, seed);
      link.isObserved = false;
      SeededNumbers numbers(seed * 7919);
      std::vector<std::vector<Bytes>> seen; // each a whole message, as the gate would pass it on
      Bytes firstPiece;
      link.fateOf = [&](std::uint8_t, std::uint8_t, const Bytes& _bytes)
      {
        const auto datagram = Encoding::ReadDatagram(_bytes);
        const auto* hello = datagram ? std::get_if<Encoding::HelloDatagram>(&*datagram) : nullptr;
        const auto* reply = datagram ? std::get_if<Encoding::ReplyDatagram>(&*datagram) : nullptr;
        const bool isInPieces = (hello != nullptr && hello->place.count == 2) || (reply != nullptr && reply->place.count == 2);
        const std::uint8_t index = hello != nullptr ? hello->place.index : (reply != nullptr ? reply->place.index : std::uint8_t{0});
        if (!isInPieces)
        {
          seen.push_back({_bytes});
        }
        else if (index == 0)
        {
          firstPiece = _bytes;
        }
        else
        {
          seen.push_back({firstPiece, _bytes});
        }
        return Fate{ONE_WAY_NANOSECONDS};
      };
      for (std::uint8_t turn = 1; turn <= 40; ++turn)
      {
        const auto from = static_cast<std::uint8_t>(numbers.Next() % 3);
        const auto to = static_cast<std::uint8_t>((from + 1 + numbers.Next() % 2) % 3);
        link.Ask(from, to, {turn, from, to}, 5 * SECOND);
        for (int copy = 0; copy < 36; ++copy)
        {
          if (copy % 3 == 0)
          {
            link.Run(7 * MILLISECOND);
          }
          const auto target = static_cast<std::uint8_t>(numbers.Next() % 3);
          const auto sender = static_cast<std::uint8_t>(numbers.Next() % 3);
          link.At(target).Receive(AddressOf(sender), seen[numbers.Next() % seen.size()], link.now);
        }
      }
      link.Run(6 * SECOND);
      for (std::uint8_t machine = 0; machine < 3; ++machine)
      {
        std::set<Bytes> once;
        for (const Session::RequestArrived& arrived : link.machines[machine]->arrived)
        {
          Assert::IsTrue(arrived.request[2] == machine && arrived.peer == DeviceName(arrived.request[1]), L"it came to the wrong machine");
          Assert::IsTrue(once.insert(arrived.request).second, L"a request arrived twice");
        }
        for (const auto& [id, ended] : link.machines[machine]->ended)
        {
          Assert::IsTrue(ended.outcome != RequestOutcome::Answered || ended.answer[1] == machine, L"it is another machine's answer");
        }
      }
    }
  }
};

} // namespace Neuron::SessionTests
