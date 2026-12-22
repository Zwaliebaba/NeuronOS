// Session/Endpoint.h
//
// This machine's end of its sessions with the owner's other devices (ADR-052). It reaches a machine with the cookie and
// the handshake, keeps the connections, and gives every request one outcome.
//
// It does no I/O. Its owner, the identity broker, tells it the time, hands it what the network gate passes on, calls
// Advance after that and whenever NextWakeNanoseconds says, and takes the datagrams and the events out. All times are
// of the clock that only moves forward.
//
// THE FIRST STAGE HAS NO ENCRYPTION and its handshake proves nothing about who is there (Session/NullCipher.h).
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/Datagram.h"
#include "Encoding/PeerAddress.h"
#include "Session/Connection.h"
#include "Session/Randomness.h"
#include "Session/SessionEvent.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <map>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::Session
{

/// How long a machine is tried before a request to it ends as unreachable, if its deadline does not come first.
inline constexpr std::uint64_t REACH_NANOSECONDS = 5'000'000'000;
/// How long a connection that has gone silent is asked for a sign of life before a new one is tried beside it.
inline constexpr std::uint64_t RECONNECT_NANOSECONDS = 1'000'000'000;
inline constexpr std::uint64_t IDLE_CONNECTION_NANOSECONDS = 300'000'000'000;
inline constexpr std::uint64_t HALF_OPEN_NANOSECONDS = 10'000'000'000;

inline constexpr std::size_t REQUESTS_PER_DEVICE_MAX = 64;
inline constexpr std::size_t CONNECTIONS_MAX = 64;
inline constexpr std::size_t HALF_OPEN_MAX = 64;
/// The room for messages that wait or are on their way out, and for those that are half there, over all connections.
inline constexpr std::size_t OUTGOING_BYTES_MAX = std::size_t{128} * 1024 * 1024;
inline constexpr std::size_t INCOMING_BYTES_MAX = std::size_t{128} * 1024 * 1024;

/// Why a request was not taken. Nothing was sent, and no event will follow.
enum class AskFault : std::uint32_t
{
  NotAPeer = 1,   // the device is not in the list SetPeers gave
  SizeOutOfRange, // an empty message, or one above SESSION_MESSAGE_BYTES_MAX
  Full            // too many requests or bytes are open. Ask again when one has ended
};

class Endpoint
{
public:
  /// `_randomness` outlives the endpoint.
  Endpoint(const Crypto::Hash256& _ownDevice, Randomness& _randomness) noexcept;

  /// The devices the key-event log names now, this one or not. Every request to another device ends, and nothing is
  /// taken from it any more.
  void SetPeers(std::span<const Crypto::Hash256> _devices) noexcept;

  /// Sends a request to a device, which is tried at the address unless a connection to it is there already. One
  /// RequestEnded follows, at the deadline at the latest.
  [[nodiscard]] std::expected<RequestId, AskFault> Ask(const Crypto::Hash256& _device, const Encoding::PeerAddress& _address,
                                                       std::vector<std::uint8_t>&& _request, std::uint64_t _deadlineNanoseconds,
                                                       std::uint64_t _nowNanoseconds) noexcept;
  /// Finds out whether a device is there, without sending it a request. One ReachEnded follows, at the deadline at the
  /// latest. A request made at once after it says *reached* leaves without another round trip, unless it has to wait
  /// for others that are on their way.
  [[nodiscard]] std::expected<RequestId, AskFault> Reach(const Crypto::Hash256& _device, const Encoding::PeerAddress& _address,
                                                         std::uint64_t _deadlineNanoseconds, std::uint64_t _nowNanoseconds) noexcept;
  /// Ends a request or a Reach now, as its deadline would. Does nothing when it has ended.
  void Cancel(RequestId _id) noexcept;
  /// Sends the answer to a request that arrived, until the deadline. False when it can't be sent: the connection is
  /// gone, the request has been answered, the size is out of range or there is no room.
  [[nodiscard]] bool Answer(const Exchange& _exchange, std::vector<std::uint8_t>&& _answer, std::uint64_t _deadlineNanoseconds) noexcept;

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
    std::optional<std::uint64_t> firstHelloNanoseconds;
    std::uint64_t nextSendNanoseconds = 0;
    std::uint32_t sendCount = 0; // of what is being sent now, the knock or the hello
  };

  /// The answerer's side of one, from the hello to the finish.
  struct HalfOpen
  {
    ConnectionEnds ends;
    std::uint64_t repliedAtNanoseconds = 0;
    std::vector<std::vector<std::uint8_t>> reply;
  };

  struct Peer
  {
    std::vector<WaitingRequest> waiting; // for a connection
    std::vector<WaitingRequest> reaches; // which have no bytes
    Encoding::PeerAddress address;       // where it was last asked for
    std::optional<Dial> dial;
    Encoding::ConnectionId current = 0; // the connection new requests go to, or zero
  };

  [[nodiscard]] std::optional<Encoding::ConnectionId> DrawId() noexcept;
  [[nodiscard]] std::vector<std::uint8_t> OwnGreeting() const noexcept;
  [[nodiscard]] std::size_t OpenRequestCount(const Crypto::Hash256& _device, const Peer& _peer) const noexcept;
  [[nodiscard]] std::size_t OutgoingBytes() const noexcept;
  [[nodiscard]] std::size_t IncomingBytes() const noexcept;

  void OnCookie(const Encoding::PeerAddress& _address, const Encoding::CookieDatagram& _cookie, std::uint64_t _nowNanoseconds) noexcept;
  void OnHello(const Encoding::PeerAddress& _address, Encoding::ConnectionId _starterId, std::span<const std::uint8_t> _hello,
               std::uint64_t _nowNanoseconds) noexcept;
  void OnReply(const Encoding::PeerAddress& _address, const Encoding::ReplyDatagram& _datagram, std::span<const std::uint8_t> _reply,
               std::uint64_t _nowNanoseconds) noexcept;
  void OnFinish(const Encoding::PeerAddress& _address, Encoding::ConnectionId _answererId, std::span<const std::uint8_t> _finish,
                std::uint64_t _nowNanoseconds) noexcept;
  void OnSealed(const Encoding::PeerAddress& _address, const Encoding::SealedDatagram& _datagram, std::uint64_t _nowNanoseconds) noexcept;

  /// Makes room for one more connection. False when every connection is in use.
  [[nodiscard]] bool MakeRoom() noexcept;
  void Open(const ConnectionEnds& _ends, std::vector<std::vector<std::uint8_t>>&& _finish, std::uint64_t _presentAtNanoseconds,
            std::uint64_t _nowNanoseconds) noexcept;
  void AdvanceReaches(Peer& _peer, std::uint64_t _nowNanoseconds) noexcept;
  void AdvancePeer(Peer& _peer, std::uint64_t _nowNanoseconds) noexcept;
  void AdvanceDial(Peer& _peer, std::uint64_t _nowNanoseconds) noexcept;
  void Send(const Encoding::PeerAddress& _address, const std::vector<std::vector<std::uint8_t>>& _datagrams) noexcept;

  Crypto::Hash256 m_ownDevice;
  Randomness& m_randomness;
  RequestId m_nextRequestId = 1;
  std::map<Crypto::Hash256, Peer> m_peers;
  std::map<Encoding::ConnectionId, Connection> m_connections; // by this end's ID
  std::map<Encoding::ConnectionId, HalfOpen> m_halfOpen;      // the same
  std::vector<OutgoingDatagram> m_datagrams;
  std::vector<SessionEvent> m_events;
};

} // namespace Neuron::Session
