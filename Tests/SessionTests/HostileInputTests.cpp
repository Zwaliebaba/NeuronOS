// Tests/SessionTests/HostileInputTests.cpp
//
// What can be wrong with what a session reads: real traffic with bytes changed on the way, what strangers send, and content
// that nobody honest would put under the session's keys, since a device of yours may have been taken over. Nothing may end
// twice, run on or leave its bounds, which AddressSanitizer watches in the Asan configuration.
#include "pch.h"
#include "CppUnitTest.h"
#include "Session/Endpoint.h"
#include "Session/KeyAgreement.h"
#include "Tests/SessionTests/SimulatedLink.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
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

/// A connection with a request on it that stays unanswered, and a way to put content of a test's own on it.
class OpenConnection
{
public:
  OpenConnection()
  {
    link.onArrived = [](SimulatedLink&, std::uint8_t, const Session::RequestArrived&) {};
    link.fateOf = [this](std::uint8_t _from, std::uint8_t, const Bytes& _bytes)
    {
      const auto datagram = Encoding::ReadDatagram(_bytes);
      const auto* sealed = datagram ? std::get_if<Encoding::SealedDatagram>(&*datagram) : nullptr;
      if (sealed != nullptr && _from == 0)
      {
        m_receiverId = sealed->receiverId;
      }
      return Fate{ONE_WAY_NANOSECONDS};
    };
    id = link.Ask(0, 1, {1}, 100 * SECOND);
    link.Run(SECOND);
  }

  /// Hands the second machine a datagram as if the first one had sent it.
  void Inject(const Encoding::SessionContent& _content)
  {
    auto content = Encoding::WriteSessionContent(_content);
    Assert::IsTrue(content.has_value());
    link.At(1).Receive(AddressOf(0), std::vector<Bytes>{link.observer.Seal(m_receiverId, m_nextNumber, *content)}, link.now);
    m_nextNumber += 1;
  }

  SimulatedLink link;
  Session::RequestId id = 0;

private:
  Encoding::ConnectionId m_receiverId = 0;
  std::uint64_t m_nextNumber = 1000;
};

[[nodiscard]] Encoding::SessionContent Piece(std::uint64_t _number, std::uint32_t _index, std::uint32_t _count, std::size_t _byteCount,
                                             bool _isAnswer = false)
{
  return {.items = {Encoding::MessagePiece{.message = {.isAnswer = _isAnswer, .number = _number},
                                           .index = _index,
                                           .count = _count,
                                           .bytes = Bytes(_byteCount, std::uint8_t{5})}}};
}

[[nodiscard]] Bytes HelloWith(std::uint64_t _starterId, const Bytes& _message)
{
  return Encoding::WriteDatagram(
           Encoding::HelloDatagram{.starterId = _starterId, .cookie = {}, .place = {.index = 0, .count = 1}, .piece = _message})
    .value_or(Bytes{});
}

/// A hello as a stranger makes it, who has a session key and no device of yours.
[[nodiscard]] Bytes StrangersHello()
{
  PlainIdentity identity(50);
  SeededRandomness randomness(50);
  const auto agreement = Session::KeyAgreement::Start(identity, randomness, 1);
  Assert::IsTrue(agreement != nullptr);
  return agreement->Message();
}

/// The hello's two datagrams, with a cookie that a gate has already looked at.
[[nodiscard]] std::vector<Bytes> PiecesOf(std::uint64_t _starterId, const Bytes& _hello)
{
  std::vector<Bytes> datagrams;
  for (std::uint8_t index = 0; index < 2; ++index)
  {
    const std::span<const std::uint8_t> rest = std::span(_hello).subspan(index * Encoding::HELLO_PIECE_BYTES);
    const auto datagram =
      Encoding::WriteDatagram(Encoding::HelloDatagram{.starterId = _starterId,
                                                      .cookie = {},
                                                      .place = {.index = index, .count = 2},
                                                      .piece = rest.first(std::min(rest.size(), Encoding::HELLO_PIECE_BYTES))});
    datagrams.push_back(datagram.value_or(Bytes{}));
  }
  return datagrams;
}

} // namespace

