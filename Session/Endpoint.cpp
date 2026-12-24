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

/// From when on an end of a connection tries for new keys.
[[nodiscard]] std::uint64_t NewKeysAtNanoseconds(const Connection& _connection) noexcept
{
  return _connection.OpenedNanoseconds() + (_connection.IsStarter() ? NEW_KEYS_NANOSECONDS : NEW_KEYS_ANSWERER_NANOSECONDS);
}

/// How long a connection that is not in use is kept without a sign of life.
[[nodiscard]] std::uint64_t ForgottenAtNanoseconds(const Connection& _connection) noexcept
{
  if (!_connection.IsShared())
  {
    return _connection.OpenedNanoseconds() + UNSHARED_CONNECTION_NANOSECONDS;
  }
  const std::uint64_t heard = _connection.LastHeardNanoseconds();
  return std::min(heard + IDLE_CONNECTION_NANOSECONDS,
                  std::max(heard, _connection.OpenedNanoseconds() + NEW_KEYS_ANSWERER_NANOSECONDS) + IDLE_OLD_KEYS_NANOSECONDS);
}

} // namespace

Endpoint::Endpoint(const PeerName& _own, SessionIdentity& _identity, Randomness& _randomness) noexcept
  : m_own(_own),
    m_identity(_identity),
    m_randomness(_randomness)
{
}

void Endpoint::SetPeers(std::span<const PeerName> _peers) noexcept
{
  // A peer of an open kind is in no list, and stays for as long as its kind is open.
  const auto isGone = [this, _peers](const PeerName& _peer)
  { return std::ranges::find(_peers, _peer) == _peers.end() && !m_openKinds.contains(_peer.kind); };
  m_listed.clear();
  m_listed.insert(_peers.begin(), _peers.end());

  for (auto entry = m_peers.begin(); entry != m_peers.end();)
  {
    if (!isGone(entry->first))
    {
      ++entry;
      continue;
    }
    EndWaiting(entry->second);
    entry = m_peers.erase(entry);
  }
  for (auto entry = m_connections.begin(); entry != m_connections.end();)
  {
    const ConnectionEnds& ends = entry->second.Ends();
    if (!isGone(ends.peer) && m_identity.StillStands(ends.peer, ends.proof))
    {
      ++entry;
      continue;
    }
    entry->second.Close(m_events);
    entry = m_connections.erase(entry);
  }

  for (const PeerName& peer : _peers)
  {
    if (peer != m_own)
    {
      m_peers.try_emplace(peer);
    }
  }
}

void Endpoint::SetOpenKind(PeerKind _kind, bool _isOpen) noexcept
{
  if (_isOpen)
  {
    m_openKinds.insert(_kind);
    return;
  }
  if (m_openKinds.erase(_kind) != 0)
  {
    std::erase_if(m_kept, [_kind](const PeerName& _peer) { return _peer.kind == _kind; });
    // Whoever was a peer only because the kind was open is none any more.
    const std::vector<PeerName> listed(m_listed.begin(), m_listed.end());
    SetPeers(listed);
  }
}

bool Endpoint::AdmitToOpenKind(const PeerName& _peer) noexcept
{
  if (!m_openKinds.contains(_peer.kind))
  {
    return false;
  }
  const auto isAdmitted = [this, &_peer](const auto& _entry)
  { return _entry.first.kind == _peer.kind && !m_listed.contains(_entry.first); };
  // One that has no connection left makes way first.
  std::erase_if(m_peers,
                [this, &isAdmitted](const auto& _entry)
                {
                  return isAdmitted(_entry) && _entry.second.waiting.empty() && _entry.second.reaches.empty() &&
                         std::ranges::none_of(m_connections, [&_entry](const auto& _connection)
                                              { return _connection.second.Ends().peer == _entry.first; });
                });
  if (static_cast<std::size_t>(std::ranges::count_if(m_peers, isAdmitted)) >= BoundsOf(_peer.kind).connectionsMax)
  {
    // The kind is full. Whoever only holds a place makes way, the one that has held it longest first.
    auto leaving = m_peers.end();
    for (auto entry = m_peers.begin(); entry != m_peers.end(); ++entry)
    {
      if (isAdmitted(*entry) && !m_kept.contains(entry->first) &&
          (leaving == m_peers.end() || entry->second.admission < leaving->second.admission))
      {
        leaving = entry;
      }
    }
    if (leaving == m_peers.end())
    {
      return false;
    }
    Drop(PeerName(leaving->first));
  }
  m_peers.try_emplace(_peer).first->second.admission = ++m_admissions;
  return true;
}

