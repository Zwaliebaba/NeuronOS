// Tests/RuntimeServiceCoreTests/SimulatedTests.cpp
//
// The runtime's program as a process of the simulated platform (ADR-045), with real channels, real frames and the
// simulation's own delays between it and what is around it. The promises of CrashTests.cpp are read off again while
// the process is ended after each step of the simulation in turn: a crash between two steps is a crash at any point
// the simulation knows.
#include "pch.h"

#include "RuntimeServiceCore/RuntimeProgram.h"
#include "Tests/RuntimeServiceCoreTests/Around.h"
#include "Tests/RuntimeServiceCoreTests/Scenario.h"
#include "Tools/SimulatedPlatform/Simulation.h"

#include <string>
#include <string_view>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeServiceCoreTests
{

namespace
{

constexpr std::uint64_t ONE_MILLISECOND = 1'000'000;

/// One machine with the runtime's process and the Around process on it.
class SimulatedRun
{
public:
  SimulatedRun(std::uint64_t _seed, const App& _app, bool _isLinkUp)
    : m_choices(_seed),
      m_simulation(m_choices)
  {
    world.tallyApp = _app;
    world.isLinkUp = _isLinkUp;
    RuntimeServiceCore::RuntimeSettings settings;
    settings.interfaces = TestInterfaces();
    settings.readShape = ReadTestShape;
    // Short waits, so that a kept intent is tried again within the time a test runs for.
    settings.awaitNanoseconds = 50 * ONE_MILLISECOND;
    settings.attemptGapNanoseconds = 10 * ONE_MILLISECOND;
    const Platform::UdpAddress home = Platform::Ipv4Address({10, 0, 0, 1}, 0);
    m_machine = m_simulation.AddMachine({&home, 1});
    m_simulation.AddProgram("RuntimeService", [settings](Platform::Port& _port)
                            { return std::make_unique<RuntimeServiceCore::RuntimeProgram>(_port, settings); });
    m_simulation.AddProgram("Around", [this](Platform::Port& _port) { return std::make_unique<Around>(_port, world, desk); });
    m_simulation.AddInstallation(m_machine, "home");
    (void)m_simulation.Launch(m_machine, "Around", "");
  }

  World world;
  Desk desk;
  std::set<std::uint64_t> crashSteps; // the steps, from 1, after which the runtime's process is ended
  std::uint64_t stepCount = 0;

  /// Steps until the condition holds or this much of the simulation's time has passed.
  bool RunUntil(const std::function<bool()>& _condition, std::uint64_t _nanosecondsMax)
  {
    const std::uint64_t end = m_simulation.NowNanoseconds() + _nanosecondsMax;
    while (!_condition())
    {
      if (m_simulation.NowNanoseconds() >= end || !m_simulation.Step())
      {
        return _condition();
      }
      ++stepCount;
      if (crashSteps.contains(stepCount))
      {
        for (const SimulatedPlatform::ProcessNumber process : m_simulation.Running(m_machine, "RuntimeService"))
        {
          m_simulation.Crash(process);
        }
      }
    }
    return true;
  }

  /// The caller of Scenario.h's CallUntilSettled, over the channel.
  [[nodiscard]] Settled CallUntilSettled()
  {
    Settled settled;
    const std::uint64_t end = static_cast<std::uint64_t>(SimulatedPlatform::SimulationSettings{}.wallClockNanoseconds) + 3600 * ONE_SECOND;
    for (std::uint32_t attempt = 0; attempt < ATTEMPTS_MAX; ++attempt)
    {
      Encoding::CallPurpose purpose = Encoding::FirstSend{.intent = INTENT, .endsAtNanoseconds = end};
      if (attempt != 0)
      {
        purpose = Encoding::Retry{.intent = INTENT, .endsAtNanoseconds = end, .boundTo = EDGE};
      }
      const std::uint64_t number = attempt + 1;
      desk.toServe.push_back({.number = number,
                              .call = CallFor(TALLY, TALLY_INTERFACE, RECORD, purpose, Bytes64(static_cast<std::uint64_t>(AMOUNT))),
                              .waitNanoseconds = 2 * ONE_SECOND});
      if (!RunUntil([this, number] { return desk.answers.contains(number); }, 4 * ONE_SECOND))
      {
        return settled;
      }
      const CallerAnswer& answer = desk.answers[number];
      settled.seen.push_back(answer);
      const bool isUnsure = answer.isLost || answer.outcome == PCode::Outcome::TimedOut || answer.outcome == PCode::Outcome::Busy ||
                            answer.outcome == PCode::Outcome::Unreachable;
      if (!isUnsure)
      {
        settled.answer = answer;
        return settled;
      }
    }
    return settled;
  }

private:
  SimulatedPlatform::SeededChoices m_choices;
  SimulatedPlatform::Simulation m_simulation;
  SimulatedPlatform::MachineNumber m_machine{};
};

[[nodiscard]] Result RunOnce(std::uint64_t _seed, const App& _app, bool _isLinkUpAtFirst, const std::set<std::uint64_t>& _crashSteps)
{
  SimulatedRun run(_seed, _app, _isLinkUpAtFirst);
  run.crashSteps = _crashSteps;
  const Settled settled = run.CallUntilSettled();
  run.world.isLinkUp = true;
  (void)run.RunUntil([] { return false; }, 2 * ONE_SECOND);
  return CheckPromises(run.world, settled, run.stepCount);
}

void TryEveryCrash(std::uint64_t _seed, const App& _app, bool _isLinkUpAtFirst, PCode::Outcome _owed)
{
  const Result quiet = RunOnce(_seed, _app, _isLinkUpAtFirst, {});
  Assert::IsTrue(quiet.broken.empty(), quiet.broken.c_str());
  Assert::IsTrue(quiet.answer && quiet.answer->outcome == _owed, L"without a crash the caller is told what the app is owed");
  // Every step up to where the quiet run had done all its work. The quiet time after it is ticks of the desk.
  std::uint64_t crashedRuns = 0;
  for (std::uint64_t step = 1; step <= quiet.stepCount; ++step)
  {
    Result result = RunOnce(_seed, _app, _isLinkUpAtFirst, {step});
    Check(result, result.answer && result.answer->outcome == _owed, L"the caller was not told what the app is owed");
    if (!result.broken.empty())
    {
      Assert::Fail((result.broken + L" (seed " + std::to_wstring(_seed) + L", crash after step " + std::to_wstring(step) + L")").c_str());
    }
    ++crashedRuns;
  }
  Assert::IsTrue(crashedRuns > 100, L"the run is long enough to have been cut at many places");
}

} // namespace

TEST_CLASS(SimulatedTests)
{
public:
  TEST_METHOD(TheProgramServesAWriteOverItsChannels)
  {
    SimulatedRun run(1, TallyApp, true);
    const Settled settled = run.CallUntilSettled();
    Assert::IsTrue(settled.answer && settled.answer->outcome == PCode::Outcome::Done && settled.seen.size() == 1,
                   L"done at the first asking");
    Assert::IsTrue(run.world.CounterValue(TALLY) == AMOUNT && run.world.ledger.total == AMOUNT, L"committed here and posted there");
    Assert::IsTrue(run.desk.startCount == 1, L"and the runtime never ended");
  }

  TEST_METHOD(AnIntentTakesEffectOnceWhereverTheProcessEnds)
  {
    TryEveryCrash(1, TallyApp, true, PCode::Outcome::Done);
  }

  TEST_METHOD(AKeptIntentIsSentOnceWhereverTheProcessEnds)
  {
    TryEveryCrash(2, TallyApp, false, PCode::Outcome::Done);
  }

  TEST_METHOD(AFaultedActivationNeedsCheckingWhereverTheProcessEnds)
  {
    TryEveryCrash(3, FaultAfterPost, true, PCode::Outcome::NeedsChecking);
  }

  TEST_METHOD(TheProgramDoesNothingMoreOnceTheBrokerIsGone)
  {
    // The broker's end has the launcher end every service (ADR-057). Until it does, the runtime must not take the
    // ended calls for answers: the component would be told *timed out*, go on, and have its end stored.
    SimulatedRun run(5, TallyApp, true);
    run.world.lostReplies.insert(1); // the post stays out
    run.desk.toServe.push_back(
      {.number = 1,
       .call = CallFor(
         TALLY, TALLY_INTERFACE, RECORD,
         Encoding::FirstSend{.intent = INTENT,
                             .endsAtNanoseconds = static_cast<std::uint64_t>(SimulatedPlatform::SimulationSettings{}.wallClockNanoseconds) +
                                                  3600 * ONE_SECOND},
         Bytes64(static_cast<std::uint64_t>(AMOUNT))),
       .waitNanoseconds = 60 * ONE_SECOND});
    Assert::IsTrue(run.RunUntil([&run] { return run.world.sendCount == 1; }, 10 * ONE_SECOND), L"the post is on its way");
    const std::size_t keptCount = run.world.kept.size();
    run.desk.isBrokerToEnd = true;
    Disregard(run.RunUntil([] { return false; }, 5 * ONE_SECOND));
    Assert::IsTrue(run.desk.isBrokerEnded, L"the broker's channel was closed");
    Assert::AreEqual(std::uint64_t{0}, run.desk.heardAfterBrokerEnded, L"the runtime asked or answered something after that");
    Assert::AreEqual(keptCount, run.world.kept.size(), L"or stored something");
    Assert::AreEqual(std::uint64_t{1}, run.desk.startCount, L"and it waits to be ended");
  }

  TEST_METHOD(TheProgramStopsWhenTheLauncherAsks)
  {
    SimulatedPlatform::SeededChoices choices(4);
    SimulatedPlatform::Simulation simulation(choices);
    const Platform::UdpAddress home = Platform::Ipv4Address({10, 0, 0, 1}, 0);
    const SimulatedPlatform::MachineNumber machine = simulation.AddMachine({&home, 1});
    simulation.AddProgram("RuntimeService",
                          [](Platform::Port& _port) { return std::make_unique<RuntimeServiceCore::RuntimeProgram>(_port); });
    simulation.AddProgram("Launcher", {});
    simulation.AddInstallation(machine, "home");
    const SimulatedPlatform::ProcessNumber launcher = simulation.Launch(machine, "Launcher", "");
    Platform::Port& port = simulation.PortOf(launcher);
    const std::string_view installation = "home";
    Assert::IsTrue(port.OpenInstallation({reinterpret_cast<const std::uint8_t*>(installation.data()), installation.size()}).has_value(),
                   L"the installation opens");
    using Encoding::InstallationProcess;
    const Encoding::ServiceStart start{.service = InstallationProcess::RuntimeService,
                                       .channels = {InstallationProcess::Launcher, InstallationProcess::Broker,
                                                    InstallationProcess::ObjectStore, InstallationProcess::Placement},
                                       .ownAddress = std::nullopt,
                                       .peerAddress = std::nullopt};
    std::vector<Platform::ChannelId> kept;
    std::vector<Platform::ChannelId> handed;
    for (std::size_t index = 0; index < start.channels.size(); ++index)
    {
      const auto pair = port.CreateChannelPair();
      Assert::IsTrue(pair.has_value(), L"a channel pair");
      kept.push_back(pair->first);
      handed.push_back(pair->second);
    }
    const auto bytes = Encoding::WriteServiceStart(start);
    Assert::IsTrue(bytes.has_value(), L"the start record");
    Assert::IsTrue(port.StartProcess({.program = "RuntimeService", .channels = handed, .startupBytes = *bytes, .grants = {}}).has_value(),
                   L"the runtime starts");
    Ipc::ChannelLink link(port, kept[0], Ipc::Window{});
    std::optional<std::uint32_t> exitStatus;
    bool isAsked = false;
    bool isAnswered = false;
    // The launcher's side by hand: wait for an event, hand it to the link, ask once there is room.
    for (std::uint32_t turn = 0; turn < 200 && !exitStatus; ++turn)
    {
      simulation.RunFor(ONE_MILLISECOND);
      for (std::uint32_t taken = 0; taken < 64; ++taken)
      {
        const Platform::Event event = port.Wait(port.MonotonicNanoseconds());
        if (std::holds_alternative<Platform::TimedOut>(event))
        {
          break;
        }
        if (const auto* ended = std::get_if<Platform::ProcessEnded>(&event))
        {
          exitStatus = ended->exitStatus;
        }
        link.Handle(event);
      }
      if (!isAsked)
      {
        const auto stop = Encoding::WriteServiceCall(Encoding::StopService{});
        isAsked = stop && link.Calls().Call(*stop, 16, Ipc::NO_DEADLINE).has_value();
      }
      while (const auto event = link.Calls().NextEvent())
      {
        const auto* answered = std::get_if<Ipc::AnswerArrived>(&*event);
        isAnswered = isAnswered || (answered != nullptr && answered->record.empty());
      }
      link.SendWaiting();
    }
    Assert::IsTrue(isAnswered, L"StopService is answered with an empty record");
    Assert::IsTrue(exitStatus == static_cast<std::uint32_t>(RuntimeServiceCore::RuntimeExit::Stopped), L"and the process ends with zero");
  }

  TEST_METHOD(TheProgramRefusesAStartThatIsNotItsOwn)
  {
    SimulatedPlatform::SeededChoices choices(5);
    SimulatedPlatform::Simulation simulation(choices);
    const Platform::UdpAddress home = Platform::Ipv4Address({10, 0, 0, 1}, 0);
    const SimulatedPlatform::MachineNumber machine = simulation.AddMachine({&home, 1});
    simulation.AddProgram("RuntimeService",
                          [](Platform::Port& _port) { return std::make_unique<RuntimeServiceCore::RuntimeProgram>(_port); });
    const SimulatedPlatform::ProcessNumber process = simulation.Launch(machine, "RuntimeService", "not a start record");
    simulation.RunFor(100 * ONE_MILLISECOND);
    Assert::IsTrue(simulation.ExitStatus(process) == static_cast<std::uint32_t>(RuntimeServiceCore::RuntimeExit::BadStart),
                   L"bytes that are no ServiceStart end the process");
  }
};

} // namespace Neuron::RuntimeServiceCoreTests
