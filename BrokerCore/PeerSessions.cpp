// BrokerCore/PeerSessions.cpp
#include "pch.h"
#include "BrokerCore/PeerSessions.h"

#include <algorithm>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{
namespace
{

/// What a gate that takes nothing may leave waiting here. More is dropped, as the network may drop any datagram, and the
/// session sends again what mattered.
constexpr std::size_t SENDS_WAITING_MAX = 64;
constexpr std::uint32_t SENT_ANSWER_BYTES_MAX = 256;
/// A datagram that has waited this long is of no use any more: the session has given it up for lost.
constexpr std::uint64_t SEND_NANOSECONDS = 1'000'000'000;

} // namespace

PortRandomness::PortRandomness(Platform::Port& _port) noexcept
  : m_port(_port)
{
}

bool PortRandomness::Fill(std::span<std::uint8_t> _outBytes) noexcept
{
  return m_port.FillRandom(_outBytes).has_value();
}

PeerSessions::PeerSessions(Platform::Port& _port, Neighbor& _gate, const SessionSelf& _self,
                           const std::optional<Encoding::PeerAddress>& _peerAddress, OnRequest&& _onRequest) noexcept
  : m_port(_port),
    m_gate(_gate),
    m_randomness(_port),
    m_proofs(_port, _self),
    m_endpoint(_self.Name(), m_proofs, m_randomness),
    m_peerAddress(_peerAddress),
    m_onRequest(std::move(_onRequest))
{
}

void PeerSessions::SetPeers(std::span<const Crypto::Hash256> _devices) noexcept
{
  m_devices.assign(_devices.begin(), _devices.end());
  TellEndpoint();
}

void PeerSessions::SetMachines(std::span<const Encoding::KnownMachine> _machines) noexcept
{
  std::vector<Encoding::KeyGroup> keys;
  m_machineAddresses.clear();
  for (const Encoding::KnownMachine& machine : _machines.first(std::min(_machines.size(), Encoding::KNOWN_MACHINES_MAX)))
  {
    if (const auto name = Encoding::NameOf(machine.keys))
    {
      m_machineAddresses[*name] = machine.address;
      keys.push_back(machine.keys);
    }
  }
  m_proofs.SetMachines(keys);
  TellEndpoint();
}

void PeerSessions::TellEndpoint() noexcept
{
  // The proofs say which of the machines are peers now: one whose keys the log names is a device or nobody.
  const std::vector<Crypto::Hash256> machines = m_proofs.Machines();
  std::vector<Session::PeerName> peers;
  peers.reserve(m_devices.size() + machines.size() + m_lifted.size() + 1);
  for (const Crypto::Hash256& device : m_devices)
  {
    peers.push_back({.kind = Session::PeerKind::Device, .name = device});
  }
  for (const Crypto::Hash256& machine : machines)
  {
    peers.push_back({.kind = Session::PeerKind::Machine, .name = machine});
  }
  for (const Crypto::Hash256& device : m_lifted)
  {
    peers.push_back({.kind = Session::PeerKind::Lifted, .name = device});
  }
  if (m_approver)
  {
    peers.push_back(APPROVER);
  }
  m_endpoint.SetPeers(peers);
  std::erase_if(m_there, [&peers](const Session::PeerName& _peer) { return std::ranges::find(peers, _peer) == peers.end(); });
  m_isDue = true;
}

bool PeerSessions::HasAddress() const noexcept
{
  return m_peerAddress.has_value();
}

void PeerSessions::SetQuiet(bool _isQuiet) noexcept
{
  m_isQuiet = _isQuiet;
}

bool PeerSessions::Ask(const Crypto::Hash256& _device, std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds,
                       OnEnded&& _onEnded) noexcept
{
  return !m_isQuiet && m_peerAddress &&
         Ask({.kind = Session::PeerKind::Device, .name = _device}, *m_peerAddress, std::move(_request), _deadlineNanoseconds,
             std::move(_onEnded));
}

bool PeerSessions::Reach(const Crypto::Hash256& _device, std::uint64_t _deadlineNanoseconds, OnReached&& _onReached) noexcept
{
  return !m_isQuiet && m_peerAddress &&
         Reach({.kind = Session::PeerKind::Device, .name = _device}, *m_peerAddress, _deadlineNanoseconds, std::move(_onReached));
}

