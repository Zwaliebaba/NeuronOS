// GateCore/Gate.cpp
#include "pch.h"
#include "GateCore/Gate.h"
#include "Crypto/SecretBytes.h"
#include "Encoding/BrokerGateCalls.h"
#include "Encoding/LauncherRecords.h"
#include "GateCore/Sender.h"
#include "CoreLibrary/LittleEndian.h"
#include "PCode/Outcome.h"

#include <algorithm>
#include <array>
#include <utility>
#include <variant>

namespace Neuron::GateCore
{
namespace
{

/// The launcher asks for one thing at a time.
constexpr Ipc::Window LAUNCHER_WINDOW{
  .callCountMax = 4, .callBytesMax = 4 * Encoding::LAUNCHER_RECORD_BYTES_MAX, .answerBytesMax = 4 * Encoding::LAUNCHER_RECORD_BYTES_MAX};

/// What the broker may have waiting to be sent: room for the bytes of 32 of the largest asks, or of 64 smaller ones.
constexpr Ipc::Window BROKER_WINDOW{
  .callCountMax = 64, .callBytesMax = std::uint64_t{5} << 19u, .answerBytesMax = std::uint64_t{64} << 10u};

/// More than any answer to MessageArrived takes.
constexpr std::uint32_t MESSAGE_ANSWER_BYTES_MAX = 64;

[[nodiscard]] Encoding::PeerAddress PeerAddressOf(const Platform::UdpAddress& _address) noexcept
{
  return {.ipv6 = _address.ipv6, .portNumber = _address.portNumber};
}

/// Sends the question for a place that is due. One at most is. A question that the platform does not take is not sent
/// again: the next goes in a second.
void SendQuestions(Platform::Port& _port, Platform::SocketId _socket, Places& _places) noexcept
{
  while (const auto question = _places.NextQuestion(_port.MonotonicNanoseconds()))
  {
    [[maybe_unused]] const auto sent = _port.SendToLocalNetwork(_socket, question->portNumber, question->datagram);
  }
}

} // namespace

Gate::Gate(Platform::Port& _port) noexcept
  : m_port(_port)
{
}

Gate::~Gate()
{
  CloseSocket();
}

Platform::NextTurn Gate::Start() noexcept
{
  if (const auto exit = Begin())
  {
    End(*exit);
  }
  return FinishTurn();
}

std::optional<GateExit> Gate::Begin() noexcept
{
  const auto start = Encoding::ReadServiceStart(m_port.StartupBytes());
  const auto channels = m_port.StartupChannels();
  if (!start || start->service != Encoding::InstallationProcess::Gate || !start->ownAddress || start->channels.size() != 2 ||
      start->channels[0] != Encoding::InstallationProcess::Launcher || start->channels[1] != Encoding::InstallationProcess::Broker ||
      channels.size() != start->channels.size())
  {
    return GateExit::BadStart;
  }
  m_launcher = std::make_unique<Ipc::ChannelLink>(m_port, channels[0], LAUNCHER_WINDOW);
  m_broker = std::make_unique<Ipc::ChannelLink>(m_port, channels[1], BROKER_WINDOW);

  Crypto::SecretBytes<COOKIE_SECRET_BYTES> secret;
  if (!m_port.FillRandom(secret.Fill()))
  {
    return GateExit::NoRandomness;
  }
  m_filter.emplace(std::move(secret));

  const auto socket = m_port.OpenUdp({.ipv6 = start->ownAddress->ipv6, .portNumber = start->ownAddress->portNumber});
  if (!socket)
  {
    // The commonest mistake in starting an installation, and nobody else can say what is wrong. If the console does not
    // take it, the exit status still says it.
    [[maybe_unused]] const auto written =
      m_port.WriteLine("The network gate can't take datagrams at its address. Another program may be using it.");
    return GateExit::AddressRefused;
  }
  m_socket = *socket;
  m_ownPortNumber = start->ownAddress->portNumber;
  m_sender.emplace(m_port, *socket);
  return std::nullopt;
}

Platform::NextTurn Gate::OnEvent(const Platform::Event& _event) noexcept
{
  if (m_exit || !m_launcher || !m_broker)
  {
    return FinishTurn();
  }
  static_cast<void>(m_launcher->Handle(_event));
  static_cast<void>(m_broker->Handle(_event));
  if (const auto* arrived = std::get_if<Platform::DatagramArrived>(&_event))
  {
    TakeDatagram(*arrived);
  }
  else if (std::holds_alternative<Platform::SocketWritable>(_event))
  {
    if (m_sender)
    {
      m_sender->SocketHasRoom();
    }
  }
  // StopAsked is the launcher's to act on: it stops the services in their order, and asks this one by StopService.
  return FinishTurn();
}

void Gate::TakeDatagram(const Platform::DatagramArrived& _arrived) noexcept
{
  if (!m_filter || !m_sender || m_socket != _arrived.socket)
  {
    return;
  }
  const Encoding::PeerAddress from = PeerAddressOf(_arrived.from);
  Verdict verdict = m_filter->Judge(from, _arrived.bytes, m_port.MonotonicNanoseconds());
  if (const auto* answer = std::get_if<AnswerWith>(&verdict))
  {
    m_sender->SendOwn(_arrived.from, answer->datagram);
  }
  else if (auto* message = std::get_if<PassOn>(&verdict))
  {
    PassToBroker(from, std::move(*message));
  }
  else if (const auto* found = std::get_if<PlaceFound>(&verdict))
  {
    TellPlaceAnswered(from, found->place);
  }
}

void Gate::TellPlaceAnswered(const Encoding::PeerAddress& _from, const Encoding::PlaceName& _place) noexcept
{
  // At most GATE_PLACE_ANSWERS_MAX for one asking (GateCore/Places.h), so these need no room of their own. One that
  // finds no room is lost, and the broker's asking then ends as one that nobody answered.
  auto record = Encoding::WriteGateToBroker(Encoding::PlaceAnswered{.place = _place, .address = _from});
  if (record)
  {
    [[maybe_unused]] const auto called = m_broker->Calls().Call(std::move(*record), MESSAGE_ANSWER_BYTES_MAX, Ipc::NO_DEADLINE);
  }
}

void Gate::TakePlaces(Ipc::IncomingCallId _call, const Encoding::BrokerToGate& _asked) noexcept
{
  if (!m_filter)
  {
    return;
  }
  Places& places = m_filter->LocalPlaces();
  const std::uint64_t now = m_port.MonotonicNanoseconds();
  PCode::Outcome outcome = PCode::Outcome::Done;
  if (const auto* wait = std::get_if<Encoding::WaitAtPlace>(&_asked))
  {
    places.Wait(wait->place, now);
  }
  else if (const auto* ask = std::get_if<Encoding::AskForPlace>(&_asked))
  {
    // Drawn anew for each asking, so that an answer to an earlier one is not taken for this one's.
    std::array<std::uint8_t, sizeof(Encoding::ConnectionId)> drawn{};
    const Encoding::ConnectionId askingId = m_port.FillRandom(drawn) ? CoreLibrary::LoadLe64(drawn.data()) : 0;
    places.Ask(ask->place, m_ownPortNumber, askingId, now);
    if (askingId == 0)
    {
      outcome = PCode::Outcome::Unreachable;
    }
  }
  else
  {
    places.Leave();
  }
  Encoding::BrokerToGateAnswer answer{.outcome = outcome, .detail = 0, .results = std::nullopt};
  if (outcome == PCode::Outcome::Done)
  {
    answer.results = Encoding::PlacesNoted{};
  }
  auto record = Encoding::WriteBrokerToGateAnswer(answer);
  if (record && !m_broker->Calls().Answer(_call, std::move(*record)))
  {
    [[maybe_unused]] const auto refused = m_broker->Calls().Refuse(_call);
  }
}

void Gate::PassToBroker(const Encoding::PeerAddress& _from, PassOn _message) noexcept
{
  auto record = Encoding::WriteGateToBroker(Encoding::MessageArrived{.address = _from, .datagrams = std::move(_message.datagrams)});
  if (!record)
  {
    return;
  }
  const MessageRoom::Place place{.sender = SenderOf(_from), .standing = _message.standing, .bytes = record->size()};
  if (!m_room.HasRoom(place))
  {
    return;
  }
  // It waits on nothing outside this machine, and it can't be taken back: hence no deadline.
  const auto call = m_broker->Calls().Call(std::move(*record), MESSAGE_ANSWER_BYTES_MAX, Ipc::NO_DEADLINE);
  if (call)
  {
    m_room.Take(place);
    m_withBroker.emplace(*call, place);
  }
}

void Gate::TakeLauncherEvents() noexcept
{
  while (auto event = m_launcher->Calls().NextEvent())
  {
    if (const auto* call = std::get_if<Ipc::CallArrived>(&*event))
    {
      const auto asked = Encoding::ReadServiceCall(call->record);
      if (!asked || !std::holds_alternative<Encoding::StopService>(*asked))
      {
        End(GateExit::LauncherGone);
        return;
      }
      [[maybe_unused]] const auto answered = m_launcher->Calls().Answer(call->call, {});
      End(GateExit::Stopped);
    }
    else if (std::holds_alternative<Ipc::ConnectionClosed>(*event))
    {
      End(GateExit::LauncherGone);
    }
  }
}

void Gate::TakeBrokerEvents() noexcept
{
  while (auto event = m_broker->Calls().NextEvent())
  {
    if (auto* call = std::get_if<Ipc::CallArrived>(&*event))
    {
      TakeBrokerCall(std::move(*call));
    }
    else if (const auto* cancel = std::get_if<Ipc::CancelAsked>(&*event))
    {
      if (m_sender)
      {
        m_sender->Cancel(cancel->call, m_broker->Calls());
      }
    }
    else if (const auto* answer = std::get_if<Ipc::AnswerArrived>(&*event))
    {
      // What it says makes no difference here: that it came is what gives the room back.
      MessageEnded(answer->call);
    }
    else if (const auto* ended = std::get_if<Ipc::CallEnded>(&*event))
    {
      MessageEnded(ended->call);
    }
    else if (const auto* closed = std::get_if<Ipc::ConnectionClosed>(&*event))
    {
      if (closed->reason == Ipc::CloseReason::BrokenByOtherEnd)
      {
        End(GateExit::BrokerBroke);
      }
      // Without a broker there is nobody to take a datagram for. The launcher decides what becomes of this process.
      CloseSocket();
    }
  }
}

void Gate::TakeBrokerCall(Ipc::CallArrived _call) noexcept
{
  auto asked = Encoding::ReadBrokerToGate(_call.record);
  if (!asked)
  {
    End(GateExit::BrokerBroke);
    return;
  }
  auto* send = std::get_if<Encoding::SendDatagrams>(&*asked);
  if (send != nullptr && m_sender)
  {
    m_sender->Add(_call.call, _call.deadlineNanoseconds, std::move(*send));
  }
  else if (send == nullptr && m_filter && m_socket)
  {
    TakePlaces(_call.call, *asked);
  }
}

void Gate::MessageEnded(Ipc::OutgoingCallId _call) noexcept
{
  const auto found = m_withBroker.find(_call);
  if (found != m_withBroker.end())
  {
    m_room.GiveBack(found->second);
    m_withBroker.erase(found);
  }
}

void Gate::CloseSocket() noexcept
{
  m_sender.reset();
  m_filter.reset();
  if (m_socket)
  {
    m_port.CloseSocket(*m_socket);
    m_socket.reset();
  }
}

Platform::NextTurn Gate::FinishTurn() noexcept
{
  Platform::NextTurn next;
  if (m_launcher && m_broker)
  {
    TakeLauncherEvents();
    TakeBrokerEvents();
    if (m_filter && m_sender)
    {
      m_filter->PassTime(m_port.MonotonicNanoseconds());
      m_sender->SendWaiting(*m_filter, m_broker->Calls());
      if (m_socket)
      {
        SendQuestions(m_port, *m_socket, m_filter->LocalPlaces());
      }
      next.deadlineNanoseconds = m_filter->NextDeadlineNanoseconds();
    }
    m_launcher->SendWaiting();
    m_broker->SendWaiting();
    next.deadlineNanoseconds =
      std::min({next.deadlineNanoseconds, m_launcher->Calls().NextDeadlineNanoseconds(), m_broker->Calls().NextDeadlineNanoseconds()});
  }
  if (m_exit)
  {
    next.exitStatus = static_cast<std::uint32_t>(*m_exit);
  }
  return next;
}

void Gate::End(GateExit _exit) noexcept
{
  if (!m_exit)
  {
    m_exit = _exit;
  }
}

} // namespace Neuron::GateCore
