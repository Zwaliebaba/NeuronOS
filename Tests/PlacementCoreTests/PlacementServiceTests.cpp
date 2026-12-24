// Tests/PlacementCoreTests/PlacementServiceTests.cpp
//
// The service in a simulated installation, with the test in the runtime's place (ADR-045, ADR-064).
#include "pch.h"
#include "Encoding/LauncherRecords.h"
#include "Encoding/RuntimePlacementCalls.h"
#include "Ipc/CallEvent.h"
#include "Ipc/ChannelLink.h"
#include "Platform/Port.h"
#include "Platform/Program.h"
#include "PlacementCore/PlacementService.h"
#include "Tests/PlacementCoreTests/Candidates.h"
#include "Tools/SimulatedPlatform/Choices.h"
#include "Tools/SimulatedPlatform/Simulation.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::PlacementCoreTests
{

namespace
{

using Bytes = std::vector<std::uint8_t>;

constexpr std::uint64_t SEED = 16;
constexpr std::uint64_t ROUND_WAIT_NANOSECONDS = 10'000'000'000;
constexpr std::string_view INSTALLATION = "home";
constexpr std::uint32_t ANSWER_BYTES_MAX = 64u << 10u;
constexpr Ipc::Window CALLER_WINDOW{};
using Encoding::InstallationProcess;

/// A machine on which the test is the launcher and the runtime at once, and the scheduler is a process it started.
struct Fixture
{
  SimulatedPlatform::SeededChoices choices{SEED};
  SimulatedPlatform::Simulation simulation{choices};
  SimulatedPlatform::MachineNumber machine{};
  Platform::Port* port = nullptr;
  std::unique_ptr<Ipc::ChannelLink> launcher;
  std::unique_ptr<Ipc::ChannelLink> runtime;

  explicit Fixture(const std::vector<InstallationProcess>& _named = {InstallationProcess::Launcher, InstallationProcess::RuntimeService})
  {
    simulation.AddProgram("Runtime", {});
    simulation.AddProgram("Placement", [](Platform::Port& _port) { return std::make_unique<PlacementCore::PlacementService>(_port); });
    const std::array addresses{Platform::Ipv4Address({10, 0, 0, 1}, 0)};
    machine = simulation.AddMachine(addresses);
    simulation.AddInstallation(machine, INSTALLATION);
    port = &simulation.PortOf(simulation.Launch(machine, "Runtime", ""));
    Assert::IsTrue(port->OpenInstallation({reinterpret_cast<const std::uint8_t*>(INSTALLATION.data()), INSTALLATION.size()}).has_value());
    const auto toLauncher = port->CreateChannelPair();
    const auto toRuntime = port->CreateChannelPair();
    Assert::IsTrue(toLauncher.has_value() && toRuntime.has_value());
    const std::array channels{toLauncher->second, toRuntime->second};
    const auto start = Encoding::WriteServiceStart(
      {.service = InstallationProcess::Placement, .channels = _named, .ownAddress = std::nullopt, .peerAddress = std::nullopt});
    Assert::IsTrue(start.has_value());
    Assert::IsTrue(port->StartProcess({"Placement", channels, *start, {}}).has_value());
    launcher = std::make_unique<Ipc::ChannelLink>(*port, toLauncher->first, CALLER_WINDOW);
    runtime = std::make_unique<Ipc::ChannelLink>(*port, toRuntime->first, CALLER_WINDOW);
    launcher->SendWaiting();
    runtime->SendWaiting();
  }

  /// One event of the port, with each link's part of it done.
  void Round()
  {
    launcher->SendWaiting();
    runtime->SendWaiting();
    const Platform::Event event = port->Wait(port->MonotonicNanoseconds() + ROUND_WAIT_NANOSECONDS);
    Assert::IsFalse(std::holds_alternative<Platform::TimedOut>(event), L"no event came");
    static_cast<void>(launcher->Handle(event));
    static_cast<void>(runtime->Handle(event));
  }

  Ipc::CallEvent NextEvent(Ipc::ChannelLink& _link)
  {
    for (;;)
    {
      if (auto event = _link.Calls().NextEvent())
        return std::move(*event);
      Round();
    }
  }

  Ipc::CallEvent Call(Ipc::ChannelLink& _link, const Bytes& _record, std::uint32_t _answerBytesMax = ANSWER_BYTES_MAX)
  {
    auto call = _link.Calls().Call(_record, _answerBytesMax, Ipc::NO_DEADLINE);
    while (!call && call.error() == Ipc::CallFault::Full)
    {
      // Until the service has said what it takes.
      Round();
      call = _link.Calls().Call(_record, _answerBytesMax, Ipc::NO_DEADLINE);
    }
    Assert::IsTrue(call.has_value());
    for (;;)
    {
      Ipc::CallEvent event = NextEvent(_link);
      if (!std::holds_alternative<Ipc::RoomAgain>(event))
        return event;
    }
  }

  void ExpectStillRunning()
  {
    static_cast<void>(simulation.RunUntil([] { return false; }, ROUND_WAIT_NANOSECONDS));
    Assert::AreEqual(std::size_t{1}, simulation.Running(machine, "Placement").size());
  }

  /// The one process of the scheduler, found while it runs.
  SimulatedPlatform::ProcessNumber Placement()
  {
    Assert::IsTrue(simulation.RunUntil([&] { return !simulation.Running(machine, "Placement").empty(); }, ROUND_WAIT_NANOSECONDS));
    return simulation.Running(machine, "Placement").front();
  }

  std::optional<std::uint32_t> ExitStatusOf(SimulatedPlatform::ProcessNumber _process)
  {
    Assert::IsTrue(simulation.RunUntil([&] { return simulation.ExitStatus(_process).has_value(); }, ROUND_WAIT_NANOSECONDS));
    return simulation.ExitStatus(_process);
  }
};

Bytes RankRequest(const std::vector<Encoding::PlacementCandidate>& _hosts)
{
  const auto record = Encoding::WriteRuntimeToPlacement(Request(_hosts));
  Assert::IsTrue(record.has_value());
  return *record;
}

Bytes Ask(const Encoding::ServiceCall& _call)
{
  const auto record = Encoding::WriteServiceCall(_call);
  Assert::IsTrue(record.has_value());
  return *record;
}

/// How the call that asked it to stop ended. The service ends in the turn it answers in, and what a process sent just
/// before it ended may not arrive (ADR-045), so the launcher goes by the process's end.
void ExpectStopped(const Ipc::CallEvent& _event)
{
  if (const auto* answer = std::get_if<Ipc::AnswerArrived>(&_event))
  {
    Assert::IsTrue(answer->record.empty());
    return;
  }
  const auto* ended = std::get_if<Ipc::CallEnded>(&_event);
  Assert::IsNotNull(ended);
  Assert::IsTrue(ended->end == Ipc::CallEnd::Lost);
}

} // namespace

TEST_CLASS(PlacementServiceTests)
{
public:
  TEST_METHOD(ItRanksWhatItIsGivenAndSaysWhy)
  {
    Fixture fixture;
    const auto request = RankRequest({Candidate(1, false, false), Candidate(2, false, true), Candidate(3, true, true)});
    // Twice: the service keeps nothing of the first call.
    for (int round = 0; round < 2; ++round)
    {
      const Ipc::CallEvent event = fixture.Call(*fixture.runtime, request);
      const auto* arrived = std::get_if<Ipc::AnswerArrived>(&event);
      Assert::IsNotNull(arrived);
      const auto answer = Encoding::ReadRuntimeToPlacementAnswer(arrived->record);
      if (!answer || !answer->results)
      {
        Assert::Fail(L"no ranking came back");
        return;
      }
      Assert::IsTrue(answer->outcome == PCode::Outcome::Done);
      ExpectRanked(
        std::get<Encoding::HostsRanked>(*answer->results),
        {{3, Encoding::PlacementReason::Latency}, {2, Encoding::PlacementReason::Reachable}, {1, Encoding::PlacementReason::NothingAfter}});
    }
  }

  TEST_METHOD(WhereNoMachineFitsItRefusesAndSaysWhy)
  {
    Fixture fixture;
    Encoding::PlacementCandidate machine = Candidate(1, true, true);
    machine.hasCapabilities = Encoding::Fact::Unknown;
    const Ipc::CallEvent event = fixture.Call(*fixture.runtime, RankRequest({machine}));
    const auto* arrived = std::get_if<Ipc::AnswerArrived>(&event);
    Assert::IsNotNull(arrived);
    const auto answer = Encoding::ReadRuntimeToPlacementAnswer(arrived->record);
    if (!answer || !answer->results)
    {
      Assert::Fail(L"no answer came back");
      return;
    }
    Assert::IsTrue(answer->outcome == PCode::Outcome::Rejected);
    Assert::IsTrue(answer->detail == static_cast<std::uint32_t>(Encoding::ServiceDetail::NoMachineFits));
    const auto& ranked = std::get<Encoding::HostsRanked>(*answer->results);
    Assert::IsTrue(ranked.hosts.empty());
    Assert::IsTrue(ranked.leftOut ==
                   std::vector{Encoding::LeftOutHost{.device = Name(1), .constraints = {Encoding::PlacementConstraint::Capabilities}}});
  }

  TEST_METHOD(ACallWithNoRoomForItsAnswerIsNotStarted)
  {
    Fixture fixture;
    const Ipc::CallEvent event = fixture.Call(*fixture.runtime, RankRequest({Candidate(1, true, true)}), 1);
    const auto* ended = std::get_if<Ipc::CallEnded>(&event);
    Assert::IsNotNull(ended);
    Assert::IsTrue(ended->end == Ipc::CallEnd::NotStarted);
  }

  TEST_METHOD(ARecordThatDoesNotReadEndsTheService)
  {
    Fixture fixture;
    const auto placement = fixture.Placement();
    const Ipc::CallEvent event = fixture.Call(*fixture.runtime, {1, 2, 3});
    const auto* ended = std::get_if<Ipc::CallEnded>(&event);
    Assert::IsNotNull(ended);
    Assert::IsTrue(ended->end == Ipc::CallEnd::Lost);
    Assert::IsTrue(fixture.ExitStatusOf(placement) == PlacementCore::EXIT_BROKEN_CONTRACT);
  }

  TEST_METHOD(AskedToStopItAnswersAndEnds)
  {
    Fixture fixture;
    const auto placement = fixture.Placement();
    ExpectStopped(fixture.Call(*fixture.launcher, Ask(Encoding::StopService{}), 0));
    Assert::IsTrue(fixture.ExitStatusOf(placement) == PlacementCore::EXIT_ASKED);
  }

  TEST_METHOD(ItOutlivesTheRuntimeUntilItIsAskedToStop)
  {
    Fixture fixture;
    const auto placement = fixture.Placement();
    static_cast<void>(fixture.Call(*fixture.runtime, RankRequest({Candidate(1, true, true)})));
    fixture.runtime->Close();
    fixture.ExpectStillRunning();
    ExpectStopped(fixture.Call(*fixture.launcher, Ask(Encoding::StopService{}), 0));
    Assert::IsTrue(fixture.ExitStatusOf(placement) == PlacementCore::EXIT_ASKED);
  }

  TEST_METHOD(ItEndsWhenTheLauncherIsGone)
  {
    Fixture fixture;
    const auto placement = fixture.Placement();
    static_cast<void>(fixture.Call(*fixture.runtime, RankRequest({Candidate(1, true, true)})));
    fixture.launcher->Close();
    Assert::IsTrue(fixture.ExitStatusOf(placement) == PlacementCore::EXIT_ASKED);
  }

  TEST_METHOD(AStartThatNamesOtherChannelsIsRefused)
  {
    Fixture fixture({InstallationProcess::Launcher, InstallationProcess::Broker});
    Assert::IsTrue(fixture.ExitStatusOf(fixture.Placement()) == PlacementCore::EXIT_BAD_START);
  }

  TEST_METHOD(TheLauncherMayNotSayThatAnInstanceEnded)
  {
    Fixture fixture;
    const auto placement = fixture.Placement();
    static_cast<void>(fixture.Call(*fixture.launcher, Ask(Encoding::InstanceProcessEnded{.instance = 1, .exitStatus = 0}), 0));
    Assert::IsTrue(fixture.ExitStatusOf(placement) == PlacementCore::EXIT_BROKEN_CONTRACT);
  }
};

} // namespace Neuron::PlacementCoreTests
