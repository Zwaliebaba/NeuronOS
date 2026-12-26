// Tests/LauncherCoreTests/SecurityKeyStartTests.cpp
//
// How the launcher starts the process that asks a security key (ADR-146): for the broker alone, one at a time, only
// while a screen runs, and not too often. The broker and that process are in the test's hands.
#include "pch.h"
#include "Encoding/LauncherRecords.h"
#include "Encoding/SecurityKeyRecords.h"
#include "Ipc/ChannelLink.h"
#include "LauncherCore/SecurityKeyLimit.h"
#include "Tests/LauncherCoreTests/SimulatedInstallation.h"

#include <cstddef>
#include <cstdint>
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

constexpr std::string_view PROGRAM = "SecurityKey";
constexpr std::uint64_t MINUTE = 60 * SECOND;
constexpr Ipc::Window WINDOW{.callCountMax = 4, .callBytesMax = 256, .answerBytesMax = 256};

/// An installation whose broker the test plays, as far as its channel to the launcher goes.
class HandBroker
{
public:
  explicit HandBroker(std::string_view _commandLine = COMMAND_LINE_WITH_SCREEN,
                      const LauncherCore::InstallationPlan& _plan = LauncherCore::NEURONCORE_PLAN)
    : installation(1, _plan)
  {
    Simulation().AddProgram("Broker", {});
    Simulation().AddProgram(PROGRAM, {});
    installation.Launch(_commandLine);
    Simulation().RunFor(100 * MILLISECOND);
    m_process = installation.The("Broker");
    m_port = &Simulation().PortOf(m_process);
    m_link = std::make_unique<Ipc::ChannelLink>(*m_port, m_port->StartupChannels().front(), WINDOW);
    Settle();
  }

  [[nodiscard]] SimulatedPlatform::Simulation& Simulation()
  {
    return installation.Simulation();
  }
  [[nodiscard]] ProcessNumber Process() const
  {
    return m_process;
  }

  /// Handles what arrives until nothing does for a while.
  void Settle()
  {
    m_link->SendWaiting();
    for (;;)
    {
      const Platform::Event event = m_port->Wait(m_port->MonotonicNanoseconds() + 10 * MILLISECOND);
      if (std::holds_alternative<Platform::TimedOut>(event))
      {
        return;
      }
      if (const auto* handed = std::get_if<Platform::ChannelHandedIn>(&event))
      {
        labels.push_back(handed->label);
        m_channels.push_back(handed->channel);
      }
      if (const auto* closed = std::get_if<Platform::ChannelClosed>(&event))
      {
        closedCount += std::ranges::count(m_channels, closed->channel);
      }
      m_link->Handle(event);
      while (const auto told = m_link->Calls().NextEvent())
      {
        if (const auto* answered = std::get_if<Ipc::AnswerArrived>(&*told))
        {
          const auto answer = Encoding::ReadLauncherAnswer(answered->record);
          Assert::IsTrue(answer.has_value());
          m_answers.push_back(*answer);
        }
      }
      m_link->SendWaiting();
    }
  }

  void Call(const Encoding::LauncherCall& _call)
  {
    Assert::IsTrue(m_link->Calls().Call(*Encoding::WriteLauncherCall(_call), Encoding::LAUNCHER_ANSWER_BYTES, Ipc::NO_DEADLINE).has_value(),
                   L"the launcher has no room for a call");
    Settle();
  }

  /// Asks for the process, and holds the answer to this one.
  void Ask(LauncherAnswer _expected)
  {
    const std::size_t before = m_answers.size();
    Call(Encoding::AskSecurityKeyProcess{++m_question});
    Assert::AreEqual(before + 1, m_answers.size(), L"the launcher did not answer once");
    Assert::AreEqual(static_cast<std::uint32_t>(_expected), static_cast<std::uint32_t>(m_answers.back()));
  }

