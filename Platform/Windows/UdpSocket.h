// Platform/Windows/UdpSocket.h
//
// One UDP socket of the Windows port (ADR-025): the receives it keeps posted on the port's completion port, and the
// datagrams SendDatagram accepted that the platform has not yet taken. Only the port includes this header.
#pragma once

#include "Platform/Windows/WindowsSdk.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include "Platform/Event.h"
#include "Platform/Identifiers.h"
#include "Platform/PortFault.h"
#include "Platform/UdpAddress.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::Platform
{

/// How many receives a socket keeps posted, each with room for the largest datagram.
inline constexpr std::size_t UDP_RECEIVE_COUNT = 4;
/// How many datagrams may wait to be sent on one socket, whatever their size: the bytes' ceiling alone would not bound
/// how many empty ones are held (AGENTS.md R16).
inline constexpr std::size_t UDP_DATAGRAM_COUNT_IN_FLIGHT_MAX = 1024;

/// Holds everything the platform writes into while an operation is in flight, so it is not freed until Idle says that
/// none is: Close asks for that, and the completions that follow bring it about.
class UdpSocket
{
public:
  /// A socket bound to the address, with its receives posted and their completions going to _completionPort under
  /// _completionKey.
  [[nodiscard]] static std::expected<std::unique_ptr<UdpSocket>, PortFault> Open(SocketId _id, const UdpAddress& _bind,
                                                                                 HANDLE _completionPort, ULONG_PTR _completionKey) noexcept;

  UdpSocket(SocketId _id, SOCKET _socket, bool _ipv4) noexcept;
  ~UdpSocket();

  UdpSocket(const UdpSocket&) = delete;
  UdpSocket& operator=(const UdpSocket&) = delete;
  UdpSocket(UdpSocket&&) = delete;
  UdpSocket& operator=(UdpSocket&&) = delete;

  [[nodiscard]] std::expected<void, PortFault> Send(const UdpAddress& _to, std::span<const std::uint8_t> _bytes) noexcept;

  /// Posts every receive that is not: the one whose datagram the last Wait returned, so that its bytes stayed as they
  /// were until now, and any that could not be posted before.
  void PostReceives() noexcept;

  /// Closes the platform's socket. Every operation in flight then completes, and nothing more arrives.
  void Close() noexcept;

  /// Whether no operation is in flight, so that the platform holds nothing of this socket's.
  [[nodiscard]] bool Idle() const noexcept;
  [[nodiscard]] bool Closed() const noexcept;

  /// Whether the operation a completion names is this socket's.
  [[nodiscard]] bool Owns(const OVERLAPPED& _overlapped) const noexcept;

  /// What one finished operation means, if it means anything to the process.
  [[nodiscard]] std::optional<Event> OnCompleted(OVERLAPPED& _overlapped, DWORD _transferredBytes, DWORD _error) noexcept;

  /// The same operation's end, once the port is closing and no event will be reported.
  void Retire(OVERLAPPED& _overlapped) noexcept;

private:
  /// One receive or send. The platform is handed the OVERLAPPED, and what it was given stays here until it completes.
  struct Operation : OVERLAPPED
  {
    bool receive = false;
    bool inFlight = false;
    sockaddr_storage address{};
    int addressBytes = 0;
    DWORD flags = 0;
    std::vector<std::uint8_t> bytes;
  };

  void PostReceive(Operation& _operation) noexcept;
  void DropSend(const Operation& _operation) noexcept;

  SocketId m_id;
  SOCKET m_socket;
  bool m_ipv4;
  std::array<Operation, UDP_RECEIVE_COUNT> m_receives{};
  std::vector<std::unique_ptr<Operation>> m_sends;
  std::size_t m_sendingBytes = 0;
  bool m_toldFull = false;
  // Receives that failed one after another without a datagram between them.
  std::uint32_t m_failedReceiveCount = 0;
};

} // namespace Neuron::Platform