TEST_CLASS(HostileInputTests)
{
public:
  TEST_METHOD(ChangedBytesNeverBreakASession)
  {
    for (std::uint64_t seed = 0; seed < 150; ++seed)
    {
      SimulatedLink link(2, seed);
      link.alter = [random = SeededNumbers(seed)](Bytes& _bytes) mutable
      {
        if (random.Next() % 3 == 0)
        {
          // Mostly the first bytes, where the numbers and the counts are.
          const std::size_t place = random.Next() % (random.Next() % 2 == 0 ? std::min<std::size_t>(70, _bytes.size()) : _bytes.size());
          _bytes[place] = static_cast<std::uint8_t>(random.Next() & 0xFFu);
        }
      };
      std::vector<Session::RequestId> ids;
      for (std::uint8_t request = 0; request < 6; ++request)
      {
        ids.push_back(link.Ask(0, 1, Bytes(1 + request * 700u, request), 3 * SECOND));
        link.Run(400 * MILLISECOND);
      }
      link.Run(4 * SECOND);
      for (const Session::RequestId id : ids)
      {
        const Session::RequestEnded* ended = link.EndOf(0, id);
        Assert::IsTrue(ended != nullptr, L"a request did not end");
        const auto request = static_cast<std::uint8_t>(id - ids.front());
        Assert::IsTrue(ended->outcome != Session::RequestOutcome::Answered || ended->answer == Bytes(1 + request * 700u, request));
      }
      // What arrives is what was sent, and each request once.
      std::set<std::uint8_t> seen;
      for (const Session::RequestArrived& arrived : link.machines[1]->arrived)
      {
        const std::uint8_t request = arrived.request.front();
        Assert::IsTrue(arrived.device == DeviceName(0) && arrived.request == Bytes(1 + request * 700u, request));
        Assert::IsTrue(seen.insert(request).second, L"a request was handed over twice");
      }
    }
  }

  TEST_METHOD(ManyLargeMessagesThatNeverComeTakeABoundedRoom)
  {
    OpenConnection open;
    // Each claims the largest size there is. Only as many as fit are begun, and the rest is dropped.
    for (std::uint64_t number = 1; number <= 200; ++number)
    {
      open.Inject(Piece(number, 0, Encoding::MESSAGE_PIECES_MAX, Encoding::MESSAGE_PIECE_BYTES));
    }
    open.link.Run(SECOND);
    // There is still room for a small one, and the room comes back.
    open.Inject(Piece(300, 0, 1, 4));
    open.link.Run(SECOND);
    Assert::AreEqual(std::size_t{2}, open.link.machines[1]->arrived.size());
    open.link.Run(Session::PARTIAL_MESSAGE_NANOSECONDS);
    for (std::uint64_t number = 1; number <= 5; ++number)
    {
      open.Inject(Piece(number, 0, 1, 4));
    }
    open.link.Run(SECOND);
    Assert::AreEqual(std::size_t{2}, open.link.machines[1]->arrived.size(), L"a request that ran out of time was handed over");
  }

  TEST_METHOD(ManySmallMessagesThatNeverComeAreBoundedInNumber)
  {
    OpenConnection open;
    for (std::uint64_t number = 1; number <= 2 * Session::PARTIAL_MESSAGES_MAX; ++number)
    {
      open.Inject(Piece(number, 0, 2, Encoding::MESSAGE_PIECE_BYTES));
    }
    for (std::uint64_t number = 1; number <= 2 * Session::PARTIAL_MESSAGES_MAX; ++number)
    {
      open.Inject(Piece(number, 1, 2, 1));
    }
    open.link.Run(SECOND);
    // The second half was dropped with its first pieces. Each of its last pieces took up the room of one that was whole.
    Assert::AreEqual(1 + Session::PARTIAL_MESSAGES_MAX, open.link.machines[1]->arrived.size());
  }

  TEST_METHOD(ContradictionsAreIgnored)
  {
    OpenConnection open;
    open.Inject(Piece(1, 0, 2, Encoding::MESSAGE_PIECE_BYTES));
    open.Inject(Piece(1, 1, 3, Encoding::MESSAGE_PIECE_BYTES)); // the same message with another count
    open.Inject(Piece(0, 0, 1, 1));                             // a request that was handed over long ago
    open.Inject(Piece(0, 0, 1, 1, true));                       // an answer to what nobody asked
    open.Inject(Piece(UINT64_MAX, 0, 1, 1));
    open.Inject({.items = {Encoding::ArrivedDatagrams{.ranges = {{.first = 0, .last = UINT64_MAX}}}}});
    open.Inject({.items = {Encoding::Withdrawal{.message = {.isAnswer = true, .number = 9}},
                           Encoding::Withdrawal{.message = {.isAnswer = false, .number = UINT64_MAX}}}});
    open.link.Run(SECOND);
    Assert::AreEqual(std::size_t{1}, open.link.machines[1]->arrived.size());
    open.Inject(Piece(1, 1, 2, 3));
    open.link.Run(SECOND);
    Assert::AreEqual(std::size_t{2}, open.link.machines[1]->arrived.size());
  }

  TEST_METHOD(AWithdrawnRequestIsNotHandedOver)
  {
    OpenConnection open;
    open.Inject(Piece(1, 0, 2, Encoding::MESSAGE_PIECE_BYTES));
    open.Inject({.items = {Encoding::Withdrawal{.message = {.isAnswer = false, .number = 1}}}});
    open.Inject(Piece(1, 0, 2, Encoding::MESSAGE_PIECE_BYTES));
    open.Inject(Piece(1, 1, 2, 1));
    open.link.Run(SECOND);
    Assert::AreEqual(std::size_t{1}, open.link.machines[1]->arrived.size());
  }

  TEST_METHOD(ABuildWithoutEncryptionGetsNoAnswer)
  {
    // The first stage's hello: version 1, and the name of the device in the clear.
    Bytes greeting{1, 0};
    greeting.resize(2 + Crypto::HASH256_BYTES, std::uint8_t{1});
    SimulatedLink link;
    link.At(1).Receive(AddressOf(0), std::vector<Bytes>{HelloWith(7, greeting)}, link.now);
    link.At(1).Advance(link.now);
    Assert::IsTrue(link.At(1).TakeDatagrams().empty());

    // And its reply, to a hello of this build's.
    std::size_t replyCount = 0;
    link.fateOf = [&](std::uint8_t _from, std::uint8_t, const Bytes& _bytes)
    {
      const auto datagram = Encoding::ReadDatagram(_bytes);
      const auto* reply = datagram ? std::get_if<Encoding::ReplyDatagram>(&*datagram) : nullptr;
      if (reply == nullptr || _from != 1)
      {
        return Fate{ONE_WAY_NANOSECONDS};
      }
      ++replyCount;
      const auto old = Encoding::WriteDatagram(Encoding::ReplyDatagram{
        .starterId = reply->starterId, .answererId = reply->answererId, .place = {.index = 0, .count = 1}, .piece = greeting});
      link.At(0).Receive(AddressOf(1), std::vector<Bytes>{old.value_or(Bytes{})}, link.now);
      return Fate{};
    };
    const auto id = link.Ask(0, 1, {1}, 20 * SECOND);
    link.Run(20 * SECOND);
    Assert::IsTrue(replyCount > 0);
    Assert::IsTrue(link.EndOf(0, id) != nullptr && link.EndOf(0, id)->outcome == Session::RequestOutcome::Unreachable);
    Assert::IsTrue(link.requestBytesSent.empty());
  }

  TEST_METHOD(AStrangersHellosTakeABoundedRoom)
  {
    SimulatedLink link;
    const Bytes hello = StrangersHello();
    // As many senders as there are places, each with more hellos than it may have, for as long as the honest one tries.
    std::uint64_t starter = 1;
    const auto flood = [&]
    {
      for (std::uint8_t sender = 0; sender < 32; ++sender)
      {
        Encoding::PeerAddress address = AddressOf(100);
        address.ipv6[0] = 0x20;
        address.ipv6[7] = sender;
        address.ipv6[12] = static_cast<std::uint8_t>(starter & 0xFFu); // changes, and costs its sender nothing
        link.At(1).Receive(address, PiecesOf(starter, hello), link.now);
        ++starter;
      }
    };
    const auto id = link.Ask(0, 1, {1}, 2 * SECOND);
    for (std::uint32_t step = 0; step < 20; ++step)
    {
      flood();
      link.Run(5 * MILLISECOND);
    }
    link.Run(SECOND);
    Assert::IsTrue(link.EndOf(0, id) != nullptr && link.EndOf(0, id)->outcome == Session::RequestOutcome::Answered);
    Assert::IsTrue(link.machines[1]->arrived.size() == 1);
  }

  TEST_METHOD(OneSenderPushesOutOnlyItsOwnHellos)
  {
    SimulatedLink link;
    const Bytes hello = StrangersHello();
    Encoding::PeerAddress elsewhere = AddressOf(77);
    elsewhere.ipv6[0] = 0x20;
    // The honest finish takes a while, and meanwhile one sender fills all that it can.
    link.fateOf = [&](std::uint8_t, std::uint8_t, const Bytes& _bytes)
    { return Fate{_bytes[2] == 5 ? 100 * MILLISECOND : ONE_WAY_NANOSECONDS}; };
    const auto id = link.Ask(0, 1, {1}, 2 * SECOND);
    link.Run(4 * ONE_WAY_NANOSECONDS + MILLISECOND);
    for (std::uint64_t starter = 1; starter <= 4 * Session::HALF_OPEN_MAX; ++starter)
    {
      link.At(1).Receive(elsewhere, PiecesOf(starter, hello), link.now);
    }
    link.Run(500 * MILLISECOND);
    Assert::IsTrue(link.EndOf(0, id) != nullptr && link.EndOf(0, id)->outcome == Session::RequestOutcome::Answered);
  }

  TEST_METHOD(AReplayedDatagramChangesNothing)
  {
    SimulatedLink link;
    std::vector<std::pair<std::uint8_t, Bytes>> seen;
    link.fateOf = [&seen](std::uint8_t _from, std::uint8_t, const Bytes& _bytes)
    {
      seen.emplace_back(_from, _bytes);
      return Fate{ONE_WAY_NANOSECONDS};
    };
    link.Ask(0, 1, {1}, SECOND);
    link.Run(SECOND);
    const auto recorded = seen;
    for (const auto& [from, bytes] : recorded)
    {
      link.At(from == 0 ? 1 : 0).Receive(AddressOf(from), std::vector<Bytes>{bytes}, link.now);
    }
    const std::size_t sentCount = link.sentCount;
    link.Run(SECOND);
    Assert::AreEqual(std::size_t{1}, link.machines[1]->arrived.size());
    Assert::AreEqual(sentCount, link.sentCount, L"an endpoint answered what it had seen before");
  }
};

} // namespace Neuron::SessionTests
