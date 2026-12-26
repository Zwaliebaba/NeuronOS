// BrokerCore/PeerSessions.cpp
#include "pch.h"
#include "BrokerCore/PeerSessions.h"

#include <algorithm>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{
namespace
{

/// What a gate that takes nothing may leave waiting here. More is dropped, as the network may drop any datagram, and the
/// session sends again what mattered.
constexpr std::size_t SENDS_WAITING_MAX = 64;
constexpr std::uint32_t SENT_ANSWER_BYTES_MAX = 256;
/// A datagram that has waited this long is of no use any more: the session has given it up for lost.
constexpr std::uint64_t SEND_NANOSECONDS = 1'000'000'000;
/// How often at most one device is passed on where the others are, and how long it has to say that it took them.
constexpr std::uint64_t TELL_ADDRESSES_NANOSECONDS = 60'000'000'000;
constexpr std::uint64_t TELL_ANSWER_NANOSECONDS = 30'000'000'000;

} // namespace

PortRandomness::PortRandomness(Platform::Port& _port) noexcept
  : m_port(_port)
{
}

bool PortRandomness::Fill(std::span<std::uint8_t> _outBytes) noexcept
{
  return m_port.FillRandom(_outBytes).has_value();
}

PeerSessions::PeerSessions(Platform::Port& _port, Neighbor& _gate, const SessionSelf& _self,
                           const std::optional<Encoding::PeerAddress>& _peerAddress, OnRequest&& _onRequest) noexcept
  : m_port(_port),
    m_gate(_gate),
    m_randomness(_port),
    m_proofs(_port, _self),
    m_endpoint(_self.Name(), m_proofs, m_randomness),
    m_isLocked(_self.standing != nullptr),
    m_onRequest(std::move(_onRequest))
{
  // While a device is here as itself, nobody is here as the same device locked (ADR-144).
  m_proofs.SetDeviceThere([this](const Crypto::Hash256& _device)
                          { return m_endpoint.HasConnection({.kind = Session::PeerKind::Device, .name = _device}); });
  m_book.SetHint(_peerAddress);
}

void PeerSessions::SetPeers(std::span<const Crypto::Hash256> _devices) noexcept
{
  m_devices.assign(_devices.begin(), _devices.end());
  m_book.KeepHintOwnerAmong(m_devices);
  m_book.KeepHeardFrom(m_devices);
  std::erase_if(m_told, [this](const auto& _told) { return std::ranges::find(m_devices, _told.first) == m_devices.end(); });
  std::erase_if(m_dialling, [this](const auto& _dial) { return std::ranges::find(m_devices, _dial.first) == m_devices.end(); });
  TellEndpoint();
}

void PeerSessions::LoadAddresses(const Encoding::DeviceAddresses& _kept) noexcept
{
  m_book.Load(_kept);
}

void PeerSessions::KeepAddressesOf(std::span<const Crypto::Hash256> _devices) noexcept
{
  m_book.Retain([&_devices](const Crypto::Hash256& _device) { return std::ranges::find(_devices, _device) != _devices.end(); });
}

void PeerSessions::HearAddresses(const Crypto::Hash256& _teller, std::span<const Encoding::AddressOfDevice> _addresses) noexcept
{
  // Only of devices this one may dial, and only from one of them. Whoever asks was judged by the caller.
  if (std::ranges::find(m_devices, _teller) == m_devices.end())
  {
    return;
  }
  for (const Encoding::AddressOfDevice& told : _addresses.first(std::min(_addresses.size(), Encoding::PEER_ADDRESSES_MAX)))
  {
    if (std::ranges::find(m_devices, told.device) != m_devices.end())
    {
      m_book.NoteHeard(_teller, told.device, told.address);
    }
  }
}

std::optional<Encoding::DeviceAddresses> PeerSessions::TakeAddressesToKeep() noexcept
{
  return m_book.TakeChanged();
}

bool PeerSessions::HasAddressesToKeep() const noexcept
{
  return m_book.IsChanged();
}

void PeerSessions::KeepAddressesAgain() noexcept
{
  m_book.MarkChanged();
}

