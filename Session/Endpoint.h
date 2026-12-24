// Session/Endpoint.h
//
// This machine's end of its sessions with the owner's other devices (ADR-052), and with the machines it knows by their keys
// (ADR-124). It reaches a machine with the cookie and
// the handshake, keeps the connections, and gives every request one outcome.
//
// It does no I/O. Its owner, the identity broker, tells it the time, hands it what the network gate passes on, calls
// Advance after that and whenever NextWakeNanoseconds says, and takes the datagrams and the events out. All times are
// of the clock that only moves forward.
//
// The other end of every connection is a peer the owner of the endpoint named and that proved it (ADR-074), and nothing is
// ever sent without a cipher. The keys of a connection are renewed by making another one beside it (ADR-075). What a peer
// may ask is its owner's to say, and it ends a connection on which something else was asked.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/Datagram.h"
#include "Encoding/PeerAddress.h"
#include "Session/Connection.h"
#include "Session/KeyAgreement.h"
#include "Session/Randomness.h"
#include "Session/HandshakeBudget.h"
#include "Session/PeerName.h"
#include "Session/SessionEvent.h"
#include "Session/SessionIdentity.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <vector>

namespace Neuron::Session
{

/// How long a machine is tried before a request to it ends as unreachable, if its deadline does not come first.
inline constexpr std::uint64_t REACH_NANOSECONDS = 5'000'000'000;
/// How long a new connection is given for its first sign of life before another is tried beside it, at least and at most.
/// Between them it goes by how long the handshake took.
inline constexpr std::uint64_t OPENING_NANOSECONDS_MIN = 1'000'000'000;
inline constexpr std::uint64_t OPENING_NANOSECONDS_MAX = 3'000'000'000;
/// How long a connection is kept that has had no sign of life at all. The other end may have it, and have sent on it, while
/// the way was cut.
inline constexpr std::uint64_t UNSHARED_CONNECTION_NANOSECONDS = 60'000'000'000;
/// How long one hello is sent. After this the starter begins again, with other keys and a session key of that day.
inline constexpr std::uint64_t HELLO_NANOSECONDS = 60'000'000'000;
inline constexpr std::uint64_t IDLE_CONNECTION_NANOSECONDS = 300'000'000'000;
inline constexpr std::uint64_t HALF_OPEN_NANOSECONDS = 10'000'000'000;

// How long one connection's keys are used (ADR-075). A connection that is in use is replaced after the first of these, and
// asked nothing more after the third. What is on its way may still end on it, until the last.
inline constexpr std::uint64_t NEW_KEYS_NANOSECONDS = 3600 * std::uint64_t{1'000'000'000};
/// The end that did not start the connection waits this much longer, so that they do not both begin.
inline constexpr std::uint64_t NEW_KEYS_ANSWERER_NANOSECONDS = NEW_KEYS_NANOSECONDS + 600 * std::uint64_t{1'000'000'000};
inline constexpr std::uint64_t OLD_KEYS_NANOSECONDS = 2 * NEW_KEYS_NANOSECONDS;
inline constexpr std::uint64_t KEYS_NANOSECONDS_MAX = 24 * NEW_KEYS_NANOSECONDS;
/// A connection that is due for new keys and is not in use goes after this much silence. It is longer than
/// KEEP_ALIVE_NANOSECONDS, so the other end does not wait for an answer on it.
inline constexpr std::uint64_t IDLE_OLD_KEYS_NANOSECONDS = 60'000'000'000;
/// How long after it failed new keys are tried for again, while the old ones still serve.
inline constexpr std::uint64_t NEW_KEYS_PAUSE_NANOSECONDS = 60'000'000'000;

inline constexpr std::size_t HALF_OPEN_MAX = 64;
/// How many of them one sender may have. Who it is shows only in the last message, so this goes by the address (IsSameSender),
/// as it does at the gate (ADR-051).
inline constexpr std::size_t HALF_OPEN_PER_SENDER_MAX = 8;
/// Why a request was not taken. Nothing was sent, and no event will follow.
enum class AskFault : std::uint32_t
{
  NotAPeer = 1,   // the peer is not in the list SetPeers gave
  SizeOutOfRange, // an empty message, or one above SESSION_MESSAGE_BYTES_MAX
  Full            // too many requests or bytes are open. Ask again when one has ended
};

class Endpoint
{
public:
  /// `_identity` and `_randomness` outlive the endpoint. `_own` is what this machine is to itself: no session is made with it.
  Endpoint(const PeerName& _own, SessionIdentity& _identity, Randomness& _randomness) noexcept;

  /// The devices the key-event log names now, this one or not, and the machines that are known by their keys. Every
  /// request to another peer ends, and nothing is taken from it any more. The same goes for a connection whose proof no
  /// longer stands, although its peer is named.
  void SetPeers(std::span<const PeerName> _peers) noexcept;

  /// Lets anyone be a peer of this kind whom the identity names as one when this end answers a handshake, or stops that.
  /// Such a peer is in no list: it is one for as long as it has a connection, and there are no more of them than the
  /// kind has connections. Closing the kind ends them all. A kind is closed unless this was called.
  void SetOpenKind(PeerKind _kind, bool _isOpen) noexcept;
  /// Says that a peer of an open kind is one the kind was opened for. When the kind is full, the peer that has been one
  /// longest and was not kept makes way for a new one, so those that only hold a place can't keep out the one that is
  /// meant. A kept peer makes way for nobody. Closing the kind forgets it.
  void Keep(const PeerName& _peer) noexcept;
  /// The opposite, and more: a peer of an open kind is none any more. Its connections end, what waits for it ends, and it
  /// is kept no longer. The same machine may come again as any stranger may. It does nothing to a listed peer.
  void Dismiss(const PeerName& _peer) noexcept;
  /// Whether a connection with that peer is there.
  [[nodiscard]] bool HasConnection(const PeerName& _peer) const noexcept;
  /// Where the connection with that peer goes now, which is where its handshake came from or where the connection
  /// followed it since (ADR-075). None without a connection. It says where the peer was found, and nothing else.
  [[nodiscard]] std::optional<Encoding::PeerAddress> AddressOf(const PeerName& _peer) const noexcept;
  /// Which connection new requests to that peer go to. Another number is another session.
  [[nodiscard]] std::optional<Encoding::ConnectionId> ConnectionOf(const PeerName& _peer) const noexcept;
  /// How long a round trip takes on that connection, evened out. None without one, and before one was measured on it.
  [[nodiscard]] std::optional<std::uint64_t> SmoothedRoundTripNanoseconds(const PeerName& _peer) const noexcept;

  /// Sends a request to a peer, which is tried at the address unless a connection to it is there already. One
  /// RequestEnded follows, at the deadline at the latest.
  [[nodiscard]] std::expected<RequestId, AskFault> Ask(const PeerName& _peer, const Encoding::PeerAddress& _address,
                                                       std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds,
                                                       std::uint64_t _nowNanoseconds) noexcept;
  /// Finds out whether a peer is there, without sending it a request. One ReachEnded follows, at the deadline at the
  /// latest. A request made at once after it says *reached* leaves without another round trip, unless it has to wait
  /// for others that are on their way.
  [[nodiscard]] std::expected<RequestId, AskFault> Reach(const PeerName& _peer, const Encoding::PeerAddress& _address,
                                                         std::uint64_t _deadlineNanoseconds, std::uint64_t _nowNanoseconds) noexcept;
  /// Ends a request or a Reach now, as its deadline would. Does nothing when it has ended.
  void Cancel(RequestId _id) noexcept;
  /// Sends the answer to a request that arrived, until the deadline. False when it can't be sent: the connection is
  /// gone, the request has been answered, the size is out of range or there is no room.
  [[nodiscard]] bool Answer(const Exchange& _exchange, std::vector<std::uint8_t>&& _answer, std::uint64_t _deadlineNanoseconds) noexcept;
  /// Ends the connection a request arrived on, now and without a word to the other end: it asked what a peer of its kind
  /// may not ask (ADR-124). What this end asked on it ends as a connection's requests do when it is closed, and nothing that
  /// comes on it later is read. The peer stays a peer, and has to make a session anew. Does nothing when it is gone.
  void End(const Exchange& _exchange) noexcept;

  /// Takes in what the network gate passes on: one datagram, or the pieces of one handshake message in their order.
  void Receive(const Encoding::PeerAddress& _address, std::span<const std::vector<std::uint8_t>> _datagrams,
               std::uint64_t _nowNanoseconds) noexcept;

  void Advance(std::uint64_t _nowNanoseconds) noexcept;
  [[nodiscard]] std::uint64_t NextWakeNanoseconds() const noexcept;

  [[nodiscard]] std::vector<OutgoingDatagram> TakeDatagrams() noexcept;
  [[nodiscard]] std::vector<SessionEvent> TakeEvents() noexcept;

private:
  /// The starter's side of a handshake.
  struct Dial
  {
    Encoding::ConnectionId ownId = 0;
    Encoding::PeerAddress address;
    std::optional<Encoding::Cookie> cookie;
    std::unique_ptr<KeyAgreement> agreement; // from the first hello on, and the same hello each time
    std::uint64_t begunNanoseconds = 0;
    std::uint64_t helloNanoseconds = 0; // when the first hello was sent
    std::uint64_t nextSendNanoseconds = 0;
    std::uint32_t sendCount = 0; // of what is being sent now, the knock or the hello
    bool isAnotherTold = false;  // that another machine answered it was said already
  };

  /// The answerer's side of one, from the hello to the finish.
  struct HalfOpen
  {
    Encoding::ConnectionId starterId = 0;
    Encoding::PeerAddress address;
    std::uint64_t repliedAtNanoseconds = 0;
    std::vector<std::uint8_t> hello;
    std::unique_ptr<KeyAgreement> agreement;
    std::vector<std::vector<std::uint8_t>> reply;
  };

  struct Peer
  {
    std::vector<WaitingRequest> waiting; // for a connection
    std::vector<WaitingRequest> reaches; // which have no bytes
    Encoding::PeerAddress address;       // where it was last asked for
    std::optional<Dial> dial;
    Encoding::ConnectionId current = 0; // the connection new requests go to, or zero
    // The connection this end has finished and the other end has not been heard on, or zero. It carries nothing yet.
    Encoding::ConnectionId opening = 0;
    std::uint64_t openingUntilNanoseconds = 0; // when another is tried beside it
    std::uint64_t nextNewKeysNanoseconds = 0;  // when new keys for `current` may be tried for
    std::uint64_t admission = 0;               // of a peer of an open kind: the later it became one, the higher
  };

  [[nodiscard]] std::optional<Encoding::ConnectionId> DrawId() noexcept;
  [[nodiscard]] std::size_t OpenRequestCount(const PeerName& _name, const Peer& _peer) const noexcept;
  /// Of the peers of one kind: each kind has room of its own.
  [[nodiscard]] std::size_t OutgoingBytes(PeerKind _kind) const noexcept;
  [[nodiscard]] std::size_t IncomingBytes(PeerKind _kind) const noexcept;

  void OnCookie(const Encoding::PeerAddress& _address, const Encoding::CookieDatagram& _cookie, std::uint64_t _nowNanoseconds) noexcept;
  void OnHello(const Encoding::PeerAddress& _address, Encoding::ConnectionId _starterId, std::span<const std::uint8_t> _hello,
               std::uint64_t _nowNanoseconds) noexcept;
  void OnReply(const Encoding::PeerAddress& _address, const Encoding::ReplyDatagram& _datagram, std::span<const std::uint8_t> _reply,
               std::uint64_t _nowNanoseconds) noexcept;
  void OnFinish(const Encoding::PeerAddress& _address, Encoding::ConnectionId _answererId, std::span<const std::uint8_t> _finish,
                std::uint64_t _nowNanoseconds) noexcept;
  void OnSealed(const Encoding::PeerAddress& _address, const Encoding::SealedDatagram& _datagram, std::uint64_t _nowNanoseconds) noexcept;

  /// Whether this is exactly where a machine is that was heard on a connection, or that was asked for.
  [[nodiscard]] bool IsKnownSender(const Encoding::PeerAddress& _address) const noexcept;
  /// Makes room for one more connection to a peer, among those of its kind. One that has all it may loses the one it was
  /// silent on for the longest, and rather one that is not in use. False when every connection of the kind is in use, or
  /// when the only ones that are not are other peers' and this one has a connection already.
  /// Makes whoever answered a handshake a peer where its kind is open and has room. False when it is none.
  [[nodiscard]] bool AdmitToOpenKind(const PeerName& _peer) noexcept;
  /// Ends what waits for a peer and every connection with it, and it is a peer no longer.
  void Drop(const PeerName& _peer) noexcept;
  void EndWaiting(const Peer& _peer) noexcept;
  [[nodiscard]] bool MakeRoom(const PeerName& _name, const Peer& _peer) noexcept;
  void MakeHalfOpenRoom(const Encoding::PeerAddress& _address) noexcept;
  /// Makes a connection the one that new requests go to, with all that waits or has not left the previous one.
  void Adopt(Peer& _peer, Connection& _connection, std::uint64_t _nowNanoseconds) noexcept;
  void AdvanceReaches(Peer& _peer, std::uint64_t _nowNanoseconds) noexcept;
  void AdvancePeer(Peer& _peer, std::uint64_t _nowNanoseconds) noexcept;
  /// Gets new keys for a connection that is in use and old, while it goes on.
  void AdvanceNewKeys(Peer& _peer, const Connection& _current, std::uint64_t _nowNanoseconds) noexcept;
  void GiveUpOpening(Peer& _peer, std::uint64_t _nowNanoseconds) noexcept;
  void AdvanceDial(Peer& _peer, const Encoding::PeerAddress& _address, std::uint64_t _nowNanoseconds) noexcept;
  void Send(const Encoding::PeerAddress& _address, const std::vector<std::vector<std::uint8_t>>& _datagrams) noexcept;

  PeerName m_own;
  SessionIdentity& m_identity;
  Randomness& m_randomness;
  RequestId m_nextRequestId = 1;
  std::map<PeerName, Peer> m_peers;
  std::set<PeerName> m_listed;    // those of them that SetPeers gave
  std::set<PeerKind> m_openKinds; // at most one for each kind
  std::set<PeerName> m_kept;      // peers of an open kind that make way for nobody
  std::uint64_t m_admissions = 0;
  std::map<Encoding::ConnectionId, Connection> m_connections; // by this end's ID
  std::map<Encoding::ConnectionId, HalfOpen> m_halfOpen;      // the same
  HandshakeBudget m_budget;
  std::vector<OutgoingDatagram> m_datagrams;
  std::vector<SessionEvent> m_events;
};

} // namespace Neuron::Session
