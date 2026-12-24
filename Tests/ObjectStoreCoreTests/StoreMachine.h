// Tests/ObjectStoreCoreTests/StoreMachine.h
//
// A simulated machine with an object store on it, which can be switched off and on again.
#pragma once

#include "CppUnitTest.h"

#include "Encoding/StoreRecord.h"
#include "ObjectStoreCore/ObjectStore.h"
#include "PCode/Outcome.h"
#include "Platform/Event.h"
#include "Platform/Port.h"
#include "Platform/Program.h"
#include "Platform/UdpAddress.h"
#include "Tests/ObjectStoreCoreTests/StoreChoice.h"
#include "Tests/ObjectStoreCoreTests/StoreClient.h"
#include "Tests/ObjectStoreCoreTests/StoreFixtures.h"
#include "Tools/SimulatedPlatform/Simulation.h"

#include <cstdint>
#include <format>
#include <string_view>
#include <memory>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::ObjectStoreCoreTests
{

using Records = std::vector<Bytes>;

inline constexpr std::uint64_t MINUTE = 60'000'000'000;

class Machine
{
public:
  explicit Machine(std::uint64_t _seed, const SimulatedPlatform::SimulationSettings& _settings = {},
                   std::uint64_t _heldBytesMax = ObjectStoreCore::HELD_BYTES_MAX, const ObjectStoreCore::RewriteRule& _rule = {})
    : m_choices(_seed),
      m_simulation(m_choices, _settings)
  {
    const Platform::UdpAddress address = Platform::Ipv4Address({10, 0, 0, 1}, 0);
    m_machine = m_simulation.AddMachine({&address, 1});
    m_simulation.AddInstallation(m_machine, INSTALLATION);
    m_simulation.AddProgram("ObjectStore", [_heldBytesMax, _rule](Platform::Port& _port)
                            { return std::make_unique<ObjectStoreCore::ObjectStore>(_port, _heldBytesMax, _rule); });
    m_simulation.AddProgram("Client",
                            [this](Platform::Port& _port) { return std::make_unique<StoreClient>(_port, m_script, m_progress, m_habits); });
  }

  /// Switches the machine on, with this to do.
  void Start(Script _script, const ClientHabits& _habits = {})
  {
    m_script = std::move(_script);
    m_habits = _habits;
    m_progress = {};
    m_simulation.Launch(m_machine, "Client", {});
  }

  /// Has the byte store hold this record, which the object store did not write, and switches the machine off.
  void WriteToStore(const Bytes& _record)
  {
    WriteToStore(Encoding::OBJECT_STORE_NAME, {_record});
  }

  /// The same for these records, after those it holds, under either of the store's names (ADR-114).
  void WriteToStore(std::string_view _name, const Records& _records)
  {
    using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
    m_simulation.AddProgram("ByHand", {});
    Platform::Port& port = m_simulation.PortOf(m_simulation.Launch(m_machine, "ByHand", {}));
    Assert::IsTrue(port.OpenInstallation(TextBytes(INSTALLATION)).has_value());
    const auto store = port.OpenStore(_name);
    Assert::IsTrue(store.has_value());
    while (!std::holds_alternative<Platform::StoreOpened>(port.Wait(Platform::WAIT_FOREVER)))
    {
    }
    for (const Bytes& record : _records)
    {
      Assert::IsTrue(port.Append(*store, record).has_value());
    }
    Assert::IsTrue(port.Flush(*store).has_value());
    Assert::IsTrue(std::holds_alternative<Platform::StoreDurable>(port.Wait(Platform::WAIT_FOREVER)));
    SwitchOff();
  }

  void SwitchOff()
  {
    m_simulation.CutPower(m_machine);
  }

  [[nodiscard]] bool RunUntilAnswered()
  {
    return m_simulation.RunUntil([this] { return m_progress.AnsweredCount() == m_script.size() || m_progress.storeExitStatus; }, MINUTE);
  }

  /// The records under one of the store's two names.
  [[nodiscard]] Records StoredAs(std::string_view _name) const
  {
    return m_simulation.StoreRecords(m_machine, INSTALLATION, _name);
  }

  /// The records of the store, as a start chooses it among its two names (Tests/ObjectStoreCoreTests/StoreChoice.h).
  [[nodiscard]] Records Stored() const
  {
    return StoreOf(m_simulation, m_machine, INSTALLATION);
  }
  [[nodiscard]] TwoStores BothStores() const
  {
    return TwoStoresOf(m_simulation, m_machine, INSTALLATION);
  }

  [[nodiscard]] const Progress& Told() const
  {
    return m_progress;
  }
  [[nodiscard]] SimulatedPlatform::Simulation& Simulation()
  {
    return m_simulation;
  }
  [[nodiscard]] SimulatedPlatform::MachineNumber Number() const
  {
    return m_machine;
  }

private:
  SimulatedPlatform::SeededChoices m_choices;
  SimulatedPlatform::Simulation m_simulation;
  SimulatedPlatform::MachineNumber m_machine{};
  Script m_script;
  Progress m_progress;
  ClientHabits m_habits;
};

inline void RequireAllDone(const Progress& _progress)
{
  using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
  Assert::IsFalse(_progress.isBroken, L"the test's own client failed");
  for (const auto& answer : _progress.brokerAnswers)
  {
    Assert::IsTrue(answer.outcome == PCode::Outcome::Done, std::format(L"the broker was told detail {}", answer.detail).c_str());
  }
  for (const auto& answer : _progress.runtimeAnswers)
  {
    Assert::IsTrue(answer.outcome == PCode::Outcome::Done, std::format(L"the runtime was told detail {}", answer.detail).c_str());
  }
}

} // namespace Neuron::ObjectStoreCoreTests
