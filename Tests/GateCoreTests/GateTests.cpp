// Tests/GateCoreTests/GateTests.cpp
//
// The gate between a stranger, the broker and the launcher.
#include "pch.h"
#include "Tests/GateCoreTests/GateStage.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::GateCoreTests
{
namespace
{

using GateCore::GateExit;
using PCode::Outcome;

constexpr Encoding::ConnectionId STARTER_ID = 11;
constexpr Encoding::ConnectionId ANSWERER_ID = 22;

constexpr Encoding::PeerAddress STRANGER = AddressOf(STRANGER_MACHINE);

void ExpectExit(const GateStage& _stage, GateExit _exit)
{
  const auto status = _stage.GateExitStatus();
  Assert::IsTrue(status == static_cast<std::uint32_t>(_exit), L"the gate still runs, or ended for another reason");
}

void ExpectRefusedStart(const std::optional<Encoding::ServiceStart>& _start, GateExit _exit,
                        Platform::ProcessGrants _grants = {.network = true})
{
  GateStage stage;
  Bytes bytes;
  if (_start)
  {
    const auto written = Encoding::WriteServiceStart(*_start);
    Assert::IsTrue(written.has_value());
    bytes = *written;
  }
  stage.StartGate(bytes, _grants);
  ExpectExit(stage, _exit);
}

} // namespace

TEST_CLASS(GateTests)
{
public:
  TEST_METHOD(AHandshakePassesBothWays)
  {
    GateStage stage;
    stage.StartGate();
    stage.SendAsStranger(Knock(STARTER_ID));
    stage.RunFor(WHILE_NANOSECONDS);
    Assert::IsTrue(stage.messages.empty(), L"the broker need not know of a knock");
    const auto answers = stage.TakeAsStranger();
    Assert::IsTrue(answers.size() == 1);
    const auto cookie = CookieIn(answers[0]).cookie;

    const std::vector<Bytes> hello{Hello(STARTER_ID, cookie, 0), Hello(STARTER_ID, cookie, 1)};
    stage.SendAsStranger(hello[1]);
    stage.SendAsStranger(hello[0]);
    stage.RunFor(WHILE_NANOSECONDS);
    Assert::IsTrue(stage.messages == std::vector<Encoding::MessageArrived>{{.address = STRANGER, .datagrams = hello}});

    const std::vector<Bytes> reply{Reply(STARTER_ID, ANSWERER_ID, 0, 2), Reply(STARTER_ID, ANSWERER_ID, 1, 2)};
    const auto sent = stage.Send(STRANGER, reply);
    stage.RunFor(WHILE_NANOSECONDS);
    Assert::IsTrue(stage.sendOutcomes == std::map<Ipc::OutgoingCallId, Outcome>{{sent, Outcome::Done}});
    auto arrived = stage.TakeAsStranger();
    std::ranges::sort(arrived); // datagrams may overtake each other
    auto expected = reply;
    std::ranges::sort(expected);
    Assert::IsTrue(arrived == expected);

    const Bytes finish = Finish(ANSWERER_ID, 0, 1);
    stage.SendAsStranger(finish);
    stage.SendAsStranger(Sealed(ANSWERER_ID));
    stage.RunFor(WHILE_NANOSECONDS);
    Assert::IsTrue(stage.messages.size() == 3);
  }

  TEST_METHOD(AFloodFromMadeUpAddressesLeavesRoomForAConnection)
  {
    GateStage stage;
    stage.StartGate();
    stage.Send(STRANGER, {Knock(STARTER_ID)});
    stage.RunFor(WHILE_NANOSECONDS);
    stage.doesBrokerAnswer = false;
    for (std::uint32_t round = 0; round < 10; ++round)
    {
      for (std::uint8_t machine = 10; machine < 110; ++machine)
      {
        stage.Inject(AddressOf(machine), Sealed(1000 + machine, round));
      }
      stage.RunFor(SECOND_NANOSECONDS / 20);
      Assert::IsTrue(stage.UnansweredCount() <= GateCore::CLAIMED_MESSAGES_MAX);
    }
    Assert::IsTrue(stage.UnansweredCount() == GateCore::CLAIMED_MESSAGES_MAX);
    stage.SendAsStranger(Sealed(STARTER_ID));
    stage.RunFor(WHILE_NANOSECONDS);
    Assert::IsTrue(stage.messages.back().address == STRANGER, L"the flood shut out a connection of the broker's");

    // Once the broker answers there is room again.
    stage.AnswerMessages();
    stage.RunFor(WHILE_NANOSECONDS);
    const std::size_t count = stage.messages.size();
    stage.Inject(AddressOf(10), Sealed(7));
    stage.RunFor(WHILE_NANOSECONDS);
    Assert::IsTrue(stage.messages.size() == count + 1);
  }

  TEST_METHOD(MoreThanThePlatformTakesIsSentAllTheSame)
  {
    GateStage stage;
    stage.StartGate();
    const std::vector<Bytes> datagrams(Encoding::GATE_DATAGRAMS_MAX, Knock(STARTER_ID));
    constexpr std::size_t ASK_COUNT = 30; // 2.3 MB, and the platform holds 1 MiB
    for (std::size_t ask = 0; ask < ASK_COUNT; ++ask)
    {
      stage.Send(STRANGER, datagrams);
    }
    stage.RunFor(10 * SECOND_NANOSECONDS);
    Assert::IsTrue(stage.sendOutcomes.size() == ASK_COUNT);
    for (const auto& [ask, outcome] : stage.sendOutcomes)
    {
      Assert::IsTrue(outcome == Outcome::Done);
    }
  }

  TEST_METHOD(AnAskThatIsTooLateOrNoLongerWantedIsNotSent)
  {
    // A platform that takes a while over each datagram, so that what it holds stays full.
    constexpr std::uint64_t SLOW = SECOND_NANOSECONDS / 50;
    GateStage stage(1, {.socketSend = {SLOW, SLOW}});
    stage.StartGate();
    const std::vector<Bytes> datagrams(Encoding::GATE_DATAGRAMS_MAX, Sealed(1));
    for (std::size_t ask = 0; ask < 30; ++ask)
    {
      stage.Send(STRANGER, datagrams);
    }
    const auto canceled = stage.Send(STRANGER, {Knock(STARTER_ID)});
    const auto late = stage.Send(STRANGER, {Knock(STARTER_ID)}, SECOND_NANOSECONDS / 100);
    stage.RunFor(SECOND_NANOSECONDS / 200); // both have been sent whole, and wait behind the others
    stage.broker->Calls().Cancel(canceled);
    stage.RunFor(5 * SECOND_NANOSECONDS);
    Assert::IsTrue(stage.sendOutcomes.size() == 32);
    Assert::IsTrue(stage.sendOutcomes.at(canceled) == Outcome::Busy);
    Assert::IsTrue(stage.sendOutcomes.at(late) == Outcome::TimedOut);
    for (const Bytes& arrived : stage.TakeAsStranger())
    {
      Assert::IsTrue(arrived == datagrams[0], L"an ask that was not wanted was sent");
    }
  }

  TEST_METHOD(WhatIsNoDatagramIsNotSent)
  {
    GateStage stage;
    stage.StartGate();
    const auto noDatagram = stage.Send(STRANGER, {Knock(STARTER_ID), Bytes{1, 2, 3}});
    const auto cookie = stage.Send(STRANGER, {Written(Encoding::CookieDatagram{.starterId = STARTER_ID, .cookie = {}})});
    const auto good = stage.Send(STRANGER, {Knock(STARTER_ID)});
    stage.RunFor(WHILE_NANOSECONDS);
    Assert::IsTrue(stage.sendOutcomes == std::map<Ipc::OutgoingCallId, Outcome>{
                                           {noDatagram, Outcome::Rejected}, {cookie, Outcome::Rejected}, {good, Outcome::Done}});
    Assert::IsTrue(stage.TakeAsStranger().size() == 1);
  }

  TEST_METHOD(WhatThePlatformCantSendIsUnreachable)
  {
    GateStage stage;
    stage.StartGate();
    // The gate's address is of IPv4, and this one is of IPv6.
    const Encoding::PeerAddress ipv6{.ipv6 = {0x20, 1, 0xD, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1}, .portNumber = 4000};
    const auto ask = stage.Send(ipv6, {Knock(STARTER_ID)});
    stage.RunFor(WHILE_NANOSECONDS);
    Assert::IsTrue(stage.sendOutcomes.at(ask) == Outcome::Unreachable);
  }

  TEST_METHOD(TheGateEndsWhenItIsAskedTo)
  {
    GateStage stage;
    stage.StartGate();
    stage.AskToStop();
    stage.RunFor(WHILE_NANOSECONDS);
    // Its answer may be lost with the process that sent it. The exit status is what the launcher goes by.
    ExpectExit(stage, GateExit::Stopped);
  }

  TEST_METHOD(WithoutABrokerTheGateAnswersNobodyAndWaitsToBeStopped)
  {
    GateStage stage;
    stage.StartGate();
    stage.broker->Close();
    stage.RunFor(WHILE_NANOSECONDS);
    stage.SendAsStranger(Knock(STARTER_ID));
    stage.RunFor(WHILE_NANOSECONDS);
    Assert::IsTrue(stage.TakeAsStranger().empty());
    Assert::IsFalse(stage.GateExitStatus().has_value());
    stage.AskToStop();
    stage.RunFor(WHILE_NANOSECONDS);
    ExpectExit(stage, GateExit::Stopped);
  }

  TEST_METHOD(TheGateEndsWhenAnotherProcessBreaksTheContract)
  {
    GateStage badBroker;
    badBroker.StartGate();
    badBroker.SendRecord({1, 2, 3});
    badBroker.RunFor(WHILE_NANOSECONDS);
    ExpectExit(badBroker, GateExit::BrokerBroke);

    GateStage brokenChannel;
    brokenChannel.StartGate();
    brokenChannel.BreakBrokerChannel();
    brokenChannel.RunFor(WHILE_NANOSECONDS);
    ExpectExit(brokenChannel, GateExit::BrokerBroke);

    GateStage noLauncher;
    noLauncher.StartGate();
    noLauncher.launcher->Close();
    noLauncher.RunFor(WHILE_NANOSECONDS);
    ExpectExit(noLauncher, GateExit::LauncherGone);
  }

  TEST_METHOD(AGateThatCantStartSaysWhy)
  {
    auto noBroker = GateStage::GoodStart();
    noBroker.channels[1] = Encoding::InstallationProcess::ObjectStore;
    auto oneChannel = GateStage::GoodStart();
    oneChannel.channels.pop_back();
    auto otherService = GateStage::GoodStart();
    otherService.service = Encoding::InstallationProcess::Placement;
    otherService.ownAddress.reset();
    auto otherAddress = GateStage::GoodStart();
    const auto elsewhere = AddressOf(77);
    otherAddress.ownAddress = Encoding::NetworkAddress{.ipv6 = elsewhere.ipv6, .portNumber = elsewhere.portNumber};
    ExpectRefusedStart(std::nullopt, GateExit::BadStart);
    ExpectRefusedStart(noBroker, GateExit::BadStart);
    ExpectRefusedStart(oneChannel, GateExit::BadStart);
    ExpectRefusedStart(otherService, GateExit::BadStart);
    ExpectRefusedStart(otherAddress, GateExit::AddressRefused);
    ExpectRefusedStart(GateStage::GoodStart(), GateExit::AddressRefused, {});
  }

  TEST_METHOD(OneSeedGivesOneRun)
  {
    const auto run = []
    {
      GateStage stage(77);
      stage.StartGate();
      for (std::uint8_t machine = 10; machine < 60; ++machine)
      {
        stage.Inject(AddressOf(machine), Sealed(machine));
        stage.SendAsStranger(Knock(machine));
      }
      stage.RunFor(WHILE_NANOSECONDS);
      return stage.TakeAsStranger();
    };
    Assert::IsTrue(run() == run());
  }
};

} // namespace Neuron::GateCoreTests
