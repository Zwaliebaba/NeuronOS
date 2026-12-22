// Tests/IpcTests/ConnectionTests.cpp
//
// Two connections joined by nothing but a loop, with the time made up (ADR-044): what each call ends in, in each order
// things can happen; that neither end is ever made to hold more than its window; and what breaks a connection.
#include "pch.h"
#include "Ipc/CallEvent.h"
#include "Ipc/Connection.h"
#include "Ipc/Frame.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <format>
#include <map>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::IpcTests
{

namespace
{

using Bytes = std::vector<std::uint8_t>;

constexpr Ipc::Window WIDE{.callCountMax = 8, .callBytesMax = std::uint64_t{1} << 20u, .answerBytesMax = std::uint64_t{1} << 20u};

Bytes Pattern(std::size_t _sizeBytes, std::uint32_t _seed)
{
  Bytes bytes(_sizeBytes);
  for (std::size_t index = 0; index < _sizeBytes; ++index)
    bytes[index] = static_cast<std::uint8_t>((index * 31u) + (index >> 8u) + _seed);
  return bytes;
}

/// The next event, which must be of this kind.
template <typename T> T Expect(Ipc::Connection& _connection)
{
  std::optional<Ipc::CallEvent> event = _connection.NextEvent();
  T* expected = event ? std::get_if<T>(&*event) : nullptr;
  Assert::IsNotNull(expected, event ? std::format(L"another event came: {}", event->index()).c_str() : L"no event waits");
  return std::move(*expected);
}

void ExpectNothing(Ipc::Connection& _connection)
{
  const std::optional<Ipc::CallEvent> event = _connection.NextEvent();
  Assert::IsFalse(event.has_value(), L"expected no event");
}

void ExpectEnd(Ipc::Connection& _connection, Ipc::OutgoingCallId _call, Ipc::CallEnd _end)
{
  const auto ended = Expect<Ipc::CallEnded>(_connection);
  Assert::IsTrue(ended.call == _call);
  Assert::AreEqual(static_cast<std::uint32_t>(_end), static_cast<std::uint32_t>(ended.end));
}

/// Moves one frame, if there is one.
bool MoveOne(Ipc::Connection& _from, Ipc::Connection& _to, std::uint64_t _nowNanoseconds)
{
  const std::span<const std::uint8_t> frame = _from.FrameToSend(_nowNanoseconds);
  if (frame.empty())
    return false;
  const Bytes sent(frame.begin(), frame.end());
  _from.FrameSent();
  _to.Receive(sent, _nowNanoseconds);
  return true;
}

void MoveAll(Ipc::Connection& _one, Ipc::Connection& _other, std::uint64_t _nowNanoseconds)
{
  bool hasMoved = true;
  while (hasMoved)
  {
    hasMoved = MoveOne(_one, _other, _nowNanoseconds);
    hasMoved = MoveOne(_other, _one, _nowNanoseconds) || hasMoved;
  }
}

Ipc::OutgoingCallId MakeCall(Ipc::Connection& _connection, Bytes _record, std::uint32_t _answerBytesMax = 64,
                             std::uint64_t _deadlineNanoseconds = Ipc::NO_DEADLINE)
{
  const auto call = _connection.Call(std::move(_record), _answerBytesMax, _deadlineNanoseconds);
  if (!call)
    Assert::Fail(std::format(L"the call was not taken: {}", static_cast<std::uint32_t>(call.error())).c_str());
  return *call;
}

void ExpectFault(std::optional<Ipc::CallFault> _fault, Ipc::CallFault _expected)
{
  Assert::IsTrue(_fault == _expected);
}

template <typename T> std::optional<Ipc::CallFault> FaultOf(const std::expected<T, Ipc::CallFault>& _result)
{
  return _result ? std::nullopt : std::optional(_result.error());
}

/// A caller and a server that have told each other what they take.
struct Pair
{
  Ipc::Connection caller{WIDE};
  Ipc::Connection server;

  explicit Pair(const Ipc::Window& _serverWindow = WIDE)
    : server(_serverWindow)
  {
    MoveAll(caller, server, 0);
  }
};

/// One end that is open, and the frames a test sends it by hand.
struct Hostile
{
  Ipc::Connection connection;

  explicit Hostile(const Ipc::Window& _window = WIDE)
    : connection(_window)
  {
    Send(Ipc::OpenFrame{.window = WIDE});
    TakeFrames();
  }

  void Send(const Ipc::Frame& _frame)
  {
    Bytes bytes;
    Ipc::WriteFrame(_frame, bytes);
    connection.Receive(bytes, 0);
  }

  void SendCall(std::uint64_t _number, const Bytes& _piece, std::uint32_t _recordBytes, std::uint32_t _answerBytesMax = 0)
  {
    Send(Ipc::CallFirstFrame{.callNumber = _number,
                             .remainingNanoseconds = Ipc::NO_DEADLINE,
                             .recordBytes = _recordBytes,
                             .answerBytesMax = _answerBytesMax,
                             .piece = _piece});
  }

  void TakeFrames()
  {
    while (!connection.FrameToSend(0).empty())
      connection.FrameSent();
  }

  void ExpectBroken(const wchar_t* _why)
  {
    Assert::IsTrue(connection.IsClosed(), _why);
    std::optional<Ipc::CallEvent> last;
    while (auto event = connection.NextEvent())
      last = std::move(event);
    const auto* closed = last ? std::get_if<Ipc::ConnectionClosed>(&*last) : nullptr;
    Assert::IsNotNull(closed, _why);
    Assert::IsTrue(closed->reason == Ipc::CloseReason::BrokenByOtherEnd, _why);
  }
};

} // namespace

TEST_CLASS(ConnectionTests)
{
public:
  // ── Calls and answers ──

  TEST_METHOD(ACallArrivesWholeAndItsAnswerComesBack)
  {
    Pair pair;
    const auto call = MakeCall(pair.caller, {1, 2, 3});
    MoveAll(pair.caller, pair.server, 0);
    const auto arrived = Expect<Ipc::CallArrived>(pair.server);
    Assert::IsTrue(arrived.record == Bytes{1, 2, 3});
    Assert::IsTrue(arrived.deadlineNanoseconds == Ipc::NO_DEADLINE);

    Assert::IsTrue(pair.server.Answer(arrived.call, {4, 5}).has_value());
    MoveAll(pair.caller, pair.server, 0);
    const auto answer = Expect<Ipc::AnswerArrived>(pair.caller);
    Assert::IsTrue(answer.call == call);
    Assert::IsTrue(answer.record == Bytes{4, 5});
    ExpectNothing(pair.caller);
    ExpectNothing(pair.server);
  }

  TEST_METHOD(EachEndMayCallTheOtherAtOnce)
  {
    Pair pair;
    const auto there = MakeCall(pair.caller, {1});
    const auto back = MakeCall(pair.server, {2});
    MoveAll(pair.caller, pair.server, 0);
    const auto atServer = Expect<Ipc::CallArrived>(pair.server);
    const auto atCaller = Expect<Ipc::CallArrived>(pair.caller);
    Assert::IsTrue(pair.server.Answer(atServer.call, {3}).has_value());
    Assert::IsTrue(pair.caller.Answer(atCaller.call, {4}).has_value());
    MoveAll(pair.caller, pair.server, 0);
    const auto toCaller = Expect<Ipc::AnswerArrived>(pair.caller);
    const auto toServer = Expect<Ipc::AnswerArrived>(pair.server);
    Assert::IsTrue(toCaller.call == there && toCaller.record == Bytes{3});
    Assert::IsTrue(toServer.call == back && toServer.record == Bytes{4});
  }

  TEST_METHOD(AnswersComeInAnyOrder)
  {
    Pair pair;
    const auto first = MakeCall(pair.caller, {1});
    const auto second = MakeCall(pair.caller, {2});
    MoveAll(pair.caller, pair.server, 0);
    const auto firstArrived = Expect<Ipc::CallArrived>(pair.server);
    const auto secondArrived = Expect<Ipc::CallArrived>(pair.server);
    Assert::IsTrue(pair.server.Answer(secondArrived.call, {22}).has_value());
    MoveAll(pair.caller, pair.server, 0);
    Assert::IsTrue(Expect<Ipc::AnswerArrived>(pair.caller).call == second);
    Assert::IsTrue(pair.server.Answer(firstArrived.call, {11}).has_value());
    MoveAll(pair.caller, pair.server, 0);
    Assert::IsTrue(Expect<Ipc::AnswerArrived>(pair.caller).call == first);
  }

  TEST_METHOD(RecordsOfEverySizeRoundAFrameArriveWhole)
  {
    const std::size_t callRoom = Ipc::FRAME_BYTES_MAX - Ipc::CALL_FIRST_HEADER_BYTES;
    const std::size_t answerRoom = Ipc::FRAME_BYTES_MAX - Ipc::ANSWER_FIRST_HEADER_BYTES;
    const std::size_t moreRoom = Ipc::FRAME_BYTES_MAX - Ipc::MORE_HEADER_BYTES;
    for (const std::size_t size : {std::size_t{0}, std::size_t{1}, callRoom - 1, callRoom, callRoom + 1, answerRoom, answerRoom + 1,
                                   callRoom + moreRoom, callRoom + moreRoom + 1, answerRoom + moreRoom, answerRoom + moreRoom + 1})
    {
      Pair pair;
      const Bytes record = Pattern(size, 3);
      static_cast<void>(MakeCall(pair.caller, record, static_cast<std::uint32_t>(size)));
      MoveAll(pair.caller, pair.server, 0);
      auto arrived = Expect<Ipc::CallArrived>(pair.server);
      Assert::IsTrue(arrived.record == record);
      Assert::IsTrue(pair.server.Answer(arrived.call, std::move(arrived.record)).has_value());
      MoveAll(pair.caller, pair.server, 0);
      Assert::IsTrue(Expect<Ipc::AnswerArrived>(pair.caller).record == record);
    }
  }

  TEST_METHOD(ASmallCallIsNotHeldUpByALargeOne)
  {
    Pair pair;
    static_cast<void>(MakeCall(pair.caller, Pattern(1000000, 1)));
    static_cast<void>(MakeCall(pair.caller, {9}));
    Assert::IsTrue(MoveOne(pair.caller, pair.server, 0));
    Assert::IsTrue(MoveOne(pair.caller, pair.server, 0));
    Assert::IsTrue(Expect<Ipc::CallArrived>(pair.server).record == Bytes{9});
    MoveAll(pair.caller, pair.server, 0);
    Assert::IsTrue(Expect<Ipc::CallArrived>(pair.server).record == Pattern(1000000, 1));
  }

  TEST_METHOD(AnAnswerIsGivenOnceAndInsideItsRoom)
  {
    Pair pair;
    static_cast<void>(MakeCall(pair.caller, {1}, 2));
    MoveAll(pair.caller, pair.server, 0);
    const auto call = Expect<Ipc::CallArrived>(pair.server).call;
    ExpectFault(FaultOf(pair.server.Answer(call, {1, 2, 3})), Ipc::CallFault::TooLarge);
    Assert::IsTrue(pair.server.Answer(call, {1, 2}).has_value(), L"a call refused an answer still waits for one");
    ExpectFault(FaultOf(pair.server.Answer(call, {1})), Ipc::CallFault::NoSuchCall);
    ExpectFault(FaultOf(pair.server.Refuse(call)), Ipc::CallFault::NoSuchCall);
    ExpectFault(FaultOf(pair.server.Answer(Ipc::IncomingCallId{99}, {})), Ipc::CallFault::NoSuchCall);
  }

  TEST_METHOD(ARefusedCallWasNotStarted)
  {
    Pair pair;
    const auto call = MakeCall(pair.caller, {1});
    MoveAll(pair.caller, pair.server, 0);
    Assert::IsTrue(pair.server.Refuse(Expect<Ipc::CallArrived>(pair.server).call).has_value());
    MoveAll(pair.caller, pair.server, 0);
    ExpectEnd(pair.caller, call, Ipc::CallEnd::NotStarted);
  }

  TEST_METHOD(EachEndHasItsOutcome)
  {
    Assert::IsTrue(Ipc::OutcomeOf(Ipc::CallEnd::NotStarted) == PCode::Outcome::Busy);
    Assert::IsTrue(Ipc::OutcomeOf(Ipc::CallEnd::NotSent) == PCode::Outcome::Unreachable);
    Assert::IsTrue(Ipc::OutcomeOf(Ipc::CallEnd::TimedOut) == PCode::Outcome::TimedOut);
    Assert::IsTrue(Ipc::OutcomeOf(Ipc::CallEnd::Lost) == PCode::Outcome::TimedOut);
  }

  // ── Backpressure ──

  TEST_METHOD(NoCallIsTakenBeforeTheOtherEndSaysWhatItTakes)
  {
    Ipc::Connection caller(WIDE);
    Ipc::Connection server(WIDE);
    ExpectFault(FaultOf(caller.Call({1}, 0, Ipc::NO_DEADLINE)), Ipc::CallFault::Full);
    ExpectNothing(caller);
    MoveAll(caller, server, 0);
    static_cast<void>(Expect<Ipc::RoomAgain>(caller));
    static_cast<void>(MakeCall(caller, {1}));
  }

  TEST_METHOD(TheNumberOfCallsIsHeldToTheWindow)
  {
    Pair pair({.callCountMax = 2, .callBytesMax = 100, .answerBytesMax = 1000});
    static_cast<void>(MakeCall(pair.caller, {1}));
    static_cast<void>(MakeCall(pair.caller, {2}));
    ExpectFault(FaultOf(pair.caller.Call({3}, 0, Ipc::NO_DEADLINE)), Ipc::CallFault::Full);
    MoveAll(pair.caller, pair.server, 0);
    ExpectFault(FaultOf(pair.caller.Call({3}, 0, Ipc::NO_DEADLINE)), Ipc::CallFault::Full);
    ExpectNothing(pair.caller);

    Assert::IsTrue(pair.server.Answer(Expect<Ipc::CallArrived>(pair.server).call, {}).has_value());
    MoveAll(pair.caller, pair.server, 0);
    static_cast<void>(Expect<Ipc::AnswerArrived>(pair.caller));
    static_cast<void>(Expect<Ipc::RoomAgain>(pair.caller));
    ExpectNothing(pair.caller);
    static_cast<void>(MakeCall(pair.caller, {3}));
    MoveAll(pair.caller, pair.server, 0);
    Assert::IsFalse(pair.server.IsClosed());
  }

  TEST_METHOD(TheBytesOfCallsAndOfAnswersAreHeldToTheWindow)
  {
    Pair pair({.callCountMax = 8, .callBytesMax = 100, .answerBytesMax = 50});
    static_cast<void>(MakeCall(pair.caller, Pattern(60, 0), 20));
    ExpectFault(FaultOf(pair.caller.Call(Pattern(41, 0), 0, Ipc::NO_DEADLINE)), Ipc::CallFault::Full);
    ExpectFault(FaultOf(pair.caller.Call({}, 31, Ipc::NO_DEADLINE)), Ipc::CallFault::Full);
    static_cast<void>(MakeCall(pair.caller, Pattern(40, 0), 30));
    MoveAll(pair.caller, pair.server, 0);
    Assert::IsFalse(pair.server.IsClosed(), L"a window filled to its last byte is kept to");
  }

  TEST_METHOD(ACallThatNeverFitsIsNotToldToWait)
  {
    Pair pair({.callCountMax = 8, .callBytesMax = 100, .answerBytesMax = 50});
    ExpectFault(FaultOf(pair.caller.Call(Pattern(101, 0), 0, Ipc::NO_DEADLINE)), Ipc::CallFault::TooLarge);
    ExpectFault(FaultOf(pair.caller.Call({}, 51, Ipc::NO_DEADLINE)), Ipc::CallFault::TooLarge);
    Pair noServer(Ipc::Window{});
    ExpectFault(FaultOf(noServer.caller.Call({}, 0, Ipc::NO_DEADLINE)), Ipc::CallFault::TooLarge);
    Ipc::Connection unopened(WIDE);
    ExpectFault(FaultOf(unopened.Call({}, Ipc::RECORD_BYTES_MAX + 1, Ipc::NO_DEADLINE)), Ipc::CallFault::TooLarge);
  }

  TEST_METHOD(AWindowAboveTheCeilingIsStatedAsTheCeiling)
  {
    Pair pair({.callCountMax = 5000, .callBytesMax = ~std::uint64_t{0}, .answerBytesMax = ~std::uint64_t{0}});
    Assert::IsFalse(pair.caller.IsClosed());
    static_cast<void>(MakeCall(pair.caller, {1}, Ipc::RECORD_BYTES_MAX));
  }

  // ── Deadlines ──

  TEST_METHOD(TheTimeLeftIsWhatIsLeftWhenTheCallIsSent)
  {
    Pair pair;
    static_cast<void>(MakeCall(pair.caller, {1}, 0, 1000));
    // Asked for once, not taken by the channel, and asked for again later.
    Assert::IsFalse(pair.caller.FrameToSend(100).empty());
    const auto frame = pair.caller.FrameToSend(400);
    pair.server.Receive(frame, 5000);
    pair.caller.FrameSent();
    Assert::AreEqual<std::uint64_t>(5600, Expect<Ipc::CallArrived>(pair.server).deadlineNanoseconds);
  }

  TEST_METHOD(ACallPastItsDeadlineIsNotSent)
  {
    Pair pair;
    const auto call = MakeCall(pair.caller, {1}, 0, 1000);
    Assert::AreEqual<std::uint64_t>(1000, pair.caller.NextDeadlineNanoseconds());
    Assert::IsTrue(pair.caller.FrameToSend(1000).empty());
    Assert::AreEqual<std::uint64_t>(0, pair.caller.NextDeadlineNanoseconds(), L"an event waits");
    ExpectEnd(pair.caller, call, Ipc::CallEnd::NotStarted);
    Assert::AreEqual<std::uint64_t>(Ipc::NO_DEADLINE, pair.caller.NextDeadlineNanoseconds());
  }

  TEST_METHOD(ACallThatTimesOutIsCanceledAndItsLateAnswerDropped)
  {
    Pair pair({.callCountMax = 1, .callBytesMax = 100, .answerBytesMax = 100});
    const auto call = MakeCall(pair.caller, {1}, 10, 1000);
    MoveAll(pair.caller, pair.server, 0);
    const auto arrived = Expect<Ipc::CallArrived>(pair.server);
    pair.caller.PassTime(999);
    ExpectNothing(pair.caller);
    pair.caller.PassTime(1000);
    ExpectEnd(pair.caller, call, Ipc::CallEnd::TimedOut);
    MoveAll(pair.caller, pair.server, 1000);
    Assert::IsTrue(Expect<Ipc::CancelAsked>(pair.server).call == arrived.call);

    // Until it is answered it takes its place: the other end may still be at work on it.
    ExpectFault(FaultOf(pair.caller.Call({2}, 0, Ipc::NO_DEADLINE)), Ipc::CallFault::Full);
    Assert::IsTrue(pair.server.Answer(arrived.call, {5}).has_value());
    MoveAll(pair.caller, pair.server, 1001);
    static_cast<void>(Expect<Ipc::RoomAgain>(pair.caller));
    ExpectNothing(pair.caller);
  }

  TEST_METHOD(ADeadlineInTheMiddleOfAnAnswerDropsAllOfIt)
  {
    Pair pair;
    const auto call = MakeCall(pair.caller, {1}, 200000, 1000);
    MoveAll(pair.caller, pair.server, 0);
    Assert::IsTrue(pair.server.Answer(Expect<Ipc::CallArrived>(pair.server).call, Pattern(200000, 0)).has_value());
    Assert::IsTrue(MoveOne(pair.server, pair.caller, 0));
    pair.caller.PassTime(1000);
    ExpectEnd(pair.caller, call, Ipc::CallEnd::TimedOut);
    MoveAll(pair.caller, pair.server, 1000);
    ExpectNothing(pair.caller);
    ExpectNothing(pair.server);
    Assert::IsFalse(pair.caller.IsClosed() || pair.server.IsClosed());
  }

  TEST_METHOD(ACallThatArrivesPastItsDeadlineIsNotStarted)
  {
    Pair pair;
    const auto call = MakeCall(pair.caller, Pattern(100000, 0), 0, 1000);
    const auto frame = pair.caller.FrameToSend(0);
    pair.server.Receive(frame, 0);
    pair.caller.FrameSent();
    // The rest arrives too late by the server's clock, which has run ahead of the caller's.
    const auto rest = pair.caller.FrameToSend(0);
    pair.server.Receive(rest, 1000);
    pair.caller.FrameSent();
    ExpectNothing(pair.server);
    MoveAll(pair.caller, pair.server, 0);
    ExpectEnd(pair.caller, call, Ipc::CallEnd::NotStarted);
  }

  // ── Canceling ──

  TEST_METHOD(ACancelBeforeSendingEndsTheCallAtOnce)
  {
    Pair pair;
    const auto call = MakeCall(pair.caller, {1});
    pair.caller.Cancel(call);
    ExpectEnd(pair.caller, call, Ipc::CallEnd::NotStarted);
    Assert::IsTrue(pair.caller.FrameToSend(0).empty(), L"nothing was sent, so there is nothing to cancel");
    pair.caller.Cancel(call);
    ExpectNothing(pair.caller);
  }

  TEST_METHOD(ACancelInTheMiddleOfSendingStopsTheRest)
  {
    Pair pair({.callCountMax = 1, .callBytesMax = std::uint64_t{1} << 20u, .answerBytesMax = 0});
    const auto call = MakeCall(pair.caller, Pattern(1000000, 0), 0);
    Assert::IsTrue(MoveOne(pair.caller, pair.server, 0));
    pair.caller.Cancel(call);
    ExpectEnd(pair.caller, call, Ipc::CallEnd::NotStarted);
    ExpectFault(FaultOf(pair.caller.Call({1}, 0, Ipc::NO_DEADLINE)), Ipc::CallFault::Full);
    Assert::IsTrue(MoveOne(pair.caller, pair.server, 0));
    Assert::IsTrue(pair.caller.FrameToSend(0).empty());
    ExpectNothing(pair.server);
    MoveAll(pair.caller, pair.server, 0);
    static_cast<void>(Expect<Ipc::RoomAgain>(pair.caller));
    static_cast<void>(MakeCall(pair.caller, {1}, 0));
    MoveAll(pair.caller, pair.server, 0);
    Assert::IsTrue(Expect<Ipc::CallArrived>(pair.server).record == Bytes{1});
  }

  TEST_METHOD(ACancelAsksAndTheAnswerSaysWhatHappened)
  {
    Pair pair;
    const auto refused = MakeCall(pair.caller, {1});
    const auto finished = MakeCall(pair.caller, {2});
    MoveAll(pair.caller, pair.server, 0);
    const auto refusedArrived = Expect<Ipc::CallArrived>(pair.server);
    const auto finishedArrived = Expect<Ipc::CallArrived>(pair.server);
    pair.caller.Cancel(refused);
    pair.caller.Cancel(finished);
    pair.caller.Cancel(finished);
    ExpectNothing(pair.caller);
    MoveAll(pair.caller, pair.server, 0);
    Assert::IsTrue(Expect<Ipc::CancelAsked>(pair.server).call == refusedArrived.call);
    Assert::IsTrue(Expect<Ipc::CancelAsked>(pair.server).call == finishedArrived.call);
    ExpectNothing(pair.server);

    Assert::IsTrue(pair.server.Refuse(refusedArrived.call).has_value());
    Assert::IsTrue(pair.server.Answer(finishedArrived.call, {7}).has_value());
    MoveAll(pair.caller, pair.server, 0);
    ExpectEnd(pair.caller, refused, Ipc::CallEnd::NotStarted);
    Assert::IsTrue(Expect<Ipc::AnswerArrived>(pair.caller).record == Bytes{7});
  }

  TEST_METHOD(ACancelThatCrossesTheAnswerDoesNothing)
  {
    Pair pair;
    const auto call = MakeCall(pair.caller, {1});
    MoveAll(pair.caller, pair.server, 0);
    Assert::IsTrue(pair.server.Answer(Expect<Ipc::CallArrived>(pair.server).call, {2}).has_value());
    const auto view = pair.server.FrameToSend(0);
    const Bytes answer(view.begin(), view.end());
    pair.server.FrameSent();
    pair.caller.Cancel(call);
    Assert::IsTrue(MoveOne(pair.caller, pair.server, 0));
    pair.caller.Receive(answer, 0);
    Assert::IsTrue(Expect<Ipc::AnswerArrived>(pair.caller).record == Bytes{2});
    ExpectNothing(pair.server);
    Assert::IsFalse(pair.server.IsClosed());
  }

  TEST_METHOD(ACancelNotYetSentIsDroppedWhenTheAnswerComes)
  {
    Pair pair;
    const auto call = MakeCall(pair.caller, {1});
    MoveAll(pair.caller, pair.server, 0);
    Assert::IsTrue(pair.server.Answer(Expect<Ipc::CallArrived>(pair.server).call, {2}).has_value());
    pair.caller.Cancel(call);
    Assert::IsTrue(MoveOne(pair.server, pair.caller, 0));
    Assert::IsTrue(pair.caller.FrameToSend(0).empty());
  }

  // ── Closing ──

  TEST_METHOD(ClosingEndsEveryCallByWhatWasSentOfIt)
  {
    Pair pair;
    const auto sent = MakeCall(pair.caller, {1});
    MoveAll(pair.caller, pair.server, 0);
    const auto partly = MakeCall(pair.caller, Pattern(200000, 0));
    Assert::IsTrue(MoveOne(pair.caller, pair.server, 0));
    const auto unsent = MakeCall(pair.caller, {3});
    pair.caller.Close(Ipc::CloseReason::OtherEndGone);
    ExpectEnd(pair.caller, sent, Ipc::CallEnd::Lost);
    ExpectEnd(pair.caller, partly, Ipc::CallEnd::NotSent);
    ExpectEnd(pair.caller, unsent, Ipc::CallEnd::NotSent);
    Assert::IsTrue(Expect<Ipc::ConnectionClosed>(pair.caller).reason == Ipc::CloseReason::OtherEndGone);
    pair.caller.Close(Ipc::CloseReason::ClosedHere);
    ExpectNothing(pair.caller);
    Assert::IsTrue(pair.caller.FrameToSend(0).empty());
    ExpectFault(FaultOf(pair.caller.Call({}, 0, Ipc::NO_DEADLINE)), Ipc::CallFault::Closed);
  }

  TEST_METHOD(ACallNobodyHasTakenIsNotStartedOnceItsCallerIsGone)
  {
    Pair pair;
    static_cast<void>(MakeCall(pair.caller, {1}));
    static_cast<void>(MakeCall(pair.caller, {2}));
    MoveAll(pair.caller, pair.server, 0);
    const auto taken = Expect<Ipc::CallArrived>(pair.server);
    pair.server.Close(Ipc::CloseReason::OtherEndGone);
    static_cast<void>(Expect<Ipc::ConnectionClosed>(pair.server));
    ExpectNothing(pair.server);
    ExpectFault(FaultOf(pair.server.Answer(taken.call, {})), Ipc::CallFault::Closed);
  }

  // ── What the other end may not do ──

  TEST_METHOD(NothingComesBeforeOpenAndOpenComesOnce)
  {
    Hostile twice;
    twice.Send(Ipc::OpenFrame{.window = WIDE});
    twice.ExpectBroken(L"a second Open");
    Ipc::Connection early(WIDE);
    Bytes cancel;
    Ipc::WriteFrame(Ipc::CancelFrame{.callNumber = 1}, cancel);
    early.Receive(cancel, 0);
    Assert::IsTrue(early.IsClosed());
    Hostile noFrame;
    noFrame.connection.Receive(Bytes{1, 2, 3}, 0);
    noFrame.ExpectBroken(L"bytes that are no frame");
  }

  TEST_METHOD(ACallOutsideTheWindowBreaksTheConnection)
  {
    const Ipc::Window narrow{.callCountMax = 1, .callBytesMax = 10, .answerBytesMax = 20};
    Hostile count(narrow);
    count.SendCall(1, {1}, 1);
    count.SendCall(2, {1}, 1);
    count.ExpectBroken(L"one call too many");
    Hostile bytes(narrow);
    bytes.SendCall(1, Bytes(11), 11);
    bytes.ExpectBroken(L"one byte too many");
    Hostile room(narrow);
    room.SendCall(1, {}, 0, 21);
    room.ExpectBroken(L"one byte of answer too many");
    Hostile refused(narrow);
    refused.SendCall(1, {}, 0);
    refused.Send(Ipc::CancelFrame{.callNumber = 1});
    static_cast<void>(Expect<Ipc::CallArrived>(refused.connection));
    Assert::IsTrue(refused.connection.Refuse(Ipc::IncomingCallId{1}).has_value());
    refused.SendCall(2, {}, 0);
    refused.ExpectBroken(L"a call keeps its place until its answer has gone");
  }

  TEST_METHOD(CallNumbersOnlyRise)
  {
    Hostile hostile;
    hostile.SendCall(5, {}, 0);
    hostile.SendCall(5, {}, 0);
    hostile.ExpectBroken(L"a number used twice");
    Hostile lower;
    lower.SendCall(5, {}, 0);
    lower.SendCall(4, {}, 0);
    lower.ExpectBroken(L"a lower number");
  }

  TEST_METHOD(PiecesThatDoNotFollowBreakTheConnection)
  {
    const Bytes full(Ipc::FRAME_BYTES_MAX - Ipc::CALL_FIRST_HEADER_BYTES);
    const auto recordBytes = static_cast<std::uint32_t>(full.size() + 5);
    Hostile unknown;
    unknown.Send(Ipc::CallMoreFrame{.callNumber = 1, .piece = Bytes{1}});
    unknown.ExpectBroken(L"more of a call that never began");
    Hostile tooMuch;
    tooMuch.SendCall(1, full, recordBytes);
    tooMuch.Send(Ipc::CallMoreFrame{.callNumber = 1, .piece = Bytes(6)});
    tooMuch.ExpectBroken(L"more than the record has");
    Hostile tooLittle;
    tooLittle.SendCall(1, full, recordBytes);
    tooLittle.Send(Ipc::CallMoreFrame{.callNumber = 1, .piece = Bytes(4)});
    tooLittle.ExpectBroken(L"a piece shorter than it could be");
    Hostile afterEnd;
    afterEnd.SendCall(1, {1}, 1);
    afterEnd.Send(Ipc::CallMoreFrame{.callNumber = 1, .piece = Bytes{1}});
    afterEnd.ExpectBroken(L"more of a call that was whole");
  }

  TEST_METHOD(AnAnswerNobodyAskedForBreaksTheConnection)
  {
    Hostile unknown;
    unknown.Send(Ipc::AnswerFirstFrame{.callNumber = 1, .recordBytes = 0, .piece = {}});
    unknown.ExpectBroken(L"an answer to no call");
    Hostile unsent;
    static_cast<void>(MakeCall(unsent.connection, {1}));
    unsent.Send(Ipc::NotStartedFrame{.callNumber = 1});
    unsent.ExpectBroken(L"an answer to a call that was not sent");
    Hostile partly;
    static_cast<void>(MakeCall(partly.connection, Pattern(200000, 0)));
    Assert::IsFalse(partly.connection.FrameToSend(0).empty());
    partly.connection.FrameSent();
    partly.Send(Ipc::NotStartedFrame{.callNumber = 1});
    partly.ExpectBroken(L"an answer to a call that was not sent whole");
    Hostile tooLarge;
    static_cast<void>(MakeCall(tooLarge.connection, {1}, 2));
    tooLarge.TakeFrames();
    tooLarge.Send(Ipc::AnswerFirstFrame{.callNumber = 1, .recordBytes = 3, .piece = Bytes(3)});
    tooLarge.ExpectBroken(L"an answer above its room");
    Hostile twice;
    static_cast<void>(MakeCall(twice.connection, {1}));
    twice.TakeFrames();
    twice.Send(Ipc::NotStartedFrame{.callNumber = 1});
    twice.Send(Ipc::NotStartedFrame{.callNumber = 1});
    twice.ExpectBroken(L"a second answer");
    Hostile more;
    static_cast<void>(MakeCall(more.connection, {1}));
    more.TakeFrames();
    more.Send(Ipc::AnswerMoreFrame{.callNumber = 1, .piece = Bytes{1}});
    more.ExpectBroken(L"more of an answer that never began");
    Hostile early;
    static_cast<void>(MakeCall(early.connection, Pattern(200000, 0)));
    Assert::IsFalse(early.connection.FrameToSend(0).empty());
    early.connection.FrameSent();
    early.Send(Ipc::AnswerFirstFrame{.callNumber = 1, .recordBytes = 1, .piece = Bytes(1)});
    early.ExpectBroken(L"a record in answer to a call that was not sent whole");
    Hostile tooLittle;
    static_cast<void>(MakeCall(tooLittle.connection, {1}, 100000));
    tooLittle.TakeFrames();
    tooLittle.Send(
      Ipc::AnswerFirstFrame{.callNumber = 1, .recordBytes = 100000, .piece = Bytes(Ipc::FRAME_BYTES_MAX - Ipc::ANSWER_FIRST_HEADER_BYTES)});
    Assert::IsFalse(tooLittle.connection.IsClosed());
    tooLittle.Send(Ipc::AnswerMoreFrame{.callNumber = 1, .piece = Bytes(1)});
    tooLittle.ExpectBroken(L"a piece of an answer shorter than it could be");
  }

  TEST_METHOD(ACancelOfNoCallOrTwiceBreaksTheConnection)
  {
    Hostile unknown;
    unknown.Send(Ipc::CancelFrame{.callNumber = 1});
    unknown.ExpectBroken(L"a cancel of a call never made");
    Hostile twice;
    twice.SendCall(1, {}, 0);
    twice.Send(Ipc::CancelFrame{.callNumber = 1});
    twice.Send(Ipc::CancelFrame{.callNumber = 1});
    twice.ExpectBroken(L"a second cancel");
  }

  // ── Everything at once ──

  // Two ends that keep the contract, over channels that hold a few frames, doing everything they may in an order drawn
  // from a seed. Whatever the order, neither breaks the other, every call ends once, and every record is its own.
  TEST_METHOD(AnyOrderOfEverythingKeepsTheContract)
  {
    for (std::uint32_t seed = 1; seed <= 200; ++seed)
      RunMixed(seed);
  }

private:
  /// One end of the mixed run, and what it knows it did.
  struct Side
  {
    Ipc::Connection connection{Ipc::Window{.callCountMax = 3, .callBytesMax = 300000, .answerBytesMax = 300000}};
    std::deque<Bytes> channel; // what it sent and the other has not received
    std::map<std::uint64_t, std::uint32_t> open;
    std::vector<Ipc::CallArrived> inHand;
    std::uint32_t callCount = 0;
    std::uint32_t endCount = 0;
  };

  static std::uint32_t Draw(std::uint64_t& _state, std::uint32_t _below)
  {
    _state = (_state * 6364136223846793005u) + 1442695040888963407u;
    return static_cast<std::uint32_t>(_state >> 33u) % _below;
  }

  static void TakeEvents(Side& _side)
  {
    while (auto event = _side.connection.NextEvent())
    {
      if (auto* arrived = std::get_if<Ipc::CallArrived>(&*event))
      {
        Assert::IsTrue(arrived->record == Pattern(arrived->record.size(), static_cast<std::uint32_t>(arrived->record.size())));
        _side.inHand.push_back(std::move(*arrived));
        Assert::IsTrue(_side.inHand.size() <= 3);
      }
      else if (const auto* answer = std::get_if<Ipc::AnswerArrived>(&*event))
      {
        const auto found = _side.open.find(static_cast<std::uint64_t>(answer->call));
        Assert::IsTrue(found != _side.open.end(), L"a call that ended twice, or was never made");
        Assert::IsTrue(answer->record == Pattern(found->second, found->second));
        _side.open.erase(found);
        ++_side.endCount;
      }
      else if (const auto* ended = std::get_if<Ipc::CallEnded>(&*event))
      {
        Assert::AreEqual<std::size_t>(1, _side.open.erase(static_cast<std::uint64_t>(ended->call)));
        ++_side.endCount;
      }
      Assert::IsFalse(std::holds_alternative<Ipc::ConnectionClosed>(*event), L"a connection broke");
    }
  }

  static void Step(Side& _side, Side& _other, std::uint64_t& _state, std::uint64_t _nowNanoseconds, bool _mayCall)
  {
    constexpr std::array<std::uint32_t, 6> SIZES{0, 1, 500, 65508, 66000, 200000};
    switch (Draw(_state, 8))
    {
    case 0:
    case 1:
      if (_mayCall)
      {
        // The answer to a call is as long as the call, so each end can check what it gets.
        const std::uint32_t size = SIZES[Draw(_state, 6)];
        const std::uint64_t deadline = Draw(_state, 2) == 0 ? Ipc::NO_DEADLINE : _nowNanoseconds + Draw(_state, 40);
        const auto call = _side.connection.Call(Pattern(size, size), size, deadline);
        if (call)
        {
          _side.open[static_cast<std::uint64_t>(*call)] = size;
          ++_side.callCount;
        }
      }
      break;
    case 2:
      if (!_side.open.empty() && Draw(_state, 3) == 0)
        _side.connection.Cancel(Ipc::OutgoingCallId{_side.open.begin()->first});
      break;
    case 3:
      if (!_side.inHand.empty())
      {
        Ipc::CallArrived call = std::move(_side.inHand.back());
        _side.inHand.pop_back();
        const bool isTaken = Draw(_state, 4) == 0 ? _side.connection.Refuse(call.call).has_value()
                                                  : _side.connection.Answer(call.call, std::move(call.record)).has_value();
        Assert::IsTrue(isTaken);
      }
      break;
    case 4:
    case 5:
      if (_side.channel.size() < 4)
      {
        const auto frame = _side.connection.FrameToSend(_nowNanoseconds);
        if (!frame.empty())
        {
          _side.channel.emplace_back(frame.begin(), frame.end());
          _side.connection.FrameSent();
        }
      }
      break;
    default:
      if (!_other.channel.empty())
      {
        _side.connection.Receive(_other.channel.front(), _nowNanoseconds);
        _other.channel.pop_front();
      }
      break;
    }
    _side.connection.PassTime(_nowNanoseconds);
    TakeEvents(_side);
  }

  static void RunMixed(std::uint32_t _seed)
  {
    std::uint64_t state = _seed;
    std::array<Side, 2> sides;
    std::uint64_t now = 1;
    constexpr std::uint32_t CALLING_STEPS = 1500;
    constexpr std::uint32_t SETTLING_STEPS = 3000;
    for (std::uint32_t step = 0; step < CALLING_STEPS + SETTLING_STEPS; ++step)
    {
      const std::uint32_t side = Draw(state, 2);
      Step(sides[side], sides[1 - side], state, now, step < CALLING_STEPS);
      now += Draw(state, 2);
    }
    for (Side& side : sides)
    {
      Assert::IsTrue(side.callCount > 10, L"the run did too little to show anything");
      Assert::AreEqual(side.callCount, side.endCount, std::format(L"seed {}", _seed).c_str());
      // Every place in the window came back.
      for (std::uint32_t count = 0; count < 3; ++count)
        Assert::IsTrue(side.connection.Call(Pattern(100000, 0), 100000, Ipc::NO_DEADLINE).has_value());
    }
  }
};

} // namespace Neuron::IpcTests
