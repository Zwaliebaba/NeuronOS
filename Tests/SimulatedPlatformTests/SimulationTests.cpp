// Tests/SimulatedPlatformTests/SimulationTests.cpp
//
// Whole installations: programs that run as they would in processes of their own, over a link that loses things, on a
// machine whose power fails. The service here is the smallest that promises something: a journal that answers a number
// once it is durable. One that answers too early is there too, to show that such a defect is found (ADR-045).
#include "pch.h"

#include "Tests/SimulatedPlatformTests/HandDriven.h"

#include "Tools/SimulatedPlatform/Choices.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string_view>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SimulatedPlatformTests
{

namespace
{

constexpr std::uint16_t JOURNAL_PORT_NUMBER = 7;
constexpr std::uint64_t RESEND_NANOSECONDS = 100'000'000;
const Platform::UdpAddress JOURNAL_ADDRESS = Platform::Ipv4Address({10, 0, 0, 2}, JOURNAL_PORT_NUMBER);
const Platform::UdpAddress CLIENT_ADDRESS = Platform::Ipv4Address({10, 0, 0, 1}, 0);
// What a program ends with when its port refuses it something these runs always allow.
constexpr std::uint32_t REFUSED_STATUS = 9;

/// Starts the journal, granted what it needs, and starts it again whenever it ends.
class Launcher final : public Platform::Program
{
public:
  explicit Launcher(Platform::Port& _port)
    : m_port(_port)
  {
  }

  Platform::NextTurn Start() noexcept override
  {
    if (!m_port.OpenInstallation(m_port.StartupBytes()))
      return {.exitStatus = REFUSED_STATUS};
    return StartJournal();
  }

  Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override
  {
    if (std::holds_alternative<Platform::StopAsked>(_event))
      return {.exitStatus = 0};
    return std::holds_alternative<Platform::ProcessEnded>(_event) ? StartJournal() : Platform::NextTurn{};
  }

private:
  Platform::NextTurn StartJournal() noexcept
  {
    if (!m_port.StartProcess({"Journal", {}, {}, {.network = true, .storage = true}}))
      return {.exitStatus = REFUSED_STATUS};
    return {};
  }

  Platform::Port& m_port;
};

/// Appends the number in each datagram once, and answers it once it is durable, or at once if it is made hasty.
class Journal final : public Platform::Program
{
public:
  Journal(Platform::Port& _port, bool _hasty)
    : m_port(_port),
      m_hasty(_hasty)
  {
  }

  Platform::NextTurn Start() noexcept override
  {
    const auto store = m_port.OpenStore("journal");
    if (!store)
      return {.exitStatus = REFUSED_STATUS};
    m_store = *store;
    return {};
  }

  Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override
  {
    if (const auto* const record = std::get_if<Platform::RecordRead>(&_event))
      m_numbers.push_back(record->bytes.front());
    if (std::holds_alternative<Platform::StoreFailed>(_event))
      return {.exitStatus = 1}; // the launcher starts it again, and it reads what is there
    if (const auto* const opened = std::get_if<Platform::StoreOpened>(&_event))
    {
      m_durableCount = opened->recordCount;
      const auto socket = m_port.OpenUdp(JOURNAL_ADDRESS);
      if (!socket)
        return {.exitStatus = REFUSED_STATUS};
      m_socket = *socket;
    }
    if (const auto* const datagram = std::get_if<Platform::DatagramArrived>(&_event); datagram != nullptr && !datagram->bytes.empty())
      Take(datagram->bytes.front(), datagram->from);
    if (const auto* const durable = std::get_if<Platform::StoreDurable>(&_event))
    {
      m_durableCount = durable->recordCount;
      std::erase_if(m_waiting, [this](const Waiting& _waiting) { return AnswerIfDurable(_waiting); });
    }
    return {};
  }

private:
  struct Waiting
  {
    std::uint8_t number;
    Platform::UdpAddress from;
  };

  void Take(std::uint8_t _number, const Platform::UdpAddress& _from) noexcept
  {
    if (std::ranges::find(m_numbers, _number) == m_numbers.end())
    {
      if (!m_port.Append(m_store, {&_number, 1}) || !m_port.Flush(m_store))
        return; // the store has failed, and says so next
      m_numbers.push_back(_number);
    }
    if (!AnswerIfDurable({_number, _from}))
      m_waiting.push_back({_number, _from});
  }

  bool AnswerIfDurable(const Waiting& _waiting) noexcept
  {
    const auto place = std::ranges::find(m_numbers, _waiting.number) - m_numbers.begin();
    if (!m_hasty && static_cast<std::uint64_t>(place) >= m_durableCount)
      return false;
    return m_port.SendDatagram(m_socket, _waiting.from, {&_waiting.number, 1}).has_value();
  }

  Platform::Port& m_port;
  bool m_hasty;
  Platform::StoreId m_store{};
  Platform::SocketId m_socket{};
  std::vector<std::uint8_t> m_numbers;
  std::uint64_t m_durableCount = 0;
  std::vector<Waiting> m_waiting;
};

/// Sends each number until it is answered, then the next, and writes a line for each answer.
class Client final : public Platform::Program
{
public:
  Client(Platform::Port& _port, std::uint8_t _count)
    : m_port(_port),
      m_count(_count)
  {
  }

  Platform::NextTurn Start() noexcept override
  {
    const auto socket = m_port.OpenUdp({});
    if (!socket)
      return {.exitStatus = REFUSED_STATUS};
    m_socket = *socket;
    return SendNumber();
  }

  Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override
  {
    if (std::holds_alternative<Platform::TimedOut>(_event))
      return SendNumber();
    const auto* const datagram = std::get_if<Platform::DatagramArrived>(&_event);
    if (datagram == nullptr || datagram->bytes.empty() || datagram->bytes.front() != m_number)
      return {.deadlineNanoseconds = m_deadlineNanoseconds}; // an answer that came twice
    const bool written = m_port.WriteLine("answered").has_value();
    if (++m_number == m_count || !written)
      return {.exitStatus = written ? 0 : REFUSED_STATUS};
    return SendNumber();
  }

private:
  Platform::NextTurn SendNumber() noexcept
  {
    if (!m_port.SendDatagram(m_socket, JOURNAL_ADDRESS, {&m_number, 1}))
      return {.exitStatus = REFUSED_STATUS};
    m_deadlineNanoseconds = m_port.MonotonicNanoseconds() + RESEND_NANOSECONDS;
    return {.deadlineNanoseconds = m_deadlineNanoseconds};
  }

  Platform::Port& m_port;
  std::uint8_t m_count;
  Platform::SocketId m_socket{};
  std::uint8_t m_number = 0;
  std::uint64_t m_deadlineNanoseconds = 0;
};

/// The journal's installation on one machine, and its client on another.
class JournalRun
{
public:
  JournalRun(SimulatedPlatform::Choices& _choices, std::uint8_t _count, bool _hasty = false,
             const SimulatedPlatform::SimulationSettings& _settings = {})
    : m_simulation(_choices, _settings)
  {
    m_simulation.AddProgram("Launcher", [](Platform::Port& _port) { return std::make_unique<Launcher>(_port); });
    m_simulation.AddProgram("Journal", [_hasty](Platform::Port& _port) { return std::make_unique<Journal>(_port, _hasty); });
    m_simulation.AddProgram("Client", [_count](Platform::Port& _port) { return std::make_unique<Client>(_port, _count); });
    m_clientMachine = m_simulation.AddMachine({&CLIENT_ADDRESS, 1});
    m_journalMachine = m_simulation.AddMachine({&JOURNAL_ADDRESS, 1});
    m_simulation.AddInstallation(m_journalMachine, INSTALLATION);
    TurnOn();
    m_client = m_simulation.Launch(m_clientMachine, "Client", {});
  }

  void TurnOn()
  {
    m_simulation.Launch(m_journalMachine, "Launcher", INSTALLATION);
  }

  [[nodiscard]] SimulatedPlatform::Simulation& Simulation()
  {
    return m_simulation;
  }
  [[nodiscard]] SimulatedPlatform::MachineNumber JournalMachine() const
  {
    return m_journalMachine;
  }
  [[nodiscard]] SimulatedPlatform::MachineNumber ClientMachine() const
  {
    return m_clientMachine;
  }

  /// Whether the journal holds every number that was answered, each once and in order.
  [[nodiscard]] bool KeepsItsPromise() const
  {
    const auto records = m_simulation.StoreRecords(m_journalMachine, INSTALLATION, "journal");
    for (std::size_t index = 0; index < records.size(); ++index)
      if (records[index] != std::vector{static_cast<std::uint8_t>(index)})
        return false;
    return records.size() >= m_simulation.ConsoleLines().size();
  }

  [[nodiscard]] bool Finishes()
  {
    return m_simulation.RunUntil([this] { return m_simulation.ExitStatus(m_client).has_value(); }, 600 * SECOND_NANOSECONDS);
  }

private:
  SimulatedPlatform::Simulation m_simulation;
  SimulatedPlatform::MachineNumber m_clientMachine{};
  SimulatedPlatform::MachineNumber m_journalMachine{};
  SimulatedPlatform::ProcessNumber m_client{};
};

constexpr SimulatedPlatform::SimulationSettings HOSTILE{
  .link = {.lostPerMillion = 200'000, .repeatedPerMillion = 100'000},
  .store = {.failedPerMillion = 50'000},
};

/// One way for the power to fail once, after so many steps, and what is left then. Says whether the run got that far.
bool CutPowerAfter(std::uint64_t _seed, std::uint64_t _steps, bool _hasty, bool& _kept)
{
  SimulatedPlatform::SeededChoices choices(_seed);
  JournalRun run(choices, 2, _hasty);
  for (std::uint64_t step = 0; step < _steps; ++step)
    run.Simulation().Step();
  const bool running = run.Simulation().ConsoleLines().size() < 2;
  run.Simulation().CutPower(run.JournalMachine());
  // The client writes that it was answered a moment after the answer was sent, so the answers on their way count too.
  run.Simulation().RunFor(SECOND_NANOSECONDS);
  _kept = run.KeepsItsPromise();
  run.TurnOn();
  Assert::IsTrue(run.Finishes());
  return running;
}

} // namespace

TEST_CLASS(SimulationTests)
{
public:
  TEST_METHOD(OneSeedGivesOneRunAndAnotherSeedAnother)
  {
    std::array<std::uint64_t, 3> fingerprints{};
    for (const std::size_t run : {0u, 1u, 2u})
    {
      SimulatedPlatform::SeededChoices choices(run / 2);
      JournalRun journal(choices, 10, false, HOSTILE);
      Assert::IsTrue(journal.Finishes());
      fingerprints[run] = journal.Simulation().Fingerprint();
    }
    Assert::AreEqual<std::uint64_t>(fingerprints[0], fingerprints[1]);
    Assert::IsTrue(fingerprints[0] != fingerprints[2]);
  }

  TEST_METHOD(AnInstallationWorksThroughLossRepeatsCrashesAndSkew)
  {
    for (std::uint64_t seed = 0; seed < 100; ++seed)
    {
      SimulatedPlatform::SeededChoices choices(seed);
      SimulatedPlatform::SeededNumbers troubles(seed);
      JournalRun run(choices, 10, false, HOSTILE);
      run.Simulation().SetClockRateError(run.ClientMachine(), 200'000);
      for (int trouble = 0; trouble < 5; ++trouble)
      {
        run.Simulation().RunFor(troubles.Next() % (SECOND_NANOSECONDS / 5));
        const auto journals = run.Simulation().Running(run.JournalMachine(), "Journal");
        if (troubles.Next() % 2 == 0)
        {
          run.Simulation().CutPower(run.JournalMachine());
          run.TurnOn();
        }
        else if (!journals.empty())
        {
          run.Simulation().Crash(journals.front());
        }
        run.Simulation().SetWallClock(run.JournalMachine(), static_cast<std::int64_t>(troubles.Next() >> 2u));
      }
      Assert::IsTrue(run.Finishes());
      Assert::IsTrue(run.KeepsItsPromise());
      Assert::AreEqual<std::size_t>(10, run.Simulation().ConsoleLines().size());
    }
  }

  TEST_METHOD(APowerCutAfterAnyStepLosesNothingThatWasAnswered)
  {
    for (std::uint64_t seed = 0; seed < 5; ++seed)
    {
      bool kept = true;
      std::uint64_t steps = 0;
      while (CutPowerAfter(seed, steps, false, kept))
      {
        Assert::IsTrue(kept);
        ++steps;
      }
      Assert::IsTrue(steps > 20);
    }
  }

  TEST_METHOD(APowerCutAfterSomeStepFindsAnAnswerThatCameTooEarly)
  {
    bool found = false;
    for (std::uint64_t seed = 0; seed < 5; ++seed)
    {
      bool kept = true;
      for (std::uint64_t steps = 0; CutPowerAfter(seed, steps, true, kept) && kept; ++steps)
      {
      }
      found = found || !kept;
    }
    Assert::IsTrue(found);
  }

  TEST_METHOD(EveryOrderOfASmallRunIsExplored)
  {
    // Of all that varies, this leaves what the journal's promise hangs on: what of several things at one time comes first,
    // whether a datagram is lost, whether a flush is quick or slow, after which of the first steps the power fails, and
    // what of the store survives it.
    constexpr SimulatedPlatform::DelayRange EXACT{1'000, 1'000};
    constexpr SimulatedPlatform::SimulationSettings SETTINGS{
      .turn = EXACT,
      .channel = EXACT,
      .processStart = EXACT,
      .processEnd = EXACT,
      .socketSend = EXACT,
      .consoleLine = EXACT,
      .link = {.lostPerMillion = 1, .delay = EXACT},
      .store = {.read = EXACT, .write = EXACT, .flush = {1'000'000, 10'000'000}},
    };
    constexpr std::uint64_t STEP_COUNT = 16;
    constexpr std::size_t DECISION_COUNT_MAX = 40;
    for (const bool hasty : {false, true})
    {
      SimulatedPlatform::ExploredChoices choices(DECISION_COUNT_MAX);
      bool kept = true;
      bool answered = false;
      do
      {
        const std::uint64_t stepsUntilCut = choices.Pick(STEP_COUNT);
        JournalRun run(choices, 1, hasty, SETTINGS);
        for (std::uint64_t step = 0; step < stepsUntilCut; ++step)
          run.Simulation().Step();
        run.Simulation().CutPower(run.JournalMachine());
        run.Simulation().RunFor(SECOND_NANOSECONDS / 20);
        kept = kept && run.KeepsItsPromise();
        answered = answered || !run.Simulation().ConsoleLines().empty();
      } while (kept && choices.NextRun());
      Assert::IsTrue(kept == !hasty);
      Assert::IsTrue(answered && choices.RunCount() > 1);
      Assert::IsFalse(choices.Truncated() || choices.Diverged());
    }
  }

  TEST_METHOD(AProgramRunsOnAPortAsItDoesInASimulation)
  {
    // The client on its own machine, on a port the test holds, run by the loop a process's main runs. The journal's
    // answer comes from outside, to the first port number a machine gives.
    HandDriven driven;
    Client client(driven.Launcher(), 1);
    const std::array<std::uint8_t, 1> answer{0};
    bool answered = false;
    driven.Simulation().AddProgram("Answerer",
                                   [&](Platform::Port& _port)
                                   {
                                     driven.Simulation().InjectDatagram(JOURNAL_ADDRESS, Platform::Ipv4Address({10, 0, 0, 1}, 49152),
                                                                        answer);
                                     answered = true;
                                     return std::make_unique<Client>(_port, std::uint8_t{1});
                                   });
    driven.Simulation().Launch(driven.Machine(), "Answerer", {});
    Assert::AreEqual<std::uint32_t>(0, Platform::RunProgram(driven.Launcher(), client));
    Assert::IsTrue(answered);
  }

  TEST_METHOD(AProgramAskedToStopEnds)
  {
    SimulatedPlatform::SeededChoices choices(1);
    JournalRun run(choices, 1);
    run.Simulation().RunFor(SECOND_NANOSECONDS);
    const auto launcher = run.Simulation().Running(run.JournalMachine(), "Launcher").front();
    run.Simulation().AskToStop(launcher);
    run.Simulation().RunFor(SECOND_NANOSECONDS);
    Assert::AreEqual<std::uint32_t>(0, run.Simulation().ExitStatus(launcher).value_or(99));
    Assert::IsTrue(run.Simulation().Running(run.JournalMachine(), "Journal").empty());
  }
};

} // namespace Neuron::SimulatedPlatformTests
