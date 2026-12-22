// Tests/SessionTests/HostileInputTests.cpp
//
// The null cipher lets anybody through, so here everything a session reads can be wrong: real traffic with bytes
// changed on the way, and content nobody honest would send. Nothing may end twice, run on or leave its bounds, which
// AddressSanitizer watches in the Asan configuration.
#include "pch.h"
#include "CppUnitTest.h"
#include "Session/Endpoint.h"
#include "Tests/SessionTests/SimulatedLink.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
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
    content->resize(content->size() + Crypto::AEAD_TAG_BYTES);
    const auto datagram = Encoding::WriteDatagram(
      Encoding::SealedDatagram{.receiverId = m_receiverId, .keyPhase = 0, .number = m_nextNumber, .sealed = *content});
    Assert::IsTrue(datagram.has_value());
    m_nextNumber += 1;
    link.At(1).Receive(AddressOf(0), std::vector<Bytes>{*datagram}, link.now);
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
      // What was changed may be a request's name, so a request can come twice here and be answered to no avail.
      link.onArrived = [](SimulatedLink& _link, std::uint8_t _machine, const Session::RequestArrived& _request)
      { static_cast<void>(_link.At(_machine).Answer(_request.exchange, Bytes(_request.request), _link.now + SECOND)); };
      std::vector<Session::RequestId> ids;
      for (std::uint8_t request = 0; request < 6; ++request)
      {
        ids.push_back(link.Ask(0, 1, Bytes(1 + request * 700u, request), 3 * SECOND));
        link.Run(400 * MILLISECOND);
      }
      link.Run(4 * SECOND);
      for (const Session::RequestId id : ids)
      {
        Assert::IsTrue(link.EndOf(0, id) != nullptr, L"a request did not end");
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

  TEST_METHOD(AFinishIsFromTheDeviceThatSaidHello)
  {
    SimulatedLink link(3);
    const auto hello = Encoding::WriteSessionGreeting({.device = DeviceName(0)});
    const auto finish = Encoding::WriteSessionGreeting({.device = DeviceName(2)});
    Assert::IsTrue(hello.has_value() && finish.has_value());
    const auto helloDatagram =
      Encoding::WriteDatagram(Encoding::HelloDatagram{.starterId = 5, .cookie = {}, .place = {.index = 0, .count = 1}, .piece = *hello});
    link.At(1).Receive(AddressOf(0), std::vector<Bytes>{helloDatagram.value_or(Bytes{})}, link.now);
    const auto replies = link.At(1).TakeDatagrams();
    Assert::AreEqual(std::size_t{1}, replies.size());
    const auto reply = Encoding::ReadDatagram(replies.front().bytes);
    const auto* read = reply ? std::get_if<Encoding::ReplyDatagram>(&*reply) : nullptr;
    Assert::IsTrue(read != nullptr);
    const auto finishWith = [&](const Bytes& _greeting)
    {
      const auto datagram = Encoding::WriteDatagram(
        Encoding::FinishDatagram{.answererId = read->answererId, .place = {.index = 0, .count = 1}, .piece = _greeting});
      link.At(1).Receive(AddressOf(0), std::vector<Bytes>{datagram.value_or(Bytes{})}, link.now);
      link.At(1).Advance(link.now);
      return link.At(1).TakeDatagrams().size();
    };
    Assert::AreEqual(std::size_t{0}, finishWith(*finish), L"a connection was opened for another device");
    Assert::AreEqual(std::size_t{1}, finishWith(*hello), L"an open connection begins with a ping");
  }

  TEST_METHOD(AStrangersHellosTakeABoundedRoom)
  {
    SimulatedLink link;
    const auto greeting = Encoding::WriteSessionGreeting({.device = DeviceName(0)});
    Assert::IsTrue(greeting.has_value());
    for (std::uint64_t starter = 1; starter <= 10 * Session::HALF_OPEN_MAX; ++starter)
    {
      const auto hello = Encoding::WriteDatagram(
        Encoding::HelloDatagram{.starterId = starter, .cookie = {}, .place = {.index = 0, .count = 1}, .piece = *greeting});
      Assert::IsTrue(hello.has_value());
      link.At(1).Receive(AddressOf(0), std::vector<Bytes>{*hello}, link.now);
    }
    // The newest hello still gets through.
    const auto id = link.Ask(0, 1, {1}, 2 * SECOND);
    link.Run(2 * SECOND);
    Assert::IsTrue(link.EndOf(0, id) != nullptr && link.EndOf(0, id)->outcome == Session::RequestOutcome::Answered);
  }
};

} // namespace Neuron::SessionTests