void Endpoint::Keep(const PeerName& _peer) noexcept
{
  if (m_openKinds.contains(_peer.kind) && !m_listed.contains(_peer) && m_peers.contains(_peer))
  {
    m_kept.insert(_peer);
  }
}

void Endpoint::Dismiss(const PeerName& _peer) noexcept
{
  if (m_listed.contains(_peer))
  {
    return;
  }
  Drop(_peer);
  // Kept is a name, and outlives the peer's last connection: a pairing's machine that dials again is the same one. This
  // ends that too.
  m_kept.erase(_peer);
}

bool Endpoint::HasConnection(const PeerName& _peer) const noexcept
{
  return std::ranges::any_of(m_connections, [&_peer](const auto& _connection) { return _connection.second.Ends().peer == _peer; });
}

std::optional<Encoding::PeerAddress> Endpoint::AddressOf(const PeerName& _peer) const noexcept
{
  // The connection that new requests go to, if there is one, and any other with that peer otherwise.
  const auto peer = m_peers.find(_peer);
  if (peer != m_peers.end() && peer->second.current != 0)
  {
    if (const auto current = m_connections.find(peer->second.current); current != m_connections.end())
    {
      return current->second.Ends().address;
    }
  }
  for (const auto& [id, connection] : m_connections)
  {
    if (connection.Ends().peer == _peer)
    {
      return connection.Ends().address;
    }
  }
  return std::nullopt;
}

std::optional<Encoding::ConnectionId> Endpoint::ConnectionOf(const PeerName& _peer) const noexcept
{
  const auto peer = m_peers.find(_peer);
  return peer != m_peers.end() && peer->second.current != 0 && m_connections.contains(peer->second.current)
           ? std::optional(peer->second.current)
           : std::nullopt;
}

void Endpoint::EndWaiting(const Peer& _peer) noexcept
{
  for (const WaitingRequest& request : _peer.waiting)
  {
    m_events.emplace_back(RequestEnded{.id = request.id, .outcome = RequestOutcome::Unreachable, .answer = {}});
  }
  for (const WaitingRequest& reach : _peer.reaches)
  {
    m_events.emplace_back(ReachEnded{.id = reach.id, .isReached = false});
  }
}

void Endpoint::Drop(const PeerName& _peer) noexcept
{
  if (const auto entry = m_peers.find(_peer); entry != m_peers.end())
  {
    EndWaiting(entry->second);
    m_peers.erase(entry);
  }
  for (auto entry = m_connections.begin(); entry != m_connections.end();)
  {
    if (entry->second.Ends().peer != _peer)
    {
      ++entry;
      continue;
    }
    entry->second.Close(m_events);
    entry = m_connections.erase(entry);
  }
  m_kept.erase(_peer);
}

std::expected<RequestId, AskFault> Endpoint::Ask(const PeerName& _peer, const Encoding::PeerAddress& _address,
                                                 std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds,
                                                 std::uint64_t _nowNanoseconds) noexcept
{
  const auto entry = m_peers.find(_peer);
  if (entry == m_peers.end())
  {
    return std::unexpected(AskFault::NotAPeer);
  }
  const KindBounds bounds = BoundsOf(_peer.kind);
  if (_request.empty() || _request.size() > Encoding::SESSION_MESSAGE_BYTES_MAX)
  {
    return std::unexpected(AskFault::SizeOutOfRange);
  }
  Peer& peer = entry->second;
  if (OpenRequestCount(_peer, peer) >= bounds.requestsPerPeerMax || OutgoingBytes(_peer.kind) + _request.size() > bounds.outgoingBytesMax)
  {
    return std::unexpected(AskFault::Full);
  }

  const RequestId id = m_nextRequestId;
  ++m_nextRequestId;
  peer.address = _address;
  WaitingRequest request{
    .id = id, .bytes = std::move(_request), .deadlineNanoseconds = _deadlineNanoseconds, .waitingSinceNanoseconds = _nowNanoseconds};
  const auto connection = m_connections.find(peer.current);
  if (connection != m_connections.end() && _nowNanoseconds - connection->second.OpenedNanoseconds() < OLD_KEYS_NANOSECONDS)
  {
    connection->second.Ask(std::move(request), _nowNanoseconds);
  }
  else
  {
    peer.waiting.push_back(std::move(request));
  }
  return id;
}

