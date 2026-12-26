// Platform/Windows/UdpSocket.cpp
//
// UDP on Windows (ADR-025): one overlapped socket, IPv6 and IPv4 at once unless it is bound to an IPv4 address, with
// its receives and sends completing through the port's completion port.
#include "pch.h"

#include "Platform/Windows/UdpSocket.h"

#include "Platform/Port.h"

#include <mswsock.h>
#include <mstcpip.h>

#include <algorithm>
#include <bit>
#include <cstring>
#include <utility>

#pragma comment(lib, "ws2_32.lib")

namespace Neuron::Platform
{

namespace
{

// A receive that keeps failing with nothing arriving is left until the next Wait, rather than tried without end.
constexpr std::uint32_t FAILED_RECEIVE_COUNT_MAX = 16;
constexpr std::size_t IPV4_MAPPED_OFFSET = IPV6_ADDRESS_BYTES - IPV4_ADDRESS_BYTES;

/// What a socket's error says, as the contract says it.
PortFault SocketFaultOf(int _error) noexcept
{
  switch (_error)
  {
  case WSAEACCES:
    return PortFault::Denied;
  case WSAENOBUFS:
  case WSAEMFILE:
  case WSA_NOT_ENOUGH_MEMORY:
    return PortFault::Exhausted;
  default:
    return PortFault::Failed;
  }
}

/// The address as the platform takes it, and how many bytes of _out it is.
int ToPlatform(const UdpAddress& _address, bool _ipv4, sockaddr_storage& _out) noexcept
{
  _out = sockaddr_storage{};
  if (_ipv4)
  {
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(_address.portNumber);
    std::memcpy(&address.sin_addr, _address.ipv6.data() + IPV4_MAPPED_OFFSET, IPV4_ADDRESS_BYTES);
    std::memcpy(&_out, &address, sizeof(address));
    return static_cast<int>(sizeof(address));
  }
  sockaddr_in6 address{};
  address.sin6_family = AF_INET6;
  address.sin6_port = htons(_address.portNumber);
  std::memcpy(&address.sin6_addr, _address.ipv6.data(), IPV6_ADDRESS_BYTES);
  std::memcpy(&_out, &address, sizeof(address));
  return static_cast<int>(sizeof(address));
}

UdpAddress FromPlatform(const sockaddr_storage& _address) noexcept
{
  if (_address.ss_family == AF_INET)
  {
    sockaddr_in address{};
    std::memcpy(&address, &_address, sizeof(address));
    std::array<std::uint8_t, IPV4_ADDRESS_BYTES> octets{};
    std::memcpy(octets.data(), &address.sin_addr, IPV4_ADDRESS_BYTES);
    return Ipv4Address(octets, ntohs(address.sin_port));
  }
  sockaddr_in6 address{};
  std::memcpy(&address, &_address, sizeof(address));
  UdpAddress from{};
  std::memcpy(from.ipv6.data(), &address.sin6_addr, IPV6_ADDRESS_BYTES);
  from.portNumber = ntohs(address.sin6_port);
  return from;
}

/// Whether an address to bind is an IPv4 address, or IPv4's "any", both of which take an IPv4 socket.
bool BindsIpv4(const UdpAddress& _bind) noexcept
{
  return IsIpv4(_bind);
}

/// Turns off the platform's report of an ICMP error for an earlier datagram, which would otherwise fail a receive that
/// has nothing to do with it (ADR-025).
bool IgnoreIcmp(SOCKET _socket, DWORD _control) noexcept
{
  BOOL report = FALSE;
  DWORD returnedBytes = 0;
  return WSAIoctl(_socket, _control, &report, sizeof(report), nullptr, 0, &returnedBytes, nullptr, nullptr) == 0;
}

bool Configure(SOCKET _socket, const UdpAddress& _bind, bool _ipv4) noexcept
{
  // No other process may bind the same address and take this socket's datagrams.
  const BOOL exclusive = TRUE;
  if (setsockopt(_socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive)) != 0)
    return false;
  const DWORD v6Only = FALSE;
  if (!_ipv4 && setsockopt(_socket, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<const char*>(&v6Only), sizeof(v6Only)) != 0)
    return false;
  if (!IgnoreIcmp(_socket, SIO_UDP_CONNRESET) || !IgnoreIcmp(_socket, SIO_UDP_NETRESET))
    return false;
  // Port::SendToLocalNetwork sends to every machine on the link, which the platform refuses a socket that did not say
  // it would. A socket that may not say so is still a socket: it then fails that one send, and nothing else.
  const BOOL broadcast = TRUE;
  static_cast<void>(setsockopt(_socket, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&broadcast), sizeof(broadcast)));
  sockaddr_storage address{};
  const int addressBytes = ToPlatform(_bind, _ipv4, address);
  return bind(_socket, reinterpret_cast<const sockaddr*>(&address), addressBytes) == 0;
}

} // namespace