std::optional<Encoding::PeerAddress> PeerSessions::AddressFor(const Crypto::Hash256& _device) noexcept
{
  const Session::PeerName peer{.kind = Session::PeerKind::Device, .name = _device};
  if (const auto address = m_endpoint.AddressOf(peer))
  {
    return address;
  }
  if (const auto dial = m_dialling.find(_device); dial != m_dialling.end())
  {
    return dial->second;
  }
  const auto address = m_book.Dial(_device, m_port.MonotonicNanoseconds());
  if (address)
  {
    m_dialling[_device] = *address;
  }
  return address;
}

void PeerSessions::NoteDevice(const Session::PeerName& _peer, bool _isThere) noexcept
{
  if (_peer.kind != Session::PeerKind::Device)
  {
    return;
  }
  const bool wasDialled = m_dialling.contains(_peer.name);
  const auto address = m_endpoint.AddressOf(_peer);
  if (_isThere)
  {
    // It has proved its working key. A session that the same device has as a locked one ends: whoever holds a copy
    // of its standing key does not sync on beside it (ADR-144).
    EndLocked(_peer.name);
  }
  if (_isThere && address)
  {
    m_dialling.erase(_peer.name);
    m_book.NoteSeen(_peer.name, *address);
    if (wasDialled)
    {
      m_book.GiveBack(); // the try was for a device that is there, and the allowance is for those that are not
    }
    return;
  }
  // A request that ended badly on a connection says nothing about where the device is: the next one tries.
  if (!_isThere && wasDialled && !address)
  {
    m_dialling.erase(_peer.name);
    m_book.NoteFailed(_peer.name, m_port.MonotonicNanoseconds());
  }
}

void PeerSessions::EndLocked(const Crypto::Hash256& _device) noexcept
{
  const Session::PeerName locked{.kind = Session::PeerKind::Locked, .name = _device};
  if (m_endpoint.HasConnection(locked))
  {
    // A listed peer's connections end when it is taken from the list, and it is put back at once: it may come again
    // when the device is locked again, and is refused while the device is there (BrokerCore/SessionProofs.h).
    m_endedLocked = _device;
    TellEndpoint();
    m_endedLocked.reset();
    TellEndpoint();
  }
}

void PeerSessions::SetMachines(std::span<const Encoding::KnownMachine> _machines) noexcept
{
  std::vector<Encoding::KeyGroup> keys;
  m_machineAddresses.clear();
  for (const Encoding::KnownMachine& machine : _machines.first(std::min(_machines.size(), Encoding::KNOWN_MACHINES_MAX)))
  {
    if (const auto name = Encoding::NameOf(machine.keys))
    {
      m_machineAddresses[*name] = machine.address;
      keys.push_back(machine.keys);
    }
  }
  m_proofs.SetMachines(keys);
  TellEndpoint();
}

void PeerSessions::SetOutside(std::span<const Encoding::OutsideMachine> _machines) noexcept
{
  std::vector<Encoding::KeyGroup> keys;
  m_outsideAddresses.clear();
  for (const Encoding::OutsideMachine& machine : _machines.first(std::min(_machines.size(), Encoding::OUTSIDE_MACHINES_MAX)))
  {
    if (const auto name = Encoding::NameOf(machine.keys))
    {
      m_outsideAddresses[*name] = machine.address;
      keys.push_back(machine.keys);
    }
  }
  m_proofs.SetOutside(keys);
  TellEndpoint();
}

bool PeerSessions::MayBeOutside(const Crypto::Hash256& _machineKeys) const noexcept
{
  return m_proofs.MayBeOutside(_machineKeys);
}

bool PeerSessions::IsWrittenDownAsOutside(const Crypto::Hash256& _machineKeys) const noexcept
{
  return m_proofs.IsWrittenDownAsOutside(_machineKeys);
}

