// Session/Connection.cpp
#include "pch.h"
#include "Session/Connection.h"
#include "Crypto/ChaCha20Poly1305.h"

#include <algorithm>
#include <utility>
#include <variant>

namespace Neuron::Session
{
namespace
{

constexpr std::uint64_t FINISH_INTERVAL_NANOSECONDS = 250'000'000;
constexpr std::uint32_t FINISH_COUNT_MAX = 8;
// RFC 9002, section 6.1.1: a datagram is lost when one sent this many later has arrived.
constexpr std::uint64_t LOSS_DISTANCE = 3;
// How often a silent machine is asked again when nothing is wanted of it.
constexpr std::uint32_t IDLE_PROBES_MAX = 6;
// How many unanswered probes are remembered one by one.
constexpr std::uint32_t REMEMBERED_PROBES_MAX = 64;
constexpr std::size_t WITHDRAWALS_MAX = 1024;
constexpr std::uint64_t PATIENCE_NANOSECONDS_MIN = 1'000'000'000;

// What each item takes in a sealed datagram, as Encoding/SessionContent.cpp lays it out.
constexpr std::size_t CONTENT_COUNT_BYTES = 4;
constexpr std::size_t ARRIVED_BYTES = 1 + 4;
constexpr std::size_t RANGE_BYTES = 16;
constexpr std::size_t WITHDRAWAL_BYTES = 1 + 1 + 8;
constexpr std::size_t PIECE_ITEM_BYTES = Encoding::MESSAGE_PIECE_OVERHEAD_BYTES - CONTENT_COUNT_BYTES;

} // namespace

Connection::Connection(const ConnectionEnds& _ends, Crypto::SessionKeys&& _keys, std::vector<std::vector<std::uint8_t>>&& _finish,
                       std::uint64_t _presentAtNanoseconds, std::uint64_t _nowNanoseconds) noexcept
  : m_ends(_ends),
    m_sender(std::move(_keys.sendKey)),
    m_receiver(std::move(_keys.receiveKey)),
    m_isStarter(!_finish.empty()),
    m_openedNanoseconds(_nowNanoseconds),
    m_finish(std::move(_finish)),
    m_finishAtNanoseconds(_nowNanoseconds),
    m_isPingDue(!m_isStarter),
    m_isShared(!m_isStarter),
    m_presentAtNanoseconds(_presentAtNanoseconds),
    m_lastHeardNanoseconds(_nowNanoseconds)
{
}

const ConnectionEnds& Connection::Ends() const noexcept
{
  return m_ends;
}

bool Connection::IsStarter() const noexcept
{
  return m_isStarter;
}

bool Connection::IsShared() const noexcept
{
  return m_isShared;
}

std::uint64_t Connection::OpenedNanoseconds() const noexcept
{
  return m_openedNanoseconds;
}

void Connection::Ask(WaitingRequest&& _request, std::uint64_t _nowNanoseconds) noexcept
{
  m_requests.emplace(m_nextRequestNumber, Request{.id = _request.id,
                                                  .message = OutgoingMessage(std::move(_request.bytes), _request.deadlineNanoseconds),
                                                  .answer = std::nullopt});
  ++m_nextRequestNumber;
  NoticeWaiting(_nowNanoseconds);
}

bool Connection::Answer(std::uint64_t _number, std::vector<std::uint8_t>&& _bytes, std::uint64_t _deadlineNanoseconds) noexcept
{
  if (m_answers.size() >= OUTGOING_ANSWERS_MAX || m_unanswered.erase(_number) == 0)
  {
    return false;
  }
  m_answers.emplace(_number, OutgoingMessage(std::move(_bytes), _deadlineNanoseconds));
  return true;
}

bool Connection::Cancel(RequestId _id, std::vector<SessionEvent>& _outEvents) noexcept
{
  const auto request = std::ranges::find_if(m_requests, [_id](const auto& _entry) { return _entry.second.id == _id; });
  if (request == m_requests.end())
  {
    return false;
  }
  EndRequest(request, _outEvents);
  return true;
}

void Connection::Close(std::vector<SessionEvent>& _outEvents) noexcept
{
  for (auto request = m_requests.begin(); request != m_requests.end();)
  {
    request = EndRequest(request, _outEvents);
  }
}

void Connection::Receive(const Encoding::PeerAddress& _from, const Encoding::SealedDatagram& _datagram, std::size_t _roomBytes,
                         std::uint64_t _nowNanoseconds, std::vector<SessionEvent>& _outEvents) noexcept
{
  // A connection has one set of keys for as long as it lasts, so there is no other phase.
  if (_datagram.keyPhase != 0 || !m_arrivals.IsNew(_datagram.number))
  {
    return;
  }
  std::vector<std::uint8_t> plaintext(_datagram.sealed.size() - Crypto::AEAD_TAG_BYTES);
  if (!m_receiver.Open(_datagram.number, Encoding::SealedHeader(_datagram), _datagram.sealed, plaintext))
  {
    return;
  }
  const auto content = Encoding::ReadSessionContent(plaintext);
  if (!content || !HasRoomFor(*content, _roomBytes))
  {
    return;
  }

  // One that comes late says where the other end was, and not where it is.
  if (m_arrivals.Ranges().empty() || _datagram.number > m_arrivals.Ranges().back().last)
  {
    NoticeAddress(_from, _nowNanoseconds);
  }
  m_arrivals.Add(_datagram.number);
  m_isShared = true;
  m_lastHeardNanoseconds = _nowNanoseconds;
  m_finish.clear();
  for (const Encoding::SessionItem& item : content->items)
  {
    if (const auto* arrived = std::get_if<Encoding::ArrivedDatagrams>(&item); arrived != nullptr)
    {
      OnArrivedDatagrams(*arrived, _nowNanoseconds);
      continue;
    }
    m_owesArrivals = true;
    if (const auto* piece = std::get_if<Encoding::MessagePiece>(&item); piece != nullptr)
    {
      OnPiece(*piece, _nowNanoseconds, _outEvents);
    }
    else if (const auto* withdrawal = std::get_if<Encoding::Withdrawal>(&item); withdrawal != nullptr)
    {
      OnWithdrawal(withdrawal->message);
    }
  }
}

void Connection::Advance(std::uint64_t _nowNanoseconds, std::vector<OutgoingDatagram>& _outDatagrams,
                         std::vector<SessionEvent>& _outEvents) noexcept
{
  EndWhatIsOver(_nowNanoseconds, _outEvents);
  NoticeLosses(_nowNanoseconds);
  Probe(_nowNanoseconds);
  NoticeWaiting(_nowNanoseconds);
  const bool isSilent = !m_requests.empty() && _nowNanoseconds - m_lastHeardNanoseconds >= KEEP_ALIVE_NANOSECONDS;
  if ((m_waitingSinceNanoseconds || isSilent) && m_onTheWay.empty())
  {
    m_isPingDue = true;
  }
  SendFinish(_nowNanoseconds, _outDatagrams);
  CheckAddresses(_nowNanoseconds, _outDatagrams);
  while (SendDatagram(_nowNanoseconds, _outDatagrams))
  {
  }
}

std::uint64_t Connection::NextWakeNanoseconds() const noexcept
{
  std::uint64_t wake = UINT64_MAX;
  for (const auto& [number, request] : m_requests)
  {
    wake = std::min(wake, request.message.DeadlineNanoseconds());
  }
  for (const auto& [number, answer] : m_answers)
  {
    wake = std::min(wake, answer.DeadlineNanoseconds());
  }
  for (const auto& [number, partial] : m_partialRequests)
  {
    wake = std::min(wake, partial.lastPieceNanoseconds + PARTIAL_MESSAGE_NANOSECONDS);
  }
  if (!m_finish.empty())
  {
    wake = std::min(wake, m_finishAtNanoseconds);
  }
  if (!m_requests.empty() && m_onTheWay.empty())
  {
    wake = std::min(wake, m_lastHeardNanoseconds + KEEP_ALIVE_NANOSECONDS);
  }
  wake = std::min(wake, AddressTimeNanoseconds().value_or(UINT64_MAX));
  wake = std::min(wake, LossTimeNanoseconds().value_or(UINT64_MAX));
  return std::min(wake, ProbeTimeNanoseconds().value_or(UINT64_MAX));
}

void Connection::SeekPresence(bool _isSought) noexcept
{
  m_isPresenceSought = _isSought;
}

bool Connection::IsReached(std::uint64_t _nowNanoseconds) const noexcept
{
  return _nowNanoseconds - m_presentAtNanoseconds <= REACHED_NANOSECONDS;
}

std::optional<std::uint64_t> Connection::WaitingSinceNanoseconds() const noexcept
{
  return m_waitingSinceNanoseconds;
}

std::uint64_t Connection::PatienceNanoseconds() const noexcept
{
  return std::max(m_path.ProbeTimeoutNanoseconds(0), PATIENCE_NANOSECONDS_MIN);
}

std::vector<WaitingRequest> Connection::TakeUnsent(std::uint64_t _nowNanoseconds) noexcept
{
  const std::uint64_t waitingSince = m_waitingSinceNanoseconds.value_or(_nowNanoseconds);
  std::vector<WaitingRequest> unsent;
  for (auto entry = m_requests.begin(); entry != m_requests.end();)
  {
    Request& request = entry->second;
    if (request.message.HasLeft())
    {
      ++entry;
      continue;
    }
    const std::uint64_t deadline = request.message.DeadlineNanoseconds();
    unsent.push_back(
      {.id = request.id, .bytes = request.message.TakeBytes(), .deadlineNanoseconds = deadline, .waitingSinceNanoseconds = waitingSince});
    entry = m_requests.erase(entry);
  }
  m_waitingSinceNanoseconds.reset();
  return unsent;
}

std::size_t Connection::RequestCount() const noexcept
{
  return m_requests.size();
}

bool Connection::IsIdle() const noexcept
{
  return m_requests.empty() && m_answers.empty();
}

std::uint64_t Connection::LastHeardNanoseconds() const noexcept
{
  return m_lastHeardNanoseconds;
}

std::size_t Connection::OutgoingBytes() const noexcept
{
  std::size_t byteCount = 0;
  for (const auto& [number, request] : m_requests)
  {
    byteCount += request.message.SizeBytes();
  }
  for (const auto& [number, answer] : m_answers)
  {
    byteCount += answer.SizeBytes();
  }
  return byteCount;
}

std::size_t Connection::HeldBytes() const noexcept
{
  std::size_t heldBytes = 0;
  for (const auto& [number, partial] : m_partialRequests)
  {
    heldBytes += partial.assembly.HeldBytes();
  }
  for (const auto& [number, request] : m_requests)
  {
    heldBytes += request.answer ? request.answer->HeldBytes() : 0;
  }
  return heldBytes;
}

bool Connection::IsPresent(std::uint64_t _nowNanoseconds) const noexcept
{
  return _nowNanoseconds - m_presentAtNanoseconds <= PRESENCE_NANOSECONDS;
}

OutgoingMessage* Connection::FindOutgoing(const Encoding::MessageName& _name) noexcept
{
  if (_name.isAnswer)
  {
    const auto answer = m_answers.find(_name.number);
    return answer != m_answers.end() ? &answer->second : nullptr;
  }
  const auto request = m_requests.find(_name.number);
  return request != m_requests.end() ? &request->second.message : nullptr;
}

bool Connection::MaySend(const Encoding::MessageName& _name, const OutgoingMessage& _message, std::uint64_t _nowNanoseconds) const noexcept
{
  if (!_message.NextPiece())
  {
    return false;
  }
  if (_name.isAnswer || _message.HasLeft())
  {
    return true;
  }
  // The first piece of a request is what turns *unreachable* into *timed out*.
  return IsPresent(_nowNanoseconds) && _name.number - m_requests.begin()->first < REQUEST_WINDOW;
}

std::optional<Encoding::MessageName> Connection::NextToSend(std::uint64_t _nowNanoseconds) const noexcept
{
  std::optional<Encoding::MessageName> first;
  std::optional<Encoding::MessageName> next;
  const auto consider = [&](const Encoding::MessageName& _name, const OutgoingMessage& _message)
  {
    if (!MaySend(_name, _message, _nowNanoseconds))
    {
      return;
    }
    if (!first)
    {
      first = _name;
    }
    if (!next && _name > m_lastSent)
    {
      next = _name;
    }
  };
  // In ascending order: a request's name comes before every answer's.
  for (const auto& [number, request] : m_requests)
  {
    consider({.isAnswer = false, .number = number}, request.message);
  }
  for (const auto& [number, answer] : m_answers)
  {
    consider({.isAnswer = true, .number = number}, answer);
  }
  return next ? next : first;
}

bool Connection::HasRoomFor(const Encoding::SessionContent& _content, std::size_t _roomBytes) const noexcept
{
  std::size_t neededBytes = 0;
  std::size_t requestCount = m_partialRequests.size();
  for (const Encoding::SessionItem& item : _content.items)
  {
    const auto* piece = std::get_if<Encoding::MessagePiece>(&item);
    if (piece == nullptr)
    {
      continue;
    }
    bool isNew = false;
    if (piece->message.isAnswer)
    {
      const auto request = m_requests.find(piece->message.number);
      isNew = request != m_requests.end() && !request->second.answer;
    }
    else if (!m_partialRequests.contains(piece->message.number) && m_settledRequests.IsOpen(piece->message.number))
    {
      isNew = true;
      ++requestCount;
    }
    neededBytes += isNew ? piece->count * Encoding::MESSAGE_PIECE_BYTES : 0;
  }
  return neededBytes == 0 || (neededBytes <= _roomBytes && requestCount <= PARTIAL_MESSAGES_MAX);
}

void Connection::NoticeAddress(const Encoding::PeerAddress& _from, std::uint64_t _nowNanoseconds) noexcept
{
  if (_from == m_ends.address)
  {
    m_elsewhere.reset();
    return;
  }
  if (_nowNanoseconds < m_nextCheckNanoseconds)
  {
    return;
  }
  m_nextCheckNanoseconds = _nowNanoseconds + ADDRESS_CHECK_INTERVAL_NANOSECONDS;
  if (!m_elsewhere || m_elsewhere->address != _from)
  {
    m_elsewhere = Elsewhere{.address = _from, .sinceNanoseconds = _nowNanoseconds};
  }
  m_elsewhere->isCheckDue = !m_elsewhere->isConfirmed;
}

std::optional<std::uint64_t> Connection::AddressTimeNanoseconds() const noexcept
{
  if (!m_elsewhere)
  {
    return std::nullopt;
  }
  if (m_elsewhere->knownCheckCount < KNOWN_ADDRESS_CHECKS)
  {
    return m_elsewhere->knownCheckCount == 0 ? m_elsewhere->sinceNanoseconds
                                             : m_elsewhere->knownCheckedNanoseconds + ADDRESS_CHECK_INTERVAL_NANOSECONDS;
  }
  // An address that has not answered either is no reason to go, however long the known one is silent.
  return m_elsewhere->isConfirmed ? std::optional(m_elsewhere->knownCheckedNanoseconds + m_path.ProbeTimeoutNanoseconds(0)) : std::nullopt;
}

void Connection::MoveTo(const Encoding::PeerAddress& _address) noexcept
{
  m_ends.address = _address;
  m_elsewhere.reset();
  // Nothing is known of the new way, and what went the old one says nothing about it.
  m_path = PathEstimate{};
  m_probeCount = 0;
  for (const auto& [number, sent] : m_onTheWay)
  {
    SendAgain(sent);
  }
  m_onTheWay.clear();
  m_onTheWayBytes = 0;
}

void Connection::OnArrivedDatagrams(const Encoding::ArrivedDatagrams& _arrived, std::uint64_t _nowNanoseconds) noexcept
{
  std::optional<std::uint64_t> highest;
  std::uint64_t highestSentAt = 0;
  for (const Encoding::NumberRange& range : _arrived.ranges)
  {
    auto entry = m_onTheWay.lower_bound(range.first);
    while (entry != m_onTheWay.end() && entry->first <= range.last)
    {
      const SentDatagram& sent = entry->second;
      highest = entry->first;
      highestSentAt = sent.sentAtNanoseconds;
      m_presentAtNanoseconds = std::max(m_presentAtNanoseconds, sent.sentAtNanoseconds);
      m_path.OnArrived(sent.sentAtNanoseconds, sent.sizeBytes);
      m_onTheWayBytes -= sent.sizeBytes;
      if (m_elsewhere && sent.checked == m_elsewhere->address)
      {
        m_elsewhere->isConfirmed = true;
      }
      else if (m_elsewhere && sent.sentAtNanoseconds >= m_elsewhere->sinceNanoseconds)
      {
        // It is still where it was, whoever sent its datagrams on from somewhere else.
        m_elsewhere.reset();
        m_nextCheckNanoseconds = _nowNanoseconds + ADDRESS_CHECK_PAUSE_NANOSECONDS;
      }
      for (const SentPiece& piece : sent.pieces)
      {
        OutgoingMessage* message = FindOutgoing(piece.message);
        if (message != nullptr)
        {
          message->OnArrived(piece.index);
          if (piece.message.isAnswer && message->HasArrived())
          {
            m_answers.erase(piece.message.number);
          }
        }
      }
      entry = m_onTheWay.erase(entry);
    }
  }
  if (highest)
  {
    m_probeCount = 0;
    if (*highest == _arrived.ranges.back().last)
    {
      m_path.OnRoundTrip(_nowNanoseconds - highestSentAt);
    }
    m_highestArrived = std::max(m_highestArrived.value_or(0), *highest);
  }
}

void Connection::OnPiece(const Encoding::MessagePiece& _piece, std::uint64_t _nowNanoseconds,
                         std::vector<SessionEvent>& _outEvents) noexcept
{
  if (_piece.message.isAnswer)
  {
    OnAnswerPiece(_piece, _outEvents);
  }
  else
  {
    OnRequestPiece(_piece, _nowNanoseconds, _outEvents);
  }
}

void Connection::OnRequestPiece(const Encoding::MessagePiece& _piece, std::uint64_t _nowNanoseconds,
                                std::vector<SessionEvent>& _outEvents) noexcept
{
  const std::uint64_t number = _piece.message.number;
  if (!m_settledRequests.IsOpen(number))
  {
    return;
  }
  auto entry = m_partialRequests.find(number);
  if (entry == m_partialRequests.end())
  {
    entry = m_partialRequests
              .emplace(number, PartialRequest{.assembly = Encoding::PieceAssembly(_piece.count, Encoding::MESSAGE_PIECE_BYTES),
                                              .lastPieceNanoseconds = _nowNanoseconds})
              .first;
  }
  PartialRequest& partial = entry->second;
  if (partial.assembly.PieceCount() != _piece.count || !partial.assembly.Add(_piece.index, _piece.bytes))
  {
    return;
  }
  partial.lastPieceNanoseconds = _nowNanoseconds;
  if (!partial.assembly.IsWhole())
  {
    return;
  }
  m_settledRequests.Settle(number);
  m_unanswered.insert(number);
  if (m_unanswered.size() > REQUEST_WINDOW)
  {
    m_unanswered.erase(m_unanswered.begin());
  }
  _outEvents.emplace_back(RequestArrived{
    .exchange = {.connection = m_ends.ownId, .number = number}, .peer = m_ends.peer, .request = partial.assembly.TakeMessage()});
  m_partialRequests.erase(entry);
}

void Connection::OnAnswerPiece(const Encoding::MessagePiece& _piece, std::vector<SessionEvent>& _outEvents) noexcept
{
  const auto entry = m_requests.find(_piece.message.number);
  if (entry == m_requests.end() || !entry->second.message.HasLeft())
  {
    return;
  }
  Request& request = entry->second;
  if (!request.answer)
  {
    request.answer.emplace(_piece.count, Encoding::MESSAGE_PIECE_BYTES);
  }
  if (request.answer->PieceCount() != _piece.count || !request.answer->Add(_piece.index, _piece.bytes) || !request.answer->IsWhole())
  {
    return;
  }
  _outEvents.emplace_back(RequestEnded{.id = request.id, .outcome = RequestOutcome::Answered, .answer = request.answer->TakeMessage()});
  m_requests.erase(entry);
}

void Connection::OnWithdrawal(const Encoding::MessageName& _message) noexcept
{
  if (_message.isAnswer)
  {
    const auto request = m_requests.find(_message.number);
    if (request != m_requests.end())
    {
      request->second.answer.reset();
    }
    return;
  }
  m_partialRequests.erase(_message.number);
  m_settledRequests.Settle(_message.number);
}

Connection::Requests::iterator Connection::EndRequest(const Requests::iterator& _request, std::vector<SessionEvent>& _outEvents) noexcept
{
  const Request& request = _request->second;
  const bool hasLeft = request.message.HasLeft();
  if (hasLeft && !request.message.HasArrived())
  {
    Withdraw({.isAnswer = false, .number = _request->first});
  }
  _outEvents.emplace_back(
    RequestEnded{.id = request.id, .outcome = hasLeft ? RequestOutcome::TimedOut : RequestOutcome::Unreachable, .answer = {}});
  return m_requests.erase(_request);
}

void Connection::NoticeWaiting(std::uint64_t _nowNanoseconds) noexcept
{
  const bool isRequestWaiting =
    !IsPresent(_nowNanoseconds) && std::ranges::any_of(m_requests, [](const auto& _entry) { return !_entry.second.message.HasLeft(); });
  const bool isWaiting = isRequestWaiting || (m_isPresenceSought && !IsReached(_nowNanoseconds));
  if (!isWaiting)
  {
    m_waitingSinceNanoseconds.reset();
  }
  else if (!m_waitingSinceNanoseconds)
  {
    m_waitingSinceNanoseconds = _nowNanoseconds;
  }
}

void Connection::EndWhatIsOver(std::uint64_t _nowNanoseconds, std::vector<SessionEvent>& _outEvents) noexcept
{
  for (auto entry = m_requests.begin(); entry != m_requests.end();)
  {
    if (entry->second.message.DeadlineNanoseconds() <= _nowNanoseconds)
    {
      entry = EndRequest(entry, _outEvents);
    }
    else
    {
      ++entry;
    }
  }
  for (auto entry = m_answers.begin(); entry != m_answers.end();)
  {
    if (entry->second.DeadlineNanoseconds() > _nowNanoseconds)
    {
      ++entry;
      continue;
    }
    if (entry->second.HasLeft())
    {
      Withdraw({.isAnswer = true, .number = entry->first});
    }
    entry = m_answers.erase(entry);
  }
  for (auto entry = m_partialRequests.begin(); entry != m_partialRequests.end();)
  {
    if (_nowNanoseconds - entry->second.lastPieceNanoseconds < PARTIAL_MESSAGE_NANOSECONDS)
    {
      ++entry;
      continue;
    }
    // Its sender was told that pieces arrived and will not send them again, so it can't become whole any more.
    m_settledRequests.Settle(entry->first);
    entry = m_partialRequests.erase(entry);
  }
}

void Connection::SendFinish(std::uint64_t _nowNanoseconds, std::vector<OutgoingDatagram>& _outDatagrams) noexcept
{
  if (m_finish.empty() || _nowNanoseconds < m_finishAtNanoseconds)
  {
    return;
  }
  for (const std::vector<std::uint8_t>& datagram : m_finish)
  {
    _outDatagrams.push_back({.address = m_ends.address, .bytes = datagram});
  }
  m_finishAtNanoseconds = _nowNanoseconds + (FINISH_INTERVAL_NANOSECONDS << std::min(m_finishCount, 3u));
  ++m_finishCount;
  if (m_finishCount >= FINISH_COUNT_MAX && IsIdle())
  {
    m_finish.clear();
  }
}

void Connection::Withdraw(const Encoding::MessageName& _message) noexcept
{
  // One that is not told costs the other end its room for a while, and nothing else.
  if (m_withdrawals.size() < WITHDRAWALS_MAX)
  {
    m_withdrawals.push_back(_message);
  }
}

void Connection::SendAgain(const SentDatagram& _datagram) noexcept
{
  for (const SentPiece& piece : _datagram.pieces)
  {
    OutgoingMessage* message = FindOutgoing(piece.message);
    if (message != nullptr)
    {
      message->OnLost(piece.index);
    }
  }
  for (const Encoding::MessageName& message : _datagram.withdrawals)
  {
    Withdraw(message);
  }
}

void Connection::NoticeLosses(std::uint64_t _nowNanoseconds) noexcept
{
  if (!m_highestArrived)
  {
    return;
  }
  const std::uint64_t highest = *m_highestArrived;
  const std::uint64_t delay = m_path.LossDelayNanoseconds();
  for (auto entry = m_onTheWay.begin(); entry != m_onTheWay.end() && entry->first < highest;)
  {
    const SentDatagram& sent = entry->second;
    if (highest - entry->first < LOSS_DISTANCE && sent.sentAtNanoseconds + delay > _nowNanoseconds)
    {
      ++entry;
      continue;
    }
    if (!sent.checked)
    {
      // A check says something about an address, and nothing about how much the way carries.
      m_path.OnLost(sent.sentAtNanoseconds, _nowNanoseconds);
    }
    m_onTheWayBytes -= sent.sizeBytes;
    SendAgain(sent);
    entry = m_onTheWay.erase(entry);
  }
}

void Connection::Probe(std::uint64_t _nowNanoseconds) noexcept
{
  const std::optional<std::uint64_t> probeTime = ProbeTimeNanoseconds();
  if (!probeTime || *probeTime > _nowNanoseconds)
  {
    return;
  }
  ++m_probeCount;
  if (m_probeCount > IDLE_PROBES_MAX && IsIdle())
  {
    m_onTheWay.clear();
    m_onTheWayBytes = 0;
    m_probeCount = 0;
    return;
  }
  const auto oldest = m_onTheWay.begin();
  SendAgain(oldest->second);
  m_isProbeDue = true;
  if (m_probeCount > REMEMBERED_PROBES_MAX)
  {
    m_onTheWayBytes -= oldest->second.sizeBytes;
    m_onTheWay.erase(oldest);
  }
}

std::optional<std::uint64_t> Connection::LossTimeNanoseconds() const noexcept
{
  if (!m_highestArrived || m_onTheWay.empty() || m_onTheWay.begin()->first >= *m_highestArrived)
  {
    return std::nullopt;
  }
  // Numbers are given in the order of time, so the lowest is the first to be late.
  return m_onTheWay.begin()->second.sentAtNanoseconds + m_path.LossDelayNanoseconds();
}

std::optional<std::uint64_t> Connection::ProbeTimeNanoseconds() const noexcept
{
  if (m_onTheWay.empty())
  {
    return std::nullopt;
  }
  return m_lastAskedNanoseconds + m_path.ProbeTimeoutNanoseconds(m_probeCount);
}

void Connection::CheckAddresses(std::uint64_t _nowNanoseconds, std::vector<OutgoingDatagram>& _outDatagrams) noexcept
{
  if (!m_elsewhere)
  {
    return;
  }
  Elsewhere& elsewhere = *m_elsewhere;
  if (std::exchange(elsewhere.isCheckDue, false))
  {
    PingAddress(elsewhere.address, _nowNanoseconds, _outDatagrams);
  }
  const std::optional<std::uint64_t> due = AddressTimeNanoseconds();
  if (!due || *due > _nowNanoseconds)
  {
    return;
  }
  if (elsewhere.knownCheckCount == KNOWN_ADDRESS_CHECKS)
  {
    MoveTo(Encoding::PeerAddress(elsewhere.address));
    return;
  }
  ++elsewhere.knownCheckCount;
  elsewhere.knownCheckedNanoseconds = _nowNanoseconds;
  PingAddress(m_ends.address, _nowNanoseconds, _outDatagrams);
}

void Connection::PingAddress(const Encoding::PeerAddress& _address, std::uint64_t _nowNanoseconds,
                             std::vector<OutgoingDatagram>& _outDatagrams) noexcept
{
  const auto number = Seal({.items = {Encoding::Ping{}}}, _address, _outDatagrams);
  if (!number)
  {
    return;
  }
  if (m_onTheWay.empty())
  {
    m_lastAskedNanoseconds = _nowNanoseconds; // else a probe is waited for already, and is not to be put off
  }
  const std::size_t sizeBytes = _outDatagrams.back().bytes.size();
  m_onTheWayBytes += sizeBytes;
  m_onTheWay.emplace(
    *number,
    SentDatagram{.sentAtNanoseconds = _nowNanoseconds, .sizeBytes = sizeBytes, .pieces = {}, .withdrawals = {}, .checked = _address});
}

std::optional<std::uint64_t> Connection::Seal(const Encoding::SessionContent& _content, const Encoding::PeerAddress& _to,
                                              std::vector<OutgoingDatagram>& _outDatagrams) noexcept
{
  const std::optional<std::uint64_t> number = m_sender.NextNumber();
  const auto plaintext = Encoding::WriteSessionContent(_content);
  if (!number || !plaintext)
  {
    return std::nullopt;
  }
  std::vector<std::uint8_t> sealed(plaintext->size() + Crypto::AEAD_TAG_BYTES);
  const Encoding::SealedDatagram datagram{.receiverId = m_ends.peerId, .keyPhase = 0, .number = *number, .sealed = sealed};
  if (!m_sender.Seal(Encoding::SealedHeader(datagram), *plaintext, sealed))
  {
    return std::nullopt;
  }
  auto bytes = Encoding::WriteDatagram(datagram);
  if (!bytes)
  {
    return std::nullopt;
  }
  _outDatagrams.push_back({.address = _to, .bytes = *std::move(bytes)});
  return number;
}

bool Connection::SendDatagram(std::uint64_t _nowNanoseconds, std::vector<OutgoingDatagram>& _outDatagrams) noexcept
{
  Encoding::SessionContent content;
  SentDatagram sent;
  FillContent(_nowNanoseconds, content, sent);
  if (content.items.empty())
  {
    return false;
  }
  const std::optional<std::uint64_t> number = Seal(content, m_ends.address, _outDatagrams);
  if (!number)
  {
    return false;
  }

  m_owesArrivals = false;
  const bool asksForAnswer = !std::holds_alternative<Encoding::ArrivedDatagrams>(content.items.back());
  if (asksForAnswer)
  {
    m_isProbeDue = false;
    m_isPingDue = false;
    m_lastAskedNanoseconds = _nowNanoseconds;
    sent.sentAtNanoseconds = _nowNanoseconds;
    sent.sizeBytes = _outDatagrams.back().bytes.size();
    m_onTheWayBytes += sent.sizeBytes;
    m_onTheWay.emplace(*number, std::move(sent));
  }
  return true;
}

void Connection::FillContent(std::uint64_t _nowNanoseconds, Encoding::SessionContent& _outContent, SentDatagram& _outSent) noexcept
{
  std::size_t sizeBytes = CONTENT_COUNT_BYTES;
  if (m_owesArrivals)
  {
    sizeBytes += ARRIVED_BYTES + m_arrivals.Ranges().size() * RANGE_BYTES;
    _outContent.items.emplace_back(Encoding::ArrivedDatagrams{.ranges = m_arrivals.Ranges()});
  }
  // A probe goes out whatever is on the way, because what is on the way may all be lost.
  if (!m_isProbeDue && m_onTheWayBytes + Encoding::DATAGRAM_BYTES_MAX > m_path.WindowBytes())
  {
    return;
  }

  while (!m_withdrawals.empty() && sizeBytes + WITHDRAWAL_BYTES <= Encoding::SEALED_CONTENT_BYTES_MAX)
  {
    _outContent.items.emplace_back(Encoding::Withdrawal{.message = m_withdrawals.back()});
    _outSent.withdrawals.push_back(m_withdrawals.back());
    m_withdrawals.pop_back();
    sizeBytes += WITHDRAWAL_BYTES;
  }
  std::optional<Encoding::MessageName> name = NextToSend(_nowNanoseconds);
  while (name)
  {
    OutgoingMessage* message = FindOutgoing(*name);
    const std::optional<std::uint32_t> index = message != nullptr ? message->NextPiece() : std::nullopt;
    if (!index)
    {
      return;
    }
    const std::span<const std::uint8_t> piece = message->Piece(*index);
    if (sizeBytes + PIECE_ITEM_BYTES + piece.size() > Encoding::SEALED_CONTENT_BYTES_MAX)
    {
      return; // it begins the next datagram
    }
    _outContent.items.emplace_back(Encoding::MessagePiece{
      .message = *name, .index = *index, .count = message->PieceCount(), .bytes = std::vector<std::uint8_t>(piece.begin(), piece.end())});
    _outSent.pieces.push_back({.message = *name, .index = *index});
    message->OnSent();
    m_lastSent = *name;
    sizeBytes += PIECE_ITEM_BYTES + piece.size();
    name = NextToSend(_nowNanoseconds);
  }
  const bool isBare = _outSent.pieces.empty() && _outSent.withdrawals.empty();
  if (isBare && (m_isPingDue || m_isProbeDue))
  {
    _outContent.items.emplace_back(Encoding::Ping{});
  }
}

std::optional<std::uint64_t> Connection::SmoothedRoundTripNanoseconds() const noexcept
{
  return m_path.SmoothedRoundTripNanoseconds();
}

} // namespace Neuron::Session
