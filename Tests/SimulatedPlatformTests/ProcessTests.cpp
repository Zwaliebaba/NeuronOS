// Tests/SimulatedPlatformTests/ProcessTests.cpp
//
// Installations, starting and ending processes and handing them channels, as Tests/PlatformTests/ProcessTests.cpp has
// them without its confinement: the simulation checks a grant, and stops nothing that goes round the port.
#include "pch.h"

#include "Tests/SimulatedPlatformTests/HandDriven.h"

#include <array>
#include <cstdint>
#include <string_view>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SimulatedPlatformTests
{

namespace
{

void ExpectInvalid(const std::expected<Platform::ProcessId, Platform::PortFault>& _started)
{
  Assert::IsTrue(!_started.has_value() && _started.error() == Platform::PortFault::Invalid);
}

} // namespace

TEST_CLASS(ProcessTests)
{
public:
  TEST_METHOD(AnInstallationIsOneTheMachineHasAndNamedOnce)
  {
    HandDriven driven;
    Platform::Port& port = driven.Simulation().PortOf(driven.Simulation().Launch(driven.Machine(), BY_HAND, "typed by a person"));
    Assert::AreEqual(std::string("typed by a person"), Text(port.StartupBytes()));
    ExpectFault(port.StartProcess({BY_HAND, {}, {}, {}}), Platform::PortFault::Invalid);
    ExpectFault(port.OpenInstallation({}), Platform::PortFault::Invalid);
    ExpectFault(port.OpenInstallation(Bytes("elsewhere")), Platform::PortFault::Invalid);
    Assert::IsTrue(port.OpenInstallation(Bytes(INSTALLATION)).has_value());
    ExpectFault(port.OpenInstallation(Bytes(INSTALLATION)), Platform::PortFault::Invalid);
    for (const std::string_view name : {std::string_view(""), std::string_view("By.Hand"), std::string_view("NoSuchProgram"),
                                        std::string_view("ThirtyThreeCharactersIsOneTooMany")})
      ExpectFault(port.StartProcess({name, {}, {}, {}}), Platform::PortFault::Invalid);
  }

  TEST_METHOD(AProcessGetsItsStartupBytesAndChannelsInOrder)
  {
    HandDriven driven;
    Platform::Port& launcher = driven.Launcher();
    const auto first = *launcher.CreateChannelPair();
    const auto second = *launcher.CreateChannelPair();
    const std::array handed{first.second, second.second};
    const auto child = driven.Start(handed, {}, "hello");
    ExpectFault(launcher.Send(first.second, Bytes("x")), Platform::PortFault::Invalid);
    Assert::AreEqual(std::string("hello"), Text(child.port.StartupBytes()));
    const auto channels = child.port.StartupChannels();
    Assert::AreEqual<std::size_t>(2, channels.size());
    Assert::IsTrue(launcher.Send(second.first, Bytes("to the second")).has_value());
    Assert::IsTrue(Next<Platform::MessageArrived>(child.port).channel == channels[1]);
    Assert::IsTrue(launcher.Send(first.first, Bytes("to the first")).has_value());
    Assert::IsTrue(Next<Platform::MessageArrived>(child.port).channel == channels[0]);
  }

  TEST_METHOD(AStoppedProcessEndsAndItsLauncherIsTold)
  {
    HandDriven driven;
    Platform::Port& launcher = driven.Launcher();
    const auto child = driven.Start({});
    launcher.StopProcess(child.id);
    launcher.StopProcess(child.id);
    const auto ended = Next<Platform::ProcessEnded>(launcher);
    Assert::IsTrue(ended.process == child.id);
    Assert::AreEqual<std::uint32_t>(SimulatedPlatform::STOPPED_EXIT_STATUS, ended.exitStatus);
    ExpectQuiet(launcher);

    const auto crashed = driven.Start({});
    driven.Simulation().Crash(crashed.number, 0xC000'0005u);
    Assert::AreEqual<std::uint32_t>(0xC000'0005u, Next<Platform::ProcessEnded>(launcher).exitStatus);
  }

  TEST_METHOD(AProcessEndsWithItsLauncher)
  {
    HandDriven driven;
    const auto child = driven.Start({});
    driven.Simulation().Crash(driven.LauncherNumber());
    Assert::IsTrue(driven.Simulation().ExitStatus(child.number).has_value());
    Assert::IsTrue(driven.Simulation().Running(driven.Machine(), BY_HAND).empty());
    // A port outlives its process, and does nothing.
    ExpectFault(child.port.CreateChannelPair(), Platform::PortFault::Closed);
    ExpectQuiet(child.port);
  }

  TEST_METHOD(AChannelHandedToARunningProcessArrivesWithItsLabel)
  {
    HandDriven driven;
    Platform::Port& launcher = driven.Launcher();
    const auto child = driven.Start({}, {.receivesChannels = true});
    const auto pair = *launcher.CreateChannelPair();
    Assert::IsTrue(launcher.Send(pair.first, Bytes("already there")).has_value());
    Assert::IsTrue(launcher.HandChannel(pair.second, child.id, 0x1234'5678'9ABCull).has_value());
    ExpectFault(launcher.Send(pair.second, Bytes("x")), Platform::PortFault::Invalid);
    const auto handed = Next<Platform::ChannelHandedIn>(child.port);
    Assert::AreEqual<std::uint64_t>(0x1234'5678'9ABCull, handed.label);
    const auto message = Next<Platform::MessageArrived>(child.port);
    Assert::IsTrue(message.channel == handed.channel);
    Assert::AreEqual(std::string("already there"), Text(message.bytes));
  }

  TEST_METHOD(AChannelIsHandedOnlyUnusedAndOnlyToAProcessThatReceivesThem)
  {
    HandDriven driven;
    Platform::Port& launcher = driven.Launcher();
    const auto receiver = driven.Start({}, {.receivesChannels = true});
    const auto other = driven.Start({});
    const auto pair = *launcher.CreateChannelPair();
    ExpectFault(launcher.HandChannel(pair.second, other.id, 1), Platform::PortFault::Invalid);
    ExpectFault(launcher.HandChannel(pair.second, Platform::ProcessId{12345}, 1), Platform::PortFault::Invalid);
    Assert::IsTrue(launcher.Send(pair.second, Bytes("used")).has_value());
    ExpectFault(launcher.HandChannel(pair.second, receiver.id, 1), Platform::PortFault::Invalid);
    const auto waited = *launcher.CreateChannelPair();
    const std::array twice{waited.second, waited.second};
    ExpectFault(launcher.StartProcess({BY_HAND, twice, {}, {}}), Platform::PortFault::Invalid);
    Assert::IsTrue(std::holds_alternative<Platform::TimedOut>(launcher.Wait(0)));
    ExpectFault(launcher.HandChannel(waited.second, receiver.id, 1), Platform::PortFault::Invalid);
  }

  TEST_METHOD(AChannelOnItsWayToAProcessThatEndsIsClosed)
  {
    HandDriven driven;
    Platform::Port& launcher = driven.Launcher();
    const auto child = driven.Start({}, {.receivesChannels = true});
    const auto pair = *launcher.CreateChannelPair();
    Assert::IsTrue(launcher.HandChannel(pair.second, child.id, 1).has_value());
    launcher.StopProcess(child.id);
    const auto late = *launcher.CreateChannelPair();
    ExpectFault(launcher.HandChannel(late.second, child.id, 1), Platform::PortFault::Closed);
    bool closed = false;
    for (int event = 0; event < 2; ++event)
      closed =
        closed || std::holds_alternative<Platform::ChannelClosed>(launcher.Wait(launcher.MonotonicNanoseconds() + SECOND_NANOSECONDS));
    Assert::IsTrue(closed);
  }

  TEST_METHOD(APlaceHoldsOneProcessUntilItsEndWasTold)
  {
    HandDriven driven;
    Platform::Port& launcher = driven.Launcher();
    const auto start = [&](std::uint32_t _place)
    { return launcher.StartProcess({.program = BY_HAND, .channels = {}, .startupBytes = {}, .grants = {}, .place = _place}); };
    const auto first = start(1);
    Assert::IsTrue(first.has_value() && start(Platform::PROCESS_PLACE_MAX).has_value() && start(0).has_value() && start(0).has_value());
    ExpectInvalid(start(1));
    ExpectInvalid(start(Platform::PROCESS_PLACE_MAX + 1));
    launcher.StopProcess(*first);
    ExpectInvalid(start(1));
    Assert::IsTrue(std::holds_alternative<Platform::ProcessEnded>(launcher.Wait(launcher.MonotonicNanoseconds() + SECOND_NANOSECONDS)));
    Assert::IsTrue(start(1).has_value());
  }

  TEST_METHOD(AStartedProcessHasWhatItWasGrantedAndNoMore)
  {
    HandDriven driven;
    const auto none = driven.Start({});
    ExpectFault(none.port.OpenUdp({}), Platform::PortFault::Denied);
    ExpectFault(none.port.OpenStore("objects"), Platform::PortFault::Denied);
    ExpectFault(none.port.OpenInstallation(Bytes(INSTALLATION)), Platform::PortFault::Denied);
    ExpectFault(none.port.StartProcess({BY_HAND, {}, {}, {}}), Platform::PortFault::Denied);
    Assert::IsTrue(driven.Start({}, {.network = true}).port.OpenUdp({}).has_value());
    Assert::IsTrue(driven.Start({}, {.storage = true}).port.OpenStore("objects").has_value());
  }
};

} // namespace Neuron::SimulatedPlatformTests
