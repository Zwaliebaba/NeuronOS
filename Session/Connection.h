// Session/Connection.h
//
// One connection to one other machine, from the end of its handshake on (ADR-052). Both ends ask and both ends answer.
// It cuts messages into pieces, sends again what was lost, and puts together what arrives. It does no I/O and reads
// no clock: it is told the time, and hands back datagrams and events.
//
// Two promises rest here. A request ends as *unreachable* only if no part of it was sent, and none is sent unless the
// other end answered something this end sent in the last PRESENCE_NANOSECONDS. And a request is handed to the other
// machine at most once: one that has left is never moved to another connection.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/Datagram.h"
#include "Encoding/PeerAddress.h"
#include "Encoding/PieceAssembly.h"
#include "Encoding/SessionContent.h"
#include "Session/ArrivalLog.h"
#include "Session/NullCipher.h"
#include "Session/OutgoingMessage.h"
#include "Session/PathEstimate.h"
#include "Session/RequestWindow.h"
#include "Session/SessionEvent.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <vector>

namespace Neuron::Session
{

/// For how long an answer shows that a machine is there.
inline constexpr std::uint64_t PRESENCE_NANOSECONDS = 5'000'000'000;
/// A machine counts as reached when it answered what was sent this recently, so that whoever wanted to know has the rest
/// of PRESENCE_NANOSECONDS to make its request.
inline constexpr std::uint64_t REACHED_NANOSECONDS = PRESENCE_NANOSECONDS / 2;
/// Pieces of a message are kept for this long after the last one came.
inline constexpr std::uint64_t PARTIAL_MESSAGE_NANOSECONDS = 60'000'000'000;
/// How many messages of one connection may be half there at once.
inline constexpr std::size_t PARTIAL_MESSAGES_MAX = 64;
/// A connection on which this end awaits an answer is never silent for longer than this, so the other end keeps it too.
inline constexpr std::uint64_t KEEP_ALIVE_NANOSECONDS = 30'000'000'000;
/// How many answers of one connection may be on their way at once.
inline constexpr std::size_t OUTGOING_ANSWERS_MAX = 256;

/// A request as it is handed to a connection, and back again if it has not left.
struct WaitingRequest
{
  RequestId id = 0;
  std::vector<std::uint8_t> bytes;
  std::uint64_t deadlineNanoseconds = 0;
  std::uint64_t waitingSinceNanoseconds = 0; // for a sign that the machine is there
};

/// The two ends' names of a connection, and who and where the other one is.
struct ConnectionEnds
{
  Encoding::ConnectionId ownId = 0;
  Encoding::ConnectionId peerId = 0;
  Crypto::Hash256 device{};
  Encoding::PeerAddress address;
};

class Connection
{
public:
  /// `_presentAtNanoseconds` is when this end sent what the other end answered in the handshake. `_finish` is the
  /// handshake's last message as datagrams, which the starter sends until it hears from the answerer. The answerer
  /// gives none, and begins with a ping.
  Connection(const ConnectionEnds& _ends, std::vector<std::vector<std::uint8_t>>&& _finish, std::uint64_t _presentAtNanoseconds,
             std::uint64_t _nowNanoseconds) noexcept;

  [[nodiscard]] const ConnectionEnds& Ends() const noexcept;

  void Ask(WaitingRequest&& _request, std::uint64_t _nowNanoseconds) noexcept;
  /// False when no such request arrived or it has been answered, and when too many answers are on their way.
  [[nodiscard]] bool Answer(std::uint64_t _number, std::vector<std::uint8_t>&& _bytes, std::uint64_t _deadlineNanoseconds) noexcept;
  /// Ends a request before its deadline. False when it is not this connection's.
  [[nodiscard]] bool Cancel(RequestId _id, std::vector<SessionEvent>& _outEvents) noexcept;
  /// Ends every request.
  void Close(std::vector<SessionEvent>& _outEvents) noexcept;

  /// Takes a datagram in. One whose messages need more than `_roomBytes` in all is dropped as if it had been lost, so
  /// its sender slows down and sends it again.
  void Receive(const Encoding::SealedDatagram& _datagram, std::size_t _roomBytes, std::uint64_t _nowNanoseconds,
               std::vector<SessionEvent>& _outEvents) noexcept;

  /// Does what is due, and writes what may be sent now.
  void Advance(std::uint64_t _nowNanoseconds, std::vector<OutgoingDatagram>& _outDatagrams, std::vector<SessionEvent>& _outEvents) noexcept;
  /// When Advance has something to do again, if nothing else happens.
  [[nodiscard]] std::uint64_t NextWakeNanoseconds() const noexcept;

  /// Asks for a sign of life although no request waits for one, until it is told not to.
  void SeekPresence(bool _isSought) noexcept;
  [[nodiscard]] bool IsReached(std::uint64_t _nowNanoseconds) const noexcept;
  /// Since when a sign that the other end is there has been waited for, or nothing when none is.
  [[nodiscard]] std::optional<std::uint64_t> WaitingSinceNanoseconds() const noexcept;
  /// Hands back the requests that have not left, in the order they were asked.
  [[nodiscard]] std::vector<WaitingRequest> TakeUnsent(std::uint64_t _nowNanoseconds) noexcept;