void PeerSessions::TellEndpoint() noexcept
{
  // The proofs say which of the machines are peers now: one whose keys the log names is a device or nobody.
  const std::vector<Crypto::Hash256> machines = m_proofs.Machines();
  const std::vector<Crypto::Hash256> outside = m_proofs.OutsideMachines();
  std::vector<Session::PeerName> peers;
  peers.reserve(2 * m_devices.size() + machines.size() + outside.size() + m_lifted.size() + m_awaitingNews.size() + 2);
  for (const Crypto::Hash256& device : m_devices)
  {
    peers.push_back({.kind = Session::PeerKind::Device, .name = device});
  }
  for (const Crypto::Hash256& machine : machines)
  {
    peers.push_back({.kind = Session::PeerKind::Machine, .name = machine});
  }
  for (const Crypto::Hash256& machine : outside)
  {
    peers.push_back({.kind = Session::PeerKind::Outside, .name = machine});
  }
  for (const Crypto::Hash256& device : m_lifted)
  {
    peers.push_back({.kind = Session::PeerKind::Lifted, .name = device});
  }
  for (const Crypto::Hash256& device : m_awaitingNews)
  {
    if (m_endedNews != device)
    {
      peers.push_back({.kind = Session::PeerKind::Told, .name = device});
    }
  }
  if (m_proofs.TakesLocked())
  {
    // Each of your devices may come locked (ADR-144). Whether one is a peer as that is the proofs' to say, each time.
    for (const Crypto::Hash256& device : m_devices)
    {
      if (m_endedLocked != device)
      {
        peers.push_back({.kind = Session::PeerKind::Locked, .name = device});
      }
    }
  }
  for (const Crypto::Hash256& device : m_switched)
  {
    peers.push_back({.kind = Session::PeerKind::Switched, .name = device});
  }
  if (m_approver)
  {
    peers.push_back(APPROVER);
  }
  if (m_introduced)
  {
    peers.push_back(INTRODUCED);
  }
  m_endpoint.SetPeers(peers);
  std::erase_if(m_there, [&peers](const Session::PeerName& _peer) { return std::ranges::find(peers, _peer) == peers.end(); });
  m_isDue = true;
}

bool PeerSessions::HasAddress() const noexcept
{
  return m_book.HasAny();
}

void PeerSessions::SetQuiet(bool _isQuiet) noexcept
{
  m_isQuiet = _isQuiet;
}

bool PeerSessions::Ask(const Crypto::Hash256& _device, std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds,
                       OnEnded&& _onEnded) noexcept
{
  if (m_isQuiet)
  {
    return false;
  }
  if (IsLockedThere(_device))
  {
    // It is there, and locked: it has no working key to answer a device's session with, so none is tried (ADR-144).
    return false;
  }
  const bool wasDialled = m_dialling.contains(_device);
  const auto address = AddressFor(_device);
  const bool isAsked = address && Ask({.kind = Session::PeerKind::Device, .name = _device}, *address, std::move(_request),
                                      _deadlineNanoseconds, std::move(_onEnded));
  if (!isAsked && !wasDialled)
  {
    m_dialling.erase(_device); // the session had no room for it, so no try is under way
  }
  return isAsked;
}

bool PeerSessions::Reach(const Crypto::Hash256& _device, std::uint64_t _deadlineNanoseconds, OnReached&& _onReached) noexcept
{
  if (m_isQuiet)
  {
    return false;
  }
  const bool wasDialled = m_dialling.contains(_device);
  const auto address = AddressFor(_device);
  const bool isAsked =
    address && Reach({.kind = Session::PeerKind::Device, .name = _device}, *address, _deadlineNanoseconds, std::move(_onReached));
  if (!isAsked && !wasDialled)
  {
    m_dialling.erase(_device); // the session had no room for it, so no try is under way
  }
  return isAsked;
}

bool PeerSessions::IsLockedThere(const Crypto::Hash256& _device) const noexcept
{
  return m_endpoint.HasConnection({.kind = Session::PeerKind::Locked, .name = _device}) &&
         !m_endpoint.HasConnection({.kind = Session::PeerKind::Device, .name = _device});
}

void PeerSessions::LookFor(const Crypto::Hash256& _device) noexcept
{
  const Session::PeerName peer{.kind = Session::PeerKind::Device, .name = _device};
  if (m_isQuiet || m_endpoint.HasConnection(peer) || m_dialling.contains(_device))
  {
    return;
  }
  const std::uint64_t now = m_port.MonotonicNanoseconds();
  const auto address = m_book.Dial(_device, now);
  if (!address)
  {
    return;
  }
  m_dialling[_device] = *address;
  if (!Reach(peer, *address, now + Session::REACH_NANOSECONDS, [](bool) {}))
  {
    m_dialling.erase(_device); // the session had no room for it, so no try is under way
  }
}

bool PeerSessions::AskLocked(const Crypto::Hash256& _device, std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds,
                             OnEnded&& _onEnded) noexcept
{
  const Session::PeerName peer{.kind = Session::PeerKind::Locked, .name = _device};
  const auto address = m_endpoint.AddressOf(peer);
  return !m_isQuiet && address && IsLockedThere(_device) &&
         Ask(peer, *address, std::move(_request), _deadlineNanoseconds, std::move(_onEnded));
}