  [[nodiscard]] std::size_t AskerCount()
  {
    return Simulation().Running(installation.Machine(), PROGRAM).size();
  }

  /// The process that asks ends with this status.
  void EndAsker(std::uint32_t _status = Encoding::STATUS_SECURITY_KEY_ANSWERED)
  {
    Simulation().Crash(installation.The(PROGRAM), _status);
    Settle();
  }

  SimulatedInstallation installation;
  std::vector<std::uint64_t> labels; // of the channels handed over
  std::ptrdiff_t closedCount = 0;    // of those channels

private:
  ProcessNumber m_process{};
  Platform::Port* m_port = nullptr;
  std::unique_ptr<Ipc::ChannelLink> m_link;
  std::vector<LauncherAnswer> m_answers;
  std::vector<Platform::ChannelId> m_channels;
  std::uint64_t m_question = 0;
};

} // namespace

TEST_CLASS(SecurityKeyStartTests)
{
public:
  TEST_METHOD(TheBrokerGetsAChannelToOneAtATime)
  {
    HandBroker broker;
    broker.Ask(LauncherAnswer::Done);
    Assert::IsTrue(broker.labels == std::vector<std::uint64_t>{1});
    Platform::Port& asker = broker.Simulation().PortOf(broker.installation.The(PROGRAM));
    Assert::AreEqual<std::size_t>(1, asker.StartupChannels().size());
    Assert::IsTrue(asker.StartupBytes().empty());

    broker.Ask(LauncherAnswer::TooMany);
    Assert::AreEqual<std::size_t>(1, broker.AskerCount());
    broker.EndAsker();
    Assert::AreEqual<std::ptrdiff_t>(1, broker.closedCount);
    broker.Ask(LauncherAnswer::Done);
    Assert::IsTrue(broker.labels == std::vector<std::uint64_t>{1, 3});
  }

  TEST_METHOD(WithoutAScreenNobodyIsAsked)
  {
    HandBroker broker(COMMAND_LINE);
    broker.Ask(LauncherAnswer::NoScreen);
    Assert::AreEqual<std::size_t>(0, broker.AskerCount());
  }

  TEST_METHOD(ItEndsWithTheScreen)
  {
    HandBroker broker;
    broker.Ask(LauncherAnswer::Done);
    broker.Simulation().Crash(broker.installation.The("Screen"));
    broker.Settle();
    Assert::AreEqual<std::size_t>(0, broker.AskerCount());
    Assert::AreEqual<std::ptrdiff_t>(1, broker.closedCount);
    // The question wasn't answered, so the next one waits, though the screen is there again.
    broker.Simulation().RunFor(SECOND);
    broker.Ask(LauncherAnswer::TooSoon);
    broker.Simulation().RunFor(5 * SECOND);
    broker.Ask(LauncherAnswer::Done);
  }

  TEST_METHOD(ItEndsWithTheBrokerAndWithTheInstallation)
  {
    HandBroker crashed;
    crashed.Ask(LauncherAnswer::Done);
    crashed.Simulation().Crash(crashed.Process());
    crashed.Simulation().RunFor(SECOND);
    Assert::AreEqual<std::size_t>(0, crashed.AskerCount());
    static_cast<void>(crashed.installation.The("Broker")); // everything is there again

    HandBroker stopped;
    stopped.Ask(LauncherAnswer::Done);
    stopped.Simulation().AskToStop(stopped.installation.The("Launcher"));
    stopped.Settle();
    Assert::AreEqual<std::size_t>(0, stopped.AskerCount());
  }

  TEST_METHOD(NoMoreThanSixInAMinute)
  {
    HandBroker broker;
    for (std::size_t start = 0; start < LauncherCore::SECURITY_KEY_STARTS_A_MINUTE; ++start)
    {
      broker.Ask(LauncherAnswer::Done);
      broker.EndAsker();
    }
    broker.Ask(LauncherAnswer::TooSoon);
    broker.Simulation().RunFor(MINUTE);
    broker.Ask(LauncherAnswer::Done);
  }

  TEST_METHOD(OneThatCanNotBeStartedCountsToo)
  {
    LauncherCore::InstallationPlan plan = LauncherCore::NEURONCORE_PLAN;
    plan.securityKeyProgram = "Missing";
    HandBroker broker(COMMAND_LINE_WITH_SCREEN, plan);
    for (std::size_t start = 0; start < LauncherCore::SECURITY_KEY_STARTS_A_MINUTE; ++start)
    {
      broker.Ask(LauncherAnswer::NotStarted);
    }
    broker.Ask(LauncherAnswer::TooSoon);
    Assert::AreEqual(LauncherCore::SECURITY_KEY_STARTS_A_MINUTE, broker.installation.CountOf("could not be started"));
  }

  TEST_METHOD(ABrokerThatAsksForAnInstanceIsEnded)
  {
    for (const Encoding::LauncherCall& call :
         {Encoding::LauncherCall{Encoding::LaunchInstance{1}}, {Encoding::EndInstance{1}}, {Encoding::LaunchIntake{1}}})
    {
      HandBroker broker;
      broker.Call(call);
      Assert::IsTrue(broker.Simulation().ExitStatus(broker.Process()).has_value());
      broker.installation.RequireLine("Launcher: the identity broker asked for something the launcher does not know, and is ended.");
    }
  }

  TEST_METHOD(OneThatCanNotStartLeavesNothing)
  {
    HandBroker broker;
    broker.Simulation().Crash(broker.installation.The("Screen"));
    // Its end is not heard of yet, or it is not there again: whichever it is, there is no window to ask at.
    broker.Call(Encoding::AskSecurityKeyProcess{100});
    Assert::AreEqual<std::size_t>(0, broker.AskerCount());
    broker.Simulation().RunFor(10 * SECOND);
    broker.Ask(LauncherAnswer::Done);
  }

  TEST_METHOD(TheLimitIsSixAMinuteAndFortyAnHour)
  {
    constexpr std::uint64_t HOUR = 60 * MINUTE;
    LauncherCore::SecurityKeyLimit limit;
    // One every twelve seconds is never more than five in a minute.
    std::uint64_t now = SECOND;
    for (std::size_t start = 0; start < LauncherCore::SECURITY_KEY_STARTS_AN_HOUR; ++start)
    {
      Assert::IsTrue(limit.MayStart(now));
      limit.OnStarted(now);
      limit.OnEnded(true, now);
      now += 12 * SECOND;
    }
    Assert::IsFalse(limit.MayStart(now));
    Assert::IsFalse(limit.MayStart(HOUR + SECOND - 1));
    Assert::IsTrue(limit.MayStart(HOUR + SECOND));
    limit.OnStarted(HOUR + SECOND);
    Assert::IsFalse(limit.MayStart(HOUR + 13 * SECOND - 1));
    Assert::IsTrue(limit.MayStart(HOUR + 13 * SECOND));
  }

  TEST_METHOD(TheWaitDoublesUpToFiveMinutesUntilAKeyAnswers)
  {
    LauncherCore::SecurityKeyLimit limit;
    std::uint64_t now = 0;
    for (const std::uint64_t seconds : {5, 10, 20, 40, 80, 160, 300, 300})
    {
      limit.OnStarted(now);
      limit.OnEnded(false, now);
      Assert::IsFalse(limit.MayStart(now + seconds * SECOND - 1));
      now += seconds * SECOND;
      Assert::IsTrue(limit.MayStart(now));
    }
    limit.OnEnded(true, now);
    Assert::IsTrue(limit.MayStart(now));
    limit.OnEnded(false, now);
    Assert::IsFalse(limit.MayStart(now + 5 * SECOND - 1));
    Assert::IsTrue(limit.MayStart(now + 5 * SECOND));
  }
};

} // namespace Neuron::LauncherCoreTests
