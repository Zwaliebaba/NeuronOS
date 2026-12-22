// Ipc/CallEvent.h
//
// What a process learns from a Connection: calls and answers, whole (ADR-044). Every call a process makes ends in
// exactly one event, AnswerArrived or CallEnded, whatever happens to the other end.
#pragma once

#include "PCode/Outcome.h"

#include <cstdint>
#include <variant>
#include <vector>

namespace Neuron::Ipc
{

/// A call this process made, by its own number for it.
enum class OutgoingCallId : std::uint64_t
{
};

/// A call the other end made, which this process answers once.
enum class IncomingCallId : std::uint64_t
{
};

/// The other end's answer.
struct AnswerArrived
{
  OutgoingCallId call;
  std::vector<std::uint8_t> record;
};

/// How a call ended that got no answer from the work it asked for.
enum class CallEnd : std::uint32_t
{
  /// The other end never started it: it was busy, or the call was canceled or ran out of time before it could.
  NotStarted = 1,
  /// The connection closed before the call had been sent whole, so nothing can have been done for it.
  NotSent = 2,
  /// The deadline passed after the call had been sent. It may still run, and its answer will be dropped.
  TimedOut = 3,
  /// The connection closed after the call had been sent, so no answer will come. It may have run.
  Lost = 4
};

/// The outcome a call that ended so has (Design/Failure.md, "Outcomes"), for whoever knows no better. A lost call is
/// *timed out* early: no answer will come before the deadline, the effect is unknown, and whether a retry is safe
/// depends on the receiver, which is what that outcome says. The runtime knows better about an instance that ended,
/// since every write that instance made went through it, and answers for it itself (Design/Components.md,
/// "Components and links").
[[nodiscard]] constexpr PCode::Outcome OutcomeOf(CallEnd _end) noexcept
{
  switch (_end)
  {
  case CallEnd::NotStarted:
    return PCode::Outcome::Busy;
  case CallEnd::NotSent:
    return PCode::Outcome::Unreachable;
  case CallEnd::TimedOut:
  case CallEnd::Lost:
    break;
  }
  return PCode::Outcome::TimedOut;
}

struct CallEnded
{
  OutgoingCallId call;
  CallEnd end;
};

/// A whole call from the other end, to be answered once. It must not be started after the deadline, which is by this
/// process's clock, or NO_DEADLINE; a call it makes on this one's behalf takes the same deadline (AGENTS.md R22).
struct CallArrived
{
  IncomingCallId call;
  std::uint64_t deadlineNanoseconds;
  std::vector<std::uint8_t> record;
};

/// The caller no longer wants a call that has arrived. The work may be stopped or finished, and the call is answered
/// all the same, with what is true: refused if it was not started, and otherwise what became of its effect.
struct CancelAsked
{
  IncomingCallId call;
};

/// There is room for more calls, after one was told Full.
struct RoomAgain
{
};

/// Why a connection closed.
enum class CloseReason : std::uint32_t
{
  /// This process closed it.
  ClosedHere = 1,
  /// The other end closed, or its process ended.
  OtherEndGone = 2,
  /// The other end sent something the contract does not allow. It has a defect or has been taken over.
  BrokenByOtherEnd = 3,
  /// The port failed to send on the channel.
  ChannelFailed = 4
};

/// Nothing more arrives. Every call this process made has ended before this, and one it had not answered has nobody
/// left to answer.
struct ConnectionClosed
{
  CloseReason reason;
};

using CallEvent = std::variant<AnswerArrived, CallEnded, CallArrived, CancelAsked, RoomAgain, ConnectionClosed>;

} // namespace Neuron::Ipc