bool PeerSessions::IsAway(const Crypto::Hash256& _device) const noexcept
{
  return !m_endpoint.HasConnection({.kind = Session::PeerKind::Device, .name = _device}) && !m_dialling.contains(_device);
}

bool PeerSessions::AskMachine(const Crypto::Hash256& _machine, std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds,
                              OnEnded&& _onEnded) noexcept
{
  const auto address = m_machineAddresses.find(_machine);
  return address != m_machineAddresses.end() && Ask({.kind = Session::PeerKind::Machine, .name = _machine}, address->second,
                                                    std::move(_request), _deadlineNanoseconds, std::move(_onEnded));
}

bool PeerSessions::AskOutside(const Crypto::Hash256& _machine, std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds,
                              OnEnded&& _onEnded) noexcept
{
  const auto address = m_outsideAddresses.find(_machine);
  return !m_isQuiet && address != m_outsideAddresses.end() &&
         Ask({.kind = Session::PeerKind::Outside, .name = _machine}, address->second, std::move(_request), _deadlineNanoseconds,
             std::move(_onEnded));
}

bool PeerSessions::ReachMachine(const Crypto::Hash256& _machine, std::uint64_t _deadlineNanoseconds, OnReached&& _onReached) noexcept
{
  const auto address = m_machineAddresses.find(_machine);
  return address != m_machineAddresses.end() &&
         Reach({.kind = Session::PeerKind::Machine, .name = _machine}, address->second, _deadlineNanoseconds, std::move(_onReached));
}

bool PeerSessions::Ask(const Session::PeerName& _peer, const Encoding::PeerAddress& _address, std::vector<std::uint8_t>&& _request,
                       std::uint64_t _deadlineNanoseconds, OnEnded&& _onEnded) noexcept
{
  const auto asked = m_endpoint.Ask(_peer, _address, std::move(_request), _deadlineNanoseconds, m_port.MonotonicNanoseconds());
  if (!asked)
  {
    return false;
  }
  m_asked[*asked] = {_peer, std::move(_onEnded)};
  m_isDue = true;
  return true;
}

bool PeerSessions::Reach(const Session::PeerName& _peer, const Encoding::PeerAddress& _address, std::uint64_t _deadlineNanoseconds,
                         OnReached&& _onReached) noexcept
{
  const auto asked = m_endpoint.Reach(_peer, _address, _deadlineNanoseconds, m_port.MonotonicNanoseconds());
  if (!asked)
  {
    return false;
  }
  m_reaching[*asked] = {_peer, std::move(_onReached)};
  m_isDue = true;
  return true;
}

void PeerSessions::OpenPairing(bool _isOpen) noexcept
{
  m_proofs.SetPairingOpen(_isOpen);
  m_endpoint.SetOpenKind(Session::PeerKind::Pairing, _isOpen);
  m_isDue = true;
}

void PeerSessions::KeepPairingPeer(const Crypto::Hash256& _machine) noexcept
{
  m_endpoint.Keep({.kind = Session::PeerKind::Pairing, .name = _machine});
}

void PeerSessions::OpenReading(bool _isOpen) noexcept
{
  m_proofs.SetReadingOpen(_isOpen);
  m_endpoint.SetOpenKind(Session::PeerKind::Reader, _isOpen);
  m_isDue = true;
}

void PeerSessions::KeepReader(const Crypto::Hash256& _machine) noexcept
{
  m_endpoint.Keep({.kind = Session::PeerKind::Reader, .name = _machine});
}

void PeerSessions::DismissReader(const Crypto::Hash256& _machine) noexcept
{
  m_endpoint.Dismiss({.kind = Session::PeerKind::Reader, .name = _machine});
  m_isDue = true;
}

bool PeerSessions::IsReaderConnected(const Crypto::Hash256& _machine) const noexcept
{
  return m_endpoint.HasConnection({.kind = Session::PeerKind::Reader, .name = _machine});
}

void PeerSessions::SetAwaitingNews(std::span<const Crypto::Hash256> _devices) noexcept
{
  if (!std::ranges::equal(m_awaitingNews, _devices))
  {
    m_awaitingNews.assign(_devices.begin(), _devices.end());
    TellEndpoint();
  }
}

