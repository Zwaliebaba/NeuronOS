// Tests/SimulatedPlatformTests/ChannelTests.cpp
//
// Channels, with both ends in one process as Tests/PlatformTests/ChannelTests.cpp has them, and between two.
#include "pch.h"

#include "Tests/SimulatedPlatformTests/HandDriven.h"

#include <array>
#include <cstdint>
#include <variant>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SimulatedPlatformTests
{

namespace
{

std::vector<std::uint8_t> NextMessage(Platform::Port& _port, Platform::ChannelId _channel)
{
  const auto message = Next<Platform::MessageArrived>(_port);
  Assert::IsTrue(message.channel == _channel);
  return {message.bytes.begin(), message.bytes.end()};
}

} // namespace

TEST_CLASS(ChannelTests)
{
public:
  TEST_METHOD(MessagesArriveWholeInOrderInEitherDirection)
  {
    HandDriven driven;
    Platform::Port& port = driven.Launcher();
    const auto pair = *port.CreateChannelPair();
    for (std::uint8_t message = 0; message < 10; ++message)
      Assert::IsTrue(port.Send(pair.first, Pattern(std::size_t{message} * 1000u, message)).has_value());
    for (std::uint8_t message = 0; message < 10; ++message)
      Assert::IsTrue(NextMessage(port, pair.second) == Pattern(std::size_t{message} * 1000u, message));
    Assert::IsTrue(port.Send(pair.second, Bytes("and back")).has_value());
    Assert::AreEqual(std::string("and back"), Text(NextMessage(port, pair.first)));
  }

  TEST_METHOD(TheLargestMessageArrivesWholeAndOneByteMoreIsRefused)
  {
    HandDriven driven;
    Platform::Port& port = driven.Launcher();
    const auto pair = *port.CreateChannelPair();
    const auto largest = Pattern(Platform::CHANNEL_MESSAGE_BYTES_MAX, 7);
    Assert::IsTrue(port.Send(pair.first, largest).has_value());
    Assert::IsTrue(NextMessage(port, pair.second) == largest);
    ExpectFault(port.Send(pair.first, Pattern(Platform::CHANNEL_MESSAGE_BYTES_MAX + 1, 7)), Platform::PortFault::Invalid);
  }

  TEST_METHOD(ASenderTooFarAheadIsToldFullAndThenWritable)
  {
    HandDriven driven;
    Platform::Port& port = driven.Launcher();
    const auto pair = *port.CreateChannelPair();
    for (std::size_t message = 0; message < Platform::CHANNEL_MESSAGE_COUNT_IN_FLIGHT_MAX; ++message)
      Assert::IsTrue(port.Send(pair.first, Bytes("small")).has_value());
    ExpectFault(port.Send(pair.first, Bytes("one too many")), Platform::PortFault::Full);
    std::size_t arrived = 0;
    for (bool writable = false; !writable;)
    {
      const Platform::Event event = port.Wait(port.MonotonicNanoseconds() + EVENT_WAIT_NANOSECONDS);
      if (std::holds_alternative<Platform::MessageArrived>(event))
        ++arrived;
      else
        writable = std::get<Platform::ChannelWritable>(event).channel == pair.first;
    }
    Assert::IsTrue(port.Send(pair.first, Bytes("one more")).has_value());
    for (; arrived < Platform::CHANNEL_MESSAGE_COUNT_IN_FLIGHT_MAX + 1; ++arrived)
      static_cast<void>(NextMessage(port, pair.second));
    ExpectQuiet(port);
  }

  TEST_METHOD(TheBytesInFlightAreBoundedToo)
  {
    HandDriven driven;
    Platform::Port& port = driven.Launcher();
    const auto pair = *port.CreateChannelPair();
    const auto largest = Pattern(Platform::CHANNEL_MESSAGE_BYTES_MAX, 1);
    for (std::size_t sent = 0; sent < Platform::CHANNEL_BYTES_IN_FLIGHT_MAX; sent += largest.size())
      Assert::IsTrue(port.Send(pair.second, largest).has_value());
    ExpectFault(port.Send(pair.second, Bytes("x")), Platform::PortFault::Full);
  }

  TEST_METHOD(ClosingOneEndClosesTheOtherAfterWhatWasSent)
  {
    HandDriven driven;
    Platform::Port& port = driven.Launcher();
    const auto pair = *port.CreateChannelPair();
    Assert::IsTrue(port.Send(pair.first, Bytes("last words")).has_value());
    Assert::IsTrue(port.Send(pair.first, Pattern(300'000, 3)).has_value());
    port.CloseChannel(pair.first);
    Assert::AreEqual(std::string("last words"), Text(NextMessage(port, pair.second)));
    Assert::IsTrue(NextMessage(port, pair.second) == Pattern(300'000, 3));
    Assert::IsTrue(Next<Platform::ChannelClosed>(port).channel == pair.second);
    ExpectFault(port.Send(pair.second, Bytes("to no one")), Platform::PortFault::Closed);
    ExpectFault(port.Send(pair.first, Bytes("x")), Platform::PortFault::Invalid);
    port.CloseChannel(pair.second);
    ExpectFault(port.Send(pair.second, Bytes("x")), Platform::PortFault::Invalid);
    const auto later = *port.CreateChannelPair();
    Assert::IsTrue(later.first != pair.first && later.first != pair.second);
  }

  TEST_METHOD(AMessageSentBeforeTheEndWasHandedOnReachesWhoGetsIt)
  {
    HandDriven driven;
    Platform::Port& launcher = driven.Launcher();
    const auto early = *launcher.CreateChannelPair();
    Assert::IsTrue(launcher.Send(early.first, Bytes("early")).has_value());
    driven.Simulation().RunFor(SECOND_NANOSECONDS);
    const std::array handed{early.second};
    const auto child = driven.Start(handed);
    Assert::AreEqual(std::string("early"), Text(NextMessage(child.port, child.port.StartupChannels()[0])));
    Assert::IsTrue(child.port.Send(child.port.StartupChannels()[0], Bytes("answer")).has_value());
    Assert::AreEqual(std::string("answer"), Text(NextMessage(launcher, early.first)));
  }

  TEST_METHOD(ACrashLosesOnlyTheLastOfWhatWasSent)
  {
    bool lostSome = false;
    bool keptSome = false;
    for (std::uint64_t seed = 0; seed < 50; ++seed)
    {
      HandDriven driven(seed);
      Platform::Port& launcher = driven.Launcher();
      const auto pair = *launcher.CreateChannelPair();
      const std::array handed{pair.second};
      const auto child = driven.Start(handed);
      for (std::uint8_t message = 0; message < 10; ++message)
        Assert::IsTrue(child.port.Send(child.port.StartupChannels()[0], {&message, 1}).has_value());
      driven.Simulation().Crash(child.number);
      std::uint8_t expected = 0;
      bool closed = false;
      bool ended = false;
      while (!closed || !ended)
      {
        const Platform::Event event = launcher.Wait(launcher.MonotonicNanoseconds() + EVENT_WAIT_NANOSECONDS);
        Assert::IsFalse(std::holds_alternative<Platform::TimedOut>(event));
        if (const auto* const message = std::get_if<Platform::MessageArrived>(&event))
        {
          Assert::IsFalse(closed);
          Assert::IsTrue(message->bytes.front() == expected++);
        }
        closed = closed || std::holds_alternative<Platform::ChannelClosed>(event);
        ended = ended || std::holds_alternative<Platform::ProcessEnded>(event);
      }
      lostSome = lostSome || expected < 10;
      keptSome = keptSome || expected > 0;
    }
    Assert::IsTrue(lostSome && keptSome);
  }
};

} // namespace Neuron::SimulatedPlatformTests
