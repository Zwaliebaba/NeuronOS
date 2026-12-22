// Session/Endpoint.cpp
#include "pch.h"
#include "Session/Endpoint.h"
#include "CoreLibrary/LittleEndian.h"
#include "Encoding/PieceAssembly.h"
#include "Encoding/SessionContent.h"

#include <algorithm>
#include <array>
#include <type_traits>
#include <utility>
#include <variant>

namespace Neuron::Session
{
namespace
{

constexpr std::uint64_t DIAL_INTERVAL_NANOSECONDS = 250'000'000;
constexpr std::uint32_t DIAL_DOUBLINGS_MAX = 1;
// After this many hellos without a reply the cookie is taken to have run out, and the starter knocks again.
constexpr std::uint32_t HELLOS_PER_COOKIE = 4;
constexpr std::uint32_t DRAWS_MAX = 8;

using Datagrams = std::vector<std::vector<std::uint8_t>>;

/// Cuts a handshake message into datagrams, each made by `_datagramOf` from a piece and its place.
template <class Fn>
[[nodiscard]] Datagrams CutMessage(std::span<const std::uint8_t> _message, std::size_t _fullPieceBytes, const Fn& _datagramOf) noexcept
{
  Datagrams datagrams;
  const std::size_t count = (_message.size() + _fullPieceBytes - 1) / _fullPieceBytes;
  for (std::size_t index = 0; index < count; ++index)
  {
    const std::size_t offsetBytes = index * _fullPieceBytes;
    const Encoding::PiecePlace place{.index = static_cast<std::uint8_t>(index), .count = static_cast<std::uint8_t>(count)};
    const Encoding::Datagram datagram =
      _datagramOf(place, _message.subspan(offsetBytes, std::min(_fullPieceBytes, _message.size() - offsetBytes)));
    auto bytes = Encoding::WriteDatagram(datagram);
    if (!bytes)
    {
      return {};
    }
    datagrams.push_back(*std::move(bytes));
  }
  return datagrams;
}

[[nodiscard]] bool AreOfOneMessage(const Encoding::HelloDatagram& _one, const Encoding::HelloDatagram& _other) noexcept
{
  return _one.starterId == _other.starterId;
}

[[nodiscard]] bool AreOfOneMessage(const Encoding::ReplyDatagram& _one, const Encoding::ReplyDatagram& _other) noexcept
{
  return _one.starterId == _other.starterId && _one.answererId == _other.answererId;
}

[[nodiscard]] bool AreOfOneMessage(const Encoding::FinishDatagram& _one, const Encoding::FinishDatagram& _other) noexcept
{
  return _one.answererId == _other.answererId;
}

/// The handshake message whose pieces the datagrams are, or nothing when they are not all of one message.
template <class Kind>
[[nodiscard]] std::optional<std::vector<std::uint8_t>>
JoinMessage(const Kind& _first, std::span<const std::vector<std::uint8_t>> _datagrams, std::size_t _fullPieceBytes) noexcept
{
  if (_first.place.count != _datagrams.size())
  {
    return std::nullopt;
  }
  Encoding::PieceAssembly assembly(_first.place.count, _fullPieceBytes);
  for (const std::vector<std::uint8_t>& bytes : _datagrams)
  {
    const auto datagram = Encoding::ReadDatagram(bytes);
    const auto* piece = datagram ? std::get_if<Kind>(&*datagram) : nullptr;
    if (piece == nullptr || piece->place.count != _first.place.count || !AreOfOneMessage(*piece, _first) ||
        !assembly.Add(piece->place.index, piece->piece))
    {
      return std::nullopt;
    }
  }
  if (!assembly.IsWhole())
  {
    return std::nullopt;
  }
  return assembly.TakeMessage();
}

[[nodiscard]] std::uint64_t EndsAtNanoseconds(const WaitingRequest& _request) noexcept
{
  return std::min(_request.deadlineNanoseconds, _request.waitingSinceNanoseconds + REACH_NANOSECONDS);
}

} // namespace

Endpoint::Endpoint(const Crypto::Hash256& _ownDevice, Randomness& _randomness) noexcept
  : m_ownDevice(_ownDevice),
    m_randomness(_randomness)
{
}

void Endpoint::SetPeers(std::span<const Crypto::Hash256> _devices) noexcept
{
  const auto isGone = [_devices](const Crypto::Hash256& _device) { return std::ranges::find(_devices, _device) == _devices.end(); };

  for (auto entry = m_peers.begin(); entry != m_peers.end();)
  {
    if (!isGone(entry->first))
    {
      ++entry;
      continue;
    }
    for (const WaitingRequest& request : entry->second.waiting)
    {
      m_events.emplace_back(RequestEnded{.id = request.id, .outcome = RequestOutcome::Unreachable, .answer = {}});
    }
    for (const WaitingRequest& reach : entry->second.reaches)
    {
      m_events.emplace_back(ReachEnded{.id = reach.id, .isReached = false});
    }
    entry = m_peers.erase(entry);
  }
  for (auto entry = m_connections.begin(); entry != m_connections.end();)
  {
    if (!isGone(entry->second.Ends().device))
    {
      ++entry;
      continue;
    }
    entry->second.Close(m_events);
    entry = m_connections.erase(entry);
  }
  std::erase_if(m_halfOpen, [&isGone](const auto& _entry) { return isGone(_entry.second.ends.device); });

  for (const Crypto::Hash256& device : _devices)
  {
    if (device != m_ownDevice)
    {
      m_peers.try_emplace(device);
    }
  }
}

std::expected<RequestId, AskFault> Endpoint::Ask(const Crypto::Hash256& _device, const Encoding::PeerAddress& _address,
                                                 std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds,
                                                 std::uint64_t _nowNanoseconds) noexcept
{
  const auto entry = m_peers.find(_device);
  if (entry == m_peers.end())
  {
    return std::unexpected(AskFault::NotAPeer);
  }
  if (_request.empty() || _request.size() > Encoding::SESSION_MESSAGE_BYTES_MAX)
  {
    return std::unexpected(AskFault::SizeOutOfRange);
  }
  Peer& peer = entry->second;
  if (OpenRequestCount(_device, peer) >= REQUESTS_PER_DEVICE_MAX || OutgoingBytes() + _request.size() > OUTGOING_BYTES_MAX)
  {
    return std::unexpected(AskFault::Full);
  }

  const RequestId id = m_nextRequestId;
  ++m_nextRequestId;
  peer.address = _address;
  WaitingRequest request{
    .id = id, .bytes = std::move(_request), .deadlineNanoseconds = _deadlineNanoseconds, .waitingSinceNanoseconds = _nowNanoseconds};
  const auto connection = m_connections.find(peer.current);
  if (connection != m_connections.end())
  {
    connection->second.Ask(std::move(request), _nowNanoseconds);
  }
  else
  {
    peer.waiting.push_back(std::move(request));
  }
  return id;
}

std::expected<RequestId, AskFault> Endpoint::Reach(const Crypto::Hash256& _device, const Encoding::PeerAddress& _address,
                                                   std::uint64_t _deadlineNanoseconds, std::uint64_t _nowNanoseconds) noexcept
{
  const auto entry = m_peers.find(_device);
  if (entry == m_peers.end())
  {
    return std::unexpected(AskFault::NotAPeer);
  }
  Peer& peer = entry->second;
  if (peer.reaches.size() >= REQUESTS_PER_DEVICE_MAX)
  {
    return std::unexpected(AskFault::Full);
  }
  const RequestId id = m_nextRequestId;
  ++m_nextRequestId;
  peer.address = _address;
  peer.reaches.push_back({.id = id, .bytes = {}, .deadlineNanoseconds = _deadlineNanoseconds, .waitingSinceNanoseconds = _nowNanoseconds});
  return id;
}

void Endpoint::Cancel(RequestId _id) noexcept
{
  for (auto& [device, peer] : m_peers)
  {
    if (std::erase_if(peer.reaches, [_id](const WaitingRequest& _reach) { return _reach.id == _id; }) != 0)
    {
      m_events.emplace_back(ReachEnded{.id = _id, .isReached = false});
      return;
    }
    if (std::erase_if(peer.waiting, [_id](const WaitingRequest& _request) { return _request.id == _id; }) != 0)
    {
      m_events.emplace_back(RequestEnded{.id = _id, .outcome = RequestOutcome::Unreachable, .answer = {}});
      return;
    }
  }
  for (auto& [ownId, connection] : m_connections)
  {
    if (connection.Cancel(_id, m_events))
    {
      return;
    }
  }
}

bool Endpoint::Answer(const Exchange& _exchange, std::vector<std::uint8_t>&& _answer, std::uint64_t _deadlineNanoseconds) noexcept
{
  const auto connection = m_connections.find(_exchange.connection);
  if (connection == m_connections.end() || _answer.empty() || _answer.size() > Encoding::SESSION_MESSAGE_BYTES_MAX ||
      OutgoingBytes() + _answer.size() > OUTGOING_BYTES_MAX)
  {
    return false;
  }
  return connection->second.Answer(_exchange.number, std::move(_answer), _deadlineNanoseconds);
}

void Endpoint::Receive(const Encoding::PeerAddress& _address, std::span<const std::vector<std::uint8_t>> _datagrams,
                       std::uint64_t _nowNanoseconds) noexcept
{
  if (_datagrams.empty())
  {
    return;
  }
  const auto datagram = Encoding::ReadDatagram(_datagrams.front());
  if (!datagram)
  {
    return;
  }
  if (const auto* sealed = std::get_if<Encoding::SealedDatagram>(&*datagram); sealed != nullptr)
  {
    OnSealed(_address, *sealed, _nowNanoseconds);
  }
  else if (const auto* cookie = std::get_if<Encoding::CookieDatagram>(&*datagram); cookie != nullptr)
  {
    OnCookie(_address, *cookie, _nowNanoseconds);
  }
  else if (const auto* hello = std::get_if<Encoding::HelloDatagram>(&*datagram); hello != nullptr)
  {
    if (const auto message = JoinMessage(*hello, _datagrams, Encoding::HELLO_PIECE_BYTES))
    {
      OnHello(_address, hello->starterId, *message, _nowNanoseconds);
    }
  }
  else if (const auto* reply = std::get_if<Encoding::ReplyDatagram>(&*datagram); reply != nullptr)
  {
    if (const auto message = JoinMessage(*reply, _datagrams, Encoding::REPLY_PIECE_BYTES))
    {
      OnReply(_address, *reply, *message, _nowNanoseconds);
    }
  }
  else if (const auto* finish = std::get_if<Encoding::FinishDatagram>(&*datagram); finish != nullptr)
  {
    if (const auto message = JoinMessage(*finish, _datagrams, Encoding::FINISH_PIECE_BYTES))
    {
      OnFinish(_address, finish->answererId, *message, _nowNanoseconds);
    }
  }
  // A knock is the gate's to answer, and never comes this far.
}

void Endpoint::Advance(std::uint64_t _nowNanoseconds) noexcept
{
  std::erase_if(m_halfOpen, [_nowNanoseconds](const auto& _entry)
                { return _nowNanoseconds - _entry.second.repliedAtNanoseconds >= HALF_OPEN_NANOSECONDS; });
  for (auto& [device, peer] : m_peers)
  {
    AdvancePeer(peer, _nowNanoseconds);
  }
  for (auto entry = m_connections.begin(); entry != m_connections.end();)
  {
    Connection& connection = entry->second;
    connection.Advance(_nowNanoseconds, m_datagrams, m_events);
    if (connection.IsIdle() && _nowNanoseconds - connection.LastHeardNanoseconds() >= IDLE_CONNECTION_NANOSECONDS)
    {
      entry = m_connections.erase(entry);
    }
    else
    {
      ++entry;
    }
  }
}

std::uint64_t Endpoint::NextWakeNanoseconds() const noexcept
{
  std::uint64_t wake = UINT64_MAX;
  for (const auto& [ownId, halfOpen] : m_halfOpen)
  {
    wake = std::min(wake, halfOpen.repliedAtNanoseconds + HALF_OPEN_NANOSECONDS);
  }
  for (const auto& [device, peer] : m_peers)
  {
    for (const WaitingRequest& request : peer.waiting)
    {
      wake = std::min(wake, EndsAtNanoseconds(request));
    }
    for (const WaitingRequest& reach : peer.reaches)
    {
      wake = std::min(wake, EndsAtNanoseconds(reach));
    }
    if (peer.dial)
    {
      wake = std::min(wake, peer.dial->nextSendNanoseconds);
    }
    const auto connection = m_connections.find(peer.current);
    const std::optional<std::uint64_t> waitingSince =
      connection != m_connections.end() ? connection->second.WaitingSinceNanoseconds() : std::nullopt;
    if (waitingSince)
    {
      wake = std::min(wake, *waitingSince + RECONNECT_NANOSECONDS);
    }
  }
  for (const auto& [ownId, connection] : m_connections)
  {
    wake = std::min(wake, connection.NextWakeNanoseconds());
    if (connection.IsIdle())
    {
      wake = std::min(wake, connection.LastHeardNanoseconds() + IDLE_CONNECTION_NANOSECONDS);
    }
  }
  return wake;
}

std::vector<OutgoingDatagram> Endpoint::TakeDatagrams() noexcept
{
  return std::exchange(m_datagrams, {});
}

std::vector<SessionEvent> Endpoint::TakeEvents() noexcept
{
  return std::exchange(m_events, {});
}

std::optional<Encoding::ConnectionId> Endpoint::DrawId() noexcept
{
  for (std::uint32_t draw = 0; draw < DRAWS_MAX; ++draw)
  {
    std::array<std::uint8_t, sizeof(Encoding::ConnectionId)> bytes{};
    if (!m_randomness.Fill(bytes))
    {
      return std::nullopt;
    }
    const Encoding::ConnectionId drawn = CoreLibrary::LoadLe64(bytes.data());
    const bool isDialed =
      std::ranges::any_of(m_peers, [drawn](const auto& _entry) { return _entry.second.dial && _entry.second.dial->ownId == drawn; });
    if (drawn != 0 && !isDialed && !m_connections.contains(drawn) && !m_halfOpen.contains(drawn))
    {
      return drawn;
    }
  }
  return std::nullopt;
}

std::vector<std::uint8_t> Endpoint::OwnGreeting() const noexcept
{
  return Encoding::WriteSessionGreeting({.device = m_ownDevice}).value_or(std::vector<std::uint8_t>{});
}

std::size_t Endpoint::OpenRequestCount(const Crypto::Hash256& _device, const Peer& _peer) const noexcept
{
  std::size_t count = _peer.waiting.size();
  for (const auto& [ownId, connection] : m_connections)
  {
    count += connection.Ends().device == _device ? connection.RequestCount() : 0;
  }
  return count;
}

std::size_t Endpoint::OutgoingBytes() const noexcept
{
  std::size_t byteCount = 0;
  for (const auto& [device, peer] : m_peers)
  {
    for (const WaitingRequest& request : peer.waiting)
    {
      byteCount += request.bytes.size();
    }
  }
  for (const auto& [ownId, connection] : m_connections)
  {
    byteCount += connection.OutgoingBytes();
  }
  return byteCount;
}

std::size_t Endpoint::IncomingBytes() const noexcept
{
  std::size_t byteCount = 0;
  for (const auto& [ownId, connection] : m_connections)
  {
    byteCount += connection.HeldBytes();
  }
  return byteCount;
}

void Endpoint::OnCookie(const Encoding::PeerAddress& _address, const Encoding::CookieDatagram& _cookie,
                        std::uint64_t _nowNanoseconds) noexcept
{
  for (auto& [device, peer] : m_peers)
  {
    if (!peer.dial || peer.dial->ownId != _cookie.starterId || peer.dial->address != _address)
    {
      continue;
    }
    Dial& dial = *peer.dial;
    // Every knock that was resent brings a cookie. The first is enough, until a hello brings another one instead of a
    // reply. That one waits for the hello's turn, so two machines can't go back and forth without a pause.
    if (!dial.cookie)
    {
      dial.nextSendNanoseconds = _nowNanoseconds;
      dial.sendCount = 0;
    }
    dial.cookie = _cookie.cookie;
    return;
  }
}

void Endpoint::OnHello(const Encoding::PeerAddress& _address, Encoding::ConnectionId _starterId, std::span<const std::uint8_t> _hello,
                       std::uint64_t _nowNanoseconds) noexcept
{
  const auto greeting = Encoding::ReadSessionGreeting(_hello);
  if (!greeting || !m_peers.contains(greeting->device))
  {
    return;
  }
  const auto isSameStarter = [&](const ConnectionEnds& _ends)
  { return _ends.peerId == _starterId && _ends.device == greeting->device && _ends.address == _address; };
  for (const auto& [ownId, halfOpen] : m_halfOpen)
  {
    if (isSameStarter(halfOpen.ends))
    {
      Send(_address, halfOpen.reply);
      return;
    }
  }
  if (std::ranges::any_of(m_connections, [&isSameStarter](const auto& _entry) { return isSameStarter(_entry.second.Ends()); }))
  {
    return; // a hello that was late: the starter has had its reply
  }

  const std::optional<Encoding::ConnectionId> ownId = DrawId();
  if (!ownId)
  {
    return;
  }
  Datagrams reply =
    CutMessage(OwnGreeting(), Encoding::REPLY_PIECE_BYTES, [&](Encoding::PiecePlace _place, std::span<const std::uint8_t> _piece)
               { return Encoding::ReplyDatagram{.starterId = _starterId, .answererId = *ownId, .place = _place, .piece = _piece}; });
  if (m_halfOpen.size() >= HALF_OPEN_MAX)
  {
    m_halfOpen.erase(std::ranges::min_element(m_halfOpen, {}, [](const auto& _entry) { return _entry.second.repliedAtNanoseconds; }));
  }
  Send(_address, reply);
  m_halfOpen.emplace(*ownId, HalfOpen{.ends = {.ownId = *ownId, .peerId = _starterId, .device = greeting->device, .address = _address},
                                      .repliedAtNanoseconds = _nowNanoseconds,
                                      .reply = std::move(reply)});
}

void Endpoint::OnReply(const Encoding::PeerAddress& _address, const Encoding::ReplyDatagram& _datagram,
                       std::span<const std::uint8_t> _reply, std::uint64_t _nowNanoseconds) noexcept
{
  const auto greeting = Encoding::ReadSessionGreeting(_reply);
  if (!greeting)
  {
    return;
  }
  // A machine that is there and is not the one that was asked for is no answer: the dial goes on until it ends.
  const auto entry = m_peers.find(greeting->device);
  const std::optional<Dial> dial = entry != m_peers.end() ? entry->second.dial : std::nullopt;
  if (!dial || dial->ownId != _datagram.starterId || dial->address != _address || !dial->firstHelloNanoseconds || !MakeRoom())
  {
    return;
  }
  Datagrams finish =
    CutMessage(OwnGreeting(), Encoding::FINISH_PIECE_BYTES, [&](Encoding::PiecePlace _place, std::span<const std::uint8_t> _piece)
               { return Encoding::FinishDatagram{.answererId = _datagram.answererId, .place = _place, .piece = _piece}; });
  Open({.ownId = dial->ownId, .peerId = _datagram.answererId, .device = greeting->device, .address = _address}, std::move(finish),
       *dial->firstHelloNanoseconds, _nowNanoseconds);
}

void Endpoint::OnFinish(const Encoding::PeerAddress& _address, Encoding::ConnectionId _answererId, std::span<const std::uint8_t> _finish,
                        std::uint64_t _nowNanoseconds) noexcept
{
  const auto greeting = Encoding::ReadSessionGreeting(_finish);
  const auto entry = m_halfOpen.find(_answererId);
  if (!greeting || entry == m_halfOpen.end() || entry->second.ends.device != greeting->device || entry->second.ends.address != _address ||
      !MakeRoom())
  {
    return;
  }
  const ConnectionEnds ends = entry->second.ends;
  const std::uint64_t repliedAt = entry->second.repliedAtNanoseconds;
  m_halfOpen.erase(entry);
  Open(ends, {}, repliedAt, _nowNanoseconds);
}

void Endpoint::OnSealed(const Encoding::PeerAddress& _address, const Encoding::SealedDatagram& _datagram,
                        std::uint64_t _nowNanoseconds) noexcept
{
  const auto entry = m_connections.find(_datagram.receiverId);
  // The first stage's addresses are fixed. Following a machine to another one takes a cipher that shows who sent this.
  if (entry == m_connections.end() || entry->second.Ends().address != _address)
  {
    return;
  }
  const std::size_t heldBytes = IncomingBytes();
  entry->second.Receive(_datagram, INCOMING_BYTES_MAX - std::min(heldBytes, INCOMING_BYTES_MAX), _nowNanoseconds, m_events);
}

bool Endpoint::MakeRoom() noexcept
{
  if (m_connections.size() < CONNECTIONS_MAX)
  {
    return true;
  }
  auto longestSilent = m_connections.end();
  for (auto entry = m_connections.begin(); entry != m_connections.end(); ++entry)
  {
    if (entry->second.IsIdle() &&
        (longestSilent == m_connections.end() || entry->second.LastHeardNanoseconds() < longestSilent->second.LastHeardNanoseconds()))
    {
      longestSilent = entry;
    }
  }
  if (longestSilent == m_connections.end())
  {
    return false;
  }
  m_connections.erase(longestSilent);
  return true;
}

void Endpoint::Open(const ConnectionEnds& _ends, Datagrams&& _finish, std::uint64_t _presentAtNanoseconds,
                    std::uint64_t _nowNanoseconds) noexcept
{
  const auto entry = m_peers.find(_ends.device);
  if (entry == m_peers.end())
  {
    return;
  }
  Peer& peer = entry->second;
  std::vector<WaitingRequest> waiting = std::exchange(peer.waiting, {});
  const auto previous = m_connections.find(peer.current);
  if (previous != m_connections.end())
  {
    for (WaitingRequest& request : previous->second.TakeUnsent(_nowNanoseconds))
    {
      waiting.push_back(std::move(request));
    }
  }
  Connection& connection =
    m_connections.try_emplace(_ends.ownId, _ends, std::move(_finish), _presentAtNanoseconds, _nowNanoseconds).first->second;
  peer.current = _ends.ownId;
  peer.dial.reset();
  for (WaitingRequest& request : waiting)
  {
    connection.Ask(std::move(request), _nowNanoseconds);
  }
}

void Endpoint::AdvanceReaches(Peer& _peer, std::uint64_t _nowNanoseconds) noexcept
{
  const auto current = m_connections.find(_peer.current);
  const bool isReached = current != m_connections.end() && current->second.IsReached(_nowNanoseconds);
  const auto isOver = [isReached, _nowNanoseconds](const WaitingRequest& _reach)
  { return isReached || EndsAtNanoseconds(_reach) <= _nowNanoseconds; };
  for (const WaitingRequest& reach : _peer.reaches)
  {
    if (isOver(reach))
    {
      m_events.emplace_back(ReachEnded{.id = reach.id, .isReached = isReached});
    }
  }
  std::erase_if(_peer.reaches, isOver);
  if (current != m_connections.end())
  {
    current->second.SeekPresence(!_peer.reaches.empty());
  }
}

void Endpoint::AdvancePeer(Peer& _peer, std::uint64_t _nowNanoseconds) noexcept
{
  AdvanceReaches(_peer, _nowNanoseconds);
  const auto current = m_connections.find(_peer.current);
  if (current != m_connections.end())
  {
    const std::optional<std::uint64_t> waitingSince = current->second.WaitingSinceNanoseconds();
    if (!waitingSince || _nowNanoseconds - *waitingSince < RECONNECT_NANOSECONDS)
    {
      return;
    }
    // The other machine may have restarted and forgotten this connection. What has left stays with it until it ends.
    _peer.waiting = current->second.TakeUnsent(_nowNanoseconds);
    current->second.SeekPresence(false);
  }
  _peer.current = 0;

  for (const WaitingRequest& request : _peer.waiting)
  {
    if (EndsAtNanoseconds(request) <= _nowNanoseconds)
    {
      m_events.emplace_back(RequestEnded{.id = request.id, .outcome = RequestOutcome::Unreachable, .answer = {}});
    }
  }
  std::erase_if(_peer.waiting,
                [_nowNanoseconds](const WaitingRequest& _request) { return EndsAtNanoseconds(_request) <= _nowNanoseconds; });
  if (_peer.waiting.empty() && _peer.reaches.empty())
  {
    _peer.dial.reset();
    return;
  }
  AdvanceDial(_peer, _nowNanoseconds);
}

void Endpoint::AdvanceDial(Peer& _peer, std::uint64_t _nowNanoseconds) noexcept
{
  if (!_peer.dial || _peer.dial->address != _peer.address)
  {
    const std::optional<Encoding::ConnectionId> ownId = DrawId();
    if (!ownId)
    {
      _peer.dial.reset();
      return; // without randomness no machine is reached, and what waits ends in time
    }
    _peer.dial = Dial{.ownId = *ownId,
                      .address = _peer.address,
                      .cookie = std::nullopt,
                      .firstHelloNanoseconds = std::nullopt,
                      .nextSendNanoseconds = _nowNanoseconds,
                      .sendCount = 0};
  }
  Dial& dial = *_peer.dial;
  if (dial.nextSendNanoseconds > _nowNanoseconds)
  {
    return;
  }
  if (dial.cookie && dial.sendCount >= HELLOS_PER_COOKIE)
  {
    dial.cookie.reset();
    dial.sendCount = 0;
  }
  if (dial.cookie)
  {
    dial.firstHelloNanoseconds = dial.firstHelloNanoseconds.value_or(_nowNanoseconds);
    Send(
      dial.address,
      CutMessage(OwnGreeting(), Encoding::HELLO_PIECE_BYTES, [&dial](Encoding::PiecePlace _place, std::span<const std::uint8_t> _piece)
                 { return Encoding::HelloDatagram{.starterId = dial.ownId, .cookie = *dial.cookie, .place = _place, .piece = _piece}; }));
  }
  else if (auto knock = Encoding::WriteDatagram(Encoding::KnockDatagram{.starterId = dial.ownId}))
  {
    m_datagrams.push_back({.address = dial.address, .bytes = *std::move(knock)});
  }
  dial.nextSendNanoseconds = _nowNanoseconds + (DIAL_INTERVAL_NANOSECONDS << std::min(dial.sendCount, DIAL_DOUBLINGS_MAX));
  ++dial.sendCount;
}

void Endpoint::Send(const Encoding::PeerAddress& _address, const Datagrams& _datagrams) noexcept
{
  for (const std::vector<std::uint8_t>& datagram : _datagrams)
  {
    m_datagrams.push_back({.address = _address, .bytes = datagram});
  }
}

} // namespace Neuron::Session
