// BrokerCore/PeerSessions.cpp
#include "pch.h"
#include "BrokerCore/PeerSessions.h"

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

PeerSessions::PeerSessions(Platform::Port& _port, Neighbor& _gate, const LocalIdentity& _identity,
                           const std::optional<Encoding::PeerAddress>& _peerAddress, OnRequest&& _onRequest) noexcept
  : m_port(_port),
    m_gate(_gate),
    m_randomness(_port),
    m_proofs(_port, _identity),
    m_endpoint(_identity.Self(), m_proofs, m_randomness),
    m_peerAddress(_peerAddress),
    m_onRequest(std::move(_onRequest))
{
}

void PeerSessions::SetPeers(std::span<const Crypto::Hash256> _devices) noexcept
{
  m_endpoint.SetPeers(_devices);
  m_isDue = true;
}

bool PeerSessions::HasAddress() const noexcept
{
  return m_peerAddress.has_value();
}

bool PeerSessions::Ask(const Crypto::Hash256& _device, std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds,
                       OnEnded&& _onEnded) noexcept
{
  if (!m_peerAddress)
  {
    return false;
  }
  const auto asked = m_endpoint.Ask(_device, *m_peerAddress, std::move(_request), _deadlineNanoseconds, m_port.MonotonicNanoseconds());
  if (!asked)
  {
    return false;
  }
  m_asked[*asked] = {_device, std::move(_onEnded)};
  m_isDue = true;
  return true;
}

bool PeerSessions::Reach(const Crypto::Hash256& _device, std::uint64_t _deadlineNanoseconds, OnReached&& _onReached) noexcept
{
  if (!m_peerAddress)
  {
    return false;
  }
  const auto asked = m_endpoint.Reach(_device, *m_peerAddress, _deadlineNanoseconds, m_port.MonotonicNanoseconds());
  if (!asked)
  {
    return false;
  }
  m_reaching[*asked] = {_device, std::move(_onReached)};
  m_isDue = true;
  return true;
}

void PeerSessions::Answer(const Session::Exchange& _exchange, std::vector<std::uint8_t>&& _answer,
                          std::uint64_t _deadlineNanoseconds) noexcept
{
  // Where it can't be sent the asker's request times out, which is true.
  static_cast<void>(m_endpoint.Answer(_exchange, std::move(_answer), _deadlineNanoseconds));
  m_isDue = true;
}

bool PeerSessions::WasThere(const Crypto::Hash256& _device) const noexcept
{
  return m_there.contains(_device);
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
  const auto note = [this](const Crypto::Hash256& _device, bool _isThere)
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
    note(arrived->device, true);
    m_onRequest(std::move(*arrived));
  }
  else if (auto* ended = std::get_if<Session::RequestEnded>(&_event))
  {
    auto asked = m_asked.extract(ended->id);
    if (!asked.empty())
    {
      note(asked.mapped().device, ended->outcome == Session::RequestOutcome::Answered);
      asked.mapped().onEnded(ended->outcome, std::move(ended->answer));
    }
  }
  else if (const auto* reached = std::get_if<Session::ReachEnded>(&_event))
  {
    auto reaching = m_reaching.extract(reached->id);
    if (!reaching.empty())
    {
      note(reaching.mapped().device, reached->isReached);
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
