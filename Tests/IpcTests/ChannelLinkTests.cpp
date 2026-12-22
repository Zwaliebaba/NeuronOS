// Tests/IpcTests/ChannelLinkTests.cpp
//
// Two links over a channel of the real port, both ends held by this process, as Tests/PlatformTests/ChannelTests.cpp
// holds them (ADR-044): that a connection's frames, its backpressure and its close fit what a port does.
#include "pch.h"
#include "Ipc/CallEvent.h"
#include "Ipc/ChannelLink.h"
#include "Platform/OpenPort.h"
#include "Platform/Port.h"

#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::IpcTests
{

namespace
{

using Bytes = std::vector<std::uint8_t>;

// Long enough for anything here in one process; a link silent this long has lost something.
constexpr std::uint64_t ROUND_WAIT_NANOSECONDS = 10'000'000'000;

constexpr Ipc::Window WINDOW{.callCountMax = 4, .callBytesMax = std::uint64_t{32} << 20u, .answerBytesMax = std::uint64_t{32} << 20u};

Bytes Pattern(std::size_t _sizeBytes)
{
  Bytes bytes(_sizeBytes);
  for (std::size_t index = 0; index < _sizeBytes; ++index)
    bytes[index] = static_cast<std::uint8_t>((index * 31u) + (index >> 8u));
  return bytes;
}

/// The port, and a link at each end of one channel of it.
struct Fixture
{
  std::unique_ptr<Platform::Port> port;
  std::unique_ptr<Ipc::ChannelLink> caller;
  std::unique_ptr<Ipc::ChannelLink> server;

  Fixture()
  {
    auto opened = Platform::OpenPort();
    if (!opened)
      Assert::Fail(std::format(L"OpenPort failed with fault {}", static_cast<std::uint32_t>(opened.error())).c_str());
    port = std::move(*opened);
    const auto pair = port->CreateChannelPair();
    Assert::IsTrue(pair.has_value());
    caller = std::make_unique<Ipc::ChannelLink>(*port, pair->first, WINDOW);
    server = std::make_unique<Ipc::ChannelLink>(*port, pair->second, WINDOW);
    caller->SendWaiting();
    server->SendWaiting();
  }

  /// Rounds of the loop a process runs, until the link has an event.
  Ipc::CallEvent NextEvent(Ipc::ChannelLink& _link)
  {
    for (;;)
    {
      if (auto event = _link.Calls().NextEvent())
        return std::move(*event);
      Round();
    }
  }

  template <typename T> T Expect(Ipc::ChannelLink& _link)
  {
    Ipc::CallEvent event = NextEvent(_link);
    T* expected = std::get_if<T>(&event);
    Assert::IsNotNull(expected, std::format(L"another event came: {}", event.index()).c_str());
    return std::move(*expected);
  }

  void Round()
  {
    caller->SendWaiting();
    server->SendWaiting();
    const Platform::Event event = port->Wait(port->MonotonicNanoseconds() + ROUND_WAIT_NANOSECONDS);
    Assert::IsFalse(std::holds_alternative<Platform::TimedOut>(event), L"no event came");
    const bool isCallers = caller->Handle(event);
    const bool isServers = server->Handle(event);
    Assert::IsTrue(isCallers != isServers, L"an event is one link's");
  }

  /// Makes a call once the other end has said what it takes.
  Ipc::OutgoingCallId Call(const Bytes& _record, std::uint32_t _answerBytesMax, std::uint64_t _deadlineNanoseconds = Ipc::NO_DEADLINE)
  {
    auto call = caller->Calls().Call(_record, _answerBytesMax, _deadlineNanoseconds);
    if (!call && call.error() == Ipc::CallFault::Full)
    {
      static_cast<void>(Expect<Ipc::RoomAgain>(*caller));
      call = caller->Calls().Call(_record, _answerBytesMax, _deadlineNanoseconds);
    }
    Assert::IsTrue(call.has_value());
    return *call;
  }
};

} // namespace

TEST_CLASS(ChannelLinkTests)
{
public:
  TEST_METHOD(ACallAndItsAnswerCrossAChannel)
  {
    Fixture fixture;
    const auto call = fixture.Call({1, 2, 3}, 16);
    const auto arrived = fixture.Expect<Ipc::CallArrived>(*fixture.server);
    Assert::IsTrue(arrived.record == Bytes{1, 2, 3});
    Assert::IsTrue(fixture.server->Calls().Answer(arrived.call, {4}).has_value());
    const auto answer = fixture.Expect<Ipc::AnswerArrived>(*fixture.caller);
    Assert::IsTrue(answer.call == call);
    Assert::IsTrue(answer.record == Bytes{4});
  }

  // The largest record is four times what a channel holds in flight, so this goes through Full and ChannelWritable, in
  // both directions.
  TEST_METHOD(TheLargestRecordCrossesAChannelThatFillsUp)
  {
    static_assert(Ipc::RECORD_BYTES_MAX > Platform::CHANNEL_BYTES_IN_FLIGHT_MAX);
    static_assert(Ipc::FRAME_BYTES_MAX <= Platform::CHANNEL_MESSAGE_BYTES_MAX);
    Fixture fixture;
    const Bytes largest = Pattern(Ipc::RECORD_BYTES_MAX);
    static_cast<void>(fixture.Call(largest, Ipc::RECORD_BYTES_MAX));
    auto arrived = fixture.Expect<Ipc::CallArrived>(*fixture.server);
    Assert::IsTrue(arrived.record == largest);
    Assert::IsTrue(fixture.server->Calls().Answer(arrived.call, std::move(arrived.record)).has_value());
    Assert::IsTrue(fixture.Expect<Ipc::AnswerArrived>(*fixture.caller).record == largest);
  }

  TEST_METHOD(ACallEndsAtItsDeadline)
  {
    Fixture fixture;
    const std::uint64_t deadline = fixture.port->MonotonicNanoseconds() + 200'000'000;
    const auto call = fixture.Call({1}, 16, deadline);
    const auto arrived = fixture.Expect<Ipc::CallArrived>(*fixture.server);
    Assert::AreEqual(deadline, fixture.caller->Calls().NextDeadlineNanoseconds());
    const Platform::Event event = fixture.port->Wait(deadline);
    Assert::IsTrue(std::holds_alternative<Platform::TimedOut>(event));
    Assert::IsFalse(fixture.caller->Handle(event));
    const auto ended = fixture.Expect<Ipc::CallEnded>(*fixture.caller);
    Assert::IsTrue(ended.call == call && ended.end == Ipc::CallEnd::TimedOut);
    Assert::IsTrue(fixture.Expect<Ipc::CancelAsked>(*fixture.server).call == arrived.call);
  }

  TEST_METHOD(AnAnswerGivenBeforeClosingStillArrives)
  {
    Fixture fixture;
    static_cast<void>(fixture.Call({1}, 16));
    const auto lost = fixture.Call({2}, 16);
    const auto arrived = fixture.Expect<Ipc::CallArrived>(*fixture.server);
    static_cast<void>(fixture.Expect<Ipc::CallArrived>(*fixture.server));
    Assert::IsTrue(fixture.server->Calls().Answer(arrived.call, {9}).has_value());
    fixture.server->SendWaiting();
    fixture.server->Close();
    // Something to send to an end that is gone, before what it sent has been read.
    fixture.caller->Calls().Cancel(lost);
    fixture.caller->SendWaiting();
    Assert::IsTrue(fixture.Expect<Ipc::AnswerArrived>(*fixture.caller).record == Bytes{9});
    const auto ended = fixture.Expect<Ipc::CallEnded>(*fixture.caller);
    Assert::IsTrue(ended.call == lost && ended.end == Ipc::CallEnd::Lost);
    Assert::IsTrue(fixture.Expect<Ipc::ConnectionClosed>(*fixture.caller).reason == Ipc::CloseReason::OtherEndGone);
  }

  TEST_METHOD(AnEndThatSendsNoFrameIsCutOff)
  {
    Fixture fixture;
    const auto pair = fixture.port->CreateChannelPair();
    Assert::IsTrue(pair.has_value());
    Ipc::ChannelLink link(*fixture.port, pair->first, WINDOW);
    Assert::IsTrue(fixture.port->Send(pair->second, Bytes{1, 2, 3}).has_value());
    while (!link.Calls().IsClosed())
    {
      const Platform::Event event = fixture.port->Wait(fixture.port->MonotonicNanoseconds() + ROUND_WAIT_NANOSECONDS);
      Assert::IsFalse(std::holds_alternative<Platform::TimedOut>(event), L"no event came");
      link.Handle(event);
      fixture.caller->Handle(event);
      fixture.server->Handle(event);
    }
    const auto closed = link.Calls().NextEvent();
    Assert::IsTrue(closed.has_value() && std::holds_alternative<Ipc::ConnectionClosed>(*closed));
    // The channel closed with it, which the other end is told.
    for (;;)
    {
      const Platform::Event event = fixture.port->Wait(fixture.port->MonotonicNanoseconds() + ROUND_WAIT_NANOSECONDS);
      Assert::IsFalse(std::holds_alternative<Platform::TimedOut>(event), L"no event came");
      const auto* gone = std::get_if<Platform::ChannelClosed>(&event);
      if (gone != nullptr && gone->channel == pair->second)
        break;
    }
    fixture.port->CloseChannel(pair->second);
  }
};

} // namespace Neuron::IpcTests