bool PeerSessions::IsThereForNews(const Crypto::Hash256& _device) const noexcept
{
  return m_endpoint.HasConnection({.kind = Session::PeerKind::Told, .name = _device});
}

bool PeerSessions::TellNews(const Crypto::Hash256& _device, std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds,
                            OnEnded&& _onEnded) noexcept
{
  // Over the session the device made, and to no address this end holds of it: nobody dials such a device.
  const Session::PeerName peer{.kind = Session::PeerKind::Told, .name = _device};
  const auto address = m_endpoint.AddressOf(peer);
  return address && m_endpoint.HasConnection(peer) && Ask(peer, *address, std::move(_request), _deadlineNanoseconds, std::move(_onEnded));
}

void PeerSessions::EndNews(const Crypto::Hash256& _device) noexcept
{
  if (IsThereForNews(_device))
  {
    // As a locked device's session is ended: off the list, and on it again at once.
    m_endedNews = _device;
    TellEndpoint();
    m_endedNews.reset();
    TellEndpoint();
  }
}

void PeerSessions::SetLifted(std::span<const Crypto::Hash256> _devices) noexcept
{
  if (!std::ranges::equal(m_lifted, _devices))
  {
    m_lifted.assign(_devices.begin(), _devices.end());
    TellEndpoint();
  }
}

void PeerSessions::SetSwitched(std::span<const Crypto::Hash256> _devices) noexcept
{
  if (!std::ranges::equal(m_switched, _devices))
  {
    m_switched.assign(_devices.begin(), _devices.end());
    TellEndpoint();
  }
}

bool PeerSessions::AskLifted(const Crypto::Hash256& _device, std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds,
                             OnEnded&& _onEnded) noexcept
{
  // Where the device was last, or where somebody of yours may be. How often is the asker's to bound
  // (BrokerCore/LiftCarrier.h).
  const auto address = m_book.First(_device);
  return !m_isQuiet && address && std::ranges::find(m_lifted, _device) != m_lifted.end() &&
         Ask({.kind = Session::PeerKind::Lifted, .name = _device}, *address, std::move(_request), _deadlineNanoseconds,
             std::move(_onEnded));
}

void PeerSessions::SetApprover(const std::optional<Encoding::PeerAddress>& _address) noexcept
{
  m_approver = _address;
  m_proofs.SetJoining(_address.has_value());
  TellEndpoint();
}

const std::optional<Crypto::Hash256>& PeerSessions::ApproverKeys() const noexcept
{
  return m_proofs.ApproverKeys();
}

bool PeerSessions::AskApprover(std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds, OnEnded&& _onEnded) noexcept
{
  return m_approver && Ask(APPROVER, *m_approver, std::move(_request), _deadlineNanoseconds, std::move(_onEnded));
}

void PeerSessions::SetIntroduced(const std::optional<Encoding::PeerAddress>& _address) noexcept
{
  // First without the peer, so that a session with whoever answered an asking before ends, and then with it again.
  m_introduced.reset();
  m_proofs.SetIntroducing(false);
  TellEndpoint();
  if (_address)
  {
    m_introduced = _address;
    m_proofs.SetIntroducing(true);
    TellEndpoint();
  }
}

void PeerSessions::SetSought(const std::optional<Encoding::PeerAddress>& _address, const Encoding::NodeNumber& _number) noexcept
{
  // First without the peer, so that a session with whoever answered a search before ends, and then with it again.
  m_introduced.reset();
  m_proofs.SetSeeking(std::nullopt);
  TellEndpoint();
  if (_address)
  {
    m_introduced = _address;
    m_proofs.SetSeeking(_number);
    TellEndpoint();
  }
}

bool PeerSessions::ReachIntroduced(std::uint64_t _deadlineNanoseconds, OnReached&& _onReached) noexcept
{
  return m_introduced && Reach(INTRODUCED, *m_introduced, _deadlineNanoseconds, std::move(_onReached));
}

const std::optional<Encoding::KeyGroup>& PeerSessions::SoughtKeys() const noexcept
{
  return m_proofs.SoughtKeys();
}

bool PeerSessions::WasAnotherSought() const noexcept
{
  return m_proofs.WasAnotherSought();
}

const std::optional<Crypto::Hash256>& PeerSessions::IntroducedKeys() const noexcept
{
  return m_proofs.IntroducedKeys();
}

