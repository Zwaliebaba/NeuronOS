// Rules/LookUp.h
//
// What a receiver answers to the question what became of an intent (Design/Failure.md, "Looking an outcome up"; ADR-116;
// AGENTS.md R22). A lookup never starts the work, so no decision here says to. A time is the receiver's own, in seconds,
// as in Rules/Intent.h.
#pragma once

#include "Crypto/Hash256.h"
#include "Rules/Intent.h"

#include <cstdint>

namespace Neuron::Rules
{

struct LookUpRequest
{
  /// A fingerprint of the contents of the request that is asked about.
  Crypto::Hash256 fingerprint{};
  /// The time after which the intent must no longer be started, as it was sent.
  std::uint64_t endSeconds = 0;
};

/// What a receiver holds of the intent that is asked about.
struct IntentTrace
{
  /// What it answered, if it did, an answer that the intent never happens included.
  IntentRecord record;
  /// The work was begun, and it is not known what became of all of it: it asked another machine for something and has
  /// recorded no answer, or a commit of it may still arrive.
  bool isOpen = false;
};

enum class LookUpDecision : std::uint8_t
{
  /// Return the stored answer.
  AnswerFromRecord,
  /// *Rejected*: the caller is no longer allowed, and learns nothing.
  RejectCaller,
  /// *Rejected*: the same intent with other contents.
  RejectDifferent,
  /// This receiver can't tell, or can't tell yet.
  StillUnknown,
  /// It did not happen here. Record durably that it never will, as the answer to every later request under this intent,
  /// and only then say so.
  CloseThenNever
};

/// `_skewSeconds` is the skew the freshness rule allows between two of your devices.
[[nodiscard]] LookUpDecision JudgeLookUp(const LookUpRequest& _request, const IntentTrace& _trace, ReceiverRole _role,
                                         bool _isCallerAllowed, const ReceiverTime& _time, std::uint64_t _skewSeconds) noexcept;

} // namespace Neuron::Rules
