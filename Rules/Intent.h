// Rules/Intent.h
//
// Retries under intents (Design/Failure.md, "Intents and safe retries"; AGENTS.md R22; ADR-032): what a receiver does
// with a request, and what a caller does next. A time is a number the caller of these functions hands in, in seconds,
// and on the receiving side it is the receiver's own (Rules/Freshness.h, TimeNow).
#pragma once

#include "Crypto/Hash256.h"

#include <cstdint>

namespace Neuron::Rules
{

/// What a request says about its intent, beneath the caller's signature.
struct IntentRequest
{
  /// A fingerprint of the request's contents.
  Crypto::Hash256 fingerprint{};
  /// The time after which the intent must no longer be started.
  std::uint64_t endSeconds = 0;
  /// Only the first send goes unmarked.
  bool isMarkedRetry = false;
};

/// The receiver's record of an intent, which it committed in one durable step with the effect.
struct IntentRecord
{
  bool isHeld = false;
  Crypto::Hash256 fingerprint{};
};

enum class ReceiverRole : std::uint8_t
{
  /// The receiver the intent is bound to.
  Bound,
  /// The heir of that receiver, after its removal.
  Heir,
  /// Another machine that could answer: another host of a merge active object.
  Other
};

/// What a receiver knows of time.
struct ReceiverTime
{
  /// Its TimeNow: never behind its time floor.
  std::uint64_t nowSeconds = 0;
  /// The longest end it accepts, counted from now.
  std::uint64_t longestEndSeconds = 0;
  /// The latest end of any intent it has forgotten. It is kept durably, and it never goes down.
  std::uint64_t forgottenThroughSeconds = 0;
};

enum class IntentDecision : std::uint8_t
{
  /// Run it, and commit the effect and the record of the intent in one durable step.
  Start,
  /// Return the stored answer. The caller's authority was checked again before this was asked.
  AnswerFromRecord,
  /// *Rejected*: the caller is no longer allowed.
  RejectCaller,
  /// *Rejected*: the same intent with other contents.
  RejectDifferent,
  /// *Rejected*: the intent asks for a later end than this receiver accepts.
  RejectEnd,
  /// *Rejected*: an unmarked request for an intent that is bound to another receiver.
  RejectReceiver,
  /// *Needs checking*: it may have happened, and it is not started here.
  NeedsChecking
};

[[nodiscard]] IntentDecision JudgeRequest(const IntentRequest& _request, const IntentRecord& _record, ReceiverRole _role,
                                          bool _isCallerAllowed, const ReceiverTime& _time) noexcept;

/// Whether a receiver may forget its record of an intent: its end has passed on the receiver's own clock, by more than
/// the skew the freshness rule allows.
[[nodiscard]] bool MayForget(std::uint64_t _endSeconds, std::uint64_t _nowSeconds, std::uint64_t _skewSeconds) noexcept;

/// `forgottenThroughSeconds` after forgetting an intent with this end.
[[nodiscard]] std::uint64_t ForgottenThroughAfter(std::uint64_t _forgottenThroughSeconds, std::uint64_t _endSeconds) noexcept;

/// What a caller has recorded with an intent.
struct IntentProgress
{
  /// An attempt was sent: it ended as something other than unreachable, or the caller can't be sure.
  bool wasSent = false;
};

enum class AttemptEnd : std::uint8_t
{
  /// The receiver could not be contacted, so the request was never sent.
  Unreachable,
  /// The deadline passed with no answer.
  TimedOut,
  Answered
};

[[nodiscard]] IntentProgress AfterAttempt(IntentProgress _progress, AttemptEnd _end) noexcept;

/// After a restart that may have interrupted a send: the caller can't be sure, so the next send is marked.
[[nodiscard]] IntentProgress AfterRestart(IntentProgress _progress) noexcept;

enum class CallerStep : std::uint8_t
{
  /// Send it unmarked. Nothing was sent so far, so any receiver that could answer may be chosen and bound.
  SendFirst,
  /// Send it again to the receiver it is bound to, marked as a retry.
  SendRetry,
  /// Nothing was sent and the end has passed: nothing happened, and nothing is sent any more.
  GiveUp,
  /// *Needs checking*: something was sent and the end has passed.
  NeedsChecking
};

/// What a caller does with an intent that has no answer yet. `_nowSeconds` is the caller's own time.
[[nodiscard]] CallerStep NextStep(IntentProgress _progress, std::uint64_t _nowSeconds, std::uint64_t _endSeconds) noexcept;

} // namespace Neuron::Rules
