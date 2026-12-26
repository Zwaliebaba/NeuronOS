// Tests/PlatformTests/UdpTests.cpp
//
// UDP, through the platform contract (ADR-025, ADR-037): the sockets are this process's, and talk to each other over
// loopback. One test sends what no port would, from a socket of the platform's own.
#include "pch.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include "Platform/OpenPort.h"
#include "Platform/Port.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <memory>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

#pragma comment(lib, "ws2_32.lib")

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::PlatformTests
{

namespace
{

// Long enough for a datagram over loopback; a socket that stays silent this long has lost it.
constexpr std::uint64_t EVENT_WAIT_NANOSECONDS = 5'000'000'000;
// Long enough to be sure that nothing is coming.
constexpr std::uint64_t QUIET_NANOSECONDS = 200'000'000;
constexpr std::uint16_t PORT_NUMBER_FIRST = 41'000;
constexpr std::uint16_t PORT_NUMBER_COUNT = 8'000;
constexpr int BIND_ATTEMPT_COUNT = 100;

constexpr std::array<std::uint8_t, 4> LOOPBACK_IPV4{127, 0, 0, 1};

Platform::UdpAddress Loopback4(std::uint16_t _portNumber)
{
  return Platform::Ipv4Address(LOOPBACK_IPV4, _portNumber);
}

Platform::UdpAddress Loopback6(std::uint16_t _portNumber)
{
  Platform::UdpAddress address{};
  address.ipv6[15] = 1;
  address.portNumber = _portNumber;
  return address;
}

std::unique_ptr<Platform::Port> OpenUdpPort()
{
  auto opened = Platform::OpenPort();
  if (!opened)
    Assert::Fail(std::format(L"OpenPort failed with fault {}", static_cast<std::uint32_t>(opened.error())).c_str());
  return std::move(*opened);
}

/// A socket and the port number it is bound to. The contract does not say which number a socket bound to 0 was given,
/// so one that is to be sent to is bound to a number chosen here, and another tried if it is taken.
struct Bound
{
  Platform::SocketId socket;
  std::uint16_t portNumber;
};

Bound Open(Platform::Port& _port, Platform::UdpAddress _bind)
{
  std::array<std::uint8_t, 2> random{};
  Assert::IsTrue(_port.FillRandom(random).has_value());
  std::uint32_t offset = (static_cast<std::uint32_t>(random[0]) << 8u) | random[1];
  for (int attempt = 0; attempt < BIND_ATTEMPT_COUNT; ++attempt, ++offset)
  {
    _bind.portNumber = static_cast<std::uint16_t>(PORT_NUMBER_FIRST + (offset % PORT_NUMBER_COUNT));
    const auto opened = _port.OpenUdp(_bind);
    if (opened)
      return {*opened, _bind.portNumber};
    Assert::IsTrue(opened.error() == Platform::PortFault::Failed || opened.error() == Platform::PortFault::Denied);
  }
  Assert::Fail(L"no port number could be bound");
}

std::vector<std::uint8_t> Pattern(std::size_t _sizeBytes, std::uint8_t _seed)
{
  std::vector<std::uint8_t> bytes(_sizeBytes);
  for (std::size_t index = 0; index < _sizeBytes; ++index)
    bytes[index] = static_cast<std::uint8_t>((index * 31u) + _seed);
  return bytes;
}

struct Datagram
{
  Platform::SocketId socket;
  Platform::UdpAddress from;
  std::vector<std::uint8_t> bytes;
};

/// The next event, which must be a datagram, as a copy: its bytes are the port's only until the next Wait.
Datagram NextDatagram(Platform::Port& _port)
{
  const Platform::Event event = _port.Wait(_port.MonotonicNanoseconds() + EVENT_WAIT_NANOSECONDS);
  const auto* datagram = std::get_if<Platform::DatagramArrived>(&event);
  Assert::IsNotNull(datagram, std::format(L"expected a datagram, and event {} came", event.index()).c_str());
  return {datagram->socket, datagram->from, {datagram->bytes.begin(), datagram->bytes.end()}};
}

void ExpectQuiet(Platform::Port& _port)
{
  const Platform::Event event = _port.Wait(_port.MonotonicNanoseconds() + QUIET_NANOSECONDS);
  Assert::IsTrue(std::holds_alternative<Platform::TimedOut>(event), std::format(L"event {} came", event.index()).c_str());
}

void Send(Platform::Port& _port, Platform::SocketId _socket, const Platform::UdpAddress& _to, std::span<const std::uint8_t> _bytes)
{
  const auto sent = _port.SendDatagram(_socket, _to, _bytes);
  if (!sent)
    Assert::Fail(std::format(L"SendDatagram failed with fault {}", static_cast<std::uint32_t>(sent.error())).c_str());
}

void ExpectFault(const std::expected<void, Platform::PortFault>& _result, Platform::PortFault _fault)
{
  Assert::IsFalse(_result.has_value());
  Assert::AreEqual(static_cast<std::uint32_t>(_fault), static_cast<std::uint32_t>(_result.error()));
}

/// One datagram of _sizeBytes from a socket of the platform's own to the loopback's IPv6 address.
void SendFromThePlatform(std::uint16_t _portNumber, std::size_t _sizeBytes, int _count)
{
  const SOCKET socket6 = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
  Assert::IsTrue(socket6 != INVALID_SOCKET);
  sockaddr_in6 to{};
  to.sin6_family = AF_INET6;
  to.sin6_port = htons(_portNumber);
  to.sin6_addr.s6_addr[15] = 1;
  const std::vector<std::uint8_t> bytes = Pattern(_sizeBytes, 9);
  for (int index = 0; index < _count; ++index)
  {
    const int sent = sendto(socket6, reinterpret_cast<const char*>(bytes.data()), static_cast<int>(bytes.size()), 0,
                            reinterpret_cast<const sockaddr*>(&to), static_cast<int>(sizeof(to)));
    Assert::AreEqual(static_cast<int>(bytes.size()), sent);
  }
  closesocket(socket6);
}

} // namespace

TEST_CLASS(UdpTests)
{
public:
  TEST_METHOD(ADatagramArrivesWholeAndItsSenderCanBeAnswered)
  {
    for (const bool ipv6 : {false, true})
    {
      auto port = OpenUdpPort();
      const Bound first = Open(*port, ipv6 ? Loopback6(0) : Loopback4(0));
      const Bound second = Open(*port, ipv6 ? Loopback6(0) : Loopback4(0));
      const auto to = ipv6 ? Loopback6(second.portNumber) : Loopback4(second.portNumber);

      const auto there = Pattern(100, 1);
      Send(*port, first.socket, to, there);
      const Datagram arrived = NextDatagram(*port);
      Assert::IsTrue(arrived.socket == second.socket);
      Assert::IsTrue(arrived.bytes == there);
      Assert::IsTrue(arrived.from == (ipv6 ? Loopback6(first.portNumber) : Loopback4(first.portNumber)));

      const auto back = Pattern(200, 2);
      Send(*port, second.socket, arrived.from, back);
      const Datagram answer = NextDatagram(*port);
      Assert::IsTrue(answer.socket == first.socket);
      Assert::IsTrue(answer.bytes == back);
      Assert::IsTrue(answer.from == to);
    }
  }

  TEST_METHOD(ASocketBoundToAnyAddressCarriesIpv4AndIpv6)
  {
    auto port = OpenUdpPort();
    const Bound any = Open(*port, Platform::UdpAddress{});
    const Bound four = Open(*port, Loopback4(0));
    const Bound six = Open(*port, Loopback6(0));

    Send(*port, four.socket, Loopback4(any.portNumber), Pattern(10, 4));
    const Datagram fromFour = NextDatagram(*port);
    Assert::IsTrue(fromFour.socket == any.socket);
    Assert::IsTrue(fromFour.from == Loopback4(four.portNumber)); // held IPv4-mapped

    Send(*port, six.socket, Loopback6(any.portNumber), Pattern(10, 6));
    const Datagram fromSix = NextDatagram(*port);
    Assert::IsTrue(fromSix.socket == any.socket);
    Assert::IsTrue(fromSix.from == Loopback6(six.portNumber));

    Send(*port, any.socket, fromFour.from, Pattern(10, 44));
    Assert::IsTrue(NextDatagram(*port).socket == four.socket);
  }

  TEST_METHOD(EverySizeUpToTheCeilingArrivesWhole)
  {
    auto port = OpenUdpPort();
    const Bound any = Open(*port, Platform::UdpAddress{});
    const Bound four = Open(*port, Loopback4(0));
    const Bound six = Open(*port, Loopback6(0));
    for (const std::size_t sizeBytes : {std::size_t{0}, std::size_t{1}, std::size_t{1500}, Platform::UDP_DATAGRAM_BYTES_MAX})
    {
      const auto bytes = Pattern(sizeBytes, 3);
      Send(*port, four.socket, Loopback4(any.portNumber), bytes);
      Assert::IsTrue(NextDatagram(*port).bytes == bytes);
      Send(*port, six.socket, Loopback6(any.portNumber), bytes);
      Assert::IsTrue(NextDatagram(*port).bytes == bytes);
    }
  }

  TEST_METHOD(ManyDatagramsAllArriveEachAsItWasSent)
  {
    auto port = OpenUdpPort();
    const Bound from = Open(*port, Loopback4(0));
    const Bound to = Open(*port, Loopback4(0));
    // More than the receives a socket keeps posted, and fewer than its buffer holds.
    constexpr std::size_t COUNT = 32;
    for (std::size_t index = 0; index < COUNT; ++index)
      Send(*port, from.socket, Loopback4(to.portNumber), Pattern(index + 1, static_cast<std::uint8_t>(index)));
    std::vector<bool> seen(COUNT, false);
    for (std::size_t index = 0; index < COUNT; ++index)
    {
      const Datagram datagram = NextDatagram(*port);
      const std::size_t which = datagram.bytes.size() - 1;
      Assert::IsTrue(which < COUNT && !seen[which]);
      Assert::IsTrue(datagram.bytes == Pattern(which + 1, static_cast<std::uint8_t>(which)));
      seen[which] = true;
    }
    ExpectQuiet(*port);
  }

  TEST_METHOD(WhatCanNotBeSentIsInvalid)
  {
    auto port = OpenUdpPort();
    const Bound four = Open(*port, Loopback4(0));
    const Bound six = Open(*port, Loopback6(0));
    const std::vector<std::uint8_t> tooLong(Platform::UDP_DATAGRAM_BYTES_MAX + 1);
    ExpectFault(port->SendDatagram(six.socket, Loopback6(six.portNumber), tooLong), Platform::PortFault::Invalid);
    ExpectFault(port->SendDatagram(four.socket, Loopback6(six.portNumber), Pattern(1, 0)), Platform::PortFault::Invalid);
    ExpectFault(port->SendDatagram(four.socket, Loopback4(0), Pattern(1, 0)), Platform::PortFault::Invalid);
    ExpectFault(port->SendDatagram(Platform::SocketId{12345}, Loopback4(four.portNumber), {}), Platform::PortFault::Invalid);
    port->CloseSocket(four.socket);
    ExpectFault(port->SendDatagram(four.socket, Loopback4(four.portNumber), {}), Platform::PortFault::Invalid);
    port->CloseSocket(four.socket); // closing what is closed does nothing
    const Bound again = Open(*port, Loopback4(0));
    Assert::IsTrue(again.socket != four.socket && again.socket != six.socket); // a number is never given twice
  }

  TEST_METHOD(AnAddressThatIsTakenCanNotBeBound)
  {
    auto port = OpenUdpPort();
    const Bound taken = Open(*port, Loopback4(0));
    const auto second = port->OpenUdp(Loopback4(taken.portNumber));
    Assert::IsFalse(second.has_value());
  }

  TEST_METHOD(AClosedSocketReceivesNothing)
  {
    auto port = OpenUdpPort();
    const Bound from = Open(*port, Loopback4(0));
    const Bound to = Open(*port, Loopback4(0));
    Send(*port, from.socket, Loopback4(to.portNumber), Pattern(10, 0));
    port->CloseSocket(to.socket);
    ExpectQuiet(*port);
  }

  TEST_METHOD(ASocketWithTooMuchWaitingAnswersFullAndThenSaysWhenItHasRoom)
  {
    auto port = OpenUdpPort();
    const Bound from = Open(*port, Loopback4(0));
    const Bound to = Open(*port, Loopback4(0));
    const auto datagram = Pattern(Platform::UDP_DATAGRAM_BYTES_MAX, 5);
    // A send is in flight until the port has seen it finish, which it does only while its process waits.
    std::size_t sentBytes = 0;
    while (sentBytes + datagram.size() <= Platform::UDP_BYTES_IN_FLIGHT_MAX)
    {
      Send(*port, from.socket, Loopback4(to.portNumber), datagram);
      sentBytes += datagram.size();
    }
    ExpectFault(port->SendDatagram(from.socket, Loopback4(to.portNumber), datagram), Platform::PortFault::Full);

    // Some of what was sent arrives too, and some may not have found room to arrive in.
    const std::uint64_t deadline = port->MonotonicNanoseconds() + EVENT_WAIT_NANOSECONDS;
    bool writable = false;
    while (!writable)
    {
      const Platform::Event event = port->Wait(deadline);
      Assert::IsFalse(std::holds_alternative<Platform::TimedOut>(event), L"SocketWritable did not come");
      if (const auto* said = std::get_if<Platform::SocketWritable>(&event))
      {
        Assert::IsTrue(said->socket == from.socket);
        writable = true;
      }
    }
    Send(*port, from.socket, Loopback4(to.portNumber), datagram);
  }

  TEST_METHOD(ADatagramOverTheCeilingIsDroppedAndTheNextArrives)
  {
    auto port = OpenUdpPort();
    const Bound to = Open(*port, Loopback6(0));
    // IPv6 carries a datagram a little longer than the ceiling, which only something other than a port sends. More of
    // them than the socket has receives, so that some are found waiting when a receive is posted again.
    SendFromThePlatform(to.portNumber, Platform::UDP_DATAGRAM_BYTES_MAX + 10, 8);
    ExpectQuiet(*port);
    SendFromThePlatform(to.portNumber, 10, 1);
    Assert::AreEqual<std::size_t>(10, NextDatagram(*port).bytes.size());
  }

  TEST_METHOD(ADatagramToNobodyDoesNotStopTheSocket)
  {
    auto port = OpenUdpPort();
    const Bound first = Open(*port, Loopback4(0));
    const Bound second = Open(*port, Loopback4(0));
    const Bound gone = Open(*port, Loopback4(0));
    port->CloseSocket(gone.socket);
    // Answered by an ICMP "port unreachable", which must not fail the next receive.
    for (int index = 0; index < 8; ++index)
      Send(*port, first.socket, Loopback4(gone.portNumber), Pattern(10, 0));
    ExpectQuiet(*port);
    Send(*port, second.socket, Loopback4(first.portNumber), Pattern(20, 0));
    Assert::AreEqual<std::size_t>(20, NextDatagram(*port).bytes.size());
  }

  TEST_METHOD(WhatIsSentToTheLocalNetworkIsTakenOrRefusedAndStopsNoSocket)
  {
    // Whether this machine has a local network, and whether its firewall lets such a datagram out or back in, is not
    // the port's to say, and a build machine may have none. So this holds the port to no more than its contract: the
    // send is taken or refused, what comes back from it is what was sent, and the sockets carry on.
    auto port = OpenUdpPort();
    const Bound listener = Open(*port, Platform::UdpAddress{});
    const Bound sender = Open(*port, Platform::UdpAddress{});
    const std::vector<std::uint8_t> said = Pattern(24, 7);
    const auto sent = port->SendToLocalNetwork(sender.socket, listener.portNumber, said);
    Assert::IsTrue(sent.has_value() || sent.error() != Platform::PortFault::Invalid);
    ExpectFault(port->SendToLocalNetwork(Platform::SocketId{12345}, listener.portNumber, said), Platform::PortFault::Invalid);
    ExpectFault(port->SendToLocalNetwork(sender.socket, 0, said), Platform::PortFault::Invalid);

    // What was sent may come back to this machine's own socket at that port number, and may not. Then one datagram
    // over the loopback, which must arrive whatever became of the other.
    const std::vector<std::uint8_t> after = Pattern(20, 1);
    Send(*port, sender.socket, Loopback4(listener.portNumber), after);
    bool hasArrived = false;
    for (int index = 0; index < 4 && !hasArrived; ++index)
    {
      const Datagram datagram = NextDatagram(*port);
      Assert::IsTrue(datagram.socket == listener.socket);
      hasArrived = datagram.bytes == after;
      Assert::IsTrue(hasArrived || datagram.bytes == said, L"something arrived that nobody here sent");
    }
    Assert::IsTrue(hasArrived);
  }

  TEST_METHOD(APortClosesWithSendsAndReceivesInFlight)
  {
    auto port = OpenUdpPort();
    const Bound from = Open(*port, Loopback4(0));
    const Bound to = Open(*port, Loopback4(0));
    for (int index = 0; index < 8; ++index)
      Send(*port, from.socket, Loopback4(to.portNumber), Pattern(1000, 0));
    port->CloseSocket(to.socket);
    port.reset();
    auto again = OpenUdpPort();
    Open(*again, Loopback4(0));
  }
};

} // namespace Neuron::PlatformTests
