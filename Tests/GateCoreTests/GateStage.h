// Tests/GateCoreTests/GateStage.h
//
// The gate as the program it is, on a simulated machine (ADR-045), with the test in the place of everyone it deals with:
// the launcher and the broker, which are one process here, and a stranger on another machine.
#pragma once

#include "CppUnitTest.h"

#include "Encoding/BrokerGateCalls.h"
#include "Encoding/LauncherRecords.h"
#include "GateCore/Gate.h"
#include "Ipc/ChannelLink.h"
#include "Platform/Port.h"
#include "Tests/GateCoreTests/GateSamples.h"
#include "Tools/SimulatedPlatform/Choices.h"
#include "Tools/SimulatedPlatform/Simulation.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::GateCoreTests
{

inline constexpr std::uint8_t GATE_MACHINE = 1;
inline constexpr std::uint8_t STRANGER_MACHINE = 2;

inline Platform::UdpAddress UdpAddressOf(const Encoding::PeerAddress& _address)
{
  return {.ipv6 = _address.ipv6, .portNumber = _address.portNumber};
}

/// Long enough on a link for whatever was sent to have arrived and been answered.
inline constexpr std::uint64_t WHILE_NANOSECONDS = SECOND_NANOSECONDS;

class GateStage
{
public:
  using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;

  explicit GateStage(std::uint64_t _seed = 1, const SimulatedPlatform::SimulationSettings& _settings = {})
    : m_choices(_seed),
      m_simulation(m_choices, _settings)
  {
    m_simulation.AddProgram("ByHand", {});
    m_simulation.AddProgram("Gate", [](Platform::Port& _port) { return std::make_unique<GateCore::Gate>(_port); });
    const auto gateAddress = UdpAddressOf(AddressOf(GATE_MACHINE));
    const auto strangerAddress = UdpAddressOf(AddressOf(STRANGER_MACHINE));
    m_machine = m_simulation.AddMachine({&gateAddress, 1});
    const auto strangerMachine = m_simulation.AddMachine({&strangerAddress, 1});
    m_simulation.AddInstallation(m_machine, "home");
    m_port = &m_simulation.PortOf(m_simulation.Launch(m_machine, "ByHand", {}));
    constexpr std::array<std::uint8_t, 4> INSTALLATION{'h', 'o', 'm', 'e'};
    Assert::IsTrue(m_port->OpenInstallation(INSTALLATION).has_value());
    m_stranger = &m_simulation.PortOf(m_simulation.Launch(strangerMachine, "ByHand", {}));
    m_strangerSocket = *m_stranger->OpenUdp({.portNumber = 4000});
  }

  /// What a gate is started with, when nothing is wrong.
  [[nodiscard]] static Encoding::ServiceStart GoodStart()
  {
    const auto address = AddressOf(GATE_MACHINE);
    return {.service = Encoding::InstallationProcess::Gate,
            .channels = {Encoding::InstallationProcess::Launcher, Encoding::InstallationProcess::Broker},
            .ownAddress = Encoding::NetworkAddress{.ipv6 = address.ipv6, .portNumber = address.portNumber},
            .peerAddress = std::nullopt};
  }

  /// Starts a gate and lets it begin.
  void StartGate(std::span<const std::uint8_t> _startupBytes, Platform::ProcessGrants _grants = {.network = true})
  {
    const auto toLauncher = m_port->CreateChannelPair();
    const auto toBroker = m_port->CreateChannelPair();
    Assert::IsTrue(toLauncher.has_value() && toBroker.has_value());
    const std::array channels{toLauncher->second, toBroker->second};
    Assert::IsTrue(
      m_port->StartProcess({.program = "Gate", .channels = channels, .startupBytes = _startupBytes, .grants = _grants}).has_value());
    m_gate = m_simulation.Running(m_machine, "Gate").back();
    constexpr Ipc::Window NOTHING{};
    constexpr Ipc::Window MESSAGES{.callCountMax = Encoding::GATE_MESSAGES_WAITING_MAX,
                                   .callBytesMax = Encoding::GATE_MESSAGE_BYTES_WAITING_MAX,
                                   .answerBytesMax = Encoding::GATE_MESSAGES_WAITING_MAX * 64};
    launcher = std::make_unique<Ipc::ChannelLink>(*m_port, toLauncher->first, NOTHING);
    broker = std::make_unique<Ipc::ChannelLink>(*m_port, toBroker->first, MESSAGES);
    RunFor(WHILE_NANOSECONDS);
  }

  void StartGate()
  {
    const auto start = Encoding::WriteServiceStart(GoodStart());
    Assert::IsTrue(start.has_value());
    StartGate(*start);
    Assert::IsFalse(GateExitStatus().has_value(), L"the gate did not start");
  }

  /// Lets time pass, and does the launcher's and the broker's part meanwhile.
  void RunFor(std::uint64_t _nanoseconds)
  {
    const std::uint64_t end = m_port->MonotonicNanoseconds() + _nanoseconds;
    do
    {
      launcher->SendWaiting();
      broker->SendWaiting();
      const Platform::Event event =
        m_port->Wait(std::min({end, launcher->Calls().NextDeadlineNanoseconds(), broker->Calls().NextDeadlineNanoseconds()}));
      static_cast<void>(launcher->Handle(event));
      static_cast<void>(broker->Handle(event));
      TakeEvents();
    } while (m_port->MonotonicNanoseconds() < end);
  }

  // ── The broker's part ──

  /// Asks the gate to send, and returns the ask's number for `sendOutcomes`.
  Ipc::OutgoingCallId Send(const Encoding::PeerAddress& _to, std::vector<Bytes> _datagrams, std::uint64_t _waitNanoseconds = 0)
  {
    auto record = Encoding::WriteBrokerToGate(Encoding::SendDatagrams{.address = _to, .datagrams = std::move(_datagrams)});
    Assert::IsTrue(record.has_value());
    return SendRecord(std::move(*record), _waitNanoseconds);
  }

  Ipc::OutgoingCallId SendRecord(Bytes _record, std::uint64_t _waitNanoseconds = 0)
  {
    const std::uint64_t deadline = _waitNanoseconds == 0 ? Ipc::NO_DEADLINE : m_port->MonotonicNanoseconds() + _waitNanoseconds;
    const auto call = broker->Calls().Call(std::move(_record), 64, deadline);
    Assert::IsTrue(call.has_value(), L"the gate takes no more asks");
    return *call;
  }

  /// Says something about places to the gate, and returns the ask's number for `sendOutcomes`.
  Ipc::OutgoingCallId Tell(const Encoding::BrokerToGate& _said)
  {
    auto record = Encoding::WriteBrokerToGate(_said);
    Assert::IsTrue(record.has_value());
    return SendRecord(std::move(*record));
  }

  /// Sends bytes on the broker's channel that are no frame of the IPC.
  void BreakBrokerChannel()
  {
    constexpr std::array<std::uint8_t, 3> NO_FRAME{1, 2, 3};
    Assert::IsTrue(m_port->Send(broker->Channel(), NO_FRAME).has_value());
  }

  /// Answers every message the broker was handed and has not answered.
  void AnswerMessages()
  {
    const auto answer = Encoding::WriteGateToBrokerAnswer({.results = Encoding::MessageTaken{}});
    for (const Ipc::IncomingCallId call : m_unanswered)
    {
      Assert::IsTrue(broker->Calls().Answer(call, *answer).has_value());
    }
    m_unanswered.clear();
  }

  [[nodiscard]] std::size_t UnansweredCount() const
  {
    return m_unanswered.size();
  }

  // ── The launcher's part ──

  void AskToStop()
  {
    const auto stop = Encoding::WriteServiceCall(Encoding::StopService{});
    Assert::IsTrue(launcher->Calls().Call(*stop, 64, Ipc::NO_DEADLINE).has_value());
  }

  [[nodiscard]] std::optional<std::uint32_t> GateExitStatus() const
  {
    return m_simulation.ExitStatus(m_gate);
  }

  // ── The stranger's part ──

  void SendAsStranger(std::span<const std::uint8_t> _bytes)
  {
    Assert::IsTrue(m_stranger->SendDatagram(m_strangerSocket, UdpAddressOf(AddressOf(GATE_MACHINE)), _bytes).has_value());
  }

  /// A datagram that says it is from this address.
  void Inject(const Encoding::PeerAddress& _from, std::span<const std::uint8_t> _bytes)
  {
    m_simulation.InjectDatagram(UdpAddressOf(_from), UdpAddressOf(AddressOf(GATE_MACHINE)), _bytes);
  }

  /// What has reached the stranger since it was last asked.
  std::vector<Bytes> TakeAsStranger()
  {
    std::vector<Bytes> taken;
    for (;;)
    {
      const Platform::Event event = m_stranger->Wait(0);
      if (const auto* arrived = std::get_if<Platform::DatagramArrived>(&event))
      {
        taken.emplace_back(arrived->bytes.begin(), arrived->bytes.end());
      }
      else if (std::holds_alternative<Platform::TimedOut>(event))
      {
        return taken;
      }
    }
  }

private:
  void TakeEvents()
  {
    while (const auto event = launcher->Calls().NextEvent())
    {
      const auto* answer = std::get_if<Ipc::AnswerArrived>(&*event);
      Assert::IsTrue(answer == nullptr || answer->record.empty(), L"a stop is answered with an empty record");
    }
    while (const auto event = broker->Calls().NextEvent())
    {
      if (const auto* arrived = std::get_if<Ipc::CallArrived>(&*event))
      {
        const auto message = Encoding::ReadGateToBroker(arrived->record);
        Assert::IsTrue(message.has_value(), L"the gate made a call that doesn't read");
        if (const auto* place = std::get_if<Encoding::PlaceAnswered>(&*message))
        {
          placesAnswered.push_back(*place);
        }
        else
        {
          messages.push_back(std::get<Encoding::MessageArrived>(*message));
        }
        m_unanswered.push_back(arrived->call);
      }
      else if (const auto* answer = std::get_if<Ipc::AnswerArrived>(&*event))
      {
        const auto read = Encoding::ReadBrokerToGateAnswer(answer->record);
        Assert::IsTrue(read.has_value());
        Assert::IsTrue(sendOutcomes.emplace(answer->call, read->outcome).second);
      }
      else if (const auto* ended = std::get_if<Ipc::CallEnded>(&*event))
      {
        Assert::IsTrue(sendOutcomes.emplace(ended->call, Ipc::OutcomeOf(ended->end)).second);
      }
    }
    if (doesBrokerAnswer)
    {
      AnswerMessages();
    }
  }

  SimulatedPlatform::SeededChoices m_choices;
  SimulatedPlatform::Simulation m_simulation;
  SimulatedPlatform::MachineNumber m_machine{};
  SimulatedPlatform::ProcessNumber m_gate{};
  Platform::Port* m_port = nullptr; // of the process that is the launcher and the broker
  Platform::Port* m_stranger = nullptr;
  Platform::SocketId m_strangerSocket{};
  std::vector<Ipc::IncomingCallId> m_unanswered;

public:
  // Last, so that they are closed before the simulation they are in is gone.
  std::unique_ptr<Ipc::ChannelLink> launcher;
  std::unique_ptr<Ipc::ChannelLink> broker;
  bool doesBrokerAnswer = true;
  std::vector<Encoding::MessageArrived> messages;             // what the broker was handed
  std::vector<Encoding::PlaceAnswered> placesAnswered;        // who answered what the broker asks for
  std::map<Ipc::OutgoingCallId, PCode::Outcome> sendOutcomes; // how each ask ended
};

} // namespace Neuron::GateCoreTests
