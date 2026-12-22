// Tests/SystemTests/LoopbackRelay.h
//
// The network between two real installations on this machine: a relay on the loopback interface, which each installation
// takes for the other (ADR-070). Cutting the link is dropping what arrives, so no rule of the machine's firewall is
// touched and no administrator is needed for it. Include it before anything that includes <windows.h>.
#pragma once

#include "CppUnitTest.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <stop_token>
#include <thread>
#include <vector>

#pragma comment(lib, "ws2_32.lib")

namespace Neuron::SystemTests
{

/// WinSock, for as long as this lives.
class WinSockUse
{
public:
  WinSockUse()
  {
    WSADATA data{};
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(WSAStartup(MAKEWORD(2, 2), &data) == 0, L"WinSock must start");
  }
  WinSockUse(const WinSockUse&) = delete;
  WinSockUse& operator=(const WinSockUse&) = delete;
  WinSockUse(WinSockUse&&) = delete;
  WinSockUse& operator=(WinSockUse&&) = delete;
  ~WinSockUse()
  {
    WSACleanup();
  }
};

/// A UDP socket on 127.0.0.1, at a number that was free.
class LoopbackSocket
{
public:
  LoopbackSocket()
    : m_socket(socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP))
  {
    using Microsoft::VisualStudio::CppUnitTestFramework::Assert;
    Assert::IsTrue(m_socket != INVALID_SOCKET, L"a socket must open");
    sockaddr_in address = AddressOf(0);
    int addressBytes = sizeof(address);
    const bool isBound = bind(m_socket, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0 &&
                         getsockname(m_socket, reinterpret_cast<sockaddr*>(&address), &addressBytes) == 0;
    if (!isBound)
    {
      closesocket(m_socket);
      Assert::Fail(L"a socket must bind on 127.0.0.1");
    }
    m_portNumber = ntohs(address.sin_port);
  }
  LoopbackSocket(const LoopbackSocket&) = delete;
  LoopbackSocket& operator=(const LoopbackSocket&) = delete;
  LoopbackSocket(LoopbackSocket&&) = delete;
  LoopbackSocket& operator=(LoopbackSocket&&) = delete;
  ~LoopbackSocket()
  {
    closesocket(m_socket);
  }

  [[nodiscard]] static sockaddr_in AddressOf(std::uint16_t _portNumber) noexcept
  {
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(_portNumber);
    return address;
  }

  [[nodiscard]] SOCKET Get() const noexcept
  {
    return m_socket;
  }
  [[nodiscard]] std::uint16_t PortNumber() const noexcept
  {
    return m_portNumber;
  }

private:
  SOCKET m_socket;
  std::uint16_t m_portNumber = 0;
};

/// Two sockets and a thread: what one installation sends to its socket leaves from the other's, so each sees every
/// datagram come from the address it was told is its peer's. It starts cut.
class LoopbackRelay
{
public:
  /// The port numbers one installation is given: its own, and what it takes for its peer's.
  struct PortNumbers
  {
    std::uint16_t own;
    std::uint16_t peer;
  };

  LoopbackRelay()
  {
    {
      // The installations' own numbers are free until their gates bind them. All four sockets are open at once here, so
      // that no two are given the same number.
      const std::array<LoopbackSocket, 2> chosen;
      for (std::size_t index = 0; index < m_ends.size(); ++index)
      {
        m_ends[index].installation = LoopbackSocket::AddressOf(chosen[index].PortNumber());
      }
    }
    m_thread = std::jthread([this](const std::stop_token& _stop) { Run(_stop); });
  }

  [[nodiscard]] PortNumbers Center() const noexcept
  {
    return NumbersOf(m_ends[0]);
  }
  [[nodiscard]] PortNumbers Edge() const noexcept
  {
    return NumbersOf(m_ends[1]);
  }

  void Restore() noexcept
  {
    m_isCut = false;
  }

  /// How many datagrams came from both installations, whether they were passed on or not.
  [[nodiscard]] std::uint32_t ArrivedCount() const noexcept
  {
    return m_arrivedCount;
  }

private:
  struct End
  {
    LoopbackSocket socket{};
    sockaddr_in installation{};
  };

  [[nodiscard]] static PortNumbers NumbersOf(const End& _end) noexcept
  {
    return {.own = ntohs(_end.installation.sin_port), .peer = _end.socket.PortNumber()};
  }

  static constexpr std::size_t DATAGRAM_BYTES_MAX = 65'535;
  static constexpr int POLL_MILLISECONDS = 20;

  void Run(const std::stop_token& _stop)
  {
    std::vector<char> datagram(DATAGRAM_BYTES_MAX);
    while (!_stop.stop_requested())
    {
      std::array<WSAPOLLFD, 2> waited{WSAPOLLFD{m_ends[0].socket.Get(), POLLRDNORM, 0}, WSAPOLLFD{m_ends[1].socket.Get(), POLLRDNORM, 0}};
      if (WSAPoll(waited.data(), static_cast<ULONG>(waited.size()), POLL_MILLISECONDS) <= 0)
      {
        continue;
      }
      for (std::size_t index = 0; index < waited.size(); ++index)
      {
        if (waited[index].revents != 0)
        {
          PassOn(m_ends[index], m_ends[1 - index], datagram);
        }
      }
    }
  }

  void PassOn(const End& _from, const End& _to, std::vector<char>& _datagram)
  {
    // It fails when an earlier datagram found nobody at the installation's address, which is what a network does too.
    const int arrivedBytes = recvfrom(_from.socket.Get(), _datagram.data(), static_cast<int>(_datagram.size()), 0, nullptr, nullptr);
    if (arrivedBytes < 0)
    {
      return;
    }
    ++m_arrivedCount;
    if (!m_isCut)
    {
      sendto(_to.socket.Get(), _datagram.data(), arrivedBytes, 0, reinterpret_cast<const sockaddr*>(&_to.installation),
             sizeof(_to.installation));
    }
  }

  WinSockUse m_winSock;
  std::array<End, 2> m_ends;
  std::atomic<bool> m_isCut = true;
  std::atomic<std::uint32_t> m_arrivedCount = 0;
  std::jthread m_thread; // last, so that it ends before what it uses
};

} // namespace Neuron::SystemTests
