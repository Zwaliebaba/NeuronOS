// Tools/SimulatedPlatform/SimulatedNetwork.cpp
#include "pch.h"

#include "Tools/SimulatedPlatform/SimulatedNetwork.h"

#include "Platform/Event.h"
#include "Platform/Port.h"
#include "Tools/SimulatedPlatform/SimulatedPort.h"

#include <algorithm>
#include <optional>

namespace Neuron::SimulatedPlatform
{

namespace
{

// The numbers a platform gives a socket bound to port number 0, from the range IANA keeps for that.
constexpr std::uint16_t FIRST_GIVEN_PORT_NUMBER = 49152;
constexpr std::uint32_t GIVEN_PORT_NUMBER_COUNT = 65536 - 49152;
// A datagram from a machine to itself: quick, whole and once, as on a loopback interface.
constexpr DelayRange LOCAL_DELAY{1'000, 50'000};

/// Whether an address says "any address of this machine": all of them, or its IPv4 ones.
bool IsAny(const Platform::UdpAddress& _address) noexcept
{
  const std::size_t checked = Platform::IsIpv4(_address) ? Platform::IPV6_ADDRESS_BYTES - Platform::IPV4_ADDRESS_BYTES : 0;
  return std::all_of(_address.ipv6.begin() + static_cast<std::ptrdiff_t>(checked), _address.ipv6.end(),
                     [](std::uint8_t _byte) { return _byte == 0; });
}

/// 127.0.0.0/8 or ::1.
bool IsLoopback(const Platform::UdpAddress& _address) noexcept
{
  if (Platform::IsIpv4(_address))
    return _address.ipv6[12] == 127;
  return std::all_of(_address.ipv6.begin(), _address.ipv6.end() - 1, [](std::uint8_t _byte) { return _byte == 0; }) &&
         _address.ipv6.back() == 1;
}

/// Whether a socket bound to one address takes a datagram sent to the other, by the addresses alone.
bool Takes(const Platform::UdpAddress& _bound, const Platform::UdpAddress& _to) noexcept
{
  if (!IsAny(_bound))
    return _bound.ipv6 == _to.ipv6;
  return !Platform::IsIpv4(_bound) || Platform::IsIpv4(_to);
}

} // namespace

SimulatedNetwork::SimulatedNetwork(Schedule& _schedule, const DelayRange& _sendDelay, const LinkSettings& _link) noexcept
  : m_schedule(_schedule),
    m_sendDelay(_sendDelay),
    m_link(_link)
{
}

bool SimulatedNetwork::AddMachine(MachineNumber _machine, std::span<const Platform::UdpAddress> _addresses) noexcept
{
  for (const Platform::UdpAddress& address : _addresses)
    if (IsAny(address) || IsLoopback(address) || m_machineOfAddress.contains(address.ipv6))
      return false;
  Machine& machine = m_machines[_machine];
  for (const Platform::UdpAddress& address : _addresses)
  {
    machine.addresses.push_back(address.ipv6);
    m_machineOfAddress[address.ipv6] = _machine;
  }
  return true;
}

void SimulatedNetwork::SetLink(MachineNumber _from, MachineNumber _to, const LinkSettings& _link) noexcept
{
  m_links[{_from, _to}] = _link;
  if (_link.cut)
    ++m_cutCounts[{_from, _to}];
}

LinkSettings SimulatedNetwork::Link(MachineNumber _from, MachineNumber _to) const noexcept
{
  if (const auto found = m_links.find({_from, _to}); found != m_links.end())
    return found->second;
  if (_from == _to)
    return LinkSettings{.delay = LOCAL_DELAY};
  return m_link;
}

bool SimulatedNetwork::PortNumberIsFree(const Machine& _machine, const Platform::UdpAddress& _bind) const noexcept
{
  const auto bound = _machine.sockets.find(_bind.portNumber);
  if (bound == _machine.sockets.end())
    return true;
  return std::ranges::none_of(bound->second, [&](const std::shared_ptr<SimulatedSocket>& _socket)
                              { return Takes(_socket->bound, _bind) || Takes(_bind, _socket->bound); });
}

std::expected<std::shared_ptr<SimulatedSocket>, Platform::PortFault>
SimulatedNetwork::Open(SimulatedPort& _holder, Platform::SocketId _id, MachineNumber _machine, const Platform::UdpAddress& _bind) noexcept
{
  Machine& machine = m_machines[_machine];
  if (!IsAny(_bind) && !IsLoopback(_bind) && std::ranges::find(machine.addresses, _bind.ipv6) == machine.addresses.end())
    return std::unexpected(Platform::PortFault::Failed); // not an address of this machine
  Platform::UdpAddress bound = _bind;
  if (bound.portNumber == 0)
  {
    for (std::uint32_t tried = 0; tried < GIVEN_PORT_NUMBER_COUNT; ++tried)
    {
      bound.portNumber = static_cast<std::uint16_t>(FIRST_GIVEN_PORT_NUMBER + (machine.lastPortNumber++ % GIVEN_PORT_NUMBER_COUNT));
      if (PortNumberIsFree(machine, bound))
        break;
    }
  }
  if (!PortNumberIsFree(machine, bound))
    return std::unexpected(Platform::PortFault::Failed);

  auto socket = std::make_shared<SimulatedSocket>();
  socket->id = _id;
  socket->holder = &_holder;
  socket->machine = _machine;
  socket->bound = bound;
  machine.sockets[bound.portNumber].push_back(socket);
  return socket;
}

std::expected<void, Platform::PortFault> SimulatedNetwork::Send(const std::shared_ptr<SimulatedSocket>& _socket,
                                                                const Platform::UdpAddress& _to,
                                                                std::span<const std::uint8_t> _bytes) noexcept
{
  SimulatedSocket& socket = *_socket;
  const bool toIpv4 = Platform::IsIpv4(_to);
  if (_bytes.size() > Platform::UDP_DATAGRAM_BYTES_MAX || _to.portNumber == 0 || (Platform::IsIpv4(socket.bound) && !toIpv4))
    return std::unexpected(Platform::PortFault::Invalid);
  if (socket.sending.size() >= SOCKET_SEND_COUNT_MAX || socket.sendingBytes + _bytes.size() > Platform::UDP_BYTES_IN_FLIGHT_MAX)
  {
    socket.toldFull = true;
    return std::unexpected(Platform::PortFault::Full);
  }

  // A socket bound to no one address sends from the loopback's to the loopback, and else from the machine's first
  // address of the kind it sends to.
  Platform::UdpAddress from = socket.bound;
  if (IsAny(from))
  {
    const std::vector<Address>& addresses = m_machines[socket.machine].addresses;
    const auto sameKind = std::ranges::find_if(addresses, [&](const Address& _address)
                                               { return Platform::IsIpv4(Platform::UdpAddress{_address, 0}) == toIpv4; });
    if (IsLoopback(_to))
      from.ipv6 = _to.ipv6;
    else if (sameKind != addresses.end())
      from.ipv6 = *sameKind;
    else
      return std::unexpected(Platform::PortFault::Failed); // no way there
  }

  auto datagram = std::make_shared<const Datagram>(from, _to, std::vector<std::uint8_t>(_bytes.begin(), _bytes.end()));
  Schedule::Action hand = [this, machine = socket.machine, datagram]() noexcept { Hand(machine, datagram); };
  socket.lastHandoverNanoseconds = m_schedule.Later(m_sendDelay, socket.lastHandoverNanoseconds);
  const Schedule::Ticket handover = m_schedule.At(socket.lastHandoverNanoseconds,
                                                  [this, sender = _socket]() noexcept
                                                  {
                                                    sender->sending.front().hand();
                                                    SaySendDone(sender);
                                                  });
  socket.sending.push_back({_bytes.size(), handover, std::move(hand)});
  socket.sendingBytes += _bytes.size();
  return {};
}

void SimulatedNetwork::SaySendDone(const std::shared_ptr<SimulatedSocket>& _socket) noexcept
{
  _socket->sendingBytes -= _socket->sending.front().sizeBytes;
  _socket->sending.pop_front();
  if (!_socket->toldFull || _socket->sending.size() >= SOCKET_SEND_COUNT_MAX ||
      _socket->sendingBytes + Platform::UDP_DATAGRAM_BYTES_MAX > Platform::UDP_BYTES_IN_FLIGHT_MAX)
    return;
  _socket->toldFull = false;
  _socket->holder->Arrive(
    [socket = _socket]() noexcept -> std::optional<Platform::Event>
    {
      if (socket->closed)
        return std::nullopt;
      return Platform::SocketWritable{socket->id};
    });
}

std::expected<void, Platform::PortFault> SimulatedNetwork::SendToLocalNetwork(const std::shared_ptr<SimulatedSocket>& _socket,
                                                                              std::uint16_t _portNumber,
                                                                              std::span<const std::uint8_t> _bytes) noexcept
{
  const auto sender = m_machines.find(_socket->machine);
  if (sender == m_machines.end() || _portNumber == 0 || _bytes.size() > Platform::UDP_DATAGRAM_BYTES_MAX)
    return std::unexpected(Platform::PortFault::Invalid);
  const auto isIpv4 = [](const Address& _address) { return Platform::IsIpv4(Platform::UdpAddress{_address, 0}); };
  // A socket bound to the loopback, or to an IPv6 address alone, has no local network to send this to.
  if (IsLoopback(_socket->bound) || (!IsAny(_socket->bound) && !isIpv4(_socket->bound.ipv6)) ||
      std::ranges::none_of(sender->second.addresses, isIpv4))
    return std::unexpected(Platform::PortFault::Failed);

  std::vector<Platform::UdpAddress> neighbors;
  for (const auto& [number, machine] : m_machines)
  {
    const auto address = std::ranges::find_if(machine.addresses, isIpv4);
    if (number != _socket->machine && machine.localNetwork == sender->second.localNetwork && address != machine.addresses.end())
      neighbors.push_back({*address, _portNumber});
  }
  // All or none, as one datagram is: a socket that is full takes nothing.
  if (_socket->sending.size() + neighbors.size() > SOCKET_SEND_COUNT_MAX ||
      _socket->sendingBytes + neighbors.size() * _bytes.size() > Platform::UDP_BYTES_IN_FLIGHT_MAX)
  {
    _socket->toldFull = true;
    return std::unexpected(Platform::PortFault::Full);
  }
  for (const Platform::UdpAddress& neighbor : neighbors)
  {
    if (const auto sent = Send(_socket, neighbor, _bytes); !sent)
      return sent;
  }
  return {};
}

void SimulatedNetwork::SetLocalNetwork(MachineNumber _machine, std::uint32_t _network) noexcept
{
  const auto found = m_machines.find(_machine);
  if (found != m_machines.end())
    found->second.localNetwork = _network;
}

void SimulatedNetwork::Close(SimulatedSocket& _socket) noexcept
{
  if (_socket.closed)
    return;
  _socket.closed = true;
  const std::uint64_t handedCount = m_schedule.Decisions().Pick(_socket.sending.size() + 1);
  for (std::size_t index = 0; index < _socket.sending.size(); ++index)
  {
    m_schedule.Cancel(_socket.sending[index].handover);
    if (index < handedCount)
      _socket.sending[index].hand();
  }
  _socket.sending.clear();
  _socket.sendingBytes = 0;
  auto& sockets = m_machines[_socket.machine].sockets;
  const auto bound = sockets.find(_socket.bound.portNumber);
  std::erase_if(bound->second, [&](const std::shared_ptr<SimulatedSocket>& _other) { return _other.get() == &_socket; });
  if (bound->second.empty())
    sockets.erase(bound);
}

void SimulatedNetwork::Inject(const Platform::UdpAddress& _from, const Platform::UdpAddress& _to,
                              std::span<const std::uint8_t> _bytes) noexcept
{
  const auto machine = m_machineOfAddress.find(_to.ipv6);
  if (machine == m_machineOfAddress.end())
    return;
  auto datagram = std::make_shared<const Datagram>(_from, _to, std::vector<std::uint8_t>(_bytes.begin(), _bytes.end()));
  m_schedule.At(m_schedule.NowNanoseconds() + 1, [this, to = machine->second, datagram]() noexcept { Deliver(to, datagram); });
}

void SimulatedNetwork::Hand(MachineNumber _fromMachine, const std::shared_ptr<const Datagram>& _datagram) noexcept
{
  // What has the loopback's address at one end only goes nowhere, on any platform.
  if (IsLoopback(_datagram->from) != IsLoopback(_datagram->to))
    return;
  MachineNumber toMachine = _fromMachine;
  if (!IsLoopback(_datagram->to))
  {
    const auto found = m_machineOfAddress.find(_datagram->to.ipv6);
    if (found == m_machineOfAddress.end())
      return;
    toMachine = found->second;
  }
  const LinkSettings link = Link(_fromMachine, toMachine);
  if (link.cut || m_schedule.Decisions().Happens(link.lostPerMillion))
    return;
  Travel(_fromMachine, toMachine, _datagram);
  if (m_schedule.Decisions().Happens(link.repeatedPerMillion))
    Travel(_fromMachine, toMachine, _datagram);
}

void SimulatedNetwork::Travel(MachineNumber _fromMachine, MachineNumber _toMachine,
                              const std::shared_ptr<const Datagram>& _datagram) noexcept
{
  const std::pair way{_fromMachine, _toMachine};
  m_schedule.At(m_schedule.Later(Link(_fromMachine, _toMachine).delay),
                [this, way, cutCount = m_cutCounts[way], datagram = _datagram]() noexcept
                {
                  if (m_cutCounts[way] == cutCount)
                    Deliver(way.second, datagram);
                });
}

void SimulatedNetwork::Deliver(MachineNumber _machine, const std::shared_ptr<const Datagram>& _datagram) noexcept
{
  if (_datagram->bytes.size() > Platform::UDP_DATAGRAM_BYTES_MAX)
    return; // only a stranger sends one, and a port drops it
  const Machine& machine = m_machines[_machine];
  const auto bound = machine.sockets.find(_datagram->to.portNumber);
  if (bound == machine.sockets.end())
    return;
  // Two sockets that would both take it cannot both be bound.
  const auto found = std::ranges::find_if(bound->second, [&](const std::shared_ptr<SimulatedSocket>& _socket)
                                          { return Takes(_socket->bound, _datagram->to); });
  if (found == bound->second.end())
    return;
  const std::size_t countedBytes = _datagram->bytes.size() + DATAGRAM_OVERHEAD_BYTES;
  if ((*found)->receivedBytes + countedBytes > SOCKET_RECEIVE_BYTES_MAX)
    return;
  (*found)->receivedBytes += countedBytes;
  (*found)->holder->Arrive(
    [socket = *found, datagram = _datagram, countedBytes]() noexcept -> std::optional<Platform::Event>
    {
      socket->receivedBytes -= countedBytes;
      if (socket->closed)
        return std::nullopt;
      return Platform::DatagramArrived{socket->id, datagram->from, socket->holder->Hold(std::vector<std::uint8_t>(datagram->bytes))};
    });
}

} // namespace Neuron::SimulatedPlatform
