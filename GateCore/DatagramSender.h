// GateCore/DatagramSender.h
//
// The way out of the gate's one socket (ADR-051). What the broker asks to have sent goes in the order it asked, and an
// ask is answered once the platform has taken all of it. When the platform takes no more, what is left waits here, and no
// more of it than the window that the gate states for the broker.
//
// The gate's own answers to strangers wait nowhere: one that the platform has no room for is dropped, so strangers can't
// fill a queue the broker is behind.
#pragma once

#include "Encoding/BrokerGateCalls.h"
#include "GateCore/DatagramFilter.h"
#include "Ipc/Connection.h"
#include "Platform/Identifiers.h"
#include "Platform/Port.h"
#include "Platform/UdpAddress.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <span>

namespace Neuron::GateCore
{

class DatagramSender
{
public:
  /// The port outlives it, and whoever made it closes the socket.
  DatagramSender(Platform::Port& _port, Platform::SocketId _socket) noexcept;

  /// Sends an answer of the gate's own, or drops it.
  void SendOwn(const Platform::UdpAddress& _to, std::span<const std::uint8_t> _datagram) noexcept;

  /// Puts what the broker asks for in its place.
  void Add(Ipc::IncomingCallId _call, std::uint64_t _deadlineNanoseconds, Encoding::SendDatagrams _send) noexcept;

  /// The broker no longer wants this. If none of it has been sent, none is.
  void Cancel(Ipc::IncomingCallId _call, Ipc::Connection& _calls) noexcept;

  /// Sends as much as the platform takes and answers each ask that is finished. `_filter` learns from each datagram.
  void SendWaiting(DatagramFilter& _filter, Ipc::Connection& _calls) noexcept;

  /// The platform has room again.
  void SocketHasRoom() noexcept;

private:
  struct Ask
  {
    Ipc::IncomingCallId call{};
    std::uint64_t deadlineNanoseconds = 0;
    Encoding::SendDatagrams send;
    std::size_t nextIndex = 0;
    bool isAnyTaken = false;
  };

  /// Sends the rest of an ask. False when the platform has no room for all of it.
  [[nodiscard]] bool SendRest(Ask& _ask, DatagramFilter& _filter) noexcept;

  Platform::Port& m_port;
  Platform::SocketId m_socket;
  std::deque<Ask> m_asks;
  bool m_isFull = false;
};

} // namespace Neuron::GateCore
