// Tests/BrokerCoreTests/Machine.h
//
// Brokers on a simulated machine with everything around them, which a test asks things of and switches off and on again.
#pragma once

#include "BrokerCore/Broker.h"
#include "CppUnitTest.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Tests/BrokerCoreTests/Around.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tools/SimulatedPlatform/Simulation.h"

#include <algorithm>
#include <functional>
#include <initializer_list>
#include <memory>
#include <string_view>
#include <utility>
#include <variant>

namespace Neuron::BrokerCoreTests
{

class Machine
{
public:
  static constexpr std::uint64_t MINUTE = 60 * SECOND;
  // How much of a quiet wait passes as any other time does, at its end.
  static constexpr std::uint64_t QUIET_END_NANOSECONDS = 100'000'000;

  using MakeProgram = std::function<std::unique_ptr<Platform::Program>(Platform::Port&)>;

  [[nodiscard]] static std::unique_ptr<Platform::Program> MakeBroker(Platform::Port& _port)
  {
    return std::make_unique<BrokerCore::Broker>(_port);
  }

  /// Which devices have a broker here, and whether the test plays another machine beside them. A test of one part of the
  /// broker may have that part run in the broker's place.
  Machine(const Household& _household, std::initializer_list<std::size_t> _devices, bool _hasStranger = false, std::uint64_t _seed = 1,
          const MakeProgram& _makeBroker = MakeBroker)
    : around(_household),
      m_choices(_seed),
      m_simulation(m_choices)
  {
    for (const std::size_t device : _devices)
    {
      around.installations.push_back(std::make_unique<Installation>(_household, device));
    }
    if (_hasStranger)
    {
      around.stranger.emplace();
    }
    m_machine = m_simulation.AddMachine({});
    m_simulation.AddInstallation(m_machine, INSTALLATION);
    m_simulation.AddProgram("Broker", _makeBroker);
    m_simulation.AddProgram("Around", [this](Platform::Port& _port) { return std::make_unique<Around>(_port, around); });
  }

  void Start()
  {
    static_cast<void>(m_simulation.Launch(m_machine, "Around", {}));
  }
  void CutPower()
  {
    m_simulation.CutPower(m_machine);
  }

  /// Lets this much time pass. The test asks nothing meanwhile, so what stands around the brokers looks for something
  /// asked far less often, and the wait costs few steps. What was asked before goes on as it would. The last of the
  /// time passes as any other does, so that whatever the test asks next is seen as soon as ever.
  void Wait(std::uint64_t _nanoseconds)
  {
    static_cast<void>(StepsWhileWaiting(_nanoseconds));
  }

  /// The same, and how many steps the simulation took: what a broker that has turns without end shows in.
  [[nodiscard]] std::uint64_t StepsWhileWaiting(std::uint64_t _nanoseconds)
  {
    std::uint64_t steps = 0;
    const auto count = [&steps]
    {
      ++steps;
      return false;
    };
    if (_nanoseconds > 2 * QUIET_END_NANOSECONDS)
    {
      around.isQuiet = true;
      static_cast<void>(m_simulation.RunUntil(count, _nanoseconds - QUIET_END_NANOSECONDS));
      around.isQuiet = false;
      _nanoseconds = QUIET_END_NANOSECONDS;
    }
    static_cast<void>(m_simulation.RunUntil(count, _nanoseconds));
    return steps;
  }

  /// Runs until something holds. Whether it came to that.
  [[nodiscard]] bool RunUntil(const std::function<bool()>& _condition, std::uint64_t _nanosecondsMax = MINUTE)
  {
    return m_simulation.RunUntil(_condition, _nanosecondsMax);
  }

  /// Asks as the runtime and waits for the end.
  Encoding::RuntimeToBrokerAnswer Ask(std::size_t _place, Encoding::RuntimeToBroker _request, std::uint64_t _timeLeft = 20 * SECOND)
  {
    RuntimeAsked& asked = around.installations[_place]->runtimeAsked.emplace_back(
      RuntimeAsked{.request = std::move(_request), .timeLeftNanoseconds = _timeLeft});
    return Await(asked.end);
  }
  Encoding::StoreToBrokerAnswer AskAsStore(std::size_t _place, Encoding::StoreToBroker _request, std::uint64_t _timeLeft = 20 * SECOND)
  {
    StoreAsked& asked =
      around.installations[_place]->storeAsked.emplace_back(StoreAsked{.request = std::move(_request), .timeLeftNanoseconds = _timeLeft});
    return Await(asked.end);
  }
  /// The store says that a round has read that device's key events to their end.
  void ReadLogOf(std::size_t _place, const Hash256& _device)
  {
    static_cast<void>(AskAsStore(_place, Encoding::ReadSyncScope{.device = _device, .hasReadLog = true}));
  }
  /// Asks a broker as the machine that the test plays, and waits for the end.
  Session::RequestEnded AskAsStranger(std::size_t _place, Bytes _request, const std::optional<Session::PeerName>& _peer = {})
  {
    using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
    Stranger::Request& asked = Held(around.stranger).requests.emplace_back(Stranger::Request{.to = _place, .bytes = std::move(_request)});
    asked.peer = _peer;
    Assert::IsTrue(RunUntil([&asked] { return asked.end.has_value(); }), L"the request did not end");
    return Held(asked.end);
  }
  /// Makes a session with a broker as the machine that the test plays, and asks nothing. Whether there is one.
  [[nodiscard]] bool ReachAsStranger(std::size_t _place, const std::optional<Session::PeerName>& _peer = {})
  {
    using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
    Stranger::Request& asked = Held(around.stranger).requests.emplace_back(Stranger::Request{.to = _place, .bytes = {}});
    asked.peer = _peer;
    asked.isReach = true;
    Assert::IsTrue(RunUntil([&asked] { return asked.isReached.has_value(); }), L"the reaching did not end");
    return Held(asked.isReached);
  }

  [[nodiscard]] SimulatedPlatform::Simulation& Simulation()
  {
    return m_simulation;
  }
  [[nodiscard]] bool HasSaid(std::string_view _words) const
  {
    return std::ranges::any_of(m_simulation.ConsoleLines(),
                               [_words](const SimulatedPlatform::ConsoleLine& _line) { return _line.text.contains(_words); });
  }
  [[nodiscard]] std::size_t SaidCount(std::string_view _words) const
  {
    return static_cast<std::size_t>(std::ranges::count_if(m_simulation.ConsoleLines(), [_words](const SimulatedPlatform::ConsoleLine& _line)
                                                          { return _line.text.contains(_words); }));
  }
  void SetWallClock(std::uint64_t _nanoseconds)
  {
    m_simulation.SetWallClock(m_machine, static_cast<std::int64_t>(_nanoseconds));
  }

  [[nodiscard]] Installation& At(std::size_t _place) const
  {
    return *around.installations[_place];
  }

  Surroundings around;

private:
  template <class Answer> [[nodiscard]] Answer Await(const Ended<Answer>& _end)
  {
    using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;
    Assert::IsTrue(RunUntil([&_end] { return _end.index() != 0; }), L"the call did not end");
    Assert::IsFalse(around.isBroken, L"a broker sent what does not read");
    Assert::IsTrue(std::holds_alternative<Answer>(_end), L"the call ended without an answer");
    return std::get<Answer>(_end);
  }

  SimulatedPlatform::SeededChoices m_choices;
  SimulatedPlatform::Simulation m_simulation;
  SimulatedPlatform::MachineNumber m_machine{};
};

} // namespace Neuron::BrokerCoreTests
