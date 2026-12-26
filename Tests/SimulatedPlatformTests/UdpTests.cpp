// Tests/SimulatedPlatformTests/UdpTests.cpp
//
// Sockets on one machine, as Tests/PlatformTests has them, and what a link between two machines does to a datagram.
#include "pch.h"

#include "Tests/SimulatedPlatformTests/HandDriven.h"

#include <algorithm>
#include <cstdint>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SimulatedPlatformTests
{

namespace
{

Platform::UdpAddress Loopback4(std::uint16_t _portNumber)
{
  return Platform::Ipv4Address({127, 0, 0, 1}, _portNumber);
}

Platform::UdpAddress Loopback6(std::uint16_t _portNumber)
{
  Platform::UdpAddress address{};
  address.ipv6.back() = 1;
  address.portNumber = _portNumber;
  return address;
}

Platform::UdpAddress At(Platform::UdpAddress _address, std::uint16_t _portNumber)
{
  _address.portNumber = _portNumber;
  return _address;
}

/// Two machines with a socket each, on port number 1, held by processes the test drives.
struct TwoMachines
{
  explicit TwoMachines(std::uint64_t _seed, const SimulatedPlatform::LinkSettings& _link = {})
    : choices(_seed),
      simulation(choices, {.link = _link})
  {
    simulation.AddProgram(BY_HAND, {});
    const Platform::UdpAddress addressA = AddressA();
    const Platform::UdpAddress addressB = AddressB();
    a = simulation.AddMachine({&addressA, 1});
    b = simulation.AddMachine({&addressB, 1});
    portA = &simulation.PortOf(simulation.Launch(a, BY_HAND, {}));
    portB = &simulation.PortOf(simulation.Launch(b, BY_HAND, {}));
    socketA = *portA->OpenUdp({.portNumber = 1});
    socketB = *portB->OpenUdp({.portNumber = 1});
  }

  static Platform::UdpAddress AddressA()
  {
    return Platform::Ipv4Address({10, 0, 0, 1}, 1);
  }
  static Platform::UdpAddress AddressB()
  {
    return Platform::Ipv4Address({10, 0, 0, 2}, 1);
  }

  /// Sends datagrams of one byte, counting up, from A to B.
  void SendCounted(std::uint8_t _count) const
  {
    for (std::uint8_t number = 0; number < _count; ++number)
      Assert::IsTrue(portA->SendDatagram(socketA, AddressB(), {&number, 1}).has_value());
  }

  /// The first byte of each datagram that reaches B until nothing does for a while.
  [[nodiscard]] std::vector<std::uint8_t> Received() const
  {
    std::vector<std::uint8_t> received;
    for (;;)
    {
      const Platform::Event event = portB->Wait(portB->MonotonicNanoseconds() + SECOND_NANOSECONDS);
      const auto* const datagram = std::get_if<Platform::DatagramArrived>(&event);
      if (datagram == nullptr)
        return received;
      received.push_back(datagram->bytes.front());
    }
  }

  SimulatedPlatform::SeededChoices choices;
  SimulatedPlatform::Simulation simulation;
  SimulatedPlatform::MachineNumber a{};
  SimulatedPlatform::MachineNumber b{};
  Platform::Port* portA = nullptr;
  Platform::Port* portB = nullptr;
  Platform::SocketId socketA{};
  Platform::SocketId socketB{};
};

} // namespace

TEST_CLASS(UdpTests)
{
public:
  TEST_METHOD(ADatagramArrivesWholeAndItsSenderCanBeAnswered)
  {
    HandDriven driven;
    Platform::Port& port = driven.Launcher();
    const auto any = *port.OpenUdp({.portNumber = 5});
    const auto four = *port.OpenUdp(Loopback4(6));
    const auto six = *port.OpenUdp(Loopback6(6));
    const auto home = *port.OpenUdp(At(HOME, 6));
    struct Way
    {
      Platform::SocketId socket;
      Platform::UdpAddress from;
      Platform::UdpAddress to;
    };
    for (const Way& way :
         {Way{four, Loopback4(6), Loopback4(5)}, Way{six, Loopback6(6), Loopback6(5)}, Way{home, At(HOME, 6), At(HOME, 5)}})
    {
      for (const std::size_t sizeBytes : {std::size_t{0}, std::size_t{1500}, Platform::UDP_DATAGRAM_BYTES_MAX})
      {
        Assert::IsTrue(port.SendDatagram(way.socket, way.to, Pattern(sizeBytes, 3)).has_value());
        const auto arrived = Next<Platform::DatagramArrived>(port);
        Assert::IsTrue(arrived.socket == any && arrived.from == way.from);
        Assert::IsTrue(std::ranges::equal(arrived.bytes, Pattern(sizeBytes, 3)));
        Assert::IsTrue(port.SendDatagram(any, way.from, Bytes("answer")).has_value());
        const auto answer = Next<Platform::DatagramArrived>(port);
        Assert::IsTrue(answer.socket == way.socket && answer.from == way.to);
      }
    }
  }

  TEST_METHOD(WhatIsSentToTheLocalNetworkReachesEveryOtherMachineOnItAtThatPortNumber)
  {
    TwoMachines two(1);
    const Platform::UdpAddress addressC = Platform::Ipv4Address({10, 0, 0, 3}, 1);
    const Platform::UdpAddress addressD = Platform::Ipv4Address({10, 0, 0, 4}, 1);
    const auto c = two.simulation.AddMachine({&addressC, 1});
    const auto d = two.simulation.AddMachine({&addressD, 1});
    Platform::Port& portC = two.simulation.PortOf(two.simulation.Launch(c, BY_HAND, {}));
    Platform::Port& portD = two.simulation.PortOf(two.simulation.Launch(d, BY_HAND, {}));
    const auto socketC = *portC.OpenUdp({.portNumber = 1});
    static_cast<void>(*portD.OpenUdp({.portNumber = 1}));
    static_cast<void>(*two.portB->OpenUdp({.portNumber = 2}));
    two.simulation.SetLocalNetwork(d, 7);
    const auto arrivedAt = [](Platform::Port& _port)
    {
      std::vector<Platform::UdpAddress> from;
      for (;;)
      {
        const Platform::Event event = _port.Wait(_port.MonotonicNanoseconds() + SECOND_NANOSECONDS);
        const auto* const datagram = std::get_if<Platform::DatagramArrived>(&event);
        if (datagram == nullptr)
          return from;
        Assert::IsTrue(std::ranges::equal(datagram->bytes, Bytes("who is there")));
        from.push_back(datagram->from);
      }
    };

    Assert::IsTrue(two.portA->SendToLocalNetwork(two.socketA, 1, Bytes("who is there")).has_value());
    // Each other machine on the network hears it once, from the sender's own address, and can answer there.
    Assert::IsTrue(arrivedAt(*two.portB) == std::vector{TwoMachines::AddressA()});
    Assert::IsTrue(arrivedAt(portC) == std::vector{TwoMachines::AddressA()});
    Assert::IsTrue(arrivedAt(portD).empty(), L"a machine on another local network heard it");
    Assert::IsTrue(arrivedAt(*two.portA).empty(), L"the sender heard itself");
    // A machine on another local network is still reached by its address.
    Assert::IsTrue(two.portA->SendDatagram(two.socketA, addressD, Bytes("who is there")).has_value());
    Assert::IsTrue(arrivedAt(portD) == std::vector{TwoMachines::AddressA()});

    // At another port number only who has a socket there hears it.
    Assert::IsTrue(portC.SendToLocalNetwork(socketC, 2, Bytes("who is there")).has_value());
    Assert::IsTrue(arrivedAt(*two.portB) == std::vector{addressC});
    Assert::IsTrue(arrivedAt(*two.portA).empty());

    ExpectFault(two.portA->SendToLocalNetwork(two.socketA, 0, Bytes("x")), Platform::PortFault::Invalid);
    ExpectFault(two.portA->SendToLocalNetwork(Platform::SocketId{999}, 1, Bytes("x")), Platform::PortFault::Invalid);
    ExpectFault(two.portA->SendToLocalNetwork(two.socketA, 1, Pattern(Platform::UDP_DATAGRAM_BYTES_MAX + 1, 0)),
                Platform::PortFault::Invalid);
    // A socket on the loopback has no local network.
    const auto loopback = *two.portA->OpenUdp(Loopback4(9));
    ExpectFault(two.portA->SendToLocalNetwork(loopback, 1, Bytes("x")), Platform::PortFault::Failed);
  }

  TEST_METHOD(WhatCanNotBeSentOrBoundIsRefused)
  {
    HandDriven driven;
    Platform::Port& port = driven.Launcher();
    const auto four = *port.OpenUdp(Loopback4(6));
    const auto six = *port.OpenUdp(Loopback6(7));
    ExpectFault(port.SendDatagram(six, Loopback6(7), Pattern(Platform::UDP_DATAGRAM_BYTES_MAX + 1, 0)), Platform::PortFault::Invalid);
    ExpectFault(port.SendDatagram(four, Loopback6(7), Bytes("x")), Platform::PortFault::Invalid);
    ExpectFault(port.SendDatagram(four, Loopback4(0), Bytes("x")), Platform::PortFault::Invalid);
    ExpectFault(port.OpenUdp(Loopback4(6)), Platform::PortFault::Failed);
    ExpectFault(port.OpenUdp({.portNumber = 7}), Platform::PortFault::Failed);
    ExpectFault(port.OpenUdp(Platform::Ipv4Address({10, 9, 9, 9}, 8)), Platform::PortFault::Failed);
    port.CloseSocket(four);
    port.CloseSocket(four);
    ExpectFault(port.SendDatagram(four, Loopback4(6), {}), Platform::PortFault::Invalid);
    const auto again = port.OpenUdp(Loopback4(6));
    Assert::IsTrue(again.has_value() && *again != four);
    const auto given = port.OpenUdp(Loopback4(0));
    Assert::IsTrue(given.has_value() && port.OpenUdp(Loopback4(0)).has_value());
  }

  TEST_METHOD(ASocketWithTooMuchWaitingAnswersFullAndThenSaysWhenItHasRoom)
  {
    HandDriven driven;
    Platform::Port& port = driven.Launcher();
    const auto socket = *port.OpenUdp(Loopback4(6));
    const auto datagram = Pattern(Platform::UDP_DATAGRAM_BYTES_MAX, 5);
    for (std::size_t sent = 0; sent + datagram.size() <= Platform::UDP_BYTES_IN_FLIGHT_MAX; sent += datagram.size())
      Assert::IsTrue(port.SendDatagram(socket, Loopback4(9), datagram).has_value());
    ExpectFault(port.SendDatagram(socket, Loopback4(9), datagram), Platform::PortFault::Full);
    Assert::IsTrue(Next<Platform::SocketWritable>(port).socket == socket);
    Assert::IsTrue(port.SendDatagram(socket, Loopback4(9), datagram).has_value());
  }

  TEST_METHOD(ASocketThatIsNotReadDropsWhatDoesNotFit)
  {
    HandDriven driven;
    Platform::Port& port = driven.Launcher();
    const auto from = *port.OpenUdp(Loopback4(6));
    static_cast<void>(*port.OpenUdp(Loopback4(7)));
    for (int sent = 0; sent < 10; ++sent)
      Assert::IsTrue(port.SendDatagram(from, Loopback4(7), Pattern(Platform::UDP_DATAGRAM_BYTES_MAX, 5)).has_value());
    driven.Simulation().RunFor(SECOND_NANOSECONDS);
    std::size_t arrived = 0;
    while (std::holds_alternative<Platform::DatagramArrived>(port.Wait(port.MonotonicNanoseconds() + SECOND_NANOSECONDS)))
      ++arrived;
    Assert::IsTrue(arrived > 0 && arrived < 10);
  }

  TEST_METHOD(ADatagramOverTheCeilingIsDroppedAndTheNextArrives)
  {
    HandDriven driven;
    Platform::Port& port = driven.Launcher();
    static_cast<void>(*port.OpenUdp({.portNumber = 5}));
    const auto stranger = Platform::Ipv4Address({203, 0, 113, 9}, 53);
    driven.Simulation().InjectDatagram(stranger, At(HOME, 5), Pattern(Platform::UDP_DATAGRAM_BYTES_MAX + 1, 0));
    ExpectQuiet(port);
    driven.Simulation().InjectDatagram(stranger, At(HOME, 5), Bytes("anyone can send"));
    Assert::IsTrue(Next<Platform::DatagramArrived>(port).from == stranger);
  }

  TEST_METHOD(ALinkThatVariesReordersAndLosesNothing)
  {
    bool reordered = false;
    for (std::uint64_t seed = 0; seed < 10; ++seed)
    {
      const TwoMachines machines(seed);
      machines.SendCounted(20);
      auto received = machines.Received();
      reordered = reordered || !std::ranges::is_sorted(received);
      std::ranges::sort(received);
      Assert::AreEqual<std::size_t>(20, received.size());
      Assert::IsTrue(std::ranges::adjacent_find(received) == received.end());
    }
    Assert::IsTrue(reordered);
  }

  TEST_METHOD(ALinkLosesAndRepeatsAsOftenAsItIsSetTo)
  {
    const TwoMachines losing(1, {.lostPerMillion = 500'000});
    losing.SendCounted(200);
    const std::size_t count = losing.Received().size();
    Assert::IsTrue(count > 60 && count < 140);
    const TwoMachines repeating(1, {.repeatedPerMillion = SimulatedPlatform::CERTAIN_PER_MILLION});
    repeating.SendCounted(200);
    Assert::AreEqual<std::size_t>(400, repeating.Received().size());
  }

  TEST_METHOD(ACutLinkLosesWhatIsSentAndWhatIsOnItsWay)
  {
    TwoMachines machines(1, {.delay = {1'000'000'000, 1'000'000'000}});
    machines.SendCounted(1);
    machines.simulation.RunFor(SECOND_NANOSECONDS / 2);
    machines.simulation.CutLink(machines.a, machines.b);
    machines.SendCounted(1);
    machines.simulation.RunFor(SECOND_NANOSECONDS / 4);
    machines.simulation.RestoreLink(machines.a, machines.b);
    machines.simulation.RunFor(2 * SECOND_NANOSECONDS);
    Assert::IsTrue(machines.Received().empty());
    machines.SendCounted(1);
    machines.simulation.RunFor(2 * SECOND_NANOSECONDS);
    Assert::AreEqual<std::size_t>(1, machines.Received().size());
  }

  TEST_METHOD(ALinkCanBeCutOneWay)
  {
    TwoMachines machines(1);
    machines.simulation.SetLink(machines.b, machines.a, {.cut = true});
    machines.SendCounted(1);
    Assert::AreEqual<std::size_t>(1, machines.Received().size());
    Assert::IsTrue(machines.portB->SendDatagram(machines.socketB, TwoMachines::AddressA(), Bytes("x")).has_value());
    ExpectQuiet(*machines.portA);
  }
};

} // namespace Neuron::SimulatedPlatformTests
