// Tests/BrokerCoreTests/SecurityKeyAskerTests.cpp
//
// How the broker puts a question to a security key (ADR-146). The test plays the launcher, and the process that would show
// Windows's window. Time is simulated.
#include "pch.h"
#include "BrokerCore/Neighbor.h"
#include "BrokerCore/SecurityKeyAsker.h"
#include "Encoding/LauncherRecords.h"
#include "Ipc/ChannelLink.h"
#include "Platform/Program.h"
#include "Tests/BrokerCoreTests/SecurityKeySays.h"
#include "Tools/SimulatedPlatform/Simulation.h"

#include <algorithm>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using BrokerCore::SecurityKeyFault;
using Encoding::LauncherAnswer;

constexpr std::uint64_t SECOND = 1'000'000'000;
constexpr std::uint64_t STEP = SECOND / 100;
constexpr Ipc::Window WINDOW{.callCountMax = 4, .callBytesMax = 256, .answerBytesMax = 256};
const Platform::UdpAddress ADDRESS = Platform::Ipv4Address({10, 0, 0, 1}, 0);

/// What the asked process is to the test: the far end of its channel, and what came there.
struct Process
{
  std::uint64_t number = 0;
  Platform::ChannelId channel{};
  std::vector<SaidBytes> messages;
  bool isClosed = false;
};

/// A launcher and a broker, of which only the part that asks is there.
class Scene
{
public:
  Scene()
    : m_choices(1),
      m_simulation(m_choices, {})
  {
    m_simulation.AddProgram("ByHand", {});
    const auto machine = m_simulation.AddMachine({&ADDRESS, 1});
    m_simulation.AddInstallation(machine, "home");
    m_launcherPort = &m_simulation.PortOf(m_simulation.Launch(machine, "ByHand", {}));
    const std::array<std::uint8_t, 4> name{'h', 'o', 'm', 'e'};
    Assert::IsTrue(m_launcherPort->OpenInstallation(name).has_value());
    const auto pair = *m_launcherPort->CreateChannelPair();
    const auto started = m_launcherPort->StartProcess({"ByHand", {&pair.second, 1}, {}, {.receivesChannels = true}});
    Assert::IsTrue(started.has_value());
    m_broker = *started;
    m_brokerPort = &m_simulation.PortOf(m_simulation.Running(machine, "ByHand").back());
    m_link = std::make_unique<Ipc::ChannelLink>(*m_launcherPort, pair.first, WINDOW);
    m_launcher = std::make_unique<BrokerCore::Neighbor>(*m_brokerPort, m_brokerPort->StartupChannels()[0], WINDOW);
    asker = std::make_unique<BrokerCore::SecurityKeyAsker>(*m_brokerPort, *m_launcher);
  }

  /// What the launcher answers next, in turn. Done when nothing is left here.
  std::deque<LauncherAnswer> answers;
  bool isLauncherSilent = false;
  /// Keeps the channel of a process that was started, until HandOver.
  bool isHandingLater = false;
  std::unique_ptr<BrokerCore::SecurityKeyAsker> asker;
  std::vector<std::uint64_t> asked;
  std::vector<Process> processes;
  std::vector<BrokerCore::SecurityKeyResult> results;

  [[nodiscard]] bool Ask(BrokerCore::SecurityKeyQuestion&& _question)
  {
    return asker->Ask(std::move(_question), [this](BrokerCore::SecurityKeyResult&& _result) { results.push_back(std::move(_result)); });
  }

  void RunFor(std::uint64_t _nanoseconds)
  {
    const std::uint64_t end = Now() + _nanoseconds;
    while (Now() < end)
    {
      BrokerStep();
      LauncherStep();
    }
  }

  void HandOver()
  {
    // An end can be handed on only before anything is waited for, so it is made here.
    for (const std::uint64_t number : std::exchange(m_kept, {}))
    {
      const auto pair = *m_launcherPort->CreateChannelPair();
      processes.push_back({.number = number, .channel = pair.first, .messages = {}});
      Assert::IsTrue(m_launcherPort->HandChannel(pair.second, m_broker, number).has_value());
    }
  }

  void Say(const Process& _process, const SaidBytes& _message)
  {
    Assert::IsTrue(m_launcherPort->Send(_process.channel, _message).has_value());
  }