std::expected<RequestId, AskFault> Endpoint::Reach(const PeerName& _peer, const Encoding::PeerAddress& _address,
                                                   std::uint64_t _deadlineNanoseconds, std::uint64_t _nowNanoseconds) noexcept
{
  const auto entry = m_peers.find(_peer);
  if (entry == m_peers.end())
  {
    return std::unexpected(AskFault::NotAPeer);
  }
  Peer& peer = entry->second;
  if (peer.reaches.size() >= BoundsOf(_peer.kind).requestsPerPeerMax)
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
  for (auto& [name, peer] : m_peers)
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
  if (connection == m_connections.end() || _answer.empty() || _answer.size() > Encoding::SESSION_MESSAGE_BYTES_MAX)
  {
    return false;
  }
  const PeerKind kind = connection->second.Ends().peer.kind;
  if (OutgoingBytes(kind) + _answer.size() > BoundsOf(kind).outgoingBytesMax)
  {
    return false;
  }
  return connection->second.Answer(_exchange.number, std::move(_answer), _deadlineNanoseconds);
}

void Endpoint::End(const Exchange& _exchange) noexcept
{
  const auto connection = m_connections.find(_exchange.connection);
  if (connection == m_connections.end())
  {
    return;
  }
  // Whoever it was current for finds it gone at its next turn, and dials anew when it has something to ask.
  connection->second.Close(m_events);
  m_connections.erase(connection);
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
  for (auto& [name, peer] : m_peers)
  {
    AdvancePeer(peer, _nowNanoseconds);
  }
  for (auto entry = m_connections.begin(); entry != m_connections.end();)
  {
    Connection& connection = entry->second;
    if (_nowNanoseconds - connection.OpenedNanoseconds() >= KEYS_NANOSECONDS_MAX)
    {
      connection.Close(m_events);
      entry = m_connections.erase(entry);
      continue;
    }
    connection.Advance(_nowNanoseconds, m_datagrams, m_events);
    if (connection.IsIdle() && _nowNanoseconds >= ForgottenAtNanoseconds(connection))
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
  for (const auto& [name, peer] : m_peers)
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
      wake = std::min(wake, *waitingSince + connection->second.PatienceNanoseconds());
    }
    if (m_connections.contains(peer.opening))
    {
      wake = std::min(wake, peer.openingUntilNanoseconds);
    }
    else if (connection != m_connections.end() && !peer.dial && !connection->second.IsIdle())
    {
      wake = std::min(wake, std::max(NewKeysAtNanoseconds(connection->second), peer.nextNewKeysNanoseconds));
    }
    if (connection != m_connections.end() && !connection->second.IsIdle())
    {
      wake = std::min(wake, connection->second.OpenedNanoseconds() + OLD_KEYS_NANOSECONDS);
    }
  }
  for (const auto& [ownId, connection] : m_connections)
  {
    wake = std::min(wake, connection.NextWakeNanoseconds());
    wake = std::min(wake, connection.IsIdle() ? ForgottenAtNanoseconds(connection) : connection.OpenedNanoseconds() + KEYS_NANOSECONDS_MAX);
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

std::size_t Endpoint::OpenRequestCount(const PeerName& _name, const Peer& _peer) const noexcept
{
  std::size_t count = _peer.waiting.size();
  for (const auto& [ownId, connection] : m_connections)
  {
    count += connection.Ends().peer == _name ? connection.RequestCount() : 0;
  }
  return count;
}

std::size_t Endpoint::OutgoingBytes(PeerKind _kind) const noexcept
{
  std::size_t byteCount = 0;
  for (const auto& [name, peer] : m_peers)
  {
    if (name.kind != _kind)
    {
      continue;
    }
    for (const WaitingRequest& request : peer.waiting)
    {
      byteCount += request.bytes.size();
    }
  }
  for (const auto& [ownId, connection] : m_connections)
  {
    byteCount += connection.Ends().peer.kind == _kind ? connection.OutgoingBytes() : 0;
  }
  return byteCount;
}

std::size_t Endpoint::IncomingBytes(PeerKind _kind) const noexcept
{
  std::size_t byteCount = 0;
  for (const auto& [ownId, connection] : m_connections)
  {
    byteCount += connection.Ends().peer.kind == _kind ? connection.HeldBytes() : 0;
  }
  return byteCount;
}

void Endpoint::OnCookie(const Encoding::PeerAddress& _address, const Encoding::CookieDatagram& _cookie,
                        std::uint64_t _nowNanoseconds) noexcept
{
  for (auto& [name, peer] : m_peers)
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
  // A hello that is sent again is answered with the same reply. One with other bytes is another handshake, whatever ID it
  // bears: its sender may have copied that.
  for (const auto& [ownId, halfOpen] : m_halfOpen)
  {
    if (halfOpen.starterId == _starterId && halfOpen.address == _address && std::ranges::equal(halfOpen.hello, _hello))
    {
      Send(_address, halfOpen.reply);
      return;
    }
  }
  if (std::ranges::any_of(m_connections, [&](const auto& _entry)
                          { return _entry.second.Ends().peerId == _starterId && _entry.second.Ends().address == _address; }))
  {
    return; // a hello that was late: the starter has had its reply
  }

  if (!m_budget.Take(_address, IsKnownSender(_address), _nowNanoseconds))
  {
    return; // as if it had been lost: the starter sends it again
  }
  const std::optional<Encoding::ConnectionId> ownId = DrawId();
  if (!ownId)
  {
    return;
  }
  auto agreement = KeyAgreement::Answer(m_identity, m_randomness, _hello, _starterId, *ownId);
  if (agreement == nullptr)
  {
    return;
  }
  Datagrams reply =
    CutMessage(agreement->Message(), Encoding::REPLY_PIECE_BYTES, [&](Encoding::PiecePlace _place, std::span<const std::uint8_t> _piece)
               { return Encoding::ReplyDatagram{.starterId = _starterId, .answererId = *ownId, .place = _place, .piece = _piece}; });
  MakeHalfOpenRoom(_address);
  Send(_address, reply);
  m_halfOpen.emplace(*ownId, HalfOpen{.starterId = _starterId,
                                      .address = _address,
                                      .repliedAtNanoseconds = _nowNanoseconds,
                                      .hello = std::vector<std::uint8_t>(_hello.begin(), _hello.end()),
                                      .agreement = std::move(agreement),
                                      .reply = std::move(reply)});
}

void Endpoint::OnReply(const Encoding::PeerAddress& _address, const Encoding::ReplyDatagram& _datagram,
                       std::span<const std::uint8_t> _reply, std::uint64_t _nowNanoseconds) noexcept
{
  const auto entry = std::ranges::find_if(m_peers,
                                          [&](const auto& _entry)
                                          {
                                            const std::optional<Dial>& dial = _entry.second.dial;
                                            return dial && dial->ownId == _datagram.starterId && dial->address == _address;
                                          });
  if (entry == m_peers.end())
  {
    return;
  }
  auto& [name, peer] = *entry;
  if (!peer.dial || peer.dial->agreement == nullptr || _nowNanoseconds - peer.dial->helloNanoseconds >= HELLO_NANOSECONDS)
  {
    return;
  }
  // A reply that is not from the machine that was asked for is no answer: the dial goes on until it ends.
  std::optional<PeerName> another;
  std::optional<Agreed> agreed = peer.dial->agreement->TakeReply(_reply, _datagram.answererId, name, another);
  if (!agreed)
  {
    // Who is there instead is worth knowing to whoever looks for it. Once: a reply can be sent again by anybody.
    if (another && !std::exchange(peer.dial->isAnotherTold, true))
    {
      m_events.emplace_back(AnotherAnswered{.asked = name, .shown = *another, .address = _address});
    }
    return;
  }
  const Encoding::ConnectionId ownId = peer.dial->ownId;
  // From the first hello on, so it is too long rather than too short when some were lost.
  const std::uint64_t roundTrip = _nowNanoseconds - peer.dial->helloNanoseconds;
  peer.dial.reset();
  if (!MakeRoom(name, peer))
  {
    peer.nextNewKeysNanoseconds = _nowNanoseconds + NEW_KEYS_PAUSE_NANOSECONDS;
    return;
  }
  Datagrams finish =
    CutMessage(agreed->finish, Encoding::FINISH_PIECE_BYTES, [&](Encoding::PiecePlace _place, std::span<const std::uint8_t> _piece)
               { return Encoding::FinishDatagram{.answererId = _datagram.answererId, .place = _place, .piece = _piece}; });
  // The other end may not take the finish. Until it is heard on the new connection, nothing goes there.
  const ConnectionEnds ends{
    .ownId = ownId, .peerId = _datagram.answererId, .peer = name, .address = _address, .proof = std::move(agreed->proof)};
  m_connections.try_emplace(ownId, ends, std::move(agreed->keys), std::move(finish), _nowNanoseconds, _nowNanoseconds);
  peer.opening = ownId;
  peer.openingUntilNanoseconds = _nowNanoseconds + std::clamp(2 * roundTrip, OPENING_NANOSECONDS_MIN, OPENING_NANOSECONDS_MAX);
}

void Endpoint::OnFinish(const Encoding::PeerAddress& _address, Encoding::ConnectionId _answererId, std::span<const std::uint8_t> _finish,
                        std::uint64_t _nowNanoseconds) noexcept
{
  const auto entry = m_halfOpen.find(_answererId);
  // Its age is asked here too: after a machine slept this may be the first thing that runs.
  if (entry == m_halfOpen.end() || entry->second.address != _address ||
      _nowNanoseconds - entry->second.repliedAtNanoseconds >= HALF_OPEN_NANOSECONDS)
  {
    return;
  }
  std::optional<Agreed> agreed = entry->second.agreement->TakeFinish(_finish);
  if (!agreed)
  {
    if (entry->second.agreement->IsOver())
    {
      m_halfOpen.erase(entry);
    }
    return;
  }
  const ConnectionEnds ends{
    .ownId = _answererId, .peerId = entry->second.starterId, .peer = agreed->peer, .address = _address, .proof = std::move(agreed->proof)};
  const std::uint64_t repliedAt = entry->second.repliedAtNanoseconds;
  m_halfOpen.erase(entry);
  // Only now does it show who that was.
  auto peer = m_peers.find(ends.peer);
  if (peer == m_peers.end() && AdmitToOpenKind(ends.peer))
  {
    peer = m_peers.find(ends.peer);
  }
  if (peer == m_peers.end() || !MakeRoom(ends.peer, peer->second))
  {
    return;
  }
  Connection& connection =
    m_connections.try_emplace(ends.ownId, ends, std::move(agreed->keys), Datagrams{}, repliedAt, _nowNanoseconds).first->second;
  Adopt(peer->second, connection, _nowNanoseconds);
}

void Endpoint::OnSealed(const Encoding::PeerAddress& _address, const Encoding::SealedDatagram& _datagram,
                        std::uint64_t _nowNanoseconds) noexcept
{
  const auto entry = m_connections.find(_datagram.receiverId);
  if (entry == m_connections.end() || _nowNanoseconds - entry->second.OpenedNanoseconds() >= KEYS_NANOSECONDS_MAX)
  {
    return;
  }
  Connection& connection = entry->second;
  const bool wasShared = connection.IsShared();
  const PeerKind kind = connection.Ends().peer.kind;
  const std::size_t roomBytes = BoundsOf(kind).incomingBytesMax;
  connection.Receive(_address, _datagram, roomBytes - std::min(IncomingBytes(kind), roomBytes), _nowNanoseconds, m_events);
  const auto peer = m_peers.find(connection.Ends().peer);
  if (peer == m_peers.end() || wasShared || !connection.IsShared())
  {
    return;
  }
  // One that was given up may be heard late, and then a newer one may be there already.
  const auto current = m_connections.find(peer->second.current);
  if (peer->second.opening == entry->first || current == m_connections.end() ||
      current->second.OpenedNanoseconds() <= connection.OpenedNanoseconds())
  {
    Adopt(peer->second, connection, _nowNanoseconds);
  }
}

bool Endpoint::IsKnownSender(const Encoding::PeerAddress& _address) const noexcept
{
  return std::ranges::any_of(m_connections, [&_address](const auto& _entry)
                             { return _entry.second.IsShared() && _entry.second.Ends().address == _address; }) ||
         std::ranges::any_of(m_peers, [&_address](const auto& _entry) { return _entry.second.address == _address; });
}

bool Endpoint::MakeRoom(const PeerName& _name, const Peer& _peer) noexcept
{
  const auto longestSilent = [this](const auto& _mayLeave)
  {
    auto leaving = m_connections.end();
    for (auto entry = m_connections.begin(); entry != m_connections.end(); ++entry)
    {
      if (_mayLeave(entry->second) &&
          (leaving == m_connections.end() || entry->second.LastHeardNanoseconds() < leaving->second.LastHeardNanoseconds()))
      {
        leaving = entry;
      }
    }
    return leaving;
  };
  const auto isDevices = [&_name](const Connection& _connection) { return _connection.Ends().peer == _name; };
  const KindBounds bounds = BoundsOf(_name.kind);

  const auto count = std::ranges::count_if(m_connections, [&isDevices](const auto& _entry) { return isDevices(_entry.second); });
  if (static_cast<std::size_t>(count) >= bounds.connectionsPerPeerMax)
  {
    auto leaving = longestSilent([&](const Connection& _connection)
                                 { return isDevices(_connection) && _connection.IsIdle() && _connection.Ends().ownId != _peer.current; });
    if (leaving == m_connections.end())
    {
      leaving =
        longestSilent([&](const Connection& _connection) { return isDevices(_connection) && _connection.Ends().ownId != _peer.current; });
    }
    if (leaving == m_connections.end())
    {
      return false; // a kind that may have one connection for each peer, and that one is in use
    }
    leaving->second.Close(m_events);
    m_connections.erase(leaving);
    return true;
  }
  // Only what its own kind holds counts, and only one of its own kind makes way (ADR-124).
  const auto isOfKind = [&_name](const Connection& _connection) { return _connection.Ends().peer.kind == _name.kind; };
  const auto kindCount = std::ranges::count_if(m_connections, [&isOfKind](const auto& _entry) { return isOfKind(_entry.second); });
  if (static_cast<std::size_t>(kindCount) < bounds.connectionsMax)
  {
    return true;
  }
  const bool isFirst = !m_connections.contains(_peer.current);
  const auto leaving = longestSilent([&](const Connection& _connection)
                                     { return isOfKind(_connection) && _connection.IsIdle() && (isFirst || isDevices(_connection)); });
  if (leaving == m_connections.end())
  {
    return false;
  }
  m_connections.erase(leaving);
  return true;
}

void Endpoint::MakeHalfOpenRoom(const Encoding::PeerAddress& _address) noexcept
{
  const auto countOf = [this](const Encoding::PeerAddress& _sender)
  {
    return static_cast<std::size_t>(
      std::ranges::count_if(m_halfOpen, [&_sender](const auto& _entry) { return IsSameSender(_entry.second.address, _sender); }));
  };
  const bool isSendersFull = countOf(_address) >= HALF_OPEN_PER_SENDER_MAX;
  if (!isSendersFull && m_halfOpen.size() < HALF_OPEN_MAX)
  {
    return;
  }
  // The oldest of the sender that has the most, which may be this one. So whoever has only one keeps it until there are
  // more senders than places.
  auto leaving = m_halfOpen.end();
  std::size_t mostCount = 0;
  for (auto entry = m_halfOpen.begin(); entry != m_halfOpen.end(); ++entry)
  {
    if (isSendersFull && !IsSameSender(entry->second.address, _address))
    {
      continue;
    }
    const std::size_t count = countOf(entry->second.address);
    if (count > mostCount || (count == mostCount && entry->second.repliedAtNanoseconds < leaving->second.repliedAtNanoseconds))
    {
      leaving = entry;
      mostCount = count;
    }
  }
  m_halfOpen.erase(leaving);
}

void Endpoint::Adopt(Peer& _peer, Connection& _connection, std::uint64_t _nowNanoseconds) noexcept
{
  std::vector<WaitingRequest> waiting = std::exchange(_peer.waiting, {});
  const auto previous = m_connections.find(_peer.current);
  if (previous != m_connections.end())
  {
    for (WaitingRequest& request : previous->second.TakeUnsent(_nowNanoseconds))
    {
      waiting.push_back(std::move(request));
    }
    previous->second.SeekPresence(false);
  }
  _peer.current = _connection.Ends().ownId;
  if (_peer.opening == _peer.current)
  {
    _peer.opening = 0;
  }
  _peer.dial.reset();
  for (WaitingRequest& request : waiting)
  {
    _connection.Ask(std::move(request), _nowNanoseconds);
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
  GiveUpOpening(_peer, _nowNanoseconds);
  const auto current = m_connections.find(_peer.current);
  if (current != m_connections.end())
  {
    const std::optional<std::uint64_t> waitingSince = current->second.WaitingSinceNanoseconds();
    const bool isSilent = waitingSince && _nowNanoseconds - *waitingSince >= current->second.PatienceNanoseconds();
    if (!isSilent && _nowNanoseconds - current->second.OpenedNanoseconds() < OLD_KEYS_NANOSECONDS)
    {
      AdvanceNewKeys(_peer, current->second, _nowNanoseconds);
      return;
    }
    // The other machine may have restarted and forgotten this connection. What has left stays with it until it ends.
    for (WaitingRequest& request : current->second.TakeUnsent(_nowNanoseconds))
    {
      _peer.waiting.push_back(std::move(request));
    }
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
  if (_peer.opening == 0)
  {
    AdvanceDial(_peer, _peer.address, _nowNanoseconds);
  }
}

void Endpoint::AdvanceNewKeys(Peer& _peer, const Connection& _current, std::uint64_t _nowNanoseconds) noexcept
{
  const std::uint64_t dueNanoseconds = NewKeysAtNanoseconds(_current);
  if (_nowNanoseconds < dueNanoseconds)
  {
    _peer.dial.reset(); // of a time when this connection was not there
    return;
  }
  // Once begun it goes on, also when the last request has ended meanwhile: most take less time than a handshake.
  const bool isBegun = _peer.dial || (!_current.IsIdle() && _nowNanoseconds >= _peer.nextNewKeysNanoseconds);
  if (_peer.opening != 0 || !isBegun)
  {
    return;
  }
  if (_peer.dial && _nowNanoseconds - _peer.dial->begunNanoseconds >= REACH_NANOSECONDS)
  {
    _peer.dial.reset();
  }
  else
  {
    AdvanceDial(_peer, _current.Ends().address, _nowNanoseconds);
  }
  if (!_peer.dial)
  {
    _peer.nextNewKeysNanoseconds = _nowNanoseconds + NEW_KEYS_PAUSE_NANOSECONDS;
  }
}

void Endpoint::GiveUpOpening(Peer& _peer, std::uint64_t _nowNanoseconds) noexcept
{
  if (!m_connections.contains(_peer.opening))
  {
    _peer.opening = 0;
  }
  else if (_nowNanoseconds >= _peer.openingUntilNanoseconds)
  {
    // It stays, and serves after all if the other end is heard on it later.
    _peer.opening = 0;
    _peer.nextNewKeysNanoseconds = _nowNanoseconds + NEW_KEYS_PAUSE_NANOSECONDS;
  }
}

void Endpoint::AdvanceDial(Peer& _peer, const Encoding::PeerAddress& _address, std::uint64_t _nowNanoseconds) noexcept
{
  const bool isHelloOld =
    _peer.dial && _peer.dial->agreement != nullptr && _nowNanoseconds - _peer.dial->helloNanoseconds >= HELLO_NANOSECONDS;
  if (!_peer.dial || _peer.dial->address != _address || isHelloOld)
  {
    const std::optional<Encoding::ConnectionId> ownId = DrawId();
    if (!ownId)
    {
      _peer.dial.reset();
      return; // without randomness no machine is reached, and what waits ends in time
    }
    _peer.dial = Dial{.ownId = *ownId,
                      .address = _address,
                      .cookie = std::nullopt,
                      .agreement = nullptr,
                      .begunNanoseconds = _nowNanoseconds,
                      .helloNanoseconds = 0,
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
    // The keys of a handshake are made only for a machine that answered.
    if (dial.agreement == nullptr)
    {
      dial.agreement = KeyAgreement::Start(m_identity, m_randomness, dial.ownId);
      dial.helloNanoseconds = _nowNanoseconds;
    }
    if (dial.agreement == nullptr)
    {
      _peer.dial.reset();
      return;
    }
    Send(
      dial.address,
      CutMessage(dial.agreement->Message(), Encoding::HELLO_PIECE_BYTES,
                 [&dial](Encoding::PiecePlace _place, std::span<const std::uint8_t> _piece)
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

std::optional<std::uint64_t> Endpoint::SmoothedRoundTripNanoseconds(const PeerName& _peer) const noexcept
{
  const auto current = ConnectionOf(_peer);
  return current ? m_connections.at(*current).SmoothedRoundTripNanoseconds() : std::nullopt;
}

} // namespace Neuron::Session
