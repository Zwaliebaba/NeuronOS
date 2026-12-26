// GateCore/Gate.h
//
// The network gate (Design/Platform.md, "The network gate"; ADR-051): the one process that holds a socket, and the first
// code to read what strangers send. It holds no key of yours. It checks what can be checked without one, hands whole
// messages to the identity broker, and sends what the broker gives it.
//
// It is handed one event at a time and never waits (ADR-045). What it holds is bounded whatever arrives: the pieces of
// messages that have been begun (GateCore/DatagramFilter.h), the messages that are with the broker
// (GateCore/MessageRoom.h) and what the broker asked to have sent (GateCore/DatagramSender.h).
#pragma once

#include "Encoding/PeerAddress.h"
#include "GateCore/DatagramFilter.h"
#include "GateCore/DatagramSender.h"
#include "GateCore/MessageRoom.h"
#include "Ipc/CallEvent.h"
#include "Ipc/ChannelLink.h"
#include "Platform/Event.h"
#include "Platform/Identifiers.h"
#include "Platform/Port.h"
#include "Platform/Program.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace Neuron::GateCore
{

/// What the gate's process ends with.
enum class GateExit : std::uint32_t
{
  Stopped = 0,        // it was asked to
  BadStart = 1,       // its start-up record or its channels are not what the gate is started with
  NoRandomness = 2,   // the platform gave none to make the cookies' secret from
  AddressRefused = 3, // it can't take datagrams at its address: another program does, or the address isn't this machine's
  LauncherGone = 4,   // the launcher closed its channel, or broke the contract on it
  BrokerBroke = 5     // the broker sent what the contract does not allow
};

class Gate final : public Platform::Program
{
public:
  explicit Gate(Platform::Port& _port) noexcept;
  ~Gate() override;

  Gate(const Gate&) = delete;
  Gate& operator=(const Gate&) = delete;
  Gate(Gate&&) = delete;
  Gate& operator=(Gate&&) = delete;

  [[nodiscard]] Platform::NextTurn Start() noexcept override;
  [[nodiscard]] Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override;

private:
  using MessagesWithBroker = std::map<Ipc::OutgoingCallId, MessageRoom::Place>;

  [[nodiscard]] std::optional<GateExit> Begin() noexcept;
  void TakeDatagram(const Platform::DatagramArrived& _arrived) noexcept;
  void PassToBroker(const Encoding::PeerAddress& _from, PassOn _message) noexcept;
  void TellPlaceAnswered(const Encoding::PeerAddress& _from, const Encoding::PlaceName& _place) noexcept;
  void TakePlaces(Ipc::IncomingCallId _call, const Encoding::BrokerToGate& _asked) noexcept;
  void SendQuestions() noexcept;

  void TakeLauncherEvents() noexcept;
  void TakeBrokerEvents() noexcept;
  void TakeBrokerCall(Ipc::CallArrived _call) noexcept;
  void MessageEnded(Ipc::OutgoingCallId _call) noexcept;
  void CloseSocket() noexcept;

  /// Does everything that can be done now, and says when to come back.
  [[nodiscard]] Platform::NextTurn FinishTurn() noexcept;
  void End(GateExit _exit) noexcept;

  Platform::Port& m_port;
  std::unique_ptr<Ipc::ChannelLink> m_launcher;
  std::unique_ptr<Ipc::ChannelLink> m_broker;
  std::optional<Platform::SocketId> m_socket; // while the broker is there
  std::uint16_t m_ownPortNumber = 0;          // where machines on the local network are asked for a place
  std::optional<DatagramFilter> m_filter;
  std::optional<DatagramSender> m_sender;
  MessageRoom m_room;
  MessagesWithBroker m_withBroker;
  std::optional<GateExit> m_exit;
};

} // namespace Neuron::GateCore