SessionProofs::NodeRefusal PeerSessions::IntroductionRefusal() const noexcept
{
  return m_proofs.IntroductionRefusal();
}

bool PeerSessions::AskIntroduced(std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds, OnEnded&& _onEnded) noexcept
{
  // Also while the device is quiet: quiet is about the devices of the identity, and this is none of them.
  return m_introduced && Ask(INTRODUCED, *m_introduced, std::move(_request), _deadlineNanoseconds, std::move(_onEnded));
}

void PeerSessions::Answer(const Session::Exchange& _exchange, std::vector<std::uint8_t>&& _answer,
                          std::uint64_t _deadlineNanoseconds) noexcept
{
  // Where it can't be sent the asker's request times out, which is true.
  static_cast<void>(m_endpoint.Answer(_exchange, std::move(_answer), _deadlineNanoseconds));
  m_isDue = true;
}

void PeerSessions::End(const Session::Exchange& _exchange) noexcept
{
  m_endpoint.End(_exchange);
  m_isDue = true;
}

bool PeerSessions::WasThere(const Crypto::Hash256& _device) const noexcept
{
  return m_there.contains({.kind = Session::PeerKind::Device, .name = _device});
}

bool PeerSessions::WasMachineThere(const Crypto::Hash256& _machine) const noexcept
{
  return m_there.contains({.kind = Session::PeerKind::Machine, .name = _machine});
}

void PeerSessions::Receive(const Encoding::MessageArrived& _message) noexcept
{
  m_endpoint.Receive(_message.address, _message.datagrams, m_port.MonotonicNanoseconds());
  m_isDue = true;
}

void PeerSessions::Turn() noexcept
{
  m_isDue = false;
  m_endpoint.Advance(m_port.MonotonicNanoseconds());
  SendDatagrams();
  for (Session::SessionEvent& event : m_endpoint.TakeEvents())
  {
    Tell(std::move(event));
  }
  TellAddresses();
}

void PeerSessions::TellAddresses() noexcept
{
  const std::uint64_t now = m_port.MonotonicNanoseconds();
  m_nextTellNanoseconds = UINT64_MAX;
  // A locked device is believed nothing, where the others are least of all, and it is sent the round of sync alone.
  if (m_isQuiet || m_isLocked)
  {
    return;
  }
  for (const Crypto::Hash256& device : m_devices)
  {
    const Session::PeerName peer{.kind = Session::PeerKind::Device, .name = device};
    Told& told = m_told[device]; // R16: one for each device that is yours
    // Only over a connection that is there: nobody is dialled to be told, and no stranger is told.
    const auto connection = m_endpoint.ConnectionOf(peer);
    if (connection && told.connection != connection)
    {
      told.connection = connection; // it may have started again, and hold nothing of what it was told
      told.seenNumber.reset();
    }
    if (told.isUnderWay || told.seenNumber == m_book.SeenNumber() || !connection)
    {
      continue;
    }
    if (told.atNanoseconds != 0 && now < told.atNanoseconds + TELL_ADDRESSES_NANOSECONDS)
    {
      m_nextTellNanoseconds = std::min(m_nextTellNanoseconds, told.atNanoseconds + TELL_ADDRESSES_NANOSECONDS);
      continue;
    }
    // Where this device saw the others itself, and never what it was only told. Not where it saw the one it tells.
    Encoding::PeerAddresses addresses{.addresses = m_book.Seen()};
    std::erase_if(addresses.addresses, [&](const Encoding::AddressOfDevice& _seen)
                  { return _seen.device == device || std::ranges::find(m_devices, _seen.device) == m_devices.end(); });
    const std::uint64_t number = m_book.SeenNumber();
    if (addresses.addresses.empty())
    {
      told.seenNumber = number;
      continue;
    }
    auto request = Encoding::WritePeerRequest(Encoding::PeerRequest{std::move(addresses)});
    const auto address = m_endpoint.AddressOf(peer);
    if (!request || !address)
    {
      continue;
    }
    told.atNanoseconds = now;
    told.isUnderWay = Ask(peer, *address, std::move(*request), now + TELL_ANSWER_NANOSECONDS,
                          [this, device, number](Session::RequestOutcome _outcome, std::vector<std::uint8_t>&&)
                          {
                            const auto entry = m_told.find(device);
                            if (entry == m_told.end())
                            {
                              return;
                            }
                            entry->second.isUnderWay = false;
                            // Whether it took them shows in nothing but this. Not told is tried again, no sooner
                            // than the next time is due.
                            if (_outcome == Session::RequestOutcome::Answered)
                            {
                              entry->second.seenNumber = number;
                            }
                            m_isDue = true;
                          });
  }
}

