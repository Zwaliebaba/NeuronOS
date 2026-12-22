// GateCore/MessageRoom.cpp
#include "pch.h"
#include "GateCore/MessageRoom.h"

namespace Neuron::GateCore
{

bool MessageRoom::HasRoom(const Place& _place) const noexcept
{
  if (m_messageCount >= Encoding::GATE_MESSAGES_WAITING_MAX || m_bytes + _place.bytes > Encoding::GATE_MESSAGE_BYTES_WAITING_MAX)
  {
    return false;
  }
  const auto found = m_ofSender.find(_place.sender);
  const Share share = found == m_ofSender.end() ? Share{} : found->second;
  if (share.messages >= SENDER_MESSAGES_MAX)
  {
    return false;
  }
  switch (_place.standing)
  {
  case Standing::Claimed:
    return m_ofStanding[0] < CLAIMED_MESSAGES_MAX && share.withoutConnection < SENDER_MESSAGES_WITHOUT_CONNECTION_MAX;
  case Standing::Shown:
    return m_ofStanding[1] < SHOWN_MESSAGES_MAX && share.withoutConnection < SENDER_MESSAGES_WITHOUT_CONNECTION_MAX;
  case Standing::Connection:
    return true;
  }
  return false;
}

void MessageRoom::Take(const Place& _place) noexcept
{
  Share& share = m_ofSender[_place.sender];
  ++share.messages;
  share.withoutConnection += _place.standing == Standing::Connection ? 0 : 1;
  ++m_ofStanding[static_cast<std::size_t>(_place.standing)];
  ++m_messageCount;
  m_bytes += _place.bytes;
}

void MessageRoom::GiveBack(const Place& _place) noexcept
{
  const auto found = m_ofSender.find(_place.sender);
  if (found == m_ofSender.end())
  {
    return;
  }
  Share& share = found->second;
  --share.messages;
  share.withoutConnection -= _place.standing == Standing::Connection ? 0 : 1;
  if (share.messages == 0)
  {
    m_ofSender.erase(found);
  }
  --m_ofStanding[static_cast<std::size_t>(_place.standing)];
  --m_messageCount;
  m_bytes -= _place.bytes;
}

std::size_t MessageRoom::MessageCount() const noexcept
{
  return m_messageCount;
}

} // namespace Neuron::GateCore