  void EndProcess(const Process& _process)
  {
    m_launcherPort->CloseChannel(_process.channel);
  }

  [[nodiscard]] std::uint64_t Now() const
  {
    return m_brokerPort->MonotonicNanoseconds();
  }

  [[nodiscard]] Platform::ProcessId Broker() const
  {
    return m_broker;
  }

  [[nodiscard]] Platform::Port& LauncherPort()
  {
    return *m_launcherPort;
  }

  int strangers = 0;

private:
  void BrokerStep()
  {
    m_launcher->Send(Now());
    const Platform::Event event = m_brokerPort->Wait(Now() + STEP);
    if (const auto* handed = std::get_if<Platform::ChannelHandedIn>(&event); handed != nullptr && !asker->TakeChannel(*handed))
    {
      ++strangers;
    }
    m_launcher->Handle(event);
    Assert::IsFalse(m_launcher->NextCall().has_value());
    asker->Handle(event);
    asker->Turn();
  }

  void LauncherStep()
  {
    const Platform::Event event = m_launcherPort->Wait(m_launcherPort->MonotonicNanoseconds());
    std::ignore = m_link->Handle(event);
    for (Process& process : processes)
    {
      if (const auto* message = std::get_if<Platform::MessageArrived>(&event); message != nullptr && message->channel == process.channel)
      {
        process.messages.emplace_back(message->bytes.begin(), message->bytes.end());
      }
      const auto* closed = std::get_if<Platform::ChannelClosed>(&event);
      process.isClosed = process.isClosed || (closed != nullptr && closed->channel == process.channel);
    }
    while (const auto next = m_link->Calls().NextEvent())
    {
      if (const auto* call = std::get_if<Ipc::CallArrived>(&*next))
      {
        TakeCall(*call);
      }
    }
    m_link->SendWaiting();
  }

  void TakeCall(const Ipc::CallArrived& _call)
  {
    const auto record = Encoding::ReadLauncherCall(_call.record);
    Assert::IsTrue(record.has_value());
    const auto* ask = std::get_if<Encoding::AskSecurityKeyProcess>(&*record);
    Assert::IsNotNull(ask);
    asked.push_back(ask->question);
    if (isLauncherSilent)
    {
      return;
    }
    LauncherAnswer answer = LauncherAnswer::Done;
    if (!answers.empty())
    {
      answer = answers.front();
      answers.pop_front();
    }
    if (answer == LauncherAnswer::Done)
    {
      m_kept.push_back(ask->question);
      if (!isHandingLater)
      {
        HandOver();
      }
    }
    Assert::IsTrue(m_link->Calls().Answer(_call.call, *Encoding::WriteLauncherAnswer(answer)).has_value());
  }

  SimulatedPlatform::SeededChoices m_choices;
  SimulatedPlatform::Simulation m_simulation;
  Platform::Port* m_launcherPort = nullptr;
  Platform::Port* m_brokerPort = nullptr;
  Platform::ProcessId m_broker{};
  std::unique_ptr<Ipc::ChannelLink> m_link;
  std::unique_ptr<BrokerCore::Neighbor> m_launcher;
  std::vector<std::uint64_t> m_kept;
};

[[nodiscard]] bool EndedWith(const Scene& _scene, std::size_t _index, SecurityKeyFault _fault)
{
  return _scene.results.size() == _index + 1 && !_scene.results[_index] && _scene.results[_index].error() == _fault;
}

} // namespace

