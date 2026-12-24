// Tests/LauncherCoreTests/InstallationPlanTests.cpp
//
// The plan, held to the table of Design/Platform.md, "What NeuronCore is on a machine", a second time and in other
// words, because a grant too many shows nowhere else.
#include "pch.h"
#include "LauncherCore/InstallationPlan.h"
#include "LauncherCore/RestartDelay.h"

#include <algorithm>
#include <cstdint>
#include <set>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::LauncherCoreTests
{
namespace
{

using LauncherCore::InstallationProcess;
using LauncherCore::NEURONCORE_PLAN;

[[nodiscard]] std::set<InstallationProcess> Granted(bool Platform::ProcessGrants::* _grant)
{
  std::set<InstallationProcess> granted;
  for (const LauncherCore::ServicePlan& plan : NEURONCORE_PLAN.services)
  {
    if (plan.grants.*_grant)
    {
      granted.insert(plan.service);
    }
  }
  return granted;
}

[[nodiscard]] std::set<InstallationProcess> Neighbors(InstallationProcess _service)
{
  std::set<InstallationProcess> neighbors;
  for (const LauncherCore::PlannedChannel& channel : LauncherCore::SERVICE_CHANNELS)
  {
    if (const auto other = LauncherCore::OtherEnd(channel, _service); other != InstallationProcess::Launcher)
    {
      neighbors.insert(other);
    }
  }
  return neighbors;
}

} // namespace

TEST_CLASS(InstallationPlanTests)
{
public:
  TEST_METHOD(EachServiceIsThereOnce)
  {
    std::set<InstallationProcess> services;
    for (const LauncherCore::ServicePlan& plan : NEURONCORE_PLAN.services)
    {
      services.insert(plan.service);
    }
    Assert::AreEqual(LauncherCore::SERVICE_COUNT, services.size());
    Assert::IsFalse(services.contains(InstallationProcess::Launcher));
  }

  TEST_METHOD(EachGrantGoesToTheOneServiceItIsFor)
  {
    Assert::IsTrue(Granted(&Platform::ProcessGrants::network) == std::set{InstallationProcess::Gate});
    Assert::IsTrue(Granted(&Platform::ProcessGrants::storage) == std::set{InstallationProcess::ObjectStore});
    Assert::IsTrue(Granted(&Platform::ProcessGrants::receivesChannels) ==
                   std::set{InstallationProcess::Broker, InstallationProcess::RuntimeService});
    Assert::IsTrue(Granted(&Platform::ProcessGrants::display) == std::set{InstallationProcess::Screen});
  }

  TEST_METHOD(TheGateReachesTheBrokerAndNobodyElse)
  {
    using enum InstallationProcess;
    Assert::IsTrue(Neighbors(Gate) == std::set{Broker});
    Assert::IsTrue(Neighbors(Broker) == std::set{Gate, ObjectStore, RuntimeService});
    Assert::IsTrue(Neighbors(ObjectStore) == std::set{Broker, RuntimeService});
    Assert::IsTrue(Neighbors(RuntimeService) == std::set{Broker, ObjectStore, Placement, Screen});
    Assert::IsTrue(Neighbors(Placement) == std::set{RuntimeService});
    // What is typed goes to the runtime alone, and neither the network nor the keys are next to it.
    Assert::IsTrue(Neighbors(Screen) == std::set{RuntimeService});
  }

  TEST_METHOD(AServiceIsReplacedAloneOnlyWhereItsNeighborsTakeANewChannel)
  {
    LauncherCore::InstallationPlan plan = NEURONCORE_PLAN;
    for (LauncherCore::ServicePlan& service : plan.services)
    {
      const bool isAlone = service.service == InstallationProcess::Placement || service.service == InstallationProcess::Gate ||
                           service.service == InstallationProcess::Screen;
      Assert::AreEqual(isAlone, service.isReplacedAlone);
    }
    Assert::IsTrue(LauncherCore::CanBeCarriedOut(plan));
    for (LauncherCore::ServicePlan& service : plan.services)
    {
      service.grants.receivesChannels = service.grants.receivesChannels && service.service != InstallationProcess::Broker;
    }
    Assert::IsFalse(LauncherCore::CanBeCarriedOut(plan));
  }

  TEST_METHOD(TheWaitDoublesUpToAMinuteAndIsForgottenAfterAGoodRun)
  {
    LauncherCore::RestartDelay delay;
    std::uint64_t expected = LauncherCore::RESTART_DELAY_FIRST_NANOSECONDS;
    for (int end = 0; end < 20; ++end)
    {
      Assert::AreEqual(expected, delay.AfterRunning(LauncherCore::RESTART_FORGIVEN_NANOSECONDS - 1));
      expected = std::min(2 * expected, LauncherCore::RESTART_DELAY_MAX_NANOSECONDS);
    }
    Assert::AreEqual(LauncherCore::RESTART_DELAY_MAX_NANOSECONDS, expected);
    Assert::AreEqual(LauncherCore::RESTART_DELAY_FIRST_NANOSECONDS, delay.AfterRunning(LauncherCore::RESTART_FORGIVEN_NANOSECONDS));
    Assert::AreEqual(2 * LauncherCore::RESTART_DELAY_FIRST_NANOSECONDS, delay.AfterRunning(0));
  }
};

} // namespace Neuron::LauncherCoreTests
