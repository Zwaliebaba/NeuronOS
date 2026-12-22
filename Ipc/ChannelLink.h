// Ipc/ChannelLink.h
//
// A Connection joined to one channel of a port (ADR-044). A process is one thread around one Wait (ADR-025), and does
// this in each round, for every link it holds:
//
//   wait until the earliest NextDeadlineNanoseconds
//   Handle the event
//   take each NextEvent of the connection, and make calls and answers as they ask for
//   SendWaiting
//
// A link reads whatever arrives, always: the window is what bounds that, so two processes that each have more to send
// than the other's channel takes can't come to a stop.
#pragma once

#include "Ipc/Connection.h"
#include "Platform/Event.h"
#include "Platform/Identifiers.h"
#include "Platform/Port.h"

namespace Neuron::Ipc
{

class ChannelLink
{
public:
  /// Takes the channel over: the link closes it, and nothing else sends on it. The port outlives the link.
  ChannelLink(Platform::Port& _port, Platform::ChannelId _channel, const Window& _window) noexcept;
  ~ChannelLink();

  ChannelLink(const ChannelLink&) = delete;
  ChannelLink& operator=(const ChannelLink&) = delete;
  ChannelLink(ChannelLink&&) = delete;
  ChannelLink& operator=(ChannelLink&&) = delete;

  /// The calls and answers themselves.
  [[nodiscard]] Connection& Calls() noexcept;

  [[nodiscard]] Platform::ChannelId Channel() const noexcept;

  /// Takes an event of the port, and lets time pass in the connection whatever the event is. True if it was this
  /// channel's.
  bool Handle(const Platform::Event& _event) noexcept;

  /// Sends what waits, as far as the channel takes it. Once the channel is full, it goes on after ChannelWritable.
  void SendWaiting() noexcept;

  /// Closes the channel and ends every call. What the channel had taken is still sent.
  void Close() noexcept;

private:
  void CloseChannelIfOver() noexcept;

  Platform::Port& m_port;
  Platform::ChannelId m_channel;
  Connection m_connection;
  bool m_isFull = false;
  bool m_isChannelOpen = true;
};

} // namespace Neuron::Ipc
