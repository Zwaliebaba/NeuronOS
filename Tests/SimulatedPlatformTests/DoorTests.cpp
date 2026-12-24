// Tests/SimulatedPlatformTests/DoorTests.cpp
//
// The door of an installation (ADR-142), as Tests/PlatformTests/DoorTests.cpp has the port's, without who may not open it:
// the simulation knows one account.
#include "pch.h"

#include "Tests/SimulatedPlatformTests/HandDriven.h"

#include <array>
#include <string>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SimulatedPlatformTests
{

TEST_CLASS(DoorTests)
{
public:
  TEST_METHOD(OneProgramComesThroughTheDoorToAConfinedProcess)
  {
    HandDriven driven;
    Platform::Port& launcher = driven.Launcher();
    Platform::Port& outside = driven.Simulation().PortOf(driven.OpenLauncher());
    ExpectFault(outside.EnterDoor(), Platform::PortFault::Closed);
    const std::array handed{*launcher.OpenDoor()};
    const auto keeper = driven.Start(handed);
    const Platform::ChannelId door = keeper.port.StartupChannels()[0];
    ExpectQuiet(keeper.port);
    ExpectFault(keeper.port.Send(door, Bytes("nobody")), Platform::PortFault::Closed);

    const auto inside = outside.EnterDoor();
    Assert::IsTrue(inside.has_value());
    ExpectFault(outside.EnterDoor(), Platform::PortFault::Closed);
    ExpectFault(launcher.OpenDoor(), Platform::PortFault::Denied);
    Assert::IsTrue(outside.Send(*inside, Bytes("a piece")).has_value());
    Assert::AreEqual(std::string("a piece"), Text(Next<Platform::MessageArrived>(keeper.port).bytes));
    Assert::IsTrue(keeper.port.Send(door, Bytes("word")).has_value());
    Assert::AreEqual(std::string("word"), Text(Next<Platform::MessageArrived>(outside).bytes));
    outside.CloseChannel(*inside);
    Assert::IsTrue(Next<Platform::ChannelClosed>(keeper.port).channel == door);
  }

  TEST_METHOD(ADoorIsOneOfAKindAndGoneOnceItIsClosed)
  {
    HandDriven driven;
    Platform::Port& launcher = driven.Launcher();
    const auto first = launcher.OpenDoor();
    Assert::IsTrue(first.has_value());
    ExpectFault(launcher.OpenDoor(), Platform::PortFault::Denied);
    launcher.CloseChannel(*first);
    ExpectFault(launcher.EnterDoor(), Platform::PortFault::Closed);
    const std::array handed{*launcher.OpenDoor()};
    const auto keeper = driven.Start(handed);
    launcher.StopProcess(keeper.id);
    ExpectFault(launcher.EnterDoor(), Platform::PortFault::Closed);
    Assert::IsTrue(launcher.OpenDoor().has_value());
  }

  TEST_METHOD(OnlyAProgramThatAPersonStartedOpensADoorOrGoesThroughOne)
  {
    HandDriven driven;
    const auto child = driven.Start({});
    ExpectFault(child.port.OpenDoor(), Platform::PortFault::Denied);
    Assert::IsTrue(driven.Launcher().OpenDoor().has_value());
    ExpectFault(child.port.EnterDoor(), Platform::PortFault::Denied);
    const auto stranger = driven.Simulation().Launch(driven.Machine(), BY_HAND, {});
    ExpectFault(driven.Simulation().PortOf(stranger).EnterDoor(), Platform::PortFault::Invalid);
  }
};

} // namespace Neuron::SimulatedPlatformTests
