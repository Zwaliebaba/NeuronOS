// Tests/LauncherCoreTests/SimulatedInstallation.h
//
// One machine of a simulation with an installation that the launcher runs, whose services are stand-ins that say on the
// console what they find (Tests/LauncherProbe/StandInService.h).
#pragma once

#include "CppUnitTest.h"

#include "LauncherCore/InstallationPlan.h"
#include "LauncherCore/Launcher.h"
#include "Platform/Port.h"
#include "Platform/UdpAddress.h"
#include "Tests/LauncherProbe/StandInService.h"
#include "Tools/SimulatedPlatform/Simulation.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Neuron::LauncherCoreTests
{

using SimulatedPlatform::ProcessNumber;

inline constexpr std::uint64_t MILLISECOND = 1'000'000;
inline constexpr std::uint64_t SECOND = 1'000 * MILLISECOND;
inline constexpr std::string_view COMMAND_LINE = "--installation home --address 10.0.0.1:4100 --peer 10.0.0.2:4200";
/// What an installation has where nobody sits: every service but the screen.
inline constexpr std::array<std::string_view, LauncherCore::SERVICE_COUNT - 1> SERVICE_PROGRAMS{"ObjectStore", "Gate", "Broker",
                                                                                                "Placement", "RuntimeService"};
inline constexpr std::string_view COMMAND_LINE_WITH_SCREEN = "--installation home --address 10.0.0.1:4100 --peer 10.0.0.2:4200 --screen on";
/// Who calls whom once everything runs without a screen: each planned channel both ways, and the runtime its instance.
inline constexpr std::size_t GREETING_COUNT = 2 * (LauncherCore::SERVICE_CHANNELS.size() - 1) + 1;

/// A program that ends as soon as it is started.
class EndingAtOnce final : public Platform::Program
{
public:
  static constexpr std::uint32_t STATUS = 9;

  [[nodiscard]] Platform::NextTurn Start() noexcept override
  {
    return {.exitStatus = STATUS};
  }
  [[nodiscard]] Platform::NextTurn OnEvent(const Platform::Event& /*_event*/) noexcept override
  {
    return {.exitStatus = STATUS};
  }
};

class SimulatedInstallation
{
public:
  explicit SimulatedInstallation(std::uint64_t _seed = 1, const LauncherCore::InstallationPlan& _plan = LauncherCore::NEURONCORE_PLAN,
                                 const SimulatedPlatform::SimulationSettings& _settings = {})
    : m_choices(_seed),
      m_simulation(m_choices, _settings)
  {
    const Platform::UdpAddress home = Platform::Ipv4Address({10, 0, 0, 1}, 0);
    m_machine = m_simulation.AddMachine({&home, 1});
    m_simulation.AddInstallation(m_machine, "home");
    m_simulation.AddProgram("Launcher", [_plan](Platform::Port& _port)
                            { return std::make_unique<LauncherCore::Launcher>(_port, _port.StartupBytes(), _plan); });
    for (const std::string_view program : SERVICE_PROGRAMS)
    {
      m_simulation.AddProgram(program, StandIn);
    }
    m_simulation.AddProgram("Screen", StandIn);
    m_simulation.AddProgram("Instance", StandIn);
    m_simulation.AddProgram("Intake", {});
  }

  static std::unique_ptr<Platform::Program> StandIn(Platform::Port& _port)
  {
    return std::make_unique<LauncherProbe::StandInService>(_port);
  }

  [[nodiscard]] SimulatedPlatform::Simulation& Simulation()
  {
    return m_simulation;
  }
  [[nodiscard]] SimulatedPlatform::MachineNumber Machine() const
  {
    return m_machine;
  }

  ProcessNumber Launch(std::string_view _commandLine = COMMAND_LINE)
  {
    m_launcher = m_simulation.Launch(m_machine, "Launcher", _commandLine);
    return m_launcher;
  }

  /// Launches, and waits until every neighbor has answered.
  void LaunchAndSettle()
  {
    using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
    Launch();
    Assert::IsTrue(m_simulation.RunUntil([this] { return CountOf(": answered by ") == GREETING_COUNT; }, 5 * SECOND),
                   L"the services did not all reach each other");
  }

  /// The same with a screen, which calls the runtime and is called by it.
  void LaunchAndSettleWithScreen()
  {
    using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
    Launch(COMMAND_LINE_WITH_SCREEN);
    Assert::IsTrue(m_simulation.RunUntil([this] { return CountOf(": answered by ") == GREETING_COUNT + 2; }, 5 * SECOND),
                   L"the services did not all reach each other");
  }

  /// The one process of this program, which there has to be.
  [[nodiscard]] ProcessNumber The(std::string_view _program) const
  {
    const auto running = m_simulation.Running(m_machine, _program);
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::AreEqual<std::size_t>(1, running.size(), L"not one process of a program");
    return running.front();
  }

  [[nodiscard]] std::size_t CountOf(std::string_view _part) const
  {
    return static_cast<std::size_t>(std::ranges::count_if(m_simulation.ConsoleLines(), [_part](const SimulatedPlatform::ConsoleLine& _line)
                                                          { return _line.text.contains(_part); }));
  }

  void RequireLine(std::string_view _text, std::size_t _count = 1) const
  {
    const auto count =
      static_cast<std::size_t>(std::ranges::count(m_simulation.ConsoleLines(), _text, &SimulatedPlatform::ConsoleLine::text));
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::AreEqual(_count, count, std::wstring(_text.begin(), _text.end()).c_str());
  }

  /// Asks the launcher to stop, and gives the status it ends with within the time.
  [[nodiscard]] std::optional<std::uint32_t> Stop(std::uint64_t _nanosecondsMax = 5 * SECOND)
  {
    m_simulation.AskToStop(m_launcher);
    static_cast<void>(m_simulation.RunUntil([this] { return Status().has_value(); }, _nanosecondsMax));
    return Status();
  }

  /// From here on a process of this program ends as soon as it is started, and says so.
  void MakeEndAtOnce(std::string_view _program)
  {
    m_simulation.AddProgram(_program,
                            [](Platform::Port& _port) -> std::unique_ptr<Platform::Program>
                            {
                              const auto written = _port.WriteLine("started and ending");
                              Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(written.has_value());
                              return std::make_unique<EndingAtOnce>();
                            });
  }

  [[nodiscard]] std::optional<std::uint32_t> Status() const
  {
    return m_simulation.ExitStatus(m_launcher);
  }

private:
  SimulatedPlatform::SeededChoices m_choices;
  SimulatedPlatform::Simulation m_simulation;
  SimulatedPlatform::MachineNumber m_machine{};
  ProcessNumber m_launcher{};
};

} // namespace Neuron::LauncherCoreTests
