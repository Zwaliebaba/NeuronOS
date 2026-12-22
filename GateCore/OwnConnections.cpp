// GateCore/OwnConnections.cpp
#include "pch.h"
#include "GateCore/OwnConnections.h"

#include <variant>

namespace Neuron::GateCore
{

void OwnConnections::NoteSent(const Encoding::Datagram& _datagram, const Encoding::PeerAddress& _to) noexcept
{
  if (const auto* knock = std::get_if<Encoding::KnockDatagram>(&_datagram))
  {
    Note(knock->starterId, OwnRole::Starter, _to);
  }
  else if (const auto* hello = std::get_if<Encoding::HelloDatagram>(&_datagram))
  {
    Note(hello->starterId, OwnRole::Starter, _to);
  }
  else if (const auto* reply = std::get_if<Encoding::ReplyDatagram>(&_datagram))
  {
    Note(reply->answererId, OwnRole::Answerer, _to);
  }
}

bool OwnConnections::IsAt(Encoding::ConnectionId _id, OwnRole _role, const Encoding::PeerAddress& _address) const noexcept
{
  const auto found = m_connections.find(_id);
  return found != m_connections.end() && found->second.role == _role && found->second.address == _address;
}

bool OwnConnections::Use(Encoding::ConnectionId _id) noexcept
{
  const auto found = m_connections.find(_id);
  if (found == m_connections.end())
  {
    return false;
  }
  found->second.lastUse = ++m_useCount;
  return true;
}

std::size_t OwnConnections::Count() const noexcept
{
  return m_connections.size();
}

void OwnConnections::Note(Encoding::ConnectionId _id, OwnRole _role, const Encoding::PeerAddress& _address) noexcept
{
  if (!m_connections.contains(_id))
  {
    MakeRoom(_role, SenderOf(_address));
  }
  m_connections[_id] = {.role = _role, .address = _address, .lastUse = ++m_useCount};
}

void OwnConnections::MakeRoom(OwnRole _role, const Sender& _sender) noexcept
{
  auto oldest = m_connections.end();
  auto oldestOfSender = m_connections.end();
  std::size_t answeredOfSender = 0;
  for (auto each = m_connections.begin(); each != m_connections.end(); ++each)
  {
    if (oldest == m_connections.end() || each->second.lastUse < oldest->second.lastUse)
    {
      oldest = each;
    }
    if (each->second.role == OwnRole::Answerer && SenderOf(each->second.address) == _sender)
    {
      ++answeredOfSender;
      if (oldestOfSender == m_connections.end() || each->second.lastUse < oldestOfSender->second.lastUse)
      {
        oldestOfSender = each;
      }
    }
  }
  if (_role == OwnRole::Answerer && answeredOfSender >= ANSWERED_PER_SENDER_MAX)
  {
    m_connections.erase(oldestOfSender);
  }
  else if (m_connections.size() >= OWN_CONNECTIONS_MAX)
  {
    m_connections.erase(oldest);
  }
}

} // namespace Neuron::GateCore