std::expected<std::unique_ptr<UdpSocket>, PortFault> UdpSocket::Open(SocketId _id, const UdpAddress& _bind, HANDLE _completionPort,
                                                                     ULONG_PTR _completionKey) noexcept
{
  const bool ipv4 = BindsIpv4(_bind);
  const SOCKET created =
    WSASocketW(ipv4 ? AF_INET : AF_INET6, SOCK_DGRAM, IPPROTO_UDP, nullptr, 0, WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
  if (created == INVALID_SOCKET)
    return std::unexpected(SocketFaultOf(WSAGetLastError()));
  auto opened = std::make_unique<UdpSocket>(_id, created, ipv4);
  if (!Configure(created, _bind, ipv4))
    return std::unexpected(SocketFaultOf(WSAGetLastError()));
  if (CreateIoCompletionPort(std::bit_cast<HANDLE>(created), _completionPort, _completionKey, 0) == nullptr)
    return std::unexpected(PortFault::Exhausted);
  opened->PostReceives();
  return opened;
}

UdpSocket::UdpSocket(SocketId _id, SOCKET _socket, bool _ipv4) noexcept
  : m_id(_id),
    m_socket(_socket),
    m_ipv4(_ipv4)
{
  for (Operation& operation : m_receives)
  {
    operation.receive = true;
    operation.bytes.resize(UDP_DATAGRAM_BYTES_MAX);
  }
}

UdpSocket::~UdpSocket()
{
  Close();
}

std::expected<void, PortFault> UdpSocket::Send(const UdpAddress& _to, std::span<const std::uint8_t> _bytes) noexcept
{
  if (_bytes.size() > UDP_DATAGRAM_BYTES_MAX || _to.portNumber == 0 || (m_ipv4 && !IsIpv4(_to)))
    return std::unexpected(PortFault::Invalid);
  if (m_sends.size() >= UDP_DATAGRAM_COUNT_IN_FLIGHT_MAX || m_sendingBytes + _bytes.size() > UDP_BYTES_IN_FLIGHT_MAX)
  {
    m_toldFull = true;
    return std::unexpected(PortFault::Full);
  }

  auto operation = std::make_unique<Operation>();
  operation->bytes.assign(_bytes.begin(), _bytes.end());
  operation->addressBytes = ToPlatform(_to, m_ipv4, operation->address);
  WSABUF buffer{static_cast<ULONG>(operation->bytes.size()), reinterpret_cast<char*>(operation->bytes.data())};
  if (WSASendTo(m_socket, &buffer, 1, nullptr, 0, reinterpret_cast<const sockaddr*>(&operation->address), operation->addressBytes,
                operation.get(), nullptr) != 0)
  {
    const int error = WSAGetLastError();
    if (error != WSA_IO_PENDING)
      return std::unexpected(SocketFaultOf(error));
  }
  // A send that finished at once has a completion too, and is held until it arrives.
  operation->inFlight = true;
  m_sendingBytes += operation->bytes.size();
  m_sends.push_back(std::move(operation));
  return {};
}

void UdpSocket::PostReceives() noexcept
{
  for (Operation& operation : m_receives)
    if (!operation.inFlight)
      PostReceive(operation);
}

void UdpSocket::PostReceive(Operation& _operation) noexcept
{
  if (Closed())
    return;
  static_cast<OVERLAPPED&>(_operation) = OVERLAPPED{};
  _operation.addressBytes = static_cast<int>(sizeof(_operation.address));
  _operation.flags = 0;
  WSABUF buffer{static_cast<ULONG>(_operation.bytes.size()), reinterpret_cast<char*>(_operation.bytes.data())};
  if (WSARecvFrom(m_socket, &buffer, 1, nullptr, &_operation.flags, reinterpret_cast<sockaddr*>(&_operation.address),
                  &_operation.addressBytes, &_operation, nullptr) != 0)
  {
    // A datagram that was cut short completes like any other; anything else but pending has no completion, and the
    // receive is posted again by the next Wait.
    const int error = WSAGetLastError();
    if (error != WSA_IO_PENDING && error != WSAEMSGSIZE)
      return;
  }
  _operation.inFlight = true;
}

void UdpSocket::Close() noexcept
{
  if (m_socket == INVALID_SOCKET)
    return;
  closesocket(m_socket);
  m_socket = INVALID_SOCKET;
}

bool UdpSocket::Idle() const noexcept
{
  return m_sends.empty() && std::ranges::none_of(m_receives, [](const Operation& _operation) { return _operation.inFlight; });
}

bool UdpSocket::Closed() const noexcept
{
  return m_socket == INVALID_SOCKET;
}

bool UdpSocket::Owns(const OVERLAPPED& _overlapped) const noexcept
{
  const auto named = [&](const Operation& _operation) { return static_cast<const OVERLAPPED*>(&_operation) == &_overlapped; };
  return std::ranges::any_of(m_receives, named) ||
         std::ranges::any_of(m_sends, [&](const std::unique_ptr<Operation>& _send) { return named(*_send); });
}

std::optional<Event> UdpSocket::OnCompleted(OVERLAPPED& _overlapped, DWORD _transferredBytes, DWORD _error) noexcept
{
  auto& operation = static_cast<Operation&>(_overlapped);
  if (!operation.receive)
  {
    // Whether it was sent or not, the platform has let go of it: a datagram promises nothing about delivery.
    DropSend(operation);
    if (Closed() || !m_toldFull || m_sends.size() >= UDP_DATAGRAM_COUNT_IN_FLIGHT_MAX ||
        m_sendingBytes + UDP_DATAGRAM_BYTES_MAX > UDP_BYTES_IN_FLIGHT_MAX)
      return std::nullopt;
    m_toldFull = false;
    return SocketWritable{m_id};
  }

  operation.inFlight = false;
  if (Closed())
    return std::nullopt;
  if (_error == ERROR_SUCCESS)
  {
    m_failedReceiveCount = 0;
    return DatagramArrived{m_id, FromPlatform(operation.address), std::span<const std::uint8_t>(operation.bytes.data(), _transferredBytes)};
  }
  // A datagram longer than the ceiling is cut short by the platform, and dropped here. Each of those takes one datagram
  // off the socket, so posting again at once ends; any other failure is bounded.
  if (_error == ERROR_MORE_DATA || ++m_failedReceiveCount < FAILED_RECEIVE_COUNT_MAX)
    PostReceive(operation);
  return std::nullopt;
}

void UdpSocket::Retire(OVERLAPPED& _overlapped) noexcept
{
  auto& operation = static_cast<Operation&>(_overlapped);
  if (operation.receive)
    operation.inFlight = false;
  else
    DropSend(operation);
}

void UdpSocket::DropSend(const Operation& _operation) noexcept
{
  const auto found = std::ranges::find_if(m_sends, [&](const std::unique_ptr<Operation>& _send) { return _send.get() == &_operation; });
  if (found == m_sends.end())
    return;
  m_sendingBytes -= (*found)->bytes.size();
  m_sends.erase(found);
}

} // namespace Neuron::Platform
