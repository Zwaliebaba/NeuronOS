// Tests/SimulatedPlatformTests/HandDriven.h
//
// A simulation with one machine and processes that the test drives through their ports, as Tests/PlatformTests drives the
// real one. The tests that use it are that suite's own, for every row and as far as they are not about confinement: what
// they hold the Windows port to, they hold the simulated one to (ADR-045).
#pragma once

#include "CppUnitTest.h"

#include "Platform/Port.h"
#include "Tools/SimulatedPlatform/Simulation.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::SimulatedPlatformTests
{

inline constexpr std::uint64_t SECOND_NANOSECONDS = 1'000'000'000;
// Simulated time: long enough for anything one of these tests waits for, and no time at all to wait.
inline constexpr std::uint64_t EVENT_WAIT_NANOSECONDS = 5 * SECOND_NANOSECONDS;
inline constexpr std::string_view INSTALLATION = "home";
inline constexpr std::string_view BY_HAND = "ByHand";

inline const Platform::UdpAddress HOME = Platform::Ipv4Address({10, 0, 0, 1}, 0);

inline std::span<const std::uint8_t> Bytes(std::string_view _text)
{
  return {reinterpret_cast<const std::uint8_t*>(_text.data()), _text.size()};
}

inline std::string Text(std::span<const std::uint8_t> _bytes)
{
  return {_bytes.begin(), _bytes.end()};
}

inline std::vector<std::uint8_t> Pattern(std::size_t _sizeBytes, std::uint8_t _seed)
{
  std::vector<std::uint8_t> bytes(_sizeBytes);
  for (std::size_t index = 0; index < _sizeBytes; ++index)
    bytes[index] = static_cast<std::uint8_t>((index * 31u) + _seed);
  return bytes;
}

template <typename T> void ExpectFault(const std::expected<T, Platform::PortFault>& _result, Platform::PortFault _fault)
{
  using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  Assert::IsFalse(_result.has_value(), L"a fault was expected");
  Assert::AreEqual(static_cast<std::uint32_t>(_fault), static_cast<std::uint32_t>(_result.error()));
}

/// The next event, which must be of this kind and come before the wait runs out.
template <typename T> T Next(Platform::Port& _port)
{
  using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  const Platform::Event event = _port.Wait(_port.MonotonicNanoseconds() + EVENT_WAIT_NANOSECONDS);
  const T* const expected = std::get_if<T>(&event);
  Assert::IsNotNull(expected, std::format(L"event {} came", event.index()).c_str());
  return *expected;
}

inline void ExpectQuiet(Platform::Port& _port)
{
  using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  const Platform::Event event = _port.Wait(_port.MonotonicNanoseconds() + SECOND_NANOSECONDS);
  Assert::IsTrue(std::holds_alternative<Platform::TimedOut>(event), std::format(L"event {} came", event.index()).c_str());
}

/// One machine with one installation, and a launcher the test drives, which has opened it.
class HandDriven
{
public:
  explicit HandDriven(std::uint64_t _seed = 1, const SimulatedPlatform::SimulationSettings& _settings = {})
    : m_choices(_seed),
      m_simulation(m_choices, _settings)
  {
    m_simulation.AddProgram(BY_HAND, {});
    m_machine = m_simulation.AddMachine({&HOME, 1});
    m_simulation.AddInstallation(m_machine, INSTALLATION);
    m_launcher = OpenLauncher();
  }

  [[nodiscard]] SimulatedPlatform::Simulation& Simulation()
  {
    return m_simulation;
  }
  [[nodiscard]] SimulatedPlatform::MachineNumber Machine() const
  {
    return m_machine;
  }
  [[nodiscard]] SimulatedPlatform::ProcessNumber LauncherNumber() const
  {
    return m_launcher;
  }
  [[nodiscard]] Platform::Port& Launcher()
  {
    return m_simulation.PortOf(m_launcher);
  }

  /// Another process on the machine that a person started, with the installation open.
  SimulatedPlatform::ProcessNumber OpenLauncher()
  {
    const auto process = m_simulation.Launch(m_machine, BY_HAND, {});
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(
      m_simulation.PortOf(process).OpenInstallation(Bytes(INSTALLATION)).has_value());
    return process;
  }

  struct Child
  {
    Platform::ProcessId id;
    SimulatedPlatform::ProcessNumber number;
    Platform::Port& port;
  };

  /// A process the launcher starts, which the test drives too.
  Child Start(std::span<const Platform::ChannelId> _channels, Platform::ProcessGrants _grants = {}, std::string_view _startupBytes = {})
  {
    using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
    const auto started = Launcher().StartProcess({BY_HAND, _channels, Bytes(_startupBytes), _grants});
    Assert::IsTrue(started.has_value());
    const auto number = m_simulation.Running(m_machine, BY_HAND).back();
    return {*started, number, m_simulation.PortOf(number)};
  }

private:
  SimulatedPlatform::SeededChoices m_choices;
  SimulatedPlatform::Simulation m_simulation;
  SimulatedPlatform::MachineNumber m_machine{};
  SimulatedPlatform::ProcessNumber m_launcher{};
};

} // namespace Neuron::SimulatedPlatformTests
