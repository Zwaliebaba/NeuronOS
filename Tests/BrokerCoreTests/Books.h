// Tests/BrokerCoreTests/Books.h
//
// Everything a broker knows, filled from a household by hand and without a broker, to ask one check at a time.
#pragma once

#include "BrokerCore/LocalIdentity.h"
#include "CppUnitTest.h"
#include "Platform/Identifiers.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tools/SimulatedPlatform/Simulation.h"

#include <initializer_list>
#include <memory>
#include <optional>
#include <string_view>

namespace Neuron::BrokerCoreTests
{

class Books
{
public:
  explicit Books(const Household& _household, std::size_t _self = CENTER, std::optional<Encoding::TimeFloor> _floor = {})
    : m_household(_household),
      m_choices(1),
      m_simulation(m_choices)
  {
    m_machine = m_simulation.AddMachine({});
    m_simulation.AddProgram("ByHand", {});
    port = &m_simulation.PortOf(m_simulation.Launch(m_machine, "ByHand", {}));
    identity = std::make_unique<BrokerCore::LocalIdentity>(*port, _household.identity, _floor);
    for (const Encoding::SignedRecord& event : _household.events)
    {
      Expect(identity->log.TakeEvent(event) == Encoding::RecordVerdict::Taken);
    }
    identity->log.Judge();
    for (const Household::Device& device : _household.devices)
    {
      Hold({device.certificate});
    }
    Hold(_household.released);
    std::string_view reason;
    identity->signer = BrokerCore::Signer::Open(_household.KeysOf(_self), identity->log, reason);
    Expect(identity->signer != nullptr);
    for (const auto& [name, change] : _household.creations)
    {
      Expect(identity->creations.Add(name, change));
    }
    for (std::size_t index = 0; index < DEVICE_COUNT; ++index)
    {
      TakeChain(index);
    }
  }

  void TakeChain(std::size_t _device)
  {
    const Household::Chain& chain = m_household.chains[_device];
    static_cast<void>(
      identity->chains.Take(m_household.devices[_device].name, {.start = {}, .items = chain.items}, Only(chain.signatures)));
  }

  /// Takes a credential and returns its name.
  Crypto::Hash256 Hold(const Credential& _credential)
  {
    const auto taken = identity->credentials.Take(Household::Together({_credential}));
    Expect(taken.verdicts.front() == Encoding::RecordVerdict::Taken);
    return Encoding::NameOf(_credential);
  }

  void TakeEvent(const Encoding::SignedRecord& _event)
  {
    Expect(identity->log.TakeEvent(_event) == Encoding::RecordVerdict::Taken);
    identity->log.Judge();
  }

  void SetWallClock(std::uint64_t _nanoseconds)
  {
    m_simulation.SetWallClock(m_machine, static_cast<std::int64_t>(_nanoseconds));
  }

  void Run(std::uint64_t _nanoseconds)
  {
    static_cast<void>(m_simulation.RunUntil([] { return false; }, _nanoseconds));
  }

  Platform::Port* port = nullptr;
  std::unique_ptr<BrokerCore::LocalIdentity> identity;

private:
  static void Expect(bool _holds)
  {
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(_holds, L"the household itself does not hold");
  }

  const Household& m_household;
  SimulatedPlatform::SeededChoices m_choices;
  SimulatedPlatform::Simulation m_simulation;
  SimulatedPlatform::MachineNumber m_machine{};
};

} // namespace Neuron::BrokerCoreTests
