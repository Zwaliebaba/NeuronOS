// Tests/FixtureCoreTests/FixtureToolTests.cpp
//
// The command line, and the writing of an installation's store, on the simulated platform (ADR-045).
#include "pch.h"
#include "Tests/FixtureCoreTests/FixtureWorld.h"
#include "Tools/FixtureCore/FixtureOptions.h"
#include "Tools/FixtureCore/InstallationWriter.h"
#include "Tools/SimulatedPlatform/Choices.h"
#include "Tools/SimulatedPlatform/Simulation.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::FixtureCoreTests
{

namespace
{

constexpr std::uint64_t TIMEOUT_NANOSECONDS = 30'000'000'000;
constexpr std::string_view INSTALLATION = "center";

/// A process as a person starts it, driven by hand, with the installation open.
Platform::Port& StartTool(SimulatedPlatform::Simulation& _simulation, SimulatedPlatform::MachineNumber _machine)
{
  Platform::Port& port = _simulation.PortOf(_simulation.Launch(_machine, "Fixture", ""));
  Assert::IsTrue(port.OpenInstallation({reinterpret_cast<const std::uint8_t*>(INSTALLATION.data()), INSTALLATION.size()}).has_value());
  return port;
}

} // namespace

TEST_CLASS(FixtureToolTests)
{
public:
  TEST_METHOD(TheRecordsAreInTheStoreAndASecondRunIsRefused)
  {
    SimulatedPlatform::SeededChoices choices(7);
    SimulatedPlatform::Simulation simulation(choices);
    const Platform::UdpAddress address = Platform::Ipv4Address({192, 0, 2, 1}, 1);
    const auto machine = simulation.AddMachine({&address, 1});
    simulation.AddInstallation(machine, INSTALLATION);
    simulation.AddProgram("Fixture", {});
    const World world;
    const auto state = world.Build();

    Assert::IsTrue(FixtureCore::WriteStore(StartTool(simulation, machine), state.centerRecords, TIMEOUT_NANOSECONDS).has_value());
    Assert::IsTrue(simulation.StoreRecords(machine, INSTALLATION, Encoding::OBJECT_STORE_NAME) == state.centerRecords);

    // The first process still runs; its store is closed, so a second may open it.
    const auto again = FixtureCore::WriteStore(StartTool(simulation, machine), state.centerRecords, TIMEOUT_NANOSECONDS);
    Assert::IsTrue(!again && again.error() == FixtureCore::FixtureFault::StoreNotEmpty);
    Assert::IsTrue(simulation.StoreRecords(machine, INSTALLATION, Encoding::OBJECT_STORE_NAME) == state.centerRecords);
  }

  TEST_METHOD(AStoreThatFailsIsReported)
  {
    SimulatedPlatform::SeededChoices choices(7);
    SimulatedPlatform::Simulation simulation(choices);
    const Platform::UdpAddress address = Platform::Ipv4Address({192, 0, 2, 1}, 1);
    const auto machine = simulation.AddMachine({&address, 1});
    simulation.AddInstallation(machine, INSTALLATION);
    simulation.AddProgram("Fixture", {});
    simulation.FailStore(machine, INSTALLATION, Encoding::OBJECT_STORE_NAME, Platform::PortFault::Failed);
    const World world;
    const auto written = FixtureCore::WriteStore(StartTool(simulation, machine), world.Build().centerRecords, TIMEOUT_NANOSECONDS);
    Assert::IsTrue(!written && written.error() == FixtureCore::FixtureFault::StoreNotWritten);
  }

  TEST_METHOD(TheCommandLineIsReadOrRefused)
  {
    const auto options =
      FixtureCore::ReadFixtureOptions(R"(--seed 1 --center "C:\a b\center" --edge edge --merge m.ncc --central c.ncc --time 1800000000)");
    Assert::IsTrue(options.has_value() && options->seed == 1 && options->centerFolder == R"(C:\a b\center)" &&
                   options->callerComponent.empty() && options->issuedAtSeconds == ISSUED_AT_SECONDS);
    for (const std::string_view line : {"--seed 1 --center a --edge b --merge m",                        // no central component
                                        "--center a --edge b --merge m --central c",                     // no seed
                                        "--seed x --center a --edge b --merge m --central c",            // not a number
                                        "--seed 1 --center a --edge a --merge m --central c",            // one folder for both
                                        "--seed 1 --seed 2 --center a --edge b --merge m --central c",   // twice
                                        "--seed 1 --center a --edge b --merge m --central c --time 0",   // no time
                                        "--seed 1 --center \"a --edge b --merge m --central c",          // a quote that is not closed
                                        "--seed 1 --center a --edge b --merge m --central c --other d"}) // unknown
    {
      Assert::IsFalse(FixtureCore::ReadFixtureOptions(line).has_value());
    }
  }
};

} // namespace Neuron::FixtureCoreTests
