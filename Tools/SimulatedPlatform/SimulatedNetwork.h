// Tools/SimulatedPlatform/SimulatedNetwork.h
//
// UDP between simulated machines (ADR-045): which machine has which address, what the link from each machine to each
// other does to a datagram, and the sockets bound on each machine.
#pragma once

#include "Platform/Identifiers.h"
#include "Platform/PortFault.h"
#include "Platform/UdpAddress.h"
#include "Tools/SimulatedPlatform/Schedule.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <map>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace Neuron::SimulatedPlatform
{

class SimulatedPort;

/// Names a machine of a simulation.
enum class MachineNumber : std::uint32_t
{
};

/// What the way from one machine to another does to a datagram. A link that is cut loses everything that is sent on it
/// and everything on its way. Datagrams overtake each other when the delay varies.
/// R8: a public aggregate, so plain fields.
struct LinkSettings
{
  bool cut = false;
  std::uint32_t lostPerMillion = 0;
  std::uint32_t repeatedPerMillion = 0;
  DelayRange delay{200'000, 30'000'000};
};

/// How many bytes a socket holds that have arrived and that its process has not yet taken; more are dropped, as a
/// platform's receive buffer does. Each datagram counts for its bytes and DATAGRAM_OVERHEAD_BYTES.
inline constexpr std::size_t SOCKET_RECEIVE_BYTES_MAX = std::size_t{256} << 10u;
inline constexpr std::size_t DATAGRAM_OVERHEAD_BYTES = 64;
/// How many datagrams may wait to be sent on one socket whatever their size, as on Windows (ADR-037).
inline constexpr std::size_t SOCKET_SEND_COUNT_MAX = 1024;

/// One socket of one process, which the process and the network both know.
struct SimulatedSocket
{
  struct Sending
  {
    std::size_t sizeBytes;
    Schedule::Ticket handover;
    Schedule::Action hand;
  };

  Platform::SocketId id{};
  SimulatedPort* holder = nullptr;
  MachineNumber machine{};
  Platform::UdpAddress bound;
  bool closed = false;
  bool toldFull = false;
  std::deque<Sending> sending; // accepted from the process, and not yet handed to the platform
  std::size_t sendingBytes = 0;
  std::uint64_t lastHandoverNanoseconds = 0;
  std::size_t receivedBytes = 0;
};

class SimulatedNetwork
{
public:
  SimulatedNetwork(Schedule& _schedule, const DelayRange& _sendDelay, const LinkSettings& _link) noexcept;

  /// A machine with these addresses, whose port numbers mean nothing. False, and no change, if another has one of them.
  [[nodiscard]] bool AddMachine(MachineNumber _machine, std::span<const Platform::UdpAddress> _addresses) noexcept;

  void SetLink(MachineNumber _from, MachineNumber _to, const LinkSettings& _link) noexcept;
  [[nodiscard]] LinkSettings Link(MachineNumber _from, MachineNumber _to) const noexcept;

  [[nodiscard]] std::expected<std::shared_ptr<SimulatedSocket>, Platform::PortFault>
  Open(SimulatedPort& _holder, Platform::SocketId _id, MachineNumber _machine, const Platform::UdpAddress& _bind) noexcept;

  [[nodiscard]] std::expected<void, Platform::PortFault>
  Send(const std::shared_ptr<SimulatedSocket>& _socket, const Platform::UdpAddress& _to, std::span<const std::uint8_t> _bytes) noexcept;

  /// One datagram to every other machine of the sender's local network, at that port number, each over its own link.
  /// All machines are on one local network unless SetLocalNetwork says otherwise. Over IPv4 only, as on Windows.
  [[nodiscard]] std::expected<void, Platform::PortFault> SendToLocalNetwork(const std::shared_ptr<SimulatedSocket>& _socket,
                                                                            std::uint16_t _portNumber,
                                                                            std::span<const std::uint8_t> _bytes) noexcept;

  /// Which local network a machine is on. Machines on different ones still reach each other by address.
  void SetLocalNetwork(MachineNumber _machine, std::uint32_t _network) noexcept;

  /// Closes a socket. Some of what it had accepted and not handed on is lost: none, or all after some datagram.
  void Close(SimulatedSocket& _socket) noexcept;

  /// A datagram from anywhere, as a stranger could send it: it arrives after the shortest delay, over no link.
  void Inject(const Platform::UdpAddress& _from, const Platform::UdpAddress& _to, std::span<const std::uint8_t> _bytes) noexcept;

private:
  using Address = std::array<std::uint8_t, Platform::IPV6_ADDRESS_BYTES>;

  struct Machine
  {
    std::vector<Address> addresses;
    std::map<std::uint16_t, std::vector<std::shared_ptr<SimulatedSocket>>> sockets; // by port number
    std::uint16_t lastPortNumber = 0;
    std::uint32_t localNetwork = 0;
  };

  struct Datagram
  {
    Platform::UdpAddress from;
    Platform::UdpAddress to;
    std::vector<std::uint8_t> bytes;
  };

  void Hand(MachineNumber _fromMachine, const std::shared_ptr<const Datagram>& _datagram) noexcept;
  void Travel(MachineNumber _fromMachine, MachineNumber _toMachine, const std::shared_ptr<const Datagram>& _datagram) noexcept;
  void Deliver(MachineNumber _machine, const std::shared_ptr<const Datagram>& _datagram) noexcept;
  void SaySendDone(const std::shared_ptr<SimulatedSocket>& _socket) noexcept;
  [[nodiscard]] bool PortNumberIsFree(const Machine& _machine, const Platform::UdpAddress& _bind) const noexcept;

  Schedule& m_schedule;
  DelayRange m_sendDelay;
  LinkSettings m_link;
  std::map<MachineNumber, Machine> m_machines;
  std::map<Address, MachineNumber> m_machineOfAddress;
  std::map<std::pair<MachineNumber, MachineNumber>, LinkSettings> m_links;
  // How often each link was cut: a datagram on its way when that happened is lost, though the link may be whole again.
  std::map<std::pair<MachineNumber, MachineNumber>, std::uint64_t> m_cutCounts;
};

} // namespace Neuron::SimulatedPlatform
