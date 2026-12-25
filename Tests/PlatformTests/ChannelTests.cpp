// Tests/PlatformTests/ChannelTests.cpp
//
// Channels, through the platform contract alone (ADR-025): both ends of a pair are held by this process, so what one
// end sends is read by the same port that sent it. Handing an end to another process is tested with the processes row.
#include "pch.h"

#include "Platform/OpenPort.h"
#include "Platform/Port.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::PlatformTests
{

namespace
{

// Long enough for anything a channel does in one process; a channel that stays silent this long has lost something.
constexpr std::uint64_t EVENT_WAIT_NANOSECONDS = 5'000'000'000;

std::unique_ptr<Platform::Port> OpenChannelPort()
{
  auto opened = Platform::OpenPort();
  if (!opened)
    Assert::Fail(std::format(L"OpenPort failed with fault {}", static_cast<std::uint32_t>(opened.error())).c_str());
  return std::move(*opened);
}

Platform::ChannelPair CreatePair(Platform::Port& _port)
{
  const auto pair = _port.CreateChannelPair();
  if (!pair)
    Assert::Fail(std::format(L"CreateChannelPair failed with fault {}", static_cast<std::uint32_t>(pair.error())).c_str());
  return *pair;
}

/// The next event, which must come before the wait runs out.
Platform::Event NextEvent(Platform::Port& _port)
{
  const Platform::Event event = _port.Wait(_port.MonotonicNanoseconds() + EVENT_WAIT_NANOSECONDS);
  Assert::IsFalse(std::holds_alternative<Platform::TimedOut>(event), L"no event came");
  return event;
}

/// The next message, which must arrive on the channel, as a copy: its bytes are the port's only until the next Wait.
std::vector<std::uint8_t> NextMessage(Platform::Port& _port, Platform::ChannelId _channel)
{
  const Platform::Event event = NextEvent(_port);
  const auto* message = std::get_if<Platform::MessageArrived>(&event);
  Assert::IsNotNull(message, std::format(L"expected a message, and event {} came", event.index()).c_str());
  Assert::IsTrue(message->channel == _channel);
  return {message->bytes.begin(), message->bytes.end()};
}

void ExpectClosed(Platform::Port& _port, Platform::ChannelId _channel)
{
  const Platform::Event event = NextEvent(_port);
  const auto* closed = std::get_if<Platform::ChannelClosed>(&event);
  Assert::IsNotNull(closed, std::format(L"expected ChannelClosed, and event {} came", event.index()).c_str());
  Assert::IsTrue(closed->channel == _channel);
}

std::vector<std::uint8_t> Pattern(std::size_t _sizeBytes, std::uint8_t _seed)
{
  std::vector<std::uint8_t> bytes(_sizeBytes);
  for (std::size_t index = 0; index < _sizeBytes; ++index)
    bytes[index] = static_cast<std::uint8_t>((index * 31u) + _seed);
  return bytes;
}

std::span<const std::uint8_t> Text(std::string_view _text)
{
  return {reinterpret_cast<const std::uint8_t*>(_text.data()), _text.size()};
}

} // namespace

TEST_CLASS(ChannelTests)
{
public:
  TEST_METHOD(AMessageArrivesWholeAtTheOtherEndInEitherDirection)
  {
    auto port = OpenChannelPort();
    const auto pair = CreatePair(*port);
    Assert::IsTrue(pair.first != pair.second);

    Assert::IsTrue(port->Send(pair.first, Text("there")).has_value());
    const auto there = NextMessage(*port, pair.second);
    Assert::IsTrue(std::ranges::equal(there, Text("there")));
    Assert::IsTrue(port->Send(pair.second, Text("and back")).has_value());
    const auto back = NextMessage(*port, pair.first);
    Assert::IsTrue(std::ranges::equal(back, Text("and back")));
  }

  TEST_METHOD(MessagesArriveInTheOrderSentAndKeepTheirBounds)
  {
    auto port = OpenChannelPort();
    const auto pair = CreatePair(*port);
    for (std::uint8_t message = 0; message < 10; ++message)
      Assert::IsTrue(port->Send(pair.first, Pattern(std::size_t{message} * 1000u, message)).has_value());
    for (std::uint8_t message = 0; message < 10; ++message)
      Assert::IsTrue(NextMessage(*port, pair.second) == Pattern(std::size_t{message} * 1000u, message));
  }

  TEST_METHOD(AnEmptyMessageArrivesEmpty)
  {
    auto port = OpenChannelPort();
    const auto pair = CreatePair(*port);
    Assert::IsTrue(port->Send(pair.second, {}).has_value());
    Assert::IsTrue(NextMessage(*port, pair.first).empty());
  }

  TEST_METHOD(TheLargestMessageArrivesWholeAndOneByteMoreIsRefused)
  {
    auto port = OpenChannelPort();
    const auto pair = CreatePair(*port);
    const auto largest = Pattern(Platform::CHANNEL_MESSAGE_BYTES_MAX, 7);
    Assert::IsTrue(port->Send(pair.first, largest).has_value());
    Assert::IsTrue(port->Send(pair.first, Text("after it")).has_value());
    Assert::IsTrue(NextMessage(*port, pair.second) == largest);
    Assert::AreEqual<std::size_t>(8u, NextMessage(*port, pair.second).size());

    const auto tooLarge = Pattern(Platform::CHANNEL_MESSAGE_BYTES_MAX + 1, 7);
    const auto refused = port->Send(pair.first, tooLarge);
    Assert::IsFalse(refused.has_value());
    Assert::IsTrue(refused.error() == Platform::PortFault::Invalid);
  }

  TEST_METHOD(ASenderTooFarAheadIsToldFullAndThenWritable)
  {
    auto port = OpenChannelPort();
    const auto pair = CreatePair(*port);

    // Until this process waits, nothing it sent is known to have left: the count of messages in flight is the ceiling.
    for (std::size_t message = 0; message < Platform::CHANNEL_MESSAGE_COUNT_IN_FLIGHT_MAX; ++message)
      Assert::IsTrue(port->Send(pair.first, Text("small")).has_value());
    const auto full = port->Send(pair.first, Text("one too many"));
    Assert::IsFalse(full.has_value());
    Assert::IsTrue(full.error() == Platform::PortFault::Full);

    std::size_t arrived = 0;
    bool writable = false;
    while (!writable)
    {
      const Platform::Event event = NextEvent(*port);
      if (const auto* message = std::get_if<Platform::MessageArrived>(&event))
      {
        Assert::IsTrue(message->channel == pair.second);
        ++arrived;
      }
      else
      {
        const auto* ready = std::get_if<Platform::ChannelWritable>(&event);
        Assert::IsNotNull(ready, std::format(L"unexpected event {}", event.index()).c_str());
        Assert::IsTrue(ready->channel == pair.first);
        writable = true;
      }
    }
    Assert::IsTrue(port->Send(pair.first, Text("one more")).has_value());
    while (arrived < Platform::CHANNEL_MESSAGE_COUNT_IN_FLIGHT_MAX + 1)
    {
      NextMessage(*port, pair.second);
      ++arrived;
    }
  }

  TEST_METHOD(TheBytesInFlightAreBoundedToo)
  {
    auto port = OpenChannelPort();
    const auto pair = CreatePair(*port);
    const auto largest = Pattern(Platform::CHANNEL_MESSAGE_BYTES_MAX, 1);
    const std::size_t fit = Platform::CHANNEL_BYTES_IN_FLIGHT_MAX / Platform::CHANNEL_MESSAGE_BYTES_MAX;
    for (std::size_t message = 0; message < fit; ++message)
      Assert::IsTrue(port->Send(pair.second, largest).has_value());
    const auto full = port->Send(pair.second, Text("x"));
    Assert::IsFalse(full.has_value());
    Assert::IsTrue(full.error() == Platform::PortFault::Full);
    for (std::size_t message = 0; message < fit; ++message)
    {
      Platform::Event event = NextEvent(*port);
      if (std::holds_alternative<Platform::ChannelWritable>(event))
        event = NextEvent(*port);
      const auto* arrived = std::get_if<Platform::MessageArrived>(&event);
      Assert::IsNotNull(arrived);
      Assert::AreEqual<std::size_t>(Platform::CHANNEL_MESSAGE_BYTES_MAX, arrived->bytes.size());
    }
  }

  TEST_METHOD(ClosingOneEndClosesTheOther)
  {
    auto port = OpenChannelPort();
    const auto pair = CreatePair(*port);
    port->CloseChannel(pair.first);
    ExpectClosed(*port, pair.second);
    const auto sent = port->Send(pair.second, Text("to no one"));
    Assert::IsFalse(sent.has_value());
    Assert::IsTrue(sent.error() == Platform::PortFault::Closed);
    port->CloseChannel(pair.second);

    // A closed end is a number that names nothing.
    const auto gone = port->Send(pair.first, Text("x"));
    Assert::IsFalse(gone.has_value());
    Assert::IsTrue(gone.error() == Platform::PortFault::Invalid);
  }

  TEST_METHOD(WhatWasSentBeforeCloseStillArrivesFromEitherEnd)
  {
    auto port = OpenChannelPort();
    for (const bool fromFirst : {true, false})
    {
      const auto pair = CreatePair(*port);
      const Platform::ChannelId sender = fromFirst ? pair.first : pair.second;
      const Platform::ChannelId receiver = fromFirst ? pair.second : pair.first;
      const auto large = Pattern(300'000, 3);
      Assert::IsTrue(port->Send(sender, Text("last words")).has_value());
      Assert::IsTrue(port->Send(sender, large).has_value());
      port->CloseChannel(sender);
      Assert::AreEqual<std::size_t>(10u, NextMessage(*port, receiver).size());
      Assert::IsTrue(NextMessage(*port, receiver) == large);
      ExpectClosed(*port, receiver);
      port->CloseChannel(receiver);
    }
  }

  TEST_METHOD(ANumberThePortDidNotGiveNamesNoChannel)
  {
    auto port = OpenChannelPort();
    const auto sent = port->Send(Platform::ChannelId{12345}, Text("x"));
    Assert::IsFalse(sent.has_value());
    Assert::IsTrue(sent.error() == Platform::PortFault::Invalid);
    port->CloseChannel(Platform::ChannelId{12345});
  }

  TEST_METHOD(AChannelNumberIsNeverGivenTwice)
  {
    auto port = OpenChannelPort();
    const auto first = CreatePair(*port);
    port->CloseChannel(first.first);
    port->CloseChannel(first.second);
    const auto second = CreatePair(*port);
    for (const Platform::ChannelId earlier : {first.first, first.second})
      Assert::IsTrue(second.first != earlier && second.second != earlier);
  }

  TEST_METHOD(ADeliveredMessageIsWipedByTheNextWait)
  {
    auto port = OpenChannelPort();
    const auto pair = CreatePair(*port);
    const auto sent = Pattern(1391, 5);
    Assert::IsTrue(port->Send(pair.first, sent).has_value());
    const Platform::Event event = NextEvent(*port);
    const auto* message = std::get_if<Platform::MessageArrived>(&event);
    Assert::IsNotNull(message);
    Assert::IsTrue(std::ranges::equal(message->bytes, sent));

    // The one look at a message's bytes after a Wait: an end keeps the buffer of an ordinary message, so they are still
    // the port's own memory. A program must not rely on that.
    const Platform::Event next = port->Wait(0);
    Assert::IsTrue(std::holds_alternative<Platform::TimedOut>(next));
    Assert::IsTrue(std::ranges::all_of(message->bytes, [](std::uint8_t _byte) { return _byte == 0; }));
  }

  TEST_METHOD(AnOrdinaryMessageFollowsALargeOne)
  {
    auto port = OpenChannelPort();
    const auto pair = CreatePair(*port);
    const auto large = Pattern(Platform::CHANNEL_MESSAGE_BYTES_MAX, 3);
    const auto small = Pattern(100, 4);
    for (int round = 0; round < 2; ++round)
    {
      Assert::IsTrue(port->Send(pair.first, large).has_value());
      Assert::IsTrue(port->Send(pair.first, small).has_value());
      Assert::IsTrue(NextMessage(*port, pair.second) == large);
      Assert::IsTrue(NextMessage(*port, pair.second) == small);
    }
  }

  TEST_METHOD(APortClosedWithMessagesInFlightLetsGoOfEverything)
  {
    auto port = OpenChannelPort();
    const auto pair = CreatePair(*port);
    const auto large = Pattern(Platform::CHANNEL_MESSAGE_BYTES_MAX, 9);
    for (int message = 0; message < 3; ++message)
    {
      Assert::IsTrue(port->Send(pair.first, large).has_value());
      Assert::IsTrue(port->Send(pair.second, large).has_value());
    }
    const auto spare = CreatePair(*port);
    port->CloseChannel(spare.first);
    port.reset();
    port = OpenChannelPort();
  }
};

} // namespace Neuron::PlatformTests
