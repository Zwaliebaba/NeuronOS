// Tests/IntakeCoreTests/IntakeProgramTests.cpp
//
// Intake on the simulated platform (ADR-142), between a door and a runtime that are both the test's: what each kind of
// visitor comes to, and that it never holds more than one package's worth or stays longer than it may.
#include "pch.h"

#include "AppPackage/HandInProgram.h"
#include "AppPackage/IntakeReport.h"
#include "AppPackage/PackageTransfer.h"
#include "CoreLibrary/LittleEndian.h"
#include "IntakeCore/IntakeProgram.h"
#include "Tests/IntakeCoreTests/RealApp.h"
#include "Tools/SimulatedPlatform/Simulation.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::IntakeCoreTests
{

namespace
{

using AppPackage::DoorOutcome;
using AppPackage::DoorWord;
using AppPackage::IntakeReport;

constexpr std::uint64_t SECOND_NANOSECONDS = 1'000'000'000;

std::span<const std::uint8_t> Bytes(std::string_view _text)
{
  return {reinterpret_cast<const std::uint8_t*>(_text.data()), _text.size()};
}

/// An installation whose launcher and runtime are the test, with Intake started at its door.
class Doorstep
{
public:
  explicit Doorstep(std::uint64_t _seed = 1)
    : m_choices(_seed),
      m_simulation(m_choices)
  {
    m_simulation.AddProgram("ByHand", {});
    m_simulation.AddProgram(IntakeCore::INTAKE_PROGRAM_NAME,
                            [](Platform::Port& _port) { return std::make_unique<IntakeCore::IntakeProgram>(_port); });
    m_simulation.AddProgram(
      "HandIn", [](Platform::Port& _port)
      { return std::make_unique<AppPackage::HandInProgram>(_port, [](std::string_view) { return std::optional(GoodPackage()); }); });
    const std::array addresses{Platform::Ipv4Address({10, 0, 0, 1}, 0)};
    machine = m_simulation.AddMachine(addresses);
    m_simulation.AddInstallation(machine, "home");
    m_inside = &ByHand();
    m_outside = &ByHand();
    const auto pair = m_inside->CreateChannelPair();
    const auto door = m_inside->OpenDoor();
    Assert::IsTrue(pair.has_value() && door.has_value());
    runtime = pair->first;
    const std::array handed{*door, pair->second};
    Assert::IsTrue(
      m_inside->StartProcess({.program = IntakeCore::INTAKE_PROGRAM_NAME, .channels = handed, .startupBytes = {}, .grants = {}})
        .has_value());
  }

  [[nodiscard]] SimulatedPlatform::Simulation& Simulation()
  {
    return m_simulation;
  }
  [[nodiscard]] Platform::Port& Inside()
  {
    return *m_inside;
  }
  [[nodiscard]] Platform::Port& Outside()
  {
    return *m_outside;
  }

  [[nodiscard]] Platform::ChannelId Enter()
  {
    const auto entered = m_outside->EnterDoor();
    Assert::IsTrue(entered.has_value(), L"the door is open");
    return *entered;
  }
  void Send(Platform::ChannelId _door, std::span<const std::uint8_t> _message)
  {
    Assert::IsTrue(m_outside->Send(_door, _message).has_value());
  }
  void SendSize(Platform::ChannelId _door, std::uint64_t _sizeBytes)
  {
    std::array<std::uint8_t, AppPackage::PACKAGE_SIZE_BYTES> size{};
    CoreLibrary::StoreLe64(size.data(), _sizeBytes);
    Send(_door, size);
  }

  void ExpectReport(const IntakeReport& _expected, std::uint64_t _nanosecondsMax = 5 * SECOND_NANOSECONDS)
  {
    const Platform::Event event = m_inside->Wait(m_inside->MonotonicNanoseconds() + _nanosecondsMax);
    const auto* const message = std::get_if<Platform::MessageArrived>(&event);
    Assert::IsNotNull(message, L"Intake says how the door closed");
    Assert::IsTrue(message->channel == runtime);
    const auto report = AppPackage::ReadIntakeReport(message->bytes);
    if (!report)
    {
      Assert::Fail(L"no report has these bytes");
    }
    Assert::AreEqual(static_cast<int>(_expected.outcome), static_cast<int>(report->outcome));
    Assert::AreEqual(static_cast<int>(_expected.word), static_cast<int>(report->word));
  }

  void ExpectWord(DoorWord _expected)
  {
    const Platform::Event event = m_outside->Wait(m_outside->MonotonicNanoseconds() + 5 * SECOND_NANOSECONDS);
    const auto* const message = std::get_if<Platform::MessageArrived>(&event);
    Assert::IsNotNull(message, L"whoever came gets a word");
    Assert::AreEqual<std::size_t>(1, message->bytes.size());
    Assert::AreEqual(static_cast<int>(_expected), static_cast<int>(message->bytes[0]));
  }

  /// Intake is there for as long as the runtime keeps its channel, and then for no longer than a word takes to be read.
  void ExpectEnd()
  {
    m_inside->CloseChannel(runtime);
    Assert::IsTrue(m_simulation.RunUntil([this] { return m_simulation.Running(machine, IntakeCore::INTAKE_PROGRAM_NAME).empty(); },
                                         IntakeCore::WORD_READ_NANOSECONDS + SECOND_NANOSECONDS));
    Assert::IsFalse(m_outside->EnterDoor().has_value(), L"the door is gone");
  }

  SimulatedPlatform::MachineNumber machine{};
  Platform::ChannelId runtime{};

private:
  [[nodiscard]] Platform::Port& ByHand()
  {
    Platform::Port& port = m_simulation.PortOf(m_simulation.Launch(machine, "ByHand", ""));
    Assert::IsTrue(port.OpenInstallation(Bytes("home")).has_value());
    return port;
  }

  SimulatedPlatform::SeededChoices m_choices;
  SimulatedPlatform::Simulation m_simulation;
  Platform::Port* m_inside = nullptr;
  Platform::Port* m_outside = nullptr;
};

} // namespace

TEST_CLASS(IntakeProgramTests)
{
public:
  TEST_METHOD(APackageThatHandInBringsReachesTheRuntimeWhole)
  {
    for (std::uint64_t seed = 1; seed <= 20; ++seed)
    {
      Doorstep doorstep(seed);
      const auto handIn = doorstep.Simulation().Launch(doorstep.machine, "HandIn", "--installation home Hello.package");
      doorstep.ExpectReport({.outcome = DoorOutcome::Handed});
      AppPackage::PackageReceiver receiver;
      AppPackage::TransferState state = AppPackage::TransferState::Under;
      while (state == AppPackage::TransferState::Under)
      {
        const Platform::Event event = doorstep.Inside().Wait(doorstep.Inside().MonotonicNanoseconds() + SECOND_NANOSECONDS);
        const auto* const message = std::get_if<Platform::MessageArrived>(&event);
        Assert::IsNotNull(message);
        state = receiver.Take(message->bytes);
      }
      Assert::IsTrue(state == AppPackage::TransferState::Whole && receiver.TakeBytes() == GoodPackage());
      doorstep.ExpectEnd();
      Assert::AreEqual(AppPackage::HAND_IN_DONE, doorstep.Simulation().ExitStatus(handIn).value_or(UINT32_MAX));
    }
  }

  TEST_METHOD(NobodyComesAndTheDoorClosesByItself)
  {
    Doorstep doorstep;
    doorstep.ExpectReport({.outcome = DoorOutcome::NobodyCame}, IntakeCore::DOOR_OPEN_NANOSECONDS + SECOND_NANOSECONDS);
    Assert::IsTrue(doorstep.Outside().EnterDoor().error() == Platform::PortFault::Closed);
    doorstep.ExpectEnd();
  }

  TEST_METHOD(SomebodyWhoSaysNothingOrStopsHalfwayIsNotNobody)
  {
    for (const bool speaks : {false, true})
    {
      Doorstep doorstep;
      const Platform::ChannelId door = doorstep.Enter();
      if (speaks)
      {
        doorstep.SendSize(door, 100);
      }
      doorstep.ExpectReport({.outcome = DoorOutcome::NothingWhole}, IntakeCore::DOOR_OPEN_NANOSECONDS + SECOND_NANOSECONDS);
      doorstep.ExpectWord(DoorWord::TooLate);
      doorstep.ExpectEnd();
    }
  }

  TEST_METHOD(SomebodyWhoLeavesTooSoonUsesTheDoorUp)
  {
    for (const bool speaks : {false, true})
    {
      Doorstep doorstep;
      const Platform::ChannelId door = doorstep.Enter();
      if (speaks)
      {
        doorstep.SendSize(door, 100);
      }
      doorstep.Outside().CloseChannel(door);
      doorstep.ExpectReport({.outcome = DoorOutcome::NothingWhole});
      doorstep.ExpectEnd();
    }
  }

  TEST_METHOD(WhatIsTooLargeIsRefusedBeforeAnyOfItIsTaken)
  {
    Doorstep doorstep;
    doorstep.SendSize(doorstep.Enter(), AppPackage::PACKAGE_BYTES_MAX + 1);
    doorstep.ExpectReport({.outcome = DoorOutcome::Refused, .word = DoorWord::TooLarge});
    doorstep.ExpectWord(DoorWord::TooLarge);
    doorstep.ExpectEnd();
  }

  TEST_METHOD(SomebodyWhoSendsWithoutEndIsLeftAtTheFirstWrongMessage)
  {
    Doorstep doorstep;
    const Platform::ChannelId door = doorstep.Enter();
    for (int count = 0; count < 100; ++count)
    {
      [[maybe_unused]] const auto sent = doorstep.Outside().Send(door, {});
    }
    doorstep.ExpectReport({.outcome = DoorOutcome::Refused, .word = DoorWord::NotAPackage});
    // Nothing more is listened to, and nothing more is said.
    const Platform::Event event = doorstep.Inside().Wait(doorstep.Inside().MonotonicNanoseconds() + 10 * SECOND_NANOSECONDS);
    Assert::IsTrue(std::holds_alternative<Platform::TimedOut>(event));
    doorstep.ExpectEnd();
  }

  TEST_METHOD(ARuntimeThatWantsNothingMoreEndsIt)
  {
    Doorstep doorstep;
    static_cast<void>(doorstep.Enter());
    doorstep.ExpectEnd();
  }

  TEST_METHOD(ItNeedsItsTwoChannels)
  {
    SimulatedPlatform::SeededChoices choices(1);
    SimulatedPlatform::Simulation simulation(choices);
    simulation.AddProgram(IntakeCore::INTAKE_PROGRAM_NAME,
                          [](Platform::Port& _port) { return std::make_unique<IntakeCore::IntakeProgram>(_port); });
    const std::array addresses{Platform::Ipv4Address({10, 0, 0, 1}, 0)};
    const auto process = simulation.Launch(simulation.AddMachine(addresses), IntakeCore::INTAKE_PROGRAM_NAME, "");
    simulation.RunFor(SECOND_NANOSECONDS);
    Assert::AreEqual(static_cast<std::uint32_t>(IntakeCore::IntakeExit::NotStarted), simulation.ExitStatus(process).value_or(UINT32_MAX));
  }
};

} // namespace Neuron::IntakeCoreTests
