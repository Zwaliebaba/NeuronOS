// Ipc/Connection.cpp
#include "pch.h"
#include "Ipc/Connection.h"

#include <algorithm>
#include <utility>
#include <variant>

namespace Neuron::Ipc
{

namespace
{

[[nodiscard]] std::uint64_t DeadlineAfter(std::uint64_t _nowNanoseconds, std::uint64_t _remainingNanoseconds) noexcept
{
  // A time left that reaches past the clock's end is as good as none, and NO_DEADLINE itself lands here.
  return _remainingNanoseconds >= NO_DEADLINE - _nowNanoseconds ? NO_DEADLINE : _nowNanoseconds + _remainingNanoseconds;
}

[[nodiscard]] bool HasPassed(std::uint64_t _deadlineNanoseconds, std::uint64_t _nowNanoseconds) noexcept
{
  return _deadlineNanoseconds != NO_DEADLINE && _deadlineNanoseconds <= _nowNanoseconds;
}

/// Whether one more of `_moreBytes` fits beside `_heldBytes` in `_bytesMax`. What is held is never above it.
[[nodiscard]] bool Fits(std::uint64_t _heldBytes, std::uint64_t _moreBytes, std::uint64_t _bytesMax) noexcept
{
  return _moreBytes <= _bytesMax - _heldBytes;
}

} // namespace

Connection::Connection(const Window& _window) noexcept
  : m_window{.callCountMax = std::min(_window.callCountMax, WINDOW_CALL_COUNT_MAX),
             .callBytesMax = std::min(_window.callBytesMax, WINDOW_BYTES_MAX),
             .answerBytesMax = std::min(_window.answerBytesMax, WINDOW_BYTES_MAX)}
{
  m_notices.push_back({.kind = FrameKind::Open, .callNumber = 0});
}

// ── Making calls ──

std::expected<OutgoingCallId, CallFault> Connection::Call(std::vector<std::uint8_t> _record, std::uint32_t _answerBytesMax,
                                                          std::uint64_t _deadlineNanoseconds) noexcept
{
  if (m_isClosed)
  {
    return std::unexpected(CallFault::Closed);
  }
  if (_record.size() > RECORD_BYTES_MAX || _answerBytesMax > RECORD_BYTES_MAX)
  {
    return std::unexpected(CallFault::TooLarge);
  }
  if (!m_otherWindow)
  {
    m_wasToldFull = true;
    return std::unexpected(CallFault::Full);
  }
  const Window& other = *m_otherWindow;
  if (other.callCountMax == 0 || _record.size() > other.callBytesMax || _answerBytesMax > other.answerBytesMax)
  {
    return std::unexpected(CallFault::TooLarge);
  }
  if (m_outgoing.size() >= other.callCountMax || !Fits(m_outgoingRecordBytes, _record.size(), other.callBytesMax) ||
      !Fits(m_outgoingAnswerBytes, _answerBytesMax, other.answerBytesMax))
  {
    m_wasToldFull = true;
    return std::unexpected(CallFault::Full);
  }

  const std::uint64_t callNumber = ++m_lastOutgoingNumber;
  const auto recordBytes = static_cast<std::uint32_t>(_record.size());
  OutgoingCall& call = m_outgoing[callNumber];
  call.deadlineNanoseconds = _deadlineNanoseconds;
  call.recordBytes = recordBytes;
  call.answerBytesMax = _answerBytesMax;
  m_outgoingRecordBytes += recordBytes;
  m_outgoingAnswerBytes += _answerBytesMax;
  m_departing.push_back({.isAnswer = false,
                         .callNumber = callNumber,
                         .deadlineNanoseconds = _deadlineNanoseconds,
                         .answerBytesMax = _answerBytesMax,
                         .record = std::move(_record)});
  return OutgoingCallId{callNumber};
}

void Connection::Cancel(OutgoingCallId _call) noexcept
{
  const auto found = m_outgoing.find(static_cast<std::uint64_t>(_call));
  if (found == m_outgoing.end() || found->second.hasEnded || found->second.isCancelAsked)
  {
    return;
  }
  if (!found->second.isWhole)
  {
    Withdraw(found);
    return;
  }
  found->second.isCancelAsked = true;
  m_notices.push_back({.kind = FrameKind::Cancel, .callNumber = found->first});
}

void Connection::Withdraw(const OutgoingCalls::iterator& _found) noexcept
{
  const std::uint64_t callNumber = _found->first;
  OutgoingCall& call = _found->second;
  std::erase_if(m_departing,
                [callNumber](const Departing& _departing) { return !_departing.isAnswer && _departing.callNumber == callNumber; });
  EndCall(callNumber, call, CallEnd::NotStarted);
  if (!call.isBegun)
  {
    FreeOutgoing(_found);
    return;
  }
  call.isCancelAsked = true;
  m_notices.push_back({.kind = FrameKind::Cancel, .callNumber = callNumber});
}

void Connection::EndCall(std::uint64_t _callNumber, OutgoingCall& _call, CallEnd _end) noexcept
{
  if (!_call.hasEnded)
  {
    _call.hasEnded = true;
    m_events.emplace_back(CallEnded{.call = OutgoingCallId{_callNumber}, .end = _end});
  }
}

void Connection::FreeOutgoing(const OutgoingCalls::iterator& _found) noexcept
{
  const std::uint64_t callNumber = _found->first;
  m_outgoingRecordBytes -= _found->second.recordBytes;
  m_outgoingAnswerBytes -= _found->second.answerBytesMax;
  m_outgoing.erase(_found);
  // A cancel still waiting to go would name a call that is over. Dropped, there are never more than calls.
  std::erase_if(m_notices,
                [callNumber](const Notice& _notice) { return _notice.kind == FrameKind::Cancel && _notice.callNumber == callNumber; });
  if (m_wasToldFull)
  {
    m_wasToldFull = false;
    m_events.emplace_back(RoomAgain{});
  }
}

// ── Answering ──

std::expected<void, CallFault> Connection::Answer(IncomingCallId _call, std::vector<std::uint8_t> _record) noexcept
{
  if (m_isClosed)
  {
    return std::unexpected(CallFault::Closed);
  }
  const auto found = m_incoming.find(static_cast<std::uint64_t>(_call));
  if (found == m_incoming.end() || found->second.stage != IncomingStage::InHand)
  {
    return std::unexpected(CallFault::NoSuchCall);
  }
  if (_record.size() > found->second.answerBytesMax)
  {
    return std::unexpected(CallFault::TooLarge);
  }
  found->second.stage = IncomingStage::Answered;
  m_departing.push_back({.isAnswer = true, .callNumber = found->first, .record = std::move(_record)});
  return {};
}

std::expected<void, CallFault> Connection::Refuse(IncomingCallId _call) noexcept
{
  if (m_isClosed)
  {
    return std::unexpected(CallFault::Closed);
  }
  const auto found = m_incoming.find(static_cast<std::uint64_t>(_call));
  if (found == m_incoming.end() || found->second.stage != IncomingStage::InHand)
  {
    return std::unexpected(CallFault::NoSuchCall);
  }
  QueueNotStarted(found->first, found->second);
  return {};
}

void Connection::QueueNotStarted(std::uint64_t _callNumber, IncomingCall& _call) noexcept
{
  // The call keeps its place in the window until the frame has gone, so a caller that never reads can't make these
  // pile up.
  _call.stage = IncomingStage::Answered;
  _call.record.bytes = {};
  m_notices.push_back({.kind = FrameKind::NotStarted, .callNumber = _callNumber});
}

void Connection::FreeIncoming(std::uint64_t _callNumber) noexcept
{
  const auto found = m_incoming.find(_callNumber);
  if (found != m_incoming.end())
  {
    m_incomingRecordBytes -= found->second.recordBytes;
    m_incomingAnswerBytes -= found->second.answerBytesMax;
    m_incoming.erase(found);
  }
}

// ── Events ──

std::optional<CallEvent> Connection::NextEvent() noexcept
{
  if (m_events.empty())
  {
    return std::nullopt;
  }
  std::optional<CallEvent> event(std::move(m_events.front()));
  m_events.pop_front();
  return event;
}

std::uint64_t Connection::NextDeadlineNanoseconds() const noexcept
{
  if (!m_events.empty())
  {
    return 0;
  }
  std::uint64_t earliest = NO_DEADLINE;
  for (const auto& [callNumber, call] : m_outgoing)
  {
    if (!call.hasEnded)
    {
      earliest = std::min(earliest, call.deadlineNanoseconds);
    }
  }
  return earliest;
}

void Connection::PassTime(std::uint64_t _nowNanoseconds) noexcept
{
  for (auto next = m_outgoing.begin(); next != m_outgoing.end();)
  {
    const auto current = next++;
    OutgoingCall& call = current->second;
    if (call.hasEnded || !HasPassed(call.deadlineNanoseconds, _nowNanoseconds))
    {
      continue;
    }
    if (!call.isWhole)
    {
      Withdraw(current);
      continue;
    }
    if (!call.isCancelAsked)
    {
      call.isCancelAsked = true;
      m_notices.push_back({.kind = FrameKind::Cancel, .callNumber = current->first});
    }
    // What has come of the answer goes, and what is still to come is counted and dropped.
    call.answer.bytes = {};
    EndCall(current->first, call, CallEnd::TimedOut);
  }
}

// ── The channel's side ──

void Connection::Receive(std::span<const std::uint8_t> _bytes, std::uint64_t _nowNanoseconds) noexcept
{
  if (m_isClosed)
  {
    return;
  }
  const std::optional<Frame> frame = ReadFrame(_bytes);
  if (!frame || !TakeFrame(*frame, _nowNanoseconds))
  {
    Close(CloseReason::BrokenByOtherEnd);
  }
}

bool Connection::TakeFrame(const Frame& _frame, std::uint64_t _nowNanoseconds) noexcept
{
  if (const auto* open = std::get_if<OpenFrame>(&_frame))
  {
    return TakeOpen(*open);
  }
  if (!m_otherWindow)
  {
    return false;
  }
  if (const auto* callFirst = std::get_if<CallFirstFrame>(&_frame))
  {
    return TakeCallFirst(*callFirst, _nowNanoseconds);
  }
  if (const auto* callMore = std::get_if<CallMoreFrame>(&_frame))
  {
    return TakeCallMore(*callMore, _nowNanoseconds);
  }
  if (const auto* answerFirst = std::get_if<AnswerFirstFrame>(&_frame))
  {
    return TakeAnswerFirst(*answerFirst);
  }
  if (const auto* answerMore = std::get_if<AnswerMoreFrame>(&_frame))
  {
    return TakeAnswerMore(*answerMore);
  }
  if (const auto* notStarted = std::get_if<NotStartedFrame>(&_frame))
  {
    return TakeNotStarted(*notStarted);
  }
  const auto* cancel = std::get_if<CancelFrame>(&_frame);
  return cancel != nullptr && TakeCancel(*cancel);
}

bool Connection::TakeOpen(const OpenFrame& _frame) noexcept
{
  if (m_otherWindow)
  {
    return false;
  }
  m_otherWindow = _frame.window;
  if (m_wasToldFull)
  {
    m_wasToldFull = false;
    m_events.emplace_back(RoomAgain{});
  }
  return true;
}

bool Connection::TakeCallFirst(const CallFirstFrame& _frame, std::uint64_t _nowNanoseconds) noexcept
{
  if (_frame.callNumber <= m_lastIncomingNumber || m_incoming.size() >= m_window.callCountMax ||
      !Fits(m_incomingRecordBytes, _frame.recordBytes, m_window.callBytesMax) ||
      !Fits(m_incomingAnswerBytes, _frame.answerBytesMax, m_window.answerBytesMax))
  {
    return false;
  }
  m_lastIncomingNumber = _frame.callNumber;
  m_incomingRecordBytes += _frame.recordBytes;
  m_incomingAnswerBytes += _frame.answerBytesMax;
  IncomingCall& call = m_incoming[_frame.callNumber];
  call.deadlineNanoseconds = DeadlineAfter(_nowNanoseconds, _frame.remainingNanoseconds);
  call.recordBytes = _frame.recordBytes;
  call.answerBytesMax = _frame.answerBytesMax;
  call.record.recordBytes = _frame.recordBytes;
  // The size is inside the window this end stated (R16).
  call.record.bytes.reserve(_frame.recordBytes);
  call.record.bytes.assign(_frame.piece.begin(), _frame.piece.end());
  call.record.receivedBytes = _frame.piece.size();
  DeliverCallIfWhole(_frame.callNumber, call, _nowNanoseconds);
  return true;
}

bool Connection::TakeCallMore(const CallMoreFrame& _frame, std::uint64_t _nowNanoseconds) noexcept
{
  const auto found = m_incoming.find(_frame.callNumber);
  if (found == m_incoming.end() || found->second.stage != IncomingStage::Arriving)
  {
    return false;
  }
  Arriving& record = found->second.record;
  if (_frame.piece.size() != PieceBytes(record.recordBytes - record.receivedBytes, MORE_HEADER_BYTES))
  {
    return false;
  }
  record.bytes.insert(record.bytes.end(), _frame.piece.begin(), _frame.piece.end());
  record.receivedBytes += _frame.piece.size();
  DeliverCallIfWhole(found->first, found->second, _nowNanoseconds);
  return true;
}

void Connection::DeliverCallIfWhole(std::uint64_t _callNumber, IncomingCall& _call, std::uint64_t _nowNanoseconds) noexcept
{
  if (_call.record.receivedBytes != _call.record.recordBytes)
  {
    return;
  }
  if (HasPassed(_call.deadlineNanoseconds, _nowNanoseconds))
  {
    QueueNotStarted(_callNumber, _call);
    return;
  }
  _call.stage = IncomingStage::InHand;
  m_events.emplace_back(CallArrived{.call = IncomingCallId{_callNumber},
                                    .deadlineNanoseconds = _call.deadlineNanoseconds,
                                    .record = std::exchange(_call.record.bytes, {})});
}

bool Connection::TakeCancel(const CancelFrame& _frame) noexcept
{
  if (_frame.callNumber > m_lastIncomingNumber)
  {
    return false;
  }
  const auto found = m_incoming.find(_frame.callNumber);
  if (found == m_incoming.end())
  {
    // The answer and the cancel crossed.
    return true;
  }
  IncomingCall& call = found->second;
  if (call.isCancelAsked)
  {
    return false;
  }
  call.isCancelAsked = true;
  if (call.stage == IncomingStage::Arriving)
  {
    QueueNotStarted(found->first, call);
  }
  else if (call.stage == IncomingStage::InHand)
  {
    m_events.emplace_back(CancelAsked{.call = IncomingCallId{found->first}});
  }
  return true;
}

bool Connection::TakeAnswerFirst(const AnswerFirstFrame& _frame) noexcept
{
  const auto found = m_outgoing.find(_frame.callNumber);
  if (found == m_outgoing.end())
  {
    return false;
  }
  OutgoingCall& call = found->second;
  if (!call.isWhole || call.isAnswerBegun || _frame.recordBytes > call.answerBytesMax)
  {
    return false;
  }
  call.isAnswerBegun = true;
  Arriving& answer = call.answer;
  answer.recordBytes = _frame.recordBytes;
  answer.receivedBytes = _frame.piece.size();
  if (!call.hasEnded)
  {
    answer.bytes.reserve(_frame.recordBytes);
    answer.bytes.assign(_frame.piece.begin(), _frame.piece.end());
  }
  DeliverAnswerIfWhole(found);
  return true;
}

bool Connection::TakeAnswerMore(const AnswerMoreFrame& _frame) noexcept
{
  const auto found = m_outgoing.find(_frame.callNumber);
  if (found == m_outgoing.end() || !found->second.isAnswerBegun)
  {
    return false;
  }
  Arriving& answer = found->second.answer;
  if (_frame.piece.size() != PieceBytes(answer.recordBytes - answer.receivedBytes, MORE_HEADER_BYTES))
  {
    return false;
  }
  answer.receivedBytes += _frame.piece.size();
  if (!found->second.hasEnded)
  {
    answer.bytes.insert(answer.bytes.end(), _frame.piece.begin(), _frame.piece.end());
  }
  DeliverAnswerIfWhole(found);
  return true;
}

void Connection::DeliverAnswerIfWhole(const OutgoingCalls::iterator& _found) noexcept
{
  OutgoingCall& call = _found->second;
  if (call.answer.receivedBytes != call.answer.recordBytes)
  {
    return;
  }
  if (!call.hasEnded)
  {
    call.hasEnded = true;
    m_events.emplace_back(AnswerArrived{.call = OutgoingCallId{_found->first}, .record = std::move(call.answer.bytes)});
  }
  FreeOutgoing(_found);
}

bool Connection::TakeNotStarted(const NotStartedFrame& _frame) noexcept
{
  const auto found = m_outgoing.find(_frame.callNumber);
  if (found == m_outgoing.end())
  {
    return false;
  }
  OutgoingCall& call = found->second;
  // A call that has not been sent whole is only answered once it was canceled.
  if (!call.isBegun || call.isAnswerBegun || (!call.isWhole && !call.isCancelAsked))
  {
    return false;
  }
  EndCall(found->first, call, CallEnd::NotStarted);
  FreeOutgoing(found);
  return true;
}

std::span<const std::uint8_t> Connection::FrameToSend(std::uint64_t _nowNanoseconds) noexcept
{
  m_offered = Offered::Nothing;
  if (m_isClosed)
  {
    return {};
  }
  // A call whose time is up is not sent.
  PassTime(_nowNanoseconds);
  if (!m_notices.empty())
  {
    const Notice& notice = m_notices.front();
    Frame frame = OpenFrame{.window = m_window};
    if (notice.kind == FrameKind::Cancel)
    {
      frame = CancelFrame{.callNumber = notice.callNumber};
    }
    else if (notice.kind == FrameKind::NotStarted)
    {
      frame = NotStartedFrame{.callNumber = notice.callNumber};
    }
    WriteFrame(frame, m_frame);
    m_offered = Offered::Notice;
    return m_frame;
  }
  if (m_departing.empty())
  {
    return {};
  }

  const Departing& departing = m_departing.front();
  const std::span<const std::uint8_t> left = std::span<const std::uint8_t>(departing.record).subspan(departing.sentBytes);
  const auto recordBytes = static_cast<std::uint32_t>(departing.record.size());
  const std::size_t firstHeaderBytes = departing.isAnswer ? ANSWER_FIRST_HEADER_BYTES : CALL_FIRST_HEADER_BYTES;
  const std::span<const std::uint8_t> piece = left.first(PieceBytes(left.size(), departing.isBegun ? MORE_HEADER_BYTES : firstHeaderBytes));
  Frame frame;
  if (departing.isAnswer)
  {
    if (departing.isBegun)
    {
      frame = AnswerMoreFrame{.callNumber = departing.callNumber, .piece = piece};
    }
    else
    {
      frame = AnswerFirstFrame{.callNumber = departing.callNumber, .recordBytes = recordBytes, .piece = piece};
    }
  }
  else if (departing.isBegun)
  {
    frame = CallMoreFrame{.callNumber = departing.callNumber, .piece = piece};
  }
  else
  {
    frame = CallFirstFrame{.callNumber = departing.callNumber,
                           .remainingNanoseconds =
                             departing.deadlineNanoseconds == NO_DEADLINE ? NO_DEADLINE : departing.deadlineNanoseconds - _nowNanoseconds,
                           .recordBytes = recordBytes,
                           .answerBytesMax = departing.answerBytesMax,
                           .piece = piece};
  }
  WriteFrame(frame, m_frame);
  m_offered = Offered::Piece;
  m_offeredPieceBytes = piece.size();
  return m_frame;
}

void Connection::FrameSent() noexcept
{
  const Offered offered = std::exchange(m_offered, Offered::Nothing);
  if (offered == Offered::Notice)
  {
    const Notice notice = m_notices.front();
    m_notices.pop_front();
    if (notice.kind == FrameKind::NotStarted)
    {
      FreeIncoming(notice.callNumber);
    }
    return;
  }
  if (offered != Offered::Piece)
  {
    return;
  }

  Departing departing = std::move(m_departing.front());
  m_departing.pop_front();
  departing.isBegun = true;
  departing.sentBytes += m_offeredPieceBytes;
  const bool isWhole = departing.sentBytes == departing.record.size();
  if (!departing.isAnswer)
  {
    const auto found = m_outgoing.find(departing.callNumber);
    if (found != m_outgoing.end())
    {
      found->second.isBegun = true;
      found->second.isWhole = isWhole;
    }
  }
  else if (isWhole)
  {
    FreeIncoming(departing.callNumber);
  }
  if (!isWhole)
  {
    // To the back: every record on its way gets a frame in turn, so a large one holds up none of the others.
    m_departing.push_back(std::move(departing));
  }
}

void Connection::Close(CloseReason _reason) noexcept
{
  if (m_isClosed)
  {
    return;
  }
  m_isClosed = true;
  m_offered = Offered::Nothing;
  // A call nobody has seen yet is not started: whoever made it is gone.
  std::erase_if(m_events,
                [](const CallEvent& _event)
                {
                  return std::holds_alternative<CallArrived>(_event) || std::holds_alternative<CancelAsked>(_event) ||
                         std::holds_alternative<RoomAgain>(_event);
                });
  for (auto& [callNumber, call] : m_outgoing)
  {
    EndCall(callNumber, call, call.isWhole ? CallEnd::Lost : CallEnd::NotSent);
  }
  m_outgoing.clear();
  m_incoming.clear();
  m_notices.clear();
  m_departing.clear();
  m_frame = {};
  m_outgoingRecordBytes = 0;
  m_outgoingAnswerBytes = 0;
  m_incomingRecordBytes = 0;
  m_incomingAnswerBytes = 0;
  m_events.emplace_back(ConnectionClosed{.reason = _reason});
}

bool Connection::IsClosed() const noexcept
{
  return m_isClosed;
}

} // namespace Neuron::Ipc
