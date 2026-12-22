// Rules/Intent.cpp
#include "pch.h"
#include "Rules/Intent.h"

namespace Neuron::Rules
{

IntentDecision JudgeRequest(const IntentRequest& _request, const IntentRecord& _record, ReceiverRole _role, bool _isCallerAllowed,
                            const ReceiverTime& _time) noexcept
{
  // A suspended device does not get a stored answer by retrying.
  if (!_isCallerAllowed)
  {
    return IntentDecision::RejectCaller;
  }
  if (_record.isHeld)
  {
    return _record.fingerprint == _request.fingerprint ? IntentDecision::AnswerFromRecord : IntentDecision::RejectDifferent;
  }
  // No record. A receiver never starts a request past its end, and never one it may already have forgotten: a clock
  // that was put back, by a root key lowering the time floor, would otherwise open a forgotten intent again.
  if (_time.nowSeconds > _request.endSeconds || _request.endSeconds <= _time.forgottenThroughSeconds)
  {
    return IntentDecision::NeedsChecking;
  }
  if (_request.endSeconds - _time.nowSeconds > _time.longestEndSeconds)
  {
    return IntentDecision::RejectEnd;
  }
  if (_role == ReceiverRole::Bound)
  {
    return IntentDecision::Start;
  }
  // A receiver the intent was not first sent to never runs a marked retry it has no record of.
  if (_request.isMarkedRetry)
  {
    return IntentDecision::NeedsChecking;
  }
  // An intent that was never sent runs under the heir as it would have before.
  return _role == ReceiverRole::Heir ? IntentDecision::Start : IntentDecision::RejectReceiver;
}

bool MayForget(std::uint64_t _endSeconds, std::uint64_t _nowSeconds, std::uint64_t _skewSeconds) noexcept
{
  return _nowSeconds > _endSeconds && _nowSeconds - _endSeconds > _skewSeconds;
}

std::uint64_t ForgottenThroughAfter(std::uint64_t _forgottenThroughSeconds, std::uint64_t _endSeconds) noexcept
{
  return _endSeconds > _forgottenThroughSeconds ? _endSeconds : _forgottenThroughSeconds;
}

IntentProgress AfterAttempt(IntentProgress _progress, AttemptEnd _end) noexcept
{
  // An attempt that ended unreachable does not count: nothing was sent.
  _progress.wasSent = _progress.wasSent || _end != AttemptEnd::Unreachable;
  return _progress;
}

IntentProgress AfterRestart(IntentProgress _progress) noexcept
{
  _progress.wasSent = true;
  return _progress;
}

CallerStep NextStep(IntentProgress _progress, std::uint64_t _nowSeconds, std::uint64_t _endSeconds) noexcept
{
  if (_nowSeconds > _endSeconds)
  {
    return _progress.wasSent ? CallerStep::NeedsChecking : CallerStep::GiveUp;
  }
  return _progress.wasSent ? CallerStep::SendRetry : CallerStep::SendFirst;
}

} // namespace Neuron::Rules