bool PeerSessions::AskMachine(const Crypto::Hash256& _machine, std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds,
                              OnEnded&& _onEnded) noexcept
{
  const auto address = m_machineAddresses.find(_machine);
  return address != m_machineAddresses.end() && Ask({.kind = Session::PeerKind::Machine, .name = _machine}, address->second,
                                                    std::move(_request), _deadlineNanoseconds, std::move(_onEnded));
}

bool PeerSessions::ReachMachine(const Crypto::Hash256& _machine, std::uint64_t _deadlineNanoseconds, OnReached&& _onReached) noexcept
{
  const auto address = m_machineAddresses.find(_machine);
  return address != m_machineAddresses.end() &&
         Reach({.kind = Session::PeerKind::Machine, .name = _machine}, address->second, _deadlineNanoseconds, std::move(_onReached));
}

bool PeerSessions::Ask(const Session::PeerName& _peer, const Encoding::PeerAddress& _address, std::vector<std::uint8_t>&& _request,
                       std::uint64_t _deadlineNanoseconds, OnEnded&& _onEnded) noexcept
{
  const auto asked = m_endpoint.Ask(_peer, _address, std::move(_request), _deadlineNanoseconds, m_port.MonotonicNanoseconds());
  if (!asked)
  {
    return false;
  }
  m_asked[*asked] = {_peer, std::move(_onEnded)};
  m_isDue = true;
  return true;
}

bool PeerSessions::Reach(const Session::PeerName& _peer, const Encoding::PeerAddress& _address, std::uint64_t _deadlineNanoseconds,
                         OnReached&& _onReached) noexcept
{
  const auto asked = m_endpoint.Reach(_peer, _address, _deadlineNanoseconds, m_port.MonotonicNanoseconds());
  if (!asked)
  {
    return false;
  }
  m_reaching[*asked] = {_peer, std::move(_onReached)};
  m_isDue = true;
  return true;
}

void PeerSessions::OpenPairing(bool _isOpen) noexcept
{
  m_proofs.SetPairingOpen(_isOpen);
  m_endpoint.SetOpenKind(Session::PeerKind::Pairing, _isOpen);
  m_isDue = true;
}

void PeerSessions::KeepPairingPeer(const Crypto::Hash256& _machine) noexcept
{
  m_endpoint.Keep({.kind = Session::PeerKind::Pairing, .name = _machine});
}

void PeerSessions::OpenReading(bool _isOpen) noexcept
{
  m_proofs.SetReadingOpen(_isOpen);
  m_endpoint.SetOpenKind(Session::PeerKind::Reader, _isOpen);
  m_isDue = true;
}

void PeerSessions::KeepReader(const Crypto::Hash256& _machine) noexcept
{
  m_endpoint.Keep({.kind = Session::PeerKind::Reader, .name = _machine});
}

void PeerSessions::DismissReader(const Crypto::Hash256& _machine) noexcept
{
  m_endpoint.Dismiss({.kind = Session::PeerKind::Reader, .name = _machine});
  m_isDue = true;
}

bool PeerSessions::IsReaderConnected(const Crypto::Hash256& _machine) const noexcept
{
  return m_endpoint.HasConnection({.kind = Session::PeerKind::Reader, .name = _machine});
}

void PeerSessions::SetLifted(std::span<const Crypto::Hash256> _devices) noexcept
{
  if (!std::ranges::equal(m_lifted, _devices))
  {
    m_lifted.assign(_devices.begin(), _devices.end());
    TellEndpoint();
  }
}

bool PeerSessions::AskLifted(const Crypto::Hash256& _device, std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds,
                             OnEnded&& _onEnded) noexcept
{
  return !m_isQuiet && m_peerAddress && std::ranges::find(m_lifted, _device) != m_lifted.end() &&
         Ask({.kind = Session::PeerKind::Lifted, .name = _device}, *m_peerAddress, std::move(_request), _deadlineNanoseconds,
             std::move(_onEnded));
}

void PeerSessions::SetApprover(const std::optional<Encoding::PeerAddress>& _address) noexcept
{
  m_approver = _address;
  m_proofs.SetJoining(_address.has_value());
  TellEndpoint();
}