void PeerSessions::Tell(Session::SessionEvent&& _event) noexcept
{
  const auto note = [this](const Session::PeerName& _device, bool _isThere)
  {
    NoteDevice(_device, _isThere);
    if (_isThere && _device.kind == Session::PeerKind::Locked)
    {
      // Here locked, it is not here as a device, whatever was heard of it before: nobody plans work on it (ADR-144).
      m_there.erase({.kind = Session::PeerKind::Device, .name = _device.name});
    }
    if (_isThere)
    {
      m_there.insert(_device);
    }
    else
    {
      m_there.erase(_device);
    }
  };
  if (auto* arrived = std::get_if<Session::RequestArrived>(&_event))
  {
    note(arrived->peer, true);
    m_onRequest(std::move(*arrived));
  }
  else if (auto* ended = std::get_if<Session::RequestEnded>(&_event))
  {
    auto asked = m_asked.extract(ended->id);
    if (!asked.empty())
    {
      note(asked.mapped().peer, ended->outcome == Session::RequestOutcome::Answered);
      asked.mapped().onEnded(ended->outcome, std::move(ended->answer));
    }
  }
  else if (const auto* reached = std::get_if<Session::ReachEnded>(&_event))
  {
    auto reaching = m_reaching.extract(reached->id);
    if (!reaching.empty())
    {
      note(reaching.mapped().peer, reached->isReached);
      reaching.mapped().onReached(reached->isReached);
    }
  }
  else if (const auto* another = std::get_if<Session::AnotherAnswered>(&_event))
  {
    // A device of yours showed that it is where another was looked for. That is as good as a session with it: the
    // address is its own from here on, and no longer anybody else's.
    if (another->asked.kind == Session::PeerKind::Device && another->shown.kind == Session::PeerKind::Device &&
        std::ranges::find(m_devices, another->shown.name) != m_devices.end())
    {
      m_book.NoteSeen(another->shown.name, another->address);
    }
    else if (another->asked.kind == Session::PeerKind::Device && another->shown.kind == Session::PeerKind::Locked &&
             another->asked.name == another->shown.name && m_dialling.erase(another->asked.name) != 0)
    {
      // The device that was looked for answered there, locked (ADR-144). It is not away and it is nobody else, so the
      // try does not count as a failure. Nor is the address noted as where the device is: whoever has its standing
      // key answers like that from anywhere, and so the next try goes to the next address that is known of it.
      m_book.NoteLocked(another->asked.name);
    }
  }
}

void PeerSessions::SendDatagrams() noexcept
{
  std::vector<Session::OutgoingDatagram> datagrams = m_endpoint.TakeDatagrams();
  for (std::size_t next = 0; next < datagrams.size();)
  {
    Encoding::SendDatagrams send{.address = datagrams[next].address, .datagrams = {}};
    while (next < datagrams.size() && datagrams[next].address == send.address && send.datagrams.size() < Encoding::GATE_DATAGRAMS_MAX)
    {
      send.datagrams.push_back(std::move(datagrams[next].bytes));
      ++next;
    }
    auto record = Encoding::WriteBrokerToGate(send);
    if (record && m_gate.WaitingCount() < SENDS_WAITING_MAX)
    {
      m_gate.Call(std::move(*record), SENT_ANSWER_BYTES_MAX, m_port.MonotonicNanoseconds() + SEND_NANOSECONDS,
                  [](CallResult&&)
                  {
                    // What became of it shows in whether the other machine answers.
                  });
    }
  }
}

std::uint64_t PeerSessions::NextWakeNanoseconds() const noexcept
{
  return m_isDue ? 0 : std::min(m_endpoint.NextWakeNanoseconds(), m_nextTellNanoseconds);
}

std::optional<std::uint64_t> PeerSessions::SmoothedRoundTripNanoseconds(const Crypto::Hash256& _device) const noexcept
{
  return m_endpoint.SmoothedRoundTripNanoseconds({.kind = Session::PeerKind::Device, .name = _device});
}

} // namespace Neuron::BrokerCore
