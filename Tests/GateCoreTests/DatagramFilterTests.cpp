// Tests/GateCoreTests/DatagramFilterTests.cpp
//
// What becomes of each kind of datagram, and what a stranger can make the gate send and hold.
#include "pch.h"
#include "GateCore/DatagramFilter.h"
#include "Tests/GateCoreTests/GateSamples.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::GateCoreTests
{
namespace
{

using GateCore::AnswerWith;
using GateCore::DatagramFilter;
using GateCore::Dropped;
using GateCore::Kept;
using GateCore::PassOn;
using GateCore::Standing;
using GateCore::Verdict;

constexpr Encoding::ConnectionId STARTER_ID = 11;
constexpr Encoding::ConnectionId ANSWERER_ID = 22;

constexpr Encoding::PlaceName PLACE{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
constexpr Encoding::PlaceName OTHER_PLACE{16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1};

template <class Kind> Kind Expect(const Verdict& _verdict)
{
  const auto* held = std::get_if<Kind>(&_verdict);
  Assert::IsNotNull(held, L"another verdict");
  return *held;
}

/// The cookie the filter gives this address.
Encoding::Cookie AskCookie(DatagramFilter& _filter, const Encoding::PeerAddress& _from, Encoding::ConnectionId _starterId,
                           std::uint64_t _nowNanoseconds = 0)
{
  return CookieIn(Expect<AnswerWith>(_filter.Judge(_from, Knock(_starterId), _nowNanoseconds)).datagram).cookie;
}

void NoteSent(DatagramFilter& _filter, const Bytes& _bytes, const Encoding::PeerAddress& _to)
{
  const auto datagram = Encoding::ReadDatagram(_bytes);
  Assert::IsTrue(datagram.has_value());
  _filter.NoteSent(*datagram, _to);
}

} // namespace

TEST_CLASS(DatagramFilterTests)
{
public:
  TEST_METHOD(AKnockGetsACookieForItsSenderAndLeavesNothing)
  {
    DatagramFilter filter(SecretOf(1));
    const Bytes knock = Knock(STARTER_ID);
    const auto answer = Expect<AnswerWith>(filter.Judge(AddressOf(1), knock, 0));
    Assert::IsTrue(CookieIn(answer.datagram).starterId == STARTER_ID);
    Assert::IsTrue(answer.datagram.size() <= knock.size());
    Assert::IsTrue(filter.HelloBytes() + filter.AwaitedBytes() == 0);
  }

  TEST_METHOD(AHelloIsPassedOnOnceItIsWholeInItsOrder)
  {
    DatagramFilter filter(SecretOf(1));
    const auto cookie = AskCookie(filter, AddressOf(1), STARTER_ID);
    const Bytes first = Hello(STARTER_ID, cookie, 0);
    const Bytes last = Hello(STARTER_ID, cookie, 1);
    static_cast<void>(Expect<Kept>(filter.Judge(AddressOf(1), last, 0)));
    static_cast<void>(Expect<Kept>(filter.Judge(AddressOf(1), last, 0)));
    const auto passed = Expect<PassOn>(filter.Judge(AddressOf(1), first, 0));
    Assert::IsTrue(passed.standing == Standing::Shown);
    Assert::IsTrue(passed.datagrams == std::vector<Bytes>{first, last});
    Assert::IsTrue(filter.HelloBytes() == 0, L"a message that went on is still counted");
  }

  TEST_METHOD(AHelloWithoutACookieThatHoldsGetsAnotherAndKeepsNothing)
  {
    DatagramFilter filter(SecretOf(1));
    const auto cookie = AskCookie(filter, AddressOf(1), STARTER_ID);
    const std::uint64_t tooLate = 2 * GateCore::COOKIE_PERIOD_NANOSECONDS;
    // From where the cookie was not sent, for another connection, and too late. The last piece is the smallest datagram
    // that is answered.
    const Bytes hello = Hello(STARTER_ID, cookie, 1);
    const std::array<Verdict, 3> verdicts{filter.Judge(AddressOf(2), hello, 0),
                                          filter.Judge(AddressOf(1), Hello(STARTER_ID + 1, cookie, 1), 0),
                                          filter.Judge(AddressOf(1), hello, tooLate)};
    for (const Verdict& verdict : verdicts)
    {
      Assert::IsTrue(Expect<AnswerWith>(verdict).datagram.size() <= hello.size());
    }
    Assert::IsTrue(filter.HelloBytes() == 0);
    const auto renewed = CookieIn(Expect<AnswerWith>(verdicts[2]).datagram).cookie;
    static_cast<void>(Expect<Kept>(filter.Judge(AddressOf(1), Hello(STARTER_ID, renewed, 1), tooLate)));
  }

  TEST_METHOD(ACookieAndAReplyAreTakenOnlyFromWhereTheBrokerStarted)
  {
    DatagramFilter filter(SecretOf(1));
    const Bytes cookie = Written(Encoding::CookieDatagram{.starterId = STARTER_ID, .cookie = {}});
    const Bytes reply = Reply(STARTER_ID, ANSWERER_ID, 0, 1);
    static_cast<void>(Expect<Dropped>(filter.Judge(AddressOf(1), cookie, 0)));
    static_cast<void>(Expect<Dropped>(filter.Judge(AddressOf(1), reply, 0)));

    NoteSent(filter, Knock(STARTER_ID), AddressOf(1));
    Assert::IsTrue(Expect<PassOn>(filter.Judge(AddressOf(1), cookie, 0)).standing == Standing::Connection);
    Assert::IsTrue(Expect<PassOn>(filter.Judge(AddressOf(1), reply, 0)).datagrams == std::vector<Bytes>{reply});
    static_cast<void>(Expect<Dropped>(filter.Judge(AddressOf(2), cookie, 0)));
    static_cast<void>(Expect<Dropped>(filter.Judge(AddressOf(2), reply, 0)));
    static_cast<void>(Expect<Dropped>(filter.Judge(AddressOf(1), Finish(STARTER_ID, 0, 1), 0)));
  }

  TEST_METHOD(AFinishIsTakenOnlyFromWhereTheBrokerReplied)
  {
    DatagramFilter filter(SecretOf(1));
    const Bytes first = Finish(ANSWERER_ID, 0, 2);
    const Bytes last = Finish(ANSWERER_ID, 1, 2);
    static_cast<void>(Expect<Dropped>(filter.Judge(AddressOf(1), first, 0)));
    NoteSent(filter, Reply(STARTER_ID, ANSWERER_ID, 0, 1), AddressOf(1));
    static_cast<void>(Expect<Dropped>(filter.Judge(AddressOf(2), first, 0)));
    static_cast<void>(Expect<Kept>(filter.Judge(AddressOf(1), first, 0)));
    Assert::IsTrue(Expect<PassOn>(filter.Judge(AddressOf(1), last, 0)).datagrams == std::vector<Bytes>{first, last});
    // The ID in the reply that is not the broker's own opens nothing.
    static_cast<void>(Expect<Dropped>(filter.Judge(AddressOf(1), Reply(STARTER_ID, ANSWERER_ID, 0, 1), 0)));
  }

  TEST_METHOD(ASealedDatagramGoesOnAndSaysWhetherItsConnectionIsKnown)
  {
    DatagramFilter filter(SecretOf(1));
    NoteSent(filter, Knock(STARTER_ID), AddressOf(1));
    Assert::IsTrue(Expect<PassOn>(filter.Judge(AddressOf(9), Sealed(STARTER_ID), 0)).standing == Standing::Connection,
                   L"a connection survives a change of address");
    Assert::IsTrue(Expect<PassOn>(filter.Judge(AddressOf(1), Sealed(ANSWERER_ID), 0)).standing == Standing::Claimed);
    NoteSent(filter, Sealed(ANSWERER_ID), AddressOf(1));
    Assert::IsTrue(Expect<PassOn>(filter.Judge(AddressOf(1), Sealed(ANSWERER_ID), 0)).standing == Standing::Claimed,
                   L"the ID in a sealed datagram that is sent is the other end's");
  }

  TEST_METHOD(WhatIsNoDatagramIsDropped)
  {
    DatagramFilter filter(SecretOf(1));
    const Bytes knock = Knock(STARTER_ID);
    Bytes otherVersion = knock;
    otherVersion[0] = 2;
    Bytes tooLong = knock;
    tooLong.push_back(0);
    static_cast<void>(Expect<Dropped>(filter.Judge(AddressOf(1), {}, 0)));
    static_cast<void>(Expect<Dropped>(filter.Judge(AddressOf(1), otherVersion, 0)));
    static_cast<void>(Expect<Dropped>(filter.Judge(AddressOf(1), tooLong, 0)));
    static_cast<void>(Expect<Dropped>(filter.Judge(AddressOf(1), std::span(knock).first(600), 0)));
    static_cast<void>(Expect<Dropped>(filter.Judge(AddressOf(1, 0), knock, 0)));
  }

  TEST_METHOD(PiecesAreForgottenAfterAWhile)
  {
    DatagramFilter filter(SecretOf(1));
    const auto cookie = AskCookie(filter, AddressOf(1), STARTER_ID);
    static_cast<void>(filter.Judge(AddressOf(1), Hello(STARTER_ID, cookie, 0), 3));
    Assert::IsTrue(filter.NextDeadlineNanoseconds() == 3 + GateCore::PIECES_KEPT_NANOSECONDS);
    filter.PassTime(2 + GateCore::PIECES_KEPT_NANOSECONDS);
    Assert::IsTrue(filter.HelloBytes() > 0);
    filter.PassTime(3 + GateCore::PIECES_KEPT_NANOSECONDS);
    Assert::IsTrue(filter.HelloBytes() == 0);
    static_cast<void>(Expect<Kept>(filter.Judge(AddressOf(1), Hello(STARTER_ID, cookie, 1), 4 + GateCore::PIECES_KEPT_NANOSECONDS)));
  }

  TEST_METHOD(OneSenderHoldsAShareWhateverPortAndConnectionItUses)
  {
    DatagramFilter filter(SecretOf(1));
    std::vector<Encoding::Cookie> cookies;
    const auto begin = [&](std::uint16_t _number)
    {
      const auto from = AddressOf(1, static_cast<std::uint16_t>(4000 + _number));
      cookies.push_back(AskCookie(filter, from, 100u + _number));
      static_cast<void>(Expect<Kept>(filter.Judge(from, Hello(100u + _number, cookies.back(), 0), 0)));
    };
    for (std::uint16_t number = 0; number < 100; ++number)
    {
      begin(number);
      Assert::IsTrue(filter.HelloBytes() <= GateCore::PIECES_PER_SENDER_MAX * 2 * Encoding::DATAGRAM_BYTES_MAX);
    }
    // The newest are the ones that are kept.
    static_cast<void>(Expect<PassOn>(filter.Judge(AddressOf(1, 4099), Hello(199, cookies[99], 1), 0)));
    static_cast<void>(Expect<Kept>(filter.Judge(AddressOf(1, 4000), Hello(100, cookies[0], 1), 0)));
  }

  TEST_METHOD(AllSendersTogetherHoldAStatedAmount)
  {
    DatagramFilter filter(SecretOf(1));
    NoteSent(filter, Knock(STARTER_ID), AddressOf(255));
    static_cast<void>(Expect<Kept>(filter.Judge(AddressOf(255), Reply(STARTER_ID, ANSWERER_ID, 0, 32), 0)));
    const std::size_t awaited = filter.AwaitedBytes();
    for (std::uint32_t number = 0; number < 2000; ++number)
    {
      auto from = AddressOf(static_cast<std::uint8_t>(number));
      from.ipv6[14] = static_cast<std::uint8_t>(number >> 8u);
      const auto cookie = AskCookie(filter, from, 1000 + number);
      static_cast<void>(Expect<Kept>(filter.Judge(from, Hello(1000 + number, cookie, 0), 0)));
      Assert::IsTrue(filter.HelloBytes() <= GateCore::HELLO_BYTES_MAX);
    }
    Assert::IsTrue(filter.AwaitedBytes() == awaited, L"strangers pushed out what the broker waits for");
  }

  TEST_METHOD(PiecesThatDisagreeAreOfDifferentMessages)
  {
    DatagramFilter filter(SecretOf(1));
    NoteSent(filter, Knock(STARTER_ID), AddressOf(1));
    static_cast<void>(Expect<Kept>(filter.Judge(AddressOf(1), Reply(STARTER_ID, ANSWERER_ID, 0, 2), 0)));
    static_cast<void>(Expect<Kept>(filter.Judge(AddressOf(1), Reply(STARTER_ID, ANSWERER_ID + 1, 1, 2), 0)));
    static_cast<void>(Expect<Kept>(filter.Judge(AddressOf(1), Reply(STARTER_ID, ANSWERER_ID, 1, 3), 0)));
    static_cast<void>(Expect<PassOn>(filter.Judge(AddressOf(1), Reply(STARTER_ID, ANSWERER_ID, 1, 2), 0)));
  }

  TEST_METHOD(AQuestionForAPlaceIsAnsweredOnlyWhereTheBrokerWaits)
  {
    DatagramFilter filter(SecretOf(1));
    const Bytes question = Written(Encoding::SeekDatagram{.askingId = 5, .place = PLACE});
    Expect<Dropped>(filter.Judge(AddressOf(2), question, 0));
    filter.LocalPlaces().Wait(PLACE, 0);
    const Bytes answer = Expect<AnswerWith>(filter.Judge(AddressOf(2), question, 0)).datagram;
    Assert::IsTrue(answer == Written(Encoding::HereDatagram{.askingId = 5, .place = PLACE}));
    Assert::IsTrue(answer.size() == question.size(), L"an answer is no longer than what it answers");
    Expect<Dropped>(filter.Judge(AddressOf(2), Written(Encoding::SeekDatagram{.askingId = 5, .place = OTHER_PLACE}), 0));
    // Waiting at one place is not asking for it.
    Expect<Dropped>(filter.Judge(AddressOf(2), answer, 0));
    Assert::IsTrue(filter.HelloBytes() == 0 && filter.AwaitedBytes() == 0);

    filter.LocalPlaces().Wait(OTHER_PLACE, 0);
    Expect<Dropped>(filter.Judge(AddressOf(2), question, 0));
    filter.LocalPlaces().Leave();
    Expect<Dropped>(filter.Judge(AddressOf(2), Written(Encoding::SeekDatagram{.askingId = 5, .place = OTHER_PLACE}), 0));
  }

  TEST_METHOD(NoMoreQuestionsAreAnsweredInASecondThanTheBoundAndWaitingEnds)
  {
    DatagramFilter filter(SecretOf(1));
    filter.LocalPlaces().Wait(PLACE, 0);
    const Bytes question = Written(Encoding::SeekDatagram{.askingId = 5, .place = PLACE});
    std::uint32_t answered = 0;
    for (std::uint8_t machine = 0; machine < 100; ++machine)
    {
      answered += std::holds_alternative<AnswerWith>(filter.Judge(AddressOf(machine), question, SECOND_NANOSECONDS / 2)) ? 1 : 0;
    }
    Assert::IsTrue(answered == GateCore::PLACE_ANSWERS_A_SECOND_MAX);
    Expect<AnswerWith>(filter.Judge(AddressOf(2), question, 2 * SECOND_NANOSECONDS));

    const std::uint64_t end = Encoding::GATE_PLACE_SECONDS_MAX * SECOND_NANOSECONDS;
    Assert::IsTrue(filter.NextDeadlineNanoseconds() == end);
    Expect<AnswerWith>(filter.Judge(AddressOf(2), question, end - 1));
    Expect<Dropped>(filter.Judge(AddressOf(2), question, end));
    Assert::IsFalse(filter.LocalPlaces().IsWaiting());
  }

  TEST_METHOD(WhoeverAsksForManyPlacesIsToldOfNoneForTheRestOfThatSecond)
  {
    DatagramFilter filter(SecretOf(1));
    filter.LocalPlaces().Wait(PLACE, 0);
    const Bytes right = Written(Encoding::SeekDatagram{.askingId = 5, .place = PLACE});
    const auto other = [](std::uint32_t _number)
    {
      Encoding::PlaceName place = OTHER_PLACE;
      place[0] = static_cast<std::uint8_t>(_number);
      place[1] = static_cast<std::uint8_t>(_number >> 8U);
      return Written(Encoding::SeekDatagram{.askingId = 5, .place = place});
    };
    // The right name inside a flood of others, from as many addresses as the flood likes: in each second the first few
    // questions are looked at, and whatever comes after them is not answered, whatever it names.
    std::uint32_t answered = 0;
    std::uint32_t asked = 0;
    for (std::uint64_t second = 0; second < 10; ++second)
    {
      for (std::uint32_t number = 0; number < 1000; ++number)
      {
        const std::uint64_t now = second * SECOND_NANOSECONDS + std::uint64_t{number} * 1000;
        const auto from = AddressOf(static_cast<std::uint8_t>(number));
        Expect<Dropped>(filter.Judge(from, other(number), now));
        ++asked;
        // The right one comes late in each second, as it does for somebody who has to try them all.
        if (number == 500)
        {
          answered += std::holds_alternative<AnswerWith>(filter.Judge(from, right, now)) ? 1 : 0;
        }
      }
    }
    Assert::AreEqual(std::uint32_t{0}, answered, L"the right name was answered inside a flood of others");
    Assert::IsTrue(asked == 10'000);

    // Among the first few of a second it is answered, and a few wrong names beside it change nothing.
    std::uint64_t now = 20 * SECOND_NANOSECONDS;
    for (std::uint32_t number = 0; number + 1 < GateCore::PLACE_OTHER_NAMES_A_SECOND_MAX; ++number)
    {
      Expect<Dropped>(filter.Judge(AddressOf(2), other(number), now));
    }
    Expect<AnswerWith>(filter.Judge(AddressOf(2), right, now));
    Expect<Dropped>(filter.Judge(AddressOf(2), other(99), now));
    Expect<Dropped>(filter.Judge(AddressOf(2), right, now));
    // The next second begins anew, and somebody who asks once a second for the right name is always answered then.
    now += SECOND_NANOSECONDS;
    Expect<AnswerWith>(filter.Judge(AddressOf(2), right, now));
  }

  TEST_METHOD(AnAddressThatAnswersWhatIsAskedIsToldOnceAndFewOfThem)
  {
    DatagramFilter filter(SecretOf(1));
    GateCore::Places& places = filter.LocalPlaces();
    const Bytes answer = Written(Encoding::HereDatagram{.askingId = 9, .place = PLACE});
    Expect<Dropped>(filter.Judge(AddressOf(2), answer, 0));

    places.Ask(PLACE, 4000, 9, 0);
    const GateCore::Places::Question question = places.NextQuestion(0).value_or(GateCore::Places::Question{});
    Assert::IsTrue(question.portNumber == 4000);
    Assert::IsTrue(question.datagram == Written(Encoding::SeekDatagram{.askingId = 9, .place = PLACE}));
    Assert::IsFalse(places.NextQuestion(GateCore::PLACE_QUESTION_NANOSECONDS - 1).has_value());
    Assert::IsTrue(filter.NextDeadlineNanoseconds() == GateCore::PLACE_QUESTION_NANOSECONDS);
    Assert::IsTrue(places.NextQuestion(GateCore::PLACE_QUESTION_NANOSECONDS).has_value());

    // Asking for a place is not waiting at it: this machine's own question, come back, is not answered.
    Expect<Dropped>(filter.Judge(AddressOf(2), question.datagram, 0));
    Expect<Dropped>(filter.Judge(AddressOf(2), Written(Encoding::HereDatagram{.askingId = 8, .place = PLACE}), 0));
    Expect<Dropped>(filter.Judge(AddressOf(2), Written(Encoding::HereDatagram{.askingId = 9, .place = OTHER_PLACE}), 0));
    Expect<Dropped>(filter.Judge(AddressOf(2, 0), answer, 0));

    Assert::IsTrue(Expect<GateCore::PlaceFound>(filter.Judge(AddressOf(2), answer, 0)).place == PLACE);
    Expect<Dropped>(filter.Judge(AddressOf(2), answer, 0));
    // The same machine from another port number is another address.
    Expect<GateCore::PlaceFound>(filter.Judge(AddressOf(2, 4001), answer, 0));
    Expect<GateCore::PlaceFound>(filter.Judge(AddressOf(3), answer, 0));
    Expect<GateCore::PlaceFound>(filter.Judge(AddressOf(4), answer, 0));
    Expect<Dropped>(filter.Judge(AddressOf(5), answer, 0));

    // A new asking forgets who answered the last, and takes no answer to it.
    places.Ask(PLACE, 4000, 10, 0);
    Expect<Dropped>(filter.Judge(AddressOf(2), answer, 0));
    Expect<GateCore::PlaceFound>(filter.Judge(AddressOf(2), Written(Encoding::HereDatagram{.askingId = 10, .place = PLACE}), 0));

    places.Ask(PLACE, 4000, 0, 0);
    Assert::IsFalse(places.IsAsking(), L"an asking without a number asks nothing");
    places.Ask(PLACE, 0, 11, 0);
    Assert::IsFalse(places.IsAsking(), L"an asking without a port number asks nothing");
  }
};

} // namespace Neuron::GateCoreTests
