// Tests/EncodingTests/LauncherRecordsTests.cpp
#include "pch.h"
#include "Encoding/LauncherRecords.h"
#include "Tests/EncodingTests/SampleValues.h"
#include "Tests/EncodingTests/Samples.h"

#include <cstdint>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::EncodingFault;
using Encoding::InstallationProcess;

const Encoding::NetworkAddress IPV4{.ipv6 = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 192, 0, 2, 1}, .portNumber = 4100};
const Encoding::NetworkAddress IPV6{.ipv6 = {0x20, 0x01, 0x0D, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1}, .portNumber = 4200};

[[nodiscard]] Encoding::ServiceStart GateStart()
{
  return {.service = InstallationProcess::Gate,
          .channels = {InstallationProcess::Launcher, InstallationProcess::Broker},
          .ownAddress = IPV4,
          .peerAddress = {}};
}

[[nodiscard]] Encoding::ServiceStart BrokerStart()
{
  return {.service = InstallationProcess::Broker,
          .channels = {InstallationProcess::Launcher, InstallationProcess::Gate, InstallationProcess::ObjectStore,
                       InstallationProcess::RuntimeService},
          .ownAddress = {},
          .peerAddress = IPV6};
}

} // namespace

TEST_CLASS(LauncherRecordsTests)
{
public:
  TEST_METHOD(WhatAServiceIsStartedWith)
  {
    RequireSample(SAMPLE_START_GATE, GateStart(), Encoding::WriteServiceStart, Encoding::ReadServiceStart);
    RequireSample(SAMPLE_START_BROKER_WITH_PEER, BrokerStart(), Encoding::WriteServiceStart, Encoding::ReadServiceStart);
    const Encoding::ServiceStart placement{.service = InstallationProcess::Placement,
                                           .channels = {InstallationProcess::Launcher, InstallationProcess::RuntimeService},
                                           .ownAddress = {},
                                           .peerAddress = {}};
    RequireSample(SAMPLE_START_PLACEMENT, placement, Encoding::WriteServiceStart, Encoding::ReadServiceStart);
    Encoding::ServiceStart screen = placement;
    screen.service = InstallationProcess::Screen;
    RequireSample(SAMPLE_START_SCREEN, screen, Encoding::WriteServiceStart, Encoding::ReadServiceStart);
  }

  TEST_METHOD(CallsAndAnswers)
  {
    RequireSample(SAMPLE_LAUNCH_INSTANCE, Encoding::LauncherCall{Encoding::LaunchInstance{1}}, Encoding::WriteLauncherCall,
                  Encoding::ReadLauncherCall);
    RequireSample(SAMPLE_END_INSTANCE, Encoding::LauncherCall{Encoding::EndInstance{Encoding::INSTANCE_NUMBER_MAX}},
                  Encoding::WriteLauncherCall, Encoding::ReadLauncherCall);
    RequireSample(SAMPLE_LAUNCH_INTAKE, Encoding::LauncherCall{Encoding::LaunchIntake{9}}, Encoding::WriteLauncherCall,
                  Encoding::ReadLauncherCall);
    RequireSample(SAMPLE_ASK_SECURITY_KEY_PROCESS, Encoding::LauncherCall{Encoding::AskSecurityKeyProcess{9}}, Encoding::WriteLauncherCall,
                  Encoding::ReadLauncherCall);
    RequireSample(SAMPLE_NUMBER_IN_USE, Encoding::LauncherAnswer::NumberInUse, Encoding::WriteLauncherAnswer, Encoding::ReadLauncherAnswer);
    RequireSample(SAMPLE_STOP_SERVICE, Encoding::ServiceCall{Encoding::StopService{}}, Encoding::WriteServiceCall,
                  Encoding::ReadServiceCall);
    RequireSample(SAMPLE_INSTANCE_PROCESS_ENDED,
                  Encoding::ServiceCall{Encoding::InstanceProcessEnded{.instance = 7, .exitStatus = 0xC000'0005u}},
                  Encoding::WriteServiceCall, Encoding::ReadServiceCall);
  }

  TEST_METHOD(AServiceStartsWithTheLauncherAndNamesNobodyTwice)
  {
    Encoding::ServiceStart start = BrokerStart();
    start.channels = {};
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteServiceStart(start));
    start.channels = {InstallationProcess::Gate, InstallationProcess::Launcher};
    RequireFault(EncodingFault::Contradiction, Encoding::WriteServiceStart(start));
    start.channels = {InstallationProcess::Launcher, InstallationProcess::Launcher};
    RequireFault(EncodingFault::Contradiction, Encoding::WriteServiceStart(start));
    start.channels = {InstallationProcess::Launcher, InstallationProcess::Gate, InstallationProcess::Gate};
    RequireFault(EncodingFault::Contradiction, Encoding::WriteServiceStart(start));
    start.channels = {InstallationProcess::Launcher, InstallationProcess::Broker};
    RequireFault(EncodingFault::Contradiction, Encoding::WriteServiceStart(start));
    start = BrokerStart();
    start.service = InstallationProcess::Launcher;
    RequireFault(EncodingFault::Contradiction, Encoding::WriteServiceStart(start));
    start.service = InstallationProcess{8};
    RequireFault(EncodingFault::UnknownNumber, Encoding::WriteServiceStart(start));
  }

  TEST_METHOD(AnAddressGoesToTheServiceItIsForAndHasAPortNumber)
  {
    Encoding::ServiceStart start = GateStart();
    start.ownAddress.reset();
    RequireFault(EncodingFault::Contradiction, Encoding::WriteServiceStart(start));
    start = GateStart();
    start.peerAddress = IPV6;
    RequireFault(EncodingFault::Contradiction, Encoding::WriteServiceStart(start));
    start = BrokerStart();
    start.ownAddress = IPV4;
    RequireFault(EncodingFault::Contradiction, Encoding::WriteServiceStart(start));
    start = GateStart();
    start.ownAddress = Encoding::NetworkAddress{.ipv6 = {1}, .portNumber = 0};
    RequireFault(EncodingFault::UnknownNumber, Encoding::WriteServiceStart(start));
  }

  TEST_METHOD(AnInstanceNumberIsNeitherZeroNorAServicesLabel)
  {
    for (const std::uint64_t number : {std::uint64_t{0}, Encoding::INSTANCE_NUMBER_MAX + 1, ~std::uint64_t{0}})
    {
      RequireFault(EncodingFault::UnknownNumber, Encoding::WriteLauncherCall(Encoding::LaunchInstance{number}));
      RequireFault(EncodingFault::UnknownNumber, Encoding::WriteLauncherCall(Encoding::EndInstance{number}));
      RequireFault(EncodingFault::UnknownNumber, Encoding::WriteLauncherCall(Encoding::AskSecurityKeyProcess{number}));
      RequireFault(EncodingFault::UnknownNumber, Encoding::WriteLauncherCall(Encoding::LaunchIntake{number}));
      RequireFault(EncodingFault::UnknownNumber,
                   Encoding::WriteServiceCall(Encoding::InstanceProcessEnded{.instance = number, .exitStatus = 0}));
    }
    Assert::IsTrue(Encoding::LabelOf(InstallationProcess::Launcher) > Encoding::INSTANCE_NUMBER_MAX);
    Assert::IsTrue(Encoding::LabelOf(InstallationProcess::Gate) != Encoding::LabelOf(InstallationProcess::Placement));
  }

  TEST_METHOD(ACallToTheLauncherIsAlwaysAsLong)
  {
    Assert::AreEqual(Encoding::LAUNCHER_CALL_BYTES, BytesOf(SAMPLE_LAUNCH_INSTANCE).size());
    Assert::AreEqual(Encoding::LAUNCHER_CALL_BYTES, BytesOf(SAMPLE_END_INSTANCE).size());
    Assert::AreEqual(Encoding::LAUNCHER_CALL_BYTES, BytesOf(SAMPLE_ASK_SECURITY_KEY_PROCESS).size());
    Assert::AreEqual(Encoding::LAUNCHER_CALL_BYTES, BytesOf(SAMPLE_LAUNCH_INTAKE).size());
    Assert::AreEqual(Encoding::LAUNCHER_ANSWER_BYTES, BytesOf(SAMPLE_NUMBER_IN_USE).size());
    RequireFault(EncodingFault::TooLarge, Encoding::ReadLauncherCall(std::vector<std::uint8_t>(Encoding::LAUNCHER_RECORD_BYTES_MAX + 1)));
  }
};

} // namespace Neuron::EncodingTests