TEST_CLASS(SecurityKeyAskerTests)
{
public:
  TEST_METHOD(AQuestionGoesToAProcessOfItsOwnAndItsAnswerComesBack)
  {
    Scene scene;
    Assert::IsTrue(scene.Ask(SigningQuestion()));
    Assert::IsFalse(scene.Ask(SecretQuestion()));
    scene.RunFor(SECOND);
    Assert::AreEqual<std::size_t>(1, scene.processes.size());
    Assert::AreEqual<std::size_t>(1, scene.processes[0].messages.size());
    std::array<std::uint8_t, Encoding::SECURITY_KEY_ASK_BYTES> wanted{};
    Assert::IsTrue(BrokerCore::WriteAsk(SigningQuestion(), wanted));
    Assert::IsTrue(std::ranges::equal(scene.processes[0].messages[0], wanted));
    Assert::IsTrue(scene.results.empty());

    scene.Say(scene.processes[0], SignedSaid().Message());
    scene.RunFor(SECOND);
    Assert::AreEqual<std::size_t>(1, scene.results.size());
    Assert::IsTrue(scene.results[0] && std::holds_alternative<BrokerCore::SignedBySecurityKey>(*scene.results[0]));
    Assert::IsTrue(scene.processes[0].isClosed);
    Assert::IsFalse(scene.asker->IsAsking());
    Assert::AreEqual(Platform::WAIT_FOREVER, scene.asker->NextWakeNanoseconds());

    Assert::IsTrue(scene.Ask(SecretQuestion()));
    scene.RunFor(SECOND);
    Assert::AreEqual<std::size_t>(2, scene.processes.size());
    Assert::IsTrue(scene.processes[0].number != scene.processes[1].number);
  }

  TEST_METHOD(OneAnswerIsTakenAndNoMore)
  {
    Scene scene;
    Assert::IsTrue(scene.Ask(SigningQuestion()));
    scene.RunFor(SECOND);
    scene.Say(scene.processes[0], OutcomeMessage(Encoding::SecurityKeyOutcome::Refused));
    scene.Say(scene.processes[0], SignedSaid().Message());
    scene.RunFor(SECOND);
    Assert::IsTrue(EndedWith(scene, 0, SecurityKeyFault::Refused));
  }

  TEST_METHOD(ALauncherThatSaysNotYetIsAskedAgainForAWhile)
  {
    Scene scene;
    scene.answers = {LauncherAnswer::TooMany, LauncherAnswer::TooSoon, LauncherAnswer::TooSoon};
    Assert::IsTrue(scene.Ask(SigningQuestion()));
    scene.RunFor(2 * SECOND);
    Assert::AreEqual<std::size_t>(4, scene.asked.size());
    Assert::IsTrue(std::ranges::adjacent_find(scene.asked) == scene.asked.end());
    Assert::AreEqual<std::size_t>(1, scene.processes.size());
    Assert::AreEqual<std::size_t>(1, scene.processes[0].messages.size());
    Assert::IsTrue(scene.results.empty());

    Scene never;
    never.answers.assign(1'000, LauncherAnswer::TooSoon);
    Assert::IsTrue(never.Ask(SigningQuestion()));
    never.RunFor(BrokerCore::SECURITY_KEY_PATIENCE_NANOSECONDS - SECOND);
    Assert::IsTrue(never.results.empty());
    never.RunFor(2 * SECOND);
    Assert::IsTrue(EndedWith(never, 0, SecurityKeyFault::TooSoon));
    Assert::IsTrue(never.asked.size() <= 49);
  }

  TEST_METHOD(WhatTheLauncherDoesNotStartIsSaidAtOnce)
  {
    Scene scene;
    scene.answers = {LauncherAnswer::NoScreen, LauncherAnswer::NotStarted};
    Assert::IsTrue(scene.Ask(SigningQuestion()));
    scene.RunFor(SECOND);
    Assert::IsTrue(EndedWith(scene, 0, SecurityKeyFault::NoScreen));
    Assert::IsTrue(scene.Ask(SigningQuestion()));
    scene.RunFor(SECOND);
    Assert::IsTrue(EndedWith(scene, 1, SecurityKeyFault::NotAsked));

    Scene silent;
    silent.isLauncherSilent = true;
    Assert::IsTrue(silent.Ask(SigningQuestion()));
    silent.RunFor(6 * SECOND);
    Assert::IsTrue(EndedWith(silent, 0, SecurityKeyFault::NotAsked));
  }

  TEST_METHOD(AnEndedProcessAnswersNothing)
  {
    Scene scene;
    Assert::IsTrue(scene.Ask(SigningQuestion()));
    scene.RunFor(SECOND);
    scene.EndProcess(scene.processes[0]);
    scene.RunFor(SECOND);
    Assert::IsTrue(EndedWith(scene, 0, SecurityKeyFault::NotAsked));
  }

  TEST_METHOD(NobodyIsWaitedForLongerThanTwoMinutesAndABit)
  {
    Scene scene;
    Assert::IsTrue(scene.Ask(SigningQuestion()));
    scene.RunFor(BrokerCore::SECURITY_KEY_ANSWER_NANOSECONDS - SECOND);
    Assert::IsTrue(scene.results.empty());
    scene.RunFor(2 * SECOND);
    Assert::IsTrue(EndedWith(scene, 0, SecurityKeyFault::GivenUp));
    Assert::IsTrue(scene.processes[0].isClosed);
  }

  /// What the launcher's "not yet" took is not taken from the person.
  TEST_METHOD(TheTwoMinutesBeginWithTheProcess)
  {
    Scene scene;
    scene.answers.assign(30, LauncherAnswer::TooSoon);
    Assert::IsTrue(scene.Ask(SigningQuestion()));
    scene.RunFor(10 * SECOND);
    Assert::AreEqual<std::size_t>(1, scene.processes.size());
    scene.RunFor(BrokerCore::SECURITY_KEY_ANSWER_NANOSECONDS - (5 * SECOND));
    Assert::IsTrue(scene.results.empty());
    scene.RunFor(5 * SECOND);
    Assert::IsTrue(EndedWith(scene, 0, SecurityKeyFault::GivenUp));
  }

  TEST_METHOD(AfterGivingUpTheOtherKeyCanBeAskedAtOnce)
  {
    Scene scene;
    Assert::IsTrue(scene.Ask(SigningQuestion()));
    scene.RunFor(SECOND);
    // The launcher counts it as not answered, and says so for five seconds.
    scene.answers.assign(20, LauncherAnswer::TooSoon);
    scene.asker->GiveUp();
    Assert::IsTrue(EndedWith(scene, 0, SecurityKeyFault::GivenUp));
    Assert::IsTrue(scene.Ask(SecretQuestion()));
    // What the first key still says is for nobody.
    scene.Say(scene.processes[0], SignedSaid().Message());
    scene.RunFor(6 * SECOND);
    Assert::IsTrue(scene.processes[0].isClosed);
    Assert::AreEqual<std::size_t>(2, scene.processes.size());
    scene.Say(scene.processes[1], SecretSaid().Message());
    scene.RunFor(SECOND);
    Assert::AreEqual<std::size_t>(2, scene.results.size());
    Assert::IsTrue(scene.results[1] && std::holds_alternative<BrokerCore::SecretOfSecurityKey>(*scene.results[1]));
    scene.asker->GiveUp(); // nothing is out
    Assert::AreEqual<std::size_t>(2, scene.results.size());
  }

  TEST_METHOD(AChannelThatComesTooLateIsClosedAndAnothersIsLeftAlone)
  {
    Scene scene;
    scene.isHandingLater = true;
    Assert::IsTrue(scene.Ask(SigningQuestion()));
    scene.RunFor(SECOND);
    scene.asker->GiveUp();
    Assert::IsTrue(scene.Ask(SecretQuestion()));
    scene.RunFor(SECOND);
    scene.HandOver();
    scene.RunFor(SECOND);
    Assert::IsTrue(scene.processes[0].isClosed);
    Assert::IsTrue(scene.processes[0].messages.empty());
    Assert::AreEqual<std::size_t>(1, scene.processes[1].messages.size());

    const auto pair = *scene.LauncherPort().CreateChannelPair();
    Assert::IsTrue(
      scene.LauncherPort().HandChannel(pair.second, scene.Broker(), Encoding::LabelOf(Encoding::InstallationProcess::Gate)).has_value());
    scene.RunFor(SECOND);
    Assert::AreEqual(1, scene.strangers);
  }

  TEST_METHOD(WhoeverIsToldMayAskTheNextAtOnce)
  {
    Scene scene;
    bool isAskedAgain = false;
    Assert::IsTrue(
      scene.asker->Ask(SigningQuestion(), [&](BrokerCore::SecurityKeyResult&&) { isAskedAgain = scene.Ask(SecretQuestion()); }));
    scene.RunFor(SECOND);
    scene.Say(scene.processes[0], SignedSaid().Message());
    scene.RunFor(SECOND);
    Assert::IsTrue(isAskedAgain);
    Assert::AreEqual<std::size_t>(2, scene.processes.size());
    scene.Say(scene.processes[1], SecretSaid().Message());
    scene.RunFor(SECOND);
    Assert::IsTrue(scene.results.size() == 1 && scene.results[0].has_value());
  }
};

} // namespace Neuron::BrokerCoreTests
