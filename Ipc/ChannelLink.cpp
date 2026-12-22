// Ipc/ChannelLink.cpp
#include "pch.h"
#include "Ipc/ChannelLink.h"

#include <variant>

namespace Neuron::Ipc
{

ChannelLink::ChannelLink(Platform::Port& _port, Platform::ChannelId _channel, const Window& _window) noexcept
  : m_port(_port),
    m_channel(_channel),
    m_connection(_window)
{
}

ChannelLink::~ChannelLink()
{
  Close();
}

Connection& ChannelLink::Calls() noexcept
{
  return m_connection;
}

Platform::ChannelId ChannelLink::Channel() const noexcept
{
  return m_channel;
}

bool ChannelLink::Handle(const Platform::Event& _event) noexcept
{
  const std::uint64_t nowNanoseconds = m_port.MonotonicNanoseconds();
  bool isMine = false;
  if (const auto* message = std::get_if<Platform::MessageArrived>(&_event))
  {
    isMine = message->channel == m_channel;
    if (isMine)
    {
      // Before time passes: an answer that is here is not late.
      m_connection.Receive(message->bytes, nowNanoseconds);
    }
  }
  else if (const auto* writable = std::get_if<Platform::ChannelWritable>(&_event))
  {
    isMine = writable->channel == m_channel;
    m_isFull = m_isFull && !isMine;
  }
  else if (const auto* closed = std::get_if<Platform::ChannelClosed>(&_event))
  {
    isMine = closed->channel == m_channel;
    if (isMine)
    {
      m_connection.Close(CloseReason::OtherEndGone);
    }
  }
  m_connection.PassTime(nowNanoseconds);
  CloseChannelIfOver();
  return isMine;
}

void ChannelLink::SendWaiting() noexcept
{
  while (!m_isFull)
  {
    const auto frame = m_connection.FrameToSend(m_port.MonotonicNanoseconds());
    if (frame.empty())
    {
      return;
    }
    const auto sent = m_port.Send(m_channel, frame);
    if (sent)
    {
      m_connection.FrameSent();
    }
    else if (sent.error() == Platform::PortFault::Full || sent.error() == Platform::PortFault::Closed)
    {
      // Of an end that is gone, answers it had sent may still be on their way: ChannelClosed comes after the last.
      m_isFull = true;
    }
    else
    {
      m_connection.Close(CloseReason::ChannelFailed);
      CloseChannelIfOver();
    }
  }
}

void ChannelLink::Close() noexcept
{
  m_connection.Close(CloseReason::ClosedHere);
  CloseChannelIfOver();
}

void ChannelLink::CloseChannelIfOver() noexcept
{
  if (m_connection.IsClosed() && m_isChannelOpen)
  {
    m_isChannelOpen = false;
    m_port.CloseChannel(m_channel);
  }
}

} // namespace Neuron::Ipc
