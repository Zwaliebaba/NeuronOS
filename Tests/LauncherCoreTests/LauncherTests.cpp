// Tests/LauncherCoreTests/LauncherTests.cpp
//
// The launcher with an installation of stand-ins, in a simulation: starting, stopping, and what happens when a service
// ends. What it takes from the runtime is in RuntimeCallTests.cpp, and that a real process is confined to what it was
// granted is in RealInstallationTests.cpp.
#include "pch.h"
#include "Tests/LauncherCoreTests/SimulatedInstallation.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::LauncherCoreTests
{
namespace
{

/// The services in the order they said that they were stopping.
[[nodiscard]] std::vector<std::string> StoppingOrder(SimulatedInstallation& _installation)
{
  std::vector<std::string> order;
  for (const auto& line : _installation.Simulation().ConsoleLines())
  {
    if (line.text.ends_with(": stopping"))
    {
      order.push_back(line.text.substr(0, line.text.find(':')));
    }
  }
  return order;
}

[[nodiscard]] std::vector<ProcessNumber> Services(const SimulatedInstallation& _installation)
{
  std::vector<ProcessNumber> services;
  services.reserve(SERVICE_PROGRAMS.size());
  for (const std::string_view program : SERVICE_PROGRAMS)
  {
    services.push_back(_installation.The(program));
  }
  return services;
}

/// How many processes of the installation differ between the two.
[[nodiscard]] std::size_t ReplacedCount(const std::vector<ProcessNumber>& _before, const std::vector<ProcessNumber>& _after)
{
  std::size_t count = 0;
  for (std::size_t index = 0; index < _before.size(); ++index)
  {
    count += _before[index] == _after[index] ? 0 : 1;
  }
  return count;
}

} // namespace

TEST_CLASS(LauncherTests)
{
public:
  TEST_METHOD(EachServiceGetsItsRowAndNoMore)
  {
    SimulatedInstallation installation;
    installation.LaunchAndSettle();
    installation.RequireLine("Gate: started with Launcher Broker, address 4100, network granted, storage denied");
    installation.RequireLine("Broker: started with Launcher Gate ObjectStore RuntimeService, peer 4200, network denied, storage denied");
    installation.RequireLine("ObjectStore: started with Launcher Broker RuntimeService, network denied, storage granted");
    installation.RequireLine("RuntimeService: started with Launcher Broker ObjectStore Placement, network denied, storage denied");
    installation.RequireLine("Placement: started with Launcher RuntimeService, network denied, storage denied");
    installation.RequireLine("Instance: started with 1 channel, network denied, storage denied");
  }

  TEST_METHOD(EachChannelLeadsToWhomTheStartSaysItDoes)
  {
    SimulatedInstallation installation;
    installation.LaunchAndSettle();
    for (const auto& [one, other] : {std::pair{"Gate", "Broker"}, std::pair{"Broker", "ObjectStore"}, std::pair{"Broker", "RuntimeService"},
                                     std::pair{"ObjectStore", "RuntimeService"}, std::pair{"RuntimeService", "Placement"}})
    {
      installation.RequireLine(std::format("{}: answered by {}", one, other));
      installation.RequireLine(std::format("{}: answered by {}", other, one));
      installation.RequireLine(std::format("{}: called by {}", one, other));
      installation.RequireLine(std::format("{}: called by {}", other, one));
    }
    installation.RequireLine("RuntimeService: answered by Instance");
  }

  TEST_METHOD(AnInstallationStopsFromTheRuntimeDown)
  {
    for (std::uint64_t seed = 1; seed <= 20; ++seed)
    {
      SimulatedInstallation installation(seed);
      installation.LaunchAndSettle();
      Assert::IsTrue(installation.Stop() == LauncherCore::EXIT_STOPPED);
      const std::vector<std::string> expected{"RuntimeService", "Placement", "Broker", "Gate", "ObjectStore"};
      Assert::IsTrue(StoppingOrder(installation) == expected);
      Assert::IsTrue(installation.Simulation().Running(installation.Machine(), "Instance").empty());
    }
  }

  TEST_METHOD(AStopThatComesAtAnyMomentIsCarriedOut)
  {
    for (std::uint64_t moment = 0; moment < 60; ++moment)
    {
      SimulatedInstallation installation(moment + 1);
      installation.Launch();
      installation.Simulation().RunFor(moment * MILLISECOND);
      const auto status = installation.Stop();
      Assert::IsTrue(status == LauncherCore::EXIT_STOPPED, std::format(L"asked after {} ms", moment).c_str());
    }
  }

  TEST_METHOD(AServiceThatDoesNotStopIsEndedInTime)
  {
    SimulatedInstallation installation;
    installation.Simulation().AddProgram("Broker", {}); // it never takes a turn, and neither does the instance
    installation.Simulation().AddProgram("Instance", {});
    installation.Launch();
    installation.Simulation().RunFor(SECOND);
    static_cast<void>(installation.The("Instance"));
    const std::uint64_t asked = installation.Simulation().NowNanoseconds();
    Assert::IsFalse(installation.Stop(3 * SECOND).has_value());
    // The instances end with their runtime, and wait for nobody.
    Assert::IsTrue(installation.Simulation().Running(installation.Machine(), "Instance").empty());
    Assert::IsTrue(installation.Stop() == LauncherCore::EXIT_STOPPED_ROUGHLY);
    Assert::IsTrue(installation.Simulation().NowNanoseconds() - asked < LauncherCore::STOP_NANOSECONDS + 10 * MILLISECOND);
    installation.RequireLine("Launcher: the identity broker did not stop in time.");
    for (const std::string_view program : SERVICE_PROGRAMS)
    {
      Assert::IsTrue(installation.Simulation().Running(installation.Machine(), program).empty());
    }
  }

  TEST_METHOD(AServiceThatFailsWhileStoppingIsNotReplaced)
  {
    SimulatedInstallation installation;
    installation.LaunchAndSettle();
    const ProcessNumber store = installation.The("ObjectStore");
    installation.Simulation().AskToStop(installation.The("Launcher"));
    Assert::IsTrue(installation.Simulation().RunUntil([&] { return installation.CountOf(": stopping") == 1; }, SECOND));
    installation.Simulation().Crash(store, 5);
    Assert::IsTrue(installation.Simulation().RunUntil([&] { return installation.Status().has_value(); }, 5 * SECOND));
    Assert::IsTrue(installation.Status() == LauncherCore::EXIT_STOPPED_ROUGHLY);
    Assert::AreEqual<std::size_t>(1, installation.CountOf("ObjectStore: started"));
  }

  TEST_METHOD(PlacementIsReplacedAlone)
  {
    SimulatedInstallation installation;
    installation.LaunchAndSettle();
    const auto before = Services(installation);
    const ProcessNumber instance = installation.The("Instance");
    installation.Simulation().Crash(installation.The("Placement"), 7);
    installation.Simulation().RunFor(SECOND);
    Assert::AreEqual<std::size_t>(1, ReplacedCount(before, Services(installation)));
    Assert::IsTrue(instance == installation.The("Instance"));
    installation.RequireLine("Launcher: the placement scheduler ended with status 7 and is started again.");
    installation.RequireLine("Placement: started with Launcher RuntimeService, network denied, storage denied", 2);
    installation.RequireLine("RuntimeService: answered by Placement", 2);
    installation.RequireLine("Placement: answered by RuntimeService", 2);
    Assert::IsTrue(installation.Stop() == LauncherCore::EXIT_STOPPED);
  }

  TEST_METHOD(ThereIsNoScreenUnlessOneIsAskedFor)
  {
    SimulatedInstallation installation;
    installation.LaunchAndSettle();
    installation.Simulation().RunFor(SECOND);
    Assert::AreEqual<std::size_t>(0, installation.CountOf("Screen: started"));
  }

  TEST_METHOD(TheScreenReachesTheRuntimeAndIsReplacedAlone)
  {
    SimulatedInstallation installation;
    installation.LaunchAndSettleWithScreen();
    installation.RequireLine("Screen: started with Launcher RuntimeService, network denied, storage denied");
    installation.RequireLine("RuntimeService: started with Launcher Broker ObjectStore Placement Screen, network denied, storage denied");
    const auto before = Services(installation);
    installation.Simulation().Crash(installation.The("Screen"), 7);
    installation.Simulation().RunFor(SECOND);
    Assert::AreEqual<std::size_t>(0, ReplacedCount(before, Services(installation)));
    installation.RequireLine("RuntimeService: answered by Screen", 2);
    installation.RequireLine("Screen: answered by RuntimeService", 2);
    Assert::IsTrue(installation.Stop() == LauncherCore::EXIT_STOPPED);
    // It is the first to go, so that nothing is pressed on what is stopping.
    Assert::IsTrue(StoppingOrder(installation).front() == "Screen");
  }

  TEST_METHOD(ClosingTheScreenStopsTheInstallation)
  {
    SimulatedInstallation installation;
    installation.LaunchAndSettleWithScreen();
    installation.Simulation().Crash(installation.The("Screen"), Encoding::STATUS_SCREEN_CLOSED);
    Assert::IsTrue(installation.Simulation().RunUntil([&] { return installation.Status().has_value(); }, 5 * SECOND));
    Assert::IsTrue(installation.Status() == LauncherCore::EXIT_STOPPED);
    Assert::AreEqual<std::size_t>(1, installation.CountOf("Screen: started"));
  }

  TEST_METHOD(ABrokerThatLocksTakesEverythingThatHeldAKeyWithIt)
  {
    // Locking is stopping (ADR-144): the broker ends with a status of its own, and the screen, the runtime and the
    // instances end with it. A process that has ended holds no key. All of them start again, and say why.
    SimulatedInstallation installation;
    installation.LaunchAndSettleWithScreen();
    const auto before = Services(installation);
    const ProcessNumber instance = installation.The("Instance");
    installation.Simulation().Crash(installation.The("Broker"), Encoding::STATUS_DEVICE_LOCKS);
    Assert::IsTrue(installation.Simulation().RunUntil([&] { return installation.CountOf("Screen: started") == 2; }, 5 * SECOND));
    installation.Simulation().RunFor(SECOND);
    Assert::AreEqual(before.size(), ReplacedCount(before, Services(installation)));
    Assert::IsFalse(instance == installation.The("Instance"), L"an instance outlived the lock");
    installation.RequireLine("Launcher: This machine locks. Every service is started again, locked.");
    Assert::AreEqual<std::size_t>(0, installation.CountOf("the identity broker ended with status"));
    Assert::IsTrue(installation.Stop() == LauncherCore::EXIT_STOPPED);
  }

  TEST_METHOD(AnyOtherServiceTakesEverythingWithIt)
  {
    for (const std::string_view program : {"ObjectStore", "Broker", "RuntimeService"})
    {
      SimulatedInstallation installation;
      installation.LaunchAndSettle();
      const auto before = Services(installation);
      installation.Simulation().Crash(installation.The(program));
      // At no time is there a second process of a program: the store's files and the gate's address have one owner.
      Assert::IsTrue(installation.Simulation().RunUntil(
        [&]
        {
          for (const std::string_view other : SERVICE_PROGRAMS)
          {
            Assert::IsTrue(installation.Simulation().Running(installation.Machine(), other).size() <= 1);
          }
          return installation.CountOf(": answered by ") == 2 * GREETING_COUNT;
        },
        5 * SECOND));
      Assert::AreEqual(SERVICE_PROGRAMS.size(), ReplacedCount(before, Services(installation)));
      static_cast<void>(installation.The("Instance"));
      Assert::IsTrue(installation.Stop() == LauncherCore::EXIT_STOPPED);
    }
  }

  TEST_METHOD(TheGateIsReplacedAloneAndReachesTheSameBroker)
  {
    SimulatedInstallation installation;
    installation.LaunchAndSettle();
    const auto before = Services(installation);
    const ProcessNumber instance = installation.The("Instance");
    installation.Simulation().Crash(installation.The("Gate"));
    installation.Simulation().RunFor(SECOND);
    Assert::AreEqual<std::size_t>(1, ReplacedCount(before, Services(installation)));
    Assert::IsTrue(instance == installation.The("Instance"));
    installation.RequireLine("Broker: answered by Gate", 2);
    installation.RequireLine("Gate: answered by Broker", 2);
    Assert::IsTrue(installation.Stop() == LauncherCore::EXIT_STOPPED);
  }

  TEST_METHOD(AStoreThatIsRefusedStopsTheInstallationForGood)
  {
    for (const auto& [status, reason] : {std::pair{Encoding::STATUS_STORE_DAMAGED, "what the object store keeps is damaged"},
                                         std::pair{Encoding::STATUS_STORE_UNREAD, "what the object store keeps was not written by"}})
    {
      SimulatedInstallation installation;
      installation.LaunchAndSettle();
      installation.Simulation().Crash(installation.The("ObjectStore"), status);
      Assert::IsTrue(installation.Simulation().RunUntil([&] { return installation.Status().has_value(); }, 5 * SECOND));
      Assert::IsTrue(installation.Status() == LauncherCore::EXIT_STORE_REFUSED);
      Assert::AreEqual<std::size_t>(1, installation.CountOf(reason));
      Assert::AreEqual<std::size_t>(1, installation.CountOf("ObjectStore: started"));
      // The others are asked, as at any stop.
      const std::vector<std::string> expected{"RuntimeService", "Placement", "Broker", "Gate"};
      Assert::IsTrue(StoppingOrder(installation) == expected);
    }
  }

  TEST_METHOD(OnlyTheStoreAndOnlyThoseTwoStatusesStopTheInstallation)
  {
    // 2 and 3 are other ends of the store, or of any process whose C runtime gave up.
    for (const auto& [program, status] :
         {std::pair{"Broker", Encoding::STATUS_STORE_DAMAGED}, std::pair{"RuntimeService", Encoding::STATUS_STORE_UNREAD},
          std::pair{"Gate", Encoding::STATUS_STORE_DAMAGED}, std::pair{"ObjectStore", 2u}, std::pair{"ObjectStore", 3u}})
    {
      SimulatedInstallation installation;
      installation.LaunchAndSettle();
      installation.Simulation().Crash(installation.The(program), status);
      installation.Simulation().RunFor(5 * SECOND);
      Assert::IsFalse(installation.Status().has_value());
      Assert::AreEqual<std::size_t>(2, installation.CountOf(std::format("{}: started", program)));
      Assert::IsTrue(installation.Stop() == LauncherCore::EXIT_STOPPED);
    }
  }

  TEST_METHOD(AServiceThatKeepsEndingIsTriedLessAndLessOften)
  {
    for (const std::string_view program : {"Placement", "Gate", "ObjectStore"})
    {
      SimulatedInstallation installation;
      installation.LaunchAndSettle();
      installation.MakeEndAtOnce(program);
      installation.Simulation().Crash(installation.The(program));
      installation.Simulation().RunFor(600 * SECOND);
      // Waits of 0.1 s doubling to 51.2 s are ten starts in 102 s, and then one follows each minute.
      const std::size_t starts = installation.CountOf("started and ending");
      Assert::IsTrue(starts >= 17 && starts <= 19, std::format(L"{} starts", starts).c_str());
      Assert::IsTrue((installation.CountOf("RuntimeService: started") == 1) == (program != "ObjectStore"));
      Assert::IsTrue(installation.Stop() == LauncherCore::EXIT_STOPPED);
    }
  }

  TEST_METHOD(NothingIsStartedAgainBeforeAllThatRanIsGone)
  {
    // The launcher hears of an end one to two seconds after it, far longer than it waits before a restart. Six processes
    // are ended, so the last is heard of 1.86 s later on average, and the first 1.14 s.
    constexpr std::uint64_t SEED_COUNT = 20;
    SimulatedPlatform::SimulationSettings settings;
    settings.processEnd = {SECOND, 2 * SECOND};
    std::uint64_t waitedNanoseconds = 0;
    for (std::uint64_t seed = 1; seed <= SEED_COUNT; ++seed)
    {
      SimulatedInstallation installation(seed, LauncherCore::NEURONCORE_PLAN, settings);
      installation.LaunchAndSettle();
      installation.Simulation().Crash(installation.The("Broker"));
      Assert::IsTrue(
        installation.Simulation().RunUntil([&] { return installation.CountOf("Every service is started again") == 1; }, 3 * SECOND));
      const std::uint64_t heard = installation.Simulation().NowNanoseconds();
      const std::size_t startCount = installation.CountOf(": started with");
      Assert::IsTrue(installation.Simulation().RunUntil([&] { return installation.CountOf(": started with") > startCount; }, 3 * SECOND));
      waitedNanoseconds += installation.Simulation().NowNanoseconds() - heard;
    }
    Assert::IsTrue(waitedNanoseconds / SEED_COUNT > 1'600 * MILLISECOND);
  }

  TEST_METHOD(AServiceThatClosesItsChannelToTheLauncherIsEnded)
  {
    SimulatedInstallation installation;
    installation.Simulation().AddProgram("Placement", {});
    installation.Launch();
    installation.Simulation().RunFor(100 * MILLISECOND);
    const ProcessNumber placement = installation.The("Placement");
    Platform::Port& port = installation.Simulation().PortOf(placement);
    port.CloseChannel(port.StartupChannels().front());
    installation.Simulation().RunFor(50 * MILLISECOND);
    Assert::IsTrue(installation.Simulation().ExitStatus(placement).has_value());
  }

  TEST_METHOD(AskingTwiceGivesNoMoreTime)
  {
    SimulatedInstallation installation;
    installation.Simulation().AddProgram("Broker", {});
    installation.Launch();
    installation.Simulation().RunFor(SECOND);
    const std::uint64_t asked = installation.Simulation().NowNanoseconds();
    installation.Simulation().AskToStop(installation.The("Launcher"));
    installation.Simulation().RunFor(3 * SECOND);
    Assert::IsTrue(installation.Stop() == LauncherCore::EXIT_STOPPED_ROUGHLY);
    Assert::IsTrue(installation.Simulation().NowNanoseconds() - asked < LauncherCore::STOP_NANOSECONDS + 10 * MILLISECOND);
  }

  TEST_METHOD(AStopWhileEverythingIsStartedAgainNeedsNoWait)
  {
    SimulatedInstallation installation;
    installation.LaunchAndSettle();
    installation.Simulation().Crash(installation.The("Broker"));
    installation.Simulation().RunFor(50 * MILLISECOND);
    Assert::IsTrue(installation.Stop(20 * MILLISECOND) == LauncherCore::EXIT_STOPPED);
  }

  TEST_METHOD(WhatCantBeStartedEndsTheLauncherWithAReason)
  {
    SimulatedInstallation misspelled;
    misspelled.Launch("--installation home");
    misspelled.Simulation().RunFor(SECOND);
    Assert::IsTrue(misspelled.Status() == LauncherCore::EXIT_NOT_UNDERSTOOD);
    misspelled.RequireLine("Launcher: --installation and --address are needed.");

    SimulatedInstallation elsewhere;
    elsewhere.Launch("--installation away --address 10.0.0.1:4100");
    elsewhere.Simulation().RunFor(SECOND);
    Assert::IsTrue(elsewhere.Status() == LauncherCore::EXIT_NOT_STARTED);
    Assert::AreEqual<std::size_t>(1, elsewhere.CountOf("the installation can't be opened"));

    LauncherCore::InstallationPlan plan = LauncherCore::NEURONCORE_PLAN;
    plan.services[SERVICE_PROGRAMS.size() - 1].program = "NoSuchProgram"; // the runtime, which is the last to be started
    SimulatedInstallation incomplete(1, plan);
    incomplete.Launch();
    incomplete.Simulation().RunFor(SECOND);
    Assert::IsTrue(incomplete.Status() == LauncherCore::EXIT_NOT_STARTED);
    Assert::AreEqual<std::size_t>(1, incomplete.CountOf("could not be started"));
    for (const std::string_view program : SERVICE_PROGRAMS)
    {
      Assert::IsTrue(incomplete.Simulation().Running(incomplete.Machine(), program).empty());
    }
  }

  TEST_METHOD(AConsoleThatIsGoneOrStalledStopsNothing)
  {
    for (const auto state : {SimulatedPlatform::ConsoleState::Gone, SimulatedPlatform::ConsoleState::Stalled})
    {
      SimulatedInstallation installation;
      installation.Simulation().SetConsole(installation.Machine(), state);
      installation.Launch();
      installation.Simulation().RunFor(SECOND);
      static_cast<void>(Services(installation));
      Assert::IsTrue(installation.Stop() == LauncherCore::EXIT_STOPPED);
    }
  }

  TEST_METHOD(WhateverCrashesTheInstallationComesBackWhole)
  {
    constexpr std::array<std::string_view, 6> PROGRAMS{"ObjectStore", "Gate", "Broker", "Placement", "RuntimeService", "Instance"};
    for (std::uint64_t seed = 1; seed <= 150; ++seed)
    {
      SimulatedInstallation installation(seed);
      SimulatedPlatform::SeededNumbers numbers(seed);
      installation.Launch();
      for (int crash = 0; crash < 6; ++crash)
      {
        installation.Simulation().RunFor(numbers.Next() % (300 * MILLISECOND));
        const auto running = installation.Simulation().Running(installation.Machine(), PROGRAMS[numbers.Next() % PROGRAMS.size()]);
        if (!running.empty())
        {
          installation.Simulation().Crash(running.front());
        }
      }
      installation.Simulation().RunFor(20 * SECOND);
      const std::wstring which = std::format(L"seed {}", seed);
      const auto services = Services(installation);
      Assert::IsTrue(installation.Simulation().Running(installation.Machine(), "Instance").size() <= 1, which.c_str());

      // Every neighbor reaches the process that is there now: one more end brings everything back, and all answer again.
      const std::size_t answers = installation.CountOf(": answered by ");
      installation.Simulation().Crash(installation.The("Broker"));
      Assert::IsTrue(
        installation.Simulation().RunUntil([&] { return installation.CountOf(": answered by ") == answers + GREETING_COUNT; }, 60 * SECOND),
        which.c_str());
      Assert::AreEqual(SERVICE_PROGRAMS.size(), ReplacedCount(services, Services(installation)), which.c_str());
      Assert::IsTrue(installation.Stop() == LauncherCore::EXIT_STOPPED, which.c_str());
    }
  }

  TEST_METHOD(OneSeedGivesOneRun)
  {
    std::array<std::uint64_t, 2> fingerprints{};
    for (std::uint64_t& fingerprint : fingerprints)
    {
      SimulatedInstallation installation(42);
      installation.LaunchAndSettle();
      installation.Simulation().Crash(installation.The("Gate"));
      installation.Simulation().RunFor(SECOND);
      Assert::IsTrue(installation.Stop() == LauncherCore::EXIT_STOPPED);
      fingerprint = installation.Simulation().Fingerprint();
    }
    Assert::AreEqual(fingerprints[0], fingerprints[1]);
  }
};

} // namespace Neuron::LauncherCoreTests