const std::optional<Crypto::Hash256>& PeerSessions::ApproverKeys() const noexcept
{
  return m_proofs.ApproverKeys();
}

bool PeerSessions::AskApprover(std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds, OnEnded&& _onEnded) noexcept
{
  return m_approver && Ask(APPROVER, *m_approver, std::move(_request), _deadlineNanoseconds, std::move(_onEnded));
}

void PeerSessions::Answer(const Session::Exchange& _exchange, std::vector<std::uint8_t>&& _answer,
                          std::uint64_t _deadlineNanoseconds) noexcept
{
  // Where it can't be sent the asker's request times out, which is true.
  static_cast<void>(m_endpoint.Answer(_exchange, std::move(_answer), _deadlineNanoseconds));
  m_isDue = true;
}

void PeerSessions::End(const Session::Exchange& _exchange) noexcept
{
  m_endpoint.End(_exchange);
  m_isDue = true;
}

bool PeerSessions::WasThere(const Crypto::Hash256& _device) const noexcept
{
  return m_there.contains({.kind = Session::PeerKind::Device, .name = _device});
}

bool PeerSessions::WasMachineThere(const Crypto::Hash256& _machine) const noexcept
{
  return m_there.contains({.kind = Session::PeerKind::Machine, .name = _machine});
}

void PeerSessions::Receive(const Encoding::MessageArrived& _message) noexcept
{
  m_endpoint.Receive(_message.address, _message.datagrams, m_port.MonotonicNanoseconds());
  m_isDue = true;
}

void PeerSessions::Turn() noexcept
{
  m_isDue = false;
  m_endpoint.Advance(m_port.MonotonicNanoseconds());
  SendDatagrams();
  for (Session::SessionEvent& event : m_endpoint.TakeEvents())
  {
    Tell(std::move(event));
  }
}

void PeerSessions::Tell(Session::SessionEvent&& _event) noexcept
{
  const auto note = [this](const Session::PeerName& _device, bool _isThere)
  {
    if (_isThere)
    {
      m_there.insert(_device);
    }
    else
    {
      m_there.erase(_device);
    }
  };
  if (auto* arrived = std::get_if<Session::RequestArrived>(&_event))
  {
    note(arrived->peer, true);
    m_onRequest(std::move(*arrived));
  }
  else if (auto* ended = std::get_if<Session::RequestEnded>(&_event))
  {
    auto asked = m_asked.extract(ended->id);
    if (!asked.empty())
    {
      note(asked.mapped().peer, ended->outcome == Session::RequestOutcome::Answered);
      asked.mapped().onEnded(ended->outcome, std::move(ended->answer));
    }
  }
  else if (const auto* reached = std::get_if<Session::ReachEnded>(&_event))
  {
    auto reaching = m_reaching.extract(reached->id);
    if (!reaching.empty())
    {
      note(reaching.mapped().peer, reached->isReached);
      reaching.mapped().onReached(reached->isReached);
    }
  }
}

void PeerSessions::SendDatagrams() noexcept
{
  std::vector<Session::OutgoingDatagram> datagrams = m_endpoint.TakeDatagrams();
  for (std::size_t next = 0; next < datagrams.size();)
  {
    Encoding::SendDatagrams send{.address = datagrams[next].address, .datagrams = {}};
    while (next < datagrams.size() && datagrams[next].address == send.address && send.datagrams.size() < Encoding::GATE_DATAGRAMS_MAX)
    {
      send.datagrams.push_back(std::move(datagrams[next].bytes));
      ++next;
    }
    auto record = Encoding::WriteBrokerToGate(send);
    if (record && m_gate.WaitingCount() < SENDS_WAITING_MAX)
    {
      m_gate.Call(std::move(*record), SENT_ANSWER_BYTES_MAX, m_port.MonotonicNanoseconds() + SEND_NANOSECONDS,
                  [](CallResult&&)
                  {
                    // What became of it shows in whether the other machine answers.
                  });
    }
  }
}

std::uint64_t PeerSessions::NextWakeNanoseconds() const noexcept
{
  return m_isDue ? 0 : m_endpoint.NextWakeNanoseconds();
}

} // namespace Neuron::BrokerCore
