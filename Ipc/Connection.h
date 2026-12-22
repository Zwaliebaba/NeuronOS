// Ipc/Connection.h
//
// One end of the talk between two of NeuronCore's processes (ADR-044): it makes calls, takes the other end's, matches
// each answer to its call, cancels, ends a call at its deadline, and holds each end to the window the other stated.
//
// It touches no port and reads no clock. Frames go in and come out as bytes, and the time is handed in, so every
// ordering can be tried in a test. ChannelLink joins one to a port's channel.
//
// The two ends are alike: each may call the other. What the other end does wrong closes the connection, and nothing it
// sends makes this end hold more than the window it stated.
#pragma once

#include "Ipc/CallEvent.h"
#include "Ipc/Frame.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <map>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::Ipc
{

/// Why a call was not taken, or an answer. Nothing was done.
enum class CallFault : std::uint32_t
{
  /// The other end has as much of this process's as it takes, or has not said yet what it takes. RoomAgain follows.
  Full = 1,
  /// More than the other end takes at any time, or than the caller left room for.
  TooLarge = 2,
  /// The connection is closed.
  Closed = 3,
  /// No call of the other end's by this number waits for an answer.
  NoSuchCall = 4
};

class Connection
{
public:
  /// `_window` is what this end takes on for the other at once, held to the ceilings in Ipc/Frame.h. An end that
  /// serves nobody takes no calls and states zeros.
  explicit Connection(const Window& _window) noexcept;

  // ── Making calls ──

  /// Makes a call, whose record is sent as the channel takes it. The answer's whole record may have
  /// `_answerBytesMax` bytes. Until the deadline, by the clock the times handed in are read from, or NO_DEADLINE.
  [[nodiscard]] std::expected<OutgoingCallId, CallFault> Call(std::vector<std::uint8_t> _record, std::uint32_t _answerBytesMax,
                                                              std::uint64_t _deadlineNanoseconds) noexcept;

  /// Says that a call is no longer wanted. It still ends in one event: at once if it had not been sent whole, and
  /// otherwise with what the other end answers or at its deadline. A call that has ended is left alone.
  void Cancel(OutgoingCallId _call) noexcept;

  // ── Answering ──

  /// Answers a call that arrived. A record above the room the caller left is TooLarge, and the call still waits.
  [[nodiscard]] std::expected<void, CallFault> Answer(IncomingCallId _call, std::vector<std::uint8_t> _record) noexcept;

  /// Answers that the call was not started and never will be: this process has too much to do, or it was canceled.
  [[nodiscard]] std::expected<void, CallFault> Refuse(IncomingCallId _call) noexcept;

  // ── Events ──

  /// The next thing that happened, or nothing.
  [[nodiscard]] std::optional<CallEvent> NextEvent() noexcept;

  /// When PassTime has something to do: the earliest deadline of a call, NO_DEADLINE if there is none, and zero while
  /// an event waits to be taken.
  [[nodiscard]] std::uint64_t NextDeadlineNanoseconds() const noexcept;

  /// Ends the calls whose deadline is not after now.
  void PassTime(std::uint64_t _nowNanoseconds) noexcept;

  // ── The channel's side ──

  /// Takes one message of the channel.
  void Receive(std::span<const std::uint8_t> _bytes, std::uint64_t _nowNanoseconds) noexcept;

  /// The next frame to send, or none. It is made afresh at each asking, so that it carries the time that is left now,
  /// and valid until anything else is asked of this connection. FrameSent says that the channel took it.
  [[nodiscard]] std::span<const std::uint8_t> FrameToSend(std::uint64_t _nowNanoseconds) noexcept;
  void FrameSent() noexcept;

  void Close(CloseReason _reason) noexcept;
  [[nodiscard]] bool IsClosed() const noexcept;

private:
  /// A record being put together from its pieces.
  struct Arriving
  {
    std::uint32_t recordBytes = 0;
    /// How much has come, which is more than `bytes` holds once nobody wants the record.
    std::size_t receivedBytes = 0;
    std::vector<std::uint8_t> bytes;
  };

  struct OutgoingCall
  {
    std::uint64_t deadlineNanoseconds = NO_DEADLINE;
    std::uint32_t recordBytes = 0;
    std::uint32_t answerBytesMax = 0;
    bool isBegun = false;
    bool isWhole = false;
    bool isCancelAsked = false;
    /// Its event has been raised, and only the other end's answer is still to come, to be dropped.
    bool hasEnded = false;
    bool isAnswerBegun = false;
    Arriving answer;
  };

  enum class IncomingStage : std::uint8_t
  {
    Arriving,
    InHand,
    Answered
  };

  struct IncomingCall
  {
    std::uint64_t deadlineNanoseconds = NO_DEADLINE;
    std::uint32_t recordBytes = 0;
    std::uint32_t answerBytesMax = 0;
    IncomingStage stage = IncomingStage::Arriving;
    bool isCancelAsked = false;
    Arriving record;
  };

  /// A record on its way out: a call of this end's, or an answer to one of the other's.
  struct Departing
  {
    bool isAnswer = false;
    std::uint64_t callNumber = 0;
    /// For a call, what its first frame says.
    std::uint64_t deadlineNanoseconds = NO_DEADLINE;
    std::uint32_t answerBytesMax = 0;
    std::vector<std::uint8_t> record;
    std::size_t sentBytes = 0;
    bool isBegun = false;
  };

  /// A frame of a fixed size, which goes before any piece of a record.
  struct Notice
  {
    FrameKind kind = FrameKind::Open;
    std::uint64_t callNumber = 0;
  };

  enum class Offered : std::uint8_t
  {
    Nothing,
    Notice,
    Piece
  };

  using OutgoingCalls = std::map<std::uint64_t, OutgoingCall>;
  using IncomingCalls = std::map<std::uint64_t, IncomingCall>;

  [[nodiscard]] bool TakeFrame(const Frame& _frame, std::uint64_t _nowNanoseconds) noexcept;
  [[nodiscard]] bool TakeOpen(const OpenFrame& _frame) noexcept;
  [[nodiscard]] bool TakeCallFirst(const CallFirstFrame& _frame, std::uint64_t _nowNanoseconds) noexcept;
  [[nodiscard]] bool TakeCallMore(const CallMoreFrame& _frame, std::uint64_t _nowNanoseconds) noexcept;
  [[nodiscard]] bool TakeAnswerFirst(const AnswerFirstFrame& _frame) noexcept;
  [[nodiscard]] bool TakeAnswerMore(const AnswerMoreFrame& _frame) noexcept;
  [[nodiscard]] bool TakeNotStarted(const NotStartedFrame& _frame) noexcept;
  [[nodiscard]] bool TakeCancel(const CancelFrame& _frame) noexcept;

  void DeliverCallIfWhole(std::uint64_t _callNumber, IncomingCall& _call, std::uint64_t _nowNanoseconds) noexcept;
  void DeliverAnswerIfWhole(const OutgoingCalls::iterator& _found) noexcept;
  void QueueNotStarted(std::uint64_t _callNumber, IncomingCall& _call) noexcept;

  /// Stops a call that has not been sent whole and ends it as NotStarted. The other end is told if it has begun.
  void Withdraw(const OutgoingCalls::iterator& _found) noexcept;
  void EndCall(std::uint64_t _callNumber, OutgoingCall& _call, CallEnd _end) noexcept;
  void FreeOutgoing(const OutgoingCalls::iterator& _found) noexcept;
  void FreeIncoming(std::uint64_t _callNumber) noexcept;

  Window m_window;
  std::optional<Window> m_otherWindow;

  OutgoingCalls m_outgoing;
  std::uint64_t m_lastOutgoingNumber = 0;
  std::uint64_t m_outgoingRecordBytes = 0;
  std::uint64_t m_outgoingAnswerBytes = 0;
  bool m_wasToldFull = false;

  IncomingCalls m_incoming;
  std::uint64_t m_lastIncomingNumber = 0;
  std::uint64_t m_incomingRecordBytes = 0;
  std::uint64_t m_incomingAnswerBytes = 0;

  std::deque<Notice> m_notices;
  std::deque<Departing> m_departing;
  std::vector<std::uint8_t> m_frame;
  Offered m_offered = Offered::Nothing;
  std::size_t m_offeredPieceBytes = 0;

  std::deque<CallEvent> m_events;
  bool m_isClosed = false;
};

} // namespace Neuron::Ipc
