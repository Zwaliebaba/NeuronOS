// Tests/LauncherCoreTests/RuntimeCallTests.cpp
//
// What the runtime asks of the launcher, from a runtime that the test drives by hand, so that it can also ask what no
// runtime should: it is the one process whose bytes the unconfined launcher reads (Design/Platform.md, "Confinement").
#include "pch.h"
#include "Encoding/LauncherRecords.h"
#include "Ipc/ChannelLink.h"
#include "Tests/LauncherCoreTests/SimulatedInstallation.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <string_view>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::LauncherCoreTests
{
namespace
{

using Encoding::LauncherAnswer;

constexpr Ipc::Window REPORTS{.callCountMax = 4, .callBytesMax = 256, .answerBytesMax = 256};

/// A runtime's side of its channel to the launcher, in the test's hands.
class HandRuntime
{
public:
  explicit HandRuntime(SimulatedInstallation& _installation, const Ipc::Window& _window = REPORTS,
                       std::string_view _commandLine = COMMAND_LINE)
    : m_installation(_installation)
  {
    m_installation.Simulation().AddProgram("RuntimeService", {});
    if (!_commandLine.empty()) // else it is there already
    {
      m_installation.Launch(_commandLine);
    }
    Assert::IsTrue(m_installation.Simulation().RunUntil(
      [this] { return !m_installation.Simulation().Running(m_installation.Machine(), "RuntimeService").empty(); }, SECOND));
    m_process = m_installation.The("RuntimeService");
    m_port = &m_installation.Simulation().PortOf(m_process);
    m_link = std::make_unique<Ipc::ChannelLink>(*m_port, m_port->StartupChannels().front(), _window);
  }

  [[nodiscard]] ProcessNumber Process() const
  {
    return m_process;
  }
  [[nodiscard]] Ipc::Connection& Calls()
  {
    return m_link->Calls();
  }

  /// Handles what arrives until nothing does for a while.
  void Settle()
  {
    m_link->SendWaiting();
    for (;;)
    {
      const Platform::Event event = m_port->Wait(m_port->MonotonicNanoseconds() + 100 * MILLISECOND);
      if (std::holds_alternative<Platform::TimedOut>(event))
      {
        return;
      }
      if (const auto* handed = std::get_if<Platform::ChannelHandedIn>(&event))
      {
        m_handed[handed->label] = handed->channel;
      }
      m_link->Handle(event);
      while (auto told = m_link->Calls().NextEvent())
      {
        Take(*told);
      }
      m_link->SendWaiting();
    }
  }

  /// Asks, and gives the answer.
  LauncherAnswer Ask(const Encoding::LauncherCall& _call)
  {
    Settle();
    const auto called = Calls().Call(*Encoding::WriteLauncherCall(_call), Encoding::LAUNCHER_ANSWER_BYTES, Ipc::NO_DEADLINE);
    Assert::IsTrue(called.has_value(), L"the launcher has no room for a call");
    const std::size_t before = m_answers.size();
    Settle();
    Assert::AreEqual(before + 1, m_answers.size(), L"the launcher did not answer once");
    return m_answers.back();
  }

  [[nodiscard]] const std::map<std::uint64_t, Platform::ChannelId>& Handed() const
  {
    return m_handed;
  }
  [[nodiscard]] const std::vector<Encoding::InstanceProcessEnded>& Ended() const
  {
    return m_ended;
  }
  /// Whether reports are answered as they come.
  bool answersReports = true;
  std::deque<Ipc::IncomingCallId> unanswered;

private:
  void Take(const Ipc::CallEvent& _event)
  {
    if (const auto* answered = std::get_if<Ipc::AnswerArrived>(&_event))
    {
      const auto answer = Encoding::ReadLauncherAnswer(answered->record);
      Assert::IsTrue(answer.has_value());
      m_answers.push_back(*answer);
    }
    else if (const auto* arrived = std::get_if<Ipc::CallArrived>(&_event))
    {
      const auto call = Encoding::ReadServiceCall(arrived->record);
      Assert::IsTrue(call.has_value());
      if (const auto* ended = std::get_if<Encoding::InstanceProcessEnded>(&*call))
      {
        m_ended.push_back(*ended);
      }
      if (answersReports)
      {
        Assert::IsTrue(m_link->Calls().Answer(arrived->call, {}).has_value());
      }
      else
      {
        unanswered.push_back(arrived->call);
      }
    }
  }

  SimulatedInstallation& m_installation;
  ProcessNumber m_process{};
  Platform::Port* m_port = nullptr;
  std::unique_ptr<Ipc::ChannelLink> m_link;
  std::vector<LauncherAnswer> m_answers;
  std::map<std::uint64_t, Platform::ChannelId> m_handed;
  std::vector<Encoding::InstanceProcessEnded> m_ended;
};

[[nodiscard]] std::size_t InstanceCount(SimulatedInstallation& _installation)
{
  return _installation.Simulation().Running(_installation.Machine(), "Instance").size();
}

/// A program of the same account that is no part of the installation.
[[nodiscard]] Platform::Port& Outside(SimulatedInstallation& _installation)
{
  _installation.Simulation().AddProgram("Outside", {});
  Platform::Port& port = _installation.Simulation().PortOf(_installation.Simulation().Launch(_installation.Machine(), "Outside", ""));
  constexpr std::string_view HOME = "home";
  Assert::IsTrue(port.OpenInstallation({reinterpret_cast<const std::uint8_t*>(HOME.data()), HOME.size()}).has_value());
  return port;
}

void RequireAnswer(LauncherAnswer _expected, LauncherAnswer _actual)
{
  Assert::AreEqual(static_cast<std::uint32_t>(_expected), static_cast<std::uint32_t>(_actual));
}

} // namespace

TEST_CLASS(RuntimeCallTests)
{
public:
  TEST_METHOD(AnInstanceIsStartedUnderItsNumberAndItsEndIsReportedOnce)
  {
    SimulatedInstallation installation;
    HandRuntime runtime(installation);
    RequireAnswer(LauncherAnswer::Done, runtime.Ask(Encoding::LaunchInstance{41}));
    RequireAnswer(LauncherAnswer::Done, runtime.Ask(Encoding::LaunchInstance{42}));
    Assert::IsTrue(runtime.Handed().contains(41) && runtime.Handed().contains(42) && runtime.Handed().size() == 2);
    RequireAnswer(LauncherAnswer::NumberInUse, runtime.Ask(Encoding::LaunchInstance{42}));
    Assert::AreEqual<std::size_t>(2, InstanceCount(installation));

    installation.Simulation().Crash(installation.Simulation().Running(installation.Machine(), "Instance").front(), 0xC000'0005u);
    runtime.Settle();
    Assert::IsTrue(runtime.Ended() == std::vector{Encoding::InstanceProcessEnded{.instance = 41, .exitStatus = 0xC000'0005u}});

    RequireAnswer(LauncherAnswer::Done, runtime.Ask(Encoding::EndInstance{42}));
    Assert::AreEqual<std::size_t>(2, runtime.Ended().size());
    Assert::AreEqual<std::uint64_t>(42, runtime.Ended().back().instance);
    RequireAnswer(LauncherAnswer::NoSuchInstance, runtime.Ask(Encoding::EndInstance{42}));
    // A number that has been reported is free.
    RequireAnswer(LauncherAnswer::Done, runtime.Ask(Encoding::LaunchInstance{42}));
  }

  TEST_METHOD(NoMoreInstancesRunThanTheLauncherStarts)
  {
    SimulatedInstallation installation;
    HandRuntime runtime(installation);
    for (std::uint64_t number = 1; number <= LauncherCore::INSTANCE_COUNT_MAX; ++number)
    {
      RequireAnswer(LauncherAnswer::Done, runtime.Ask(Encoding::LaunchInstance{number}));
    }
    RequireAnswer(LauncherAnswer::TooMany, runtime.Ask(Encoding::LaunchInstance{1000}));
    Assert::AreEqual(LauncherCore::INSTANCE_COUNT_MAX, InstanceCount(installation));
    RequireAnswer(LauncherAnswer::Done, runtime.Ask(Encoding::EndInstance{1}));
    RequireAnswer(LauncherAnswer::Done, runtime.Ask(Encoding::LaunchInstance{1000}));
  }

  /// The port refuses a place that is taken, so a launcher that gave one twice would fail to start the instance.
  TEST_METHOD(EachInstanceHasAPlaceOfItsOwnAndTheLowestIsGivenAgain)
  {
    SimulatedInstallation installation;
    HandRuntime runtime(installation);
    const auto places = [&installation]
    {
      std::vector<std::uint32_t> found;
      for (const auto process : installation.Simulation().Running(installation.Machine(), "Instance"))
      {
        found.push_back(installation.Simulation().PlaceOf(process));
      }
      return found;
    };
    for (const std::uint64_t number : {1, 2, 3})
    {
      RequireAnswer(LauncherAnswer::Done, runtime.Ask(Encoding::LaunchInstance{number}));
    }
    Assert::IsTrue(places() == std::vector<std::uint32_t>{1, 2, 3});
    RequireAnswer(LauncherAnswer::Done, runtime.Ask(Encoding::EndInstance{2}));
    RequireAnswer(LauncherAnswer::Done, runtime.Ask(Encoding::LaunchInstance{4}));
    RequireAnswer(LauncherAnswer::Done, runtime.Ask(Encoding::LaunchInstance{5}));
    Assert::IsTrue(places() == std::vector<std::uint32_t>{1, 3, 2, 4});
  }

  /// The door is Intake's, which is handed it first and the runtime's channel second, and is granted nothing.
  TEST_METHOD(TheDoorIsOpenedForIntakeAndNotAgainAtOnce)
  {
    SimulatedInstallation installation;
    HandRuntime runtime(installation, REPORTS, COMMAND_LINE_WITH_SCREEN);
    RequireAnswer(LauncherAnswer::Done, runtime.Ask(Encoding::LaunchInstance{1}));
    RequireAnswer(LauncherAnswer::Done, runtime.Ask(Encoding::LaunchIntake{7}));
    RequireAnswer(LauncherAnswer::NumberInUse, runtime.Ask(Encoding::LaunchInstance{7}));
    RequireAnswer(LauncherAnswer::TooSoon, runtime.Ask(Encoding::LaunchIntake{8}));
    // It is in no instance's place, and takes none from them.
    RequireAnswer(LauncherAnswer::Done, runtime.Ask(Encoding::LaunchInstance{2}));
    const ProcessNumber intake = installation.The("Intake");
    Assert::AreEqual<std::uint32_t>(0, installation.Simulation().PlaceOf(intake));

    Platform::Port& inside = installation.Simulation().PortOf(intake);
    Assert::AreEqual<std::size_t>(2, inside.StartupChannels().size());
    Assert::IsTrue(inside.StartupBytes().empty());
    Platform::Port& outside = Outside(installation);
    const auto entered = outside.EnterDoor();
    Assert::IsTrue(entered.has_value() && outside.Send(*entered, std::array<std::uint8_t, 1>{5}).has_value());
    const Platform::Event arrived = inside.Wait(inside.MonotonicNanoseconds() + SECOND);
    const auto* const message = std::get_if<Platform::MessageArrived>(&arrived);
    Assert::IsTrue(message != nullptr && message->channel == inside.StartupChannels()[0]);

    RequireAnswer(LauncherAnswer::Done, runtime.Ask(Encoding::EndInstance{7}));
    Assert::IsTrue(runtime.Ended().size() == 1 && runtime.Ended().back().instance == 7);
    // From its end, not from its start.
    RequireAnswer(LauncherAnswer::TooSoon, runtime.Ask(Encoding::LaunchIntake{8}));
    installation.Simulation().RunFor(LauncherCore::BETWEEN_DOORS_NANOSECONDS - SECOND);
    RequireAnswer(LauncherAnswer::TooSoon, runtime.Ask(Encoding::LaunchIntake{8}));
    installation.Simulation().RunFor(SECOND);
    // Whoever came through the door before keeps its name for as long as they keep their end.
    RequireAnswer(LauncherAnswer::NameTaken, runtime.Ask(Encoding::LaunchIntake{8}));
    outside.CloseChannel(*entered);
    RequireAnswer(LauncherAnswer::Done, runtime.Ask(Encoding::LaunchIntake{8}));
  }

  TEST_METHOD(WhereNobodySitsThereIsNoDoor)
  {
    SimulatedInstallation installation;
    HandRuntime runtime(installation);
    RequireAnswer(LauncherAnswer::NoDoor, runtime.Ask(Encoding::LaunchIntake{1}));
    Assert::IsFalse(Outside(installation).EnterDoor().has_value());
  }

  TEST_METHOD(ADoorThatAnotherProgramMadeFirstIsNotOpened)
  {
    SimulatedInstallation installation;
    HandRuntime runtime(installation, REPORTS, COMMAND_LINE_WITH_SCREEN);
    Platform::Port& other = Outside(installation);
    const auto taken = other.OpenDoor();
    Assert::IsTrue(taken.has_value());
    RequireAnswer(LauncherAnswer::NameTaken, runtime.Ask(Encoding::LaunchIntake{1}));
    Assert::AreEqual<std::size_t>(0, installation.Simulation().Running(installation.Machine(), "Intake").size());
    other.CloseChannel(*taken);
    RequireAnswer(LauncherAnswer::Done, runtime.Ask(Encoding::LaunchIntake{1}));
  }

  /// One that somebody has taken over does not keep the door for longer than it may, whatever the runtime does.
  TEST_METHOD(AnIntakeThatStaysIsEnded)
  {
    SimulatedInstallation installation;
    HandRuntime runtime(installation, REPORTS, COMMAND_LINE_WITH_SCREEN);
    RequireAnswer(LauncherAnswer::Done, runtime.Ask(Encoding::LaunchIntake{1}));
    installation.Simulation().RunFor(LauncherCore::INTAKE_NANOSECONDS - 5 * SECOND);
    static_cast<void>(installation.The("Intake"));
    installation.Simulation().RunFor(6 * SECOND);
    Assert::AreEqual<std::size_t>(0, installation.Simulation().Running(installation.Machine(), "Intake").size());
    runtime.Settle();
    Assert::AreEqual<std::size_t>(1, runtime.Ended().size());
  }

  /// The ten seconds are the launcher's, so a new runtime has to wait them out too.
  TEST_METHOD(ANewRuntimeGetsNoDoorAnySooner)
  {
    SimulatedInstallation installation;
    HandRuntime runtime(installation, REPORTS, COMMAND_LINE_WITH_SCREEN);
    RequireAnswer(LauncherAnswer::Done, runtime.Ask(Encoding::LaunchIntake{1}));
    installation.Simulation().Crash(runtime.Process());
    installation.Simulation().RunFor(500 * MILLISECOND);
    HandRuntime next(installation, REPORTS, {});
    RequireAnswer(LauncherAnswer::TooSoon, next.Ask(Encoding::LaunchIntake{1}));
    installation.Simulation().RunFor(LauncherCore::BETWEEN_DOORS_NANOSECONDS);
    RequireAnswer(LauncherAnswer::Done, next.Ask(Encoding::LaunchIntake{1}));
  }

  TEST_METHOD(ReportsWaitForARuntimeThatIsBehindAndNoneIsLost)
  {
    SimulatedInstallation installation;
    HandRuntime runtime(installation);
    constexpr std::uint64_t COUNT = 10;
    for (std::uint64_t number = 1; number <= COUNT; ++number)
    {
      RequireAnswer(LauncherAnswer::Done, runtime.Ask(Encoding::LaunchInstance{number}));
    }
    runtime.answersReports = false;
    for (std::uint64_t number = 1; number <= COUNT; ++number)
    {
      RequireAnswer(LauncherAnswer::Done, runtime.Ask(Encoding::EndInstance{number}));
    }
    Assert::AreEqual<std::size_t>(REPORTS.callCountMax, runtime.Ended().size());
    // One whose report is still waiting keeps its number.
    RequireAnswer(LauncherAnswer::NumberInUse, runtime.Ask(Encoding::LaunchInstance{COUNT}));
    runtime.answersReports = true;
    for (const Ipc::IncomingCallId call : runtime.unanswered)
    {
      Assert::IsTrue(runtime.Calls().Answer(call, {}).has_value());
    }
    runtime.Settle();
    Assert::AreEqual<std::size_t>(COUNT, runtime.Ended().size());
  }

  TEST_METHOD(NoInstanceIsStartedWhileTheInstallationStops)
  {
    SimulatedInstallation installation;
    HandRuntime runtime(installation);
    RequireAnswer(LauncherAnswer::Done, runtime.Ask(Encoding::LaunchInstance{1}));
    runtime.answersReports = false; // nor the call to stop
    installation.Simulation().AskToStop(installation.The("Launcher"));
    RequireAnswer(LauncherAnswer::NotStarted, runtime.Ask(Encoding::LaunchInstance{2}));
    RequireAnswer(LauncherAnswer::Done, runtime.Ask(Encoding::EndInstance{1}));
  }

  TEST_METHOD(ARuntimeThatAsksForSomethingElseIsEnded)
  {
    const std::vector<std::vector<std::uint8_t>> records{
      {},
      {1, 0, 1},
      {2, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0},    // another version
      {1, 0, 4, 1, 0, 0, 0, 0, 0, 0, 0},    // what only the broker may ask
      {1, 0, 5, 1, 0, 0, 0, 0, 0, 0, 0},    // a fifth thing to ask
      {1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0},    // no number
      {1, 0, 1, 5, 0, 0, 0, 0, 0, 0, 0x80}, // the label of a service's channel
    };
    for (const std::vector<std::uint8_t>& record : records)
    {
      SimulatedInstallation installation;
      HandRuntime runtime(installation);
      runtime.Settle();
      Assert::IsTrue(runtime.Calls().Call(record, Encoding::LAUNCHER_ANSWER_BYTES, Ipc::NO_DEADLINE).has_value());
      runtime.Settle();
      Assert::IsTrue(installation.Simulation().ExitStatus(runtime.Process()).has_value());
      Assert::AreEqual<std::size_t>(0, InstanceCount(installation));
      installation.RequireLine("Launcher: the runtime asked for something the launcher does not know, and is ended.");
    }
  }

  TEST_METHOD(ARuntimeThatLeavesNoRoomForTheAnswerOrTakesNoReportsIsEnded)
  {
    SimulatedInstallation cramped;
    HandRuntime first(cramped);
    first.Settle();
    Assert::IsTrue(first.Calls().Call(*Encoding::WriteLauncherCall(Encoding::EndInstance{1}), 0, Ipc::NO_DEADLINE).has_value());
    first.Settle();
    Assert::IsTrue(cramped.Simulation().ExitStatus(first.Process()).has_value());

    SimulatedInstallation deaf;
    HandRuntime second(deaf, Ipc::Window{});
    RequireAnswer(LauncherAnswer::Done, second.Ask(Encoding::LaunchInstance{1}));
    deaf.Simulation().Crash(deaf.The("Instance"));
    second.Settle();
    Assert::IsTrue(deaf.Simulation().ExitStatus(second.Process()).has_value());
  }

  TEST_METHOD(WhatIsNoFrameEndsTheRuntimeToo)
  {
    SimulatedInstallation installation;
    installation.Simulation().AddProgram("RuntimeService", {});
    installation.Launch();
    installation.Simulation().RunFor(100 * MILLISECOND);
    const ProcessNumber runtime = installation.The("RuntimeService");
    Platform::Port& port = installation.Simulation().PortOf(runtime);
    const std::vector<std::uint8_t> nonsense(100, std::uint8_t{0xA5});
    Assert::IsTrue(port.Send(port.StartupChannels().front(), nonsense).has_value());
    installation.Simulation().RunFor(50 * MILLISECOND);
    Assert::IsTrue(installation.Simulation().ExitStatus(runtime).has_value());
    installation.RequireLine("Launcher: the runtime broke the rules of its channel to the launcher, and is ended.");
  }

  TEST_METHOD(NoOtherServiceCanCallTheLauncher)
  {
    SimulatedInstallation installation;
    installation.Simulation().AddProgram("Gate", {});
    installation.Launch();
    installation.Simulation().RunFor(100 * MILLISECOND);
    const ProcessNumber gate = installation.The("Gate");
    Platform::Port& port = installation.Simulation().PortOf(gate);
    Ipc::ChannelLink link(port, port.StartupChannels().front(), REPORTS);
    link.SendWaiting();
    link.Handle(port.Wait(port.MonotonicNanoseconds() + SECOND));
    const auto refused =
      link.Calls().Call(*Encoding::WriteLauncherCall(Encoding::LaunchInstance{1}), Encoding::LAUNCHER_ANSWER_BYTES, Ipc::NO_DEADLINE);
    Assert::IsTrue(!refused && refused.error() == Ipc::CallFault::TooLarge);
    // And one that does not keep to its window is ended.
    std::vector<std::uint8_t> frame;
    const auto record = *Encoding::WriteLauncherCall(Encoding::LaunchInstance{1});
    Ipc::WriteFrame(Ipc::CallFirstFrame{.callNumber = 1,
                                        .remainingNanoseconds = Ipc::NO_DEADLINE,
                                        .recordBytes = Encoding::LAUNCHER_CALL_BYTES,
                                        .answerBytesMax = Encoding::LAUNCHER_ANSWER_BYTES,
                                        .piece = record},
                    frame);
    Assert::IsTrue(port.Send(port.StartupChannels().front(), frame).has_value());
    installation.Simulation().RunFor(50 * MILLISECOND);
    Assert::IsTrue(installation.Simulation().ExitStatus(gate).has_value());
    Assert::AreEqual<std::size_t>(0, installation.CountOf("Instance: started with") -
                                       installation.CountOf("RuntimeService: answered by Instance"));
  }

  TEST_METHOD(ANewRuntimeStartsWithNoInstancesAndItsNumbersFree)
  {
    SimulatedInstallation installation;
    installation.LaunchAndSettle();
    // The stand-in starts instance 1 each time it is started, and says when it is told that one ended.
    for (int end = 0; end < 5; ++end)
    {
      const ProcessNumber old = installation.The("Instance");
      installation.Simulation().Crash(installation.The("RuntimeService"));
      installation.Simulation().RunFor(10 * SECOND);
      Assert::IsTrue(old != installation.The("Instance"));
    }
    installation.RequireLine("RuntimeService: answered by Instance", 6);
    Assert::AreEqual<std::size_t>(0, installation.CountOf("RuntimeService: instance"));
  }
};

} // namespace Neuron::LauncherCoreTests