  [[nodiscard]] std::size_t RequestCount() const noexcept;
  /// Nothing of this end's is on its way or awaited.
  [[nodiscard]] bool IsIdle() const noexcept;
  [[nodiscard]] std::uint64_t LastHeardNanoseconds() const noexcept;
  /// The bytes of the requests and answers that have not ended.
  [[nodiscard]] std::size_t OutgoingBytes() const noexcept;
  /// The room taken for messages that are half there.
  [[nodiscard]] std::size_t HeldBytes() const noexcept;

private:
  struct Request
  {
    RequestId id;
    OutgoingMessage message;
    std::optional<Encoding::PieceAssembly> answer;
  };

  struct PartialRequest
  {
    Encoding::PieceAssembly assembly;
    std::uint64_t lastPieceNanoseconds;
  };

  struct SentPiece
  {
    Encoding::MessageName message;
    std::uint32_t index;
  };

  /// A datagram that asks for an answer and has had none.
  struct SentDatagram
  {
    std::uint64_t sentAtNanoseconds = 0;
    std::size_t sizeBytes = 0;
    std::vector<SentPiece> pieces;
    std::vector<Encoding::MessageName> withdrawals;
  };

  using Requests = std::map<std::uint64_t, Request>;

  [[nodiscard]] bool IsPresent(std::uint64_t _nowNanoseconds) const noexcept;
  [[nodiscard]] OutgoingMessage* FindOutgoing(const Encoding::MessageName& _name) noexcept;
  [[nodiscard]] bool MaySend(const Encoding::MessageName& _name, const OutgoingMessage& _message,
                             std::uint64_t _nowNanoseconds) const noexcept;
  [[nodiscard]] std::optional<Encoding::MessageName> NextToSend(std::uint64_t _nowNanoseconds) const noexcept;

  [[nodiscard]] bool HasRoomFor(const Encoding::SessionContent& _content, std::size_t _roomBytes) const noexcept;
  void OnArrivedDatagrams(const Encoding::ArrivedDatagrams& _arrived, std::uint64_t _nowNanoseconds) noexcept;
  void OnPiece(const Encoding::MessagePiece& _piece, std::uint64_t _nowNanoseconds, std::vector<SessionEvent>& _outEvents) noexcept;
  void OnRequestPiece(const Encoding::MessagePiece& _piece, std::uint64_t _nowNanoseconds, std::vector<SessionEvent>& _outEvents) noexcept;
  void OnAnswerPiece(const Encoding::MessagePiece& _piece, std::vector<SessionEvent>& _outEvents) noexcept;
  void OnWithdrawal(const Encoding::MessageName& _message) noexcept;

  Requests::iterator EndRequest(const Requests::iterator& _request, std::vector<SessionEvent>& _outEvents) noexcept;
  void NoticeWaiting(std::uint64_t _nowNanoseconds) noexcept;
  void EndWhatIsOver(std::uint64_t _nowNanoseconds, std::vector<SessionEvent>& _outEvents) noexcept;
  void SendFinish(std::uint64_t _nowNanoseconds, std::vector<OutgoingDatagram>& _outDatagrams) noexcept;
  void Withdraw(const Encoding::MessageName& _message) noexcept;
  void SendAgain(const SentDatagram& _datagram) noexcept;
  void NoticeLosses(std::uint64_t _nowNanoseconds) noexcept;
  void Probe(std::uint64_t _nowNanoseconds) noexcept;
  [[nodiscard]] std::optional<std::uint64_t> LossTimeNanoseconds() const noexcept;
  [[nodiscard]] std::optional<std::uint64_t> ProbeTimeNanoseconds() const noexcept;
  /// Writes one datagram, or nothing when there is nothing to say or, for what waits for an answer, no room on the way.
  [[nodiscard]] bool SendDatagram(std::uint64_t _nowNanoseconds, std::vector<OutgoingDatagram>& _outDatagrams) noexcept;
  void FillContent(std::uint64_t _nowNanoseconds, Encoding::SessionContent& _outContent, SentDatagram& _outSent) noexcept;

  ConnectionEnds m_ends;
  NullSender m_sender;
  NullReceiver m_receiver;
  PathEstimate m_path;

  // What this end sends.
  std::vector<std::vector<std::uint8_t>> m_finish; // until the other end is heard
  std::uint64_t m_finishAtNanoseconds = 0;
  std::uint32_t m_finishCount = 0;
  Requests m_requests;                                // by number, until each has ended
  std::map<std::uint64_t, OutgoingMessage> m_answers; // by the request's number, until each has arrived
  std::vector<Encoding::MessageName> m_withdrawals;
  std::uint64_t m_nextRequestNumber = 0;
  Encoding::MessageName m_lastSent; // whose turn it was, so that a large message does not hold up a small one
  std::map<std::uint64_t, SentDatagram> m_onTheWay;
  std::size_t m_onTheWayBytes = 0;
  std::uint64_t m_lastAskedNanoseconds = 0; // when the last datagram that asks for an answer was sent
  std::uint32_t m_probeCount = 0;
  bool m_isProbeDue = false;
  bool m_isPingDue = false;

  // What this end knows of the other one.
  std::uint64_t m_presentAtNanoseconds;
  bool m_isPresenceSought = false;
  std::optional<std::uint64_t> m_waitingSinceNanoseconds;
  std::uint64_t m_lastHeardNanoseconds;
  std::optional<std::uint64_t> m_highestArrived; // of this end's datagrams

  // What this end receives.
  ArrivalLog m_arrivals;
  bool m_owesArrivals = false;
  RequestWindow m_settledRequests;
  std::map<std::uint64_t, PartialRequest> m_partialRequests;
  std::set<std::uint64_t> m_unanswered; // the newest REQUEST_WINDOW requests handed over, until each is answered
};

} // namespace Neuron::Session
