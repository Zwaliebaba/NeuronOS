// GateCore/DatagramSender.cpp
#include "pch.h"
#include "GateCore/DatagramSender.h"
#include "Encoding/Datagram.h"
#include "PCode/Outcome.h"

#include <algorithm>
#include <expected>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::GateCore
{
namespace
{

/// Whether each of these is a datagram as two machines send it. A cookie is not the broker's to make, and neither is a
/// question or an answer about a place: the broker says where it waits and what it asks for (GateCore/Places.h).
[[nodiscard]] bool AreDatagrams(const std::vector<std::vector<std::uint8_t>>& _datagrams) noexcept
{
  return std::ranges::all_of(_datagrams,
                             [](const std::vector<std::uint8_t>& _bytes)
                             {
                               const auto datagram = Encoding::ReadDatagram(_bytes);
                               return datagram && !std::holds_alternative<Encoding::CookieDatagram>(*datagram) &&
                                      !std::holds_alternative<Encoding::SeekDatagram>(*datagram) &&
                                      !std::holds_alternative<Encoding::HereDatagram>(*datagram);
                             });
}

void Answer(Ipc::Connection& _calls, Ipc::IncomingCallId _call, PCode::Outcome _outcome) noexcept
{
  Encoding::BrokerToGateAnswer answer{.outcome = _outcome, .detail = 0, .results = std::nullopt};
  if (_outcome == PCode::Outcome::Done)
  {
    answer.results = Encoding::DatagramsSent{};
  }
  auto record = Encoding::WriteBrokerToGateAnswer(answer);
  // A call that left no room for its answer, or whose connection has closed, is one nobody waits for.
  if (record && !_calls.Answer(_call, std::move(*record)))
  {
    [[maybe_unused]] const auto refused = _calls.Refuse(_call);
  }
}

} // namespace

DatagramSender::DatagramSender(Platform::Port& _port, Platform::SocketId _socket) noexcept
  : m_port(_port),
    m_socket(_socket)
{
}

void DatagramSender::SendOwn(const Platform::UdpAddress& _to, std::span<const std::uint8_t> _datagram) noexcept
{
  if (m_isFull)
  {
    return;
  }
  const auto sent = m_port.SendDatagram(m_socket, _to, _datagram);
  m_isFull = !sent && sent.error() == Platform::PortFault::Full;
}

void DatagramSender::Add(Ipc::IncomingCallId _call, std::uint64_t _deadlineNanoseconds, Encoding::SendDatagrams _send) noexcept
{
  m_asks.push_back({.call = _call, .deadlineNanoseconds = _deadlineNanoseconds, .send = std::move(_send)});
}

void DatagramSender::Cancel(Ipc::IncomingCallId _call, Ipc::Connection& _calls) noexcept
{
  const auto found = std::ranges::find(m_asks, _call, &Ask::call);
  if (found != m_asks.end() && found->nextIndex == 0)
  {
    [[maybe_unused]] const auto refused = _calls.Refuse(_call);
    m_asks.erase(found);
  }
}

void DatagramSender::SendWaiting(DatagramFilter& _filter, Ipc::Connection& _calls) noexcept
{
  while (!m_asks.empty() && !m_isFull)
  {
    Ask& ask = m_asks.front();
    if (ask.nextIndex == 0 && m_port.MonotonicNanoseconds() >= ask.deadlineNanoseconds)
    {
      [[maybe_unused]] const auto refused = _calls.Refuse(ask.call);
    }
    else if (ask.nextIndex == 0 && !AreDatagrams(ask.send.datagrams))
    {
      Answer(_calls, ask.call, PCode::Outcome::Rejected);
    }
    else if (!SendRest(ask, _filter))
    {
      return;
    }
    else
    {
      Answer(_calls, ask.call, ask.isAnyTaken ? PCode::Outcome::Done : PCode::Outcome::Unreachable);
    }
    m_asks.pop_front();
  }
}

void DatagramSender::SocketHasRoom() noexcept
{
  m_isFull = false;
}

bool DatagramSender::SendRest(Ask& _ask, DatagramFilter& _filter) noexcept
{
  const Platform::UdpAddress to{.ipv6 = _ask.send.address.ipv6, .portNumber = _ask.send.address.portNumber};
  while (_ask.nextIndex < _ask.send.datagrams.size())
  {
    const std::vector<std::uint8_t>& bytes = _ask.send.datagrams[_ask.nextIndex];
    if (const auto datagram = Encoding::ReadDatagram(bytes))
    {
      _filter.NoteSent(*datagram, _ask.send.address);
    }
    const auto sent = m_port.SendDatagram(m_socket, to, bytes);
    if (!sent && sent.error() == Platform::PortFault::Full)
    {
      m_isFull = true;
      return false;
    }
    // One the platform would not take for another reason is lost, as it could have been on its way.
    _ask.isAnyTaken = _ask.isAnyTaken || sent.has_value();
    ++_ask.nextIndex;
  }
  return true;
}

} // namespace Neuron::GateCore
