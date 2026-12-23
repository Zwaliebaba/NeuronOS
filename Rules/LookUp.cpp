// Rules/LookUp.cpp
#include "pch.h"
#include "Rules/LookUp.h"

namespace Neuron::Rules
{

LookUpDecision JudgeLookUp(const LookUpRequest& _request, const IntentTrace& _trace, ReceiverRole _role, bool _isCallerAllowed,
                           const ReceiverTime& _time, std::uint64_t _skewSeconds) noexcept
{
  // Before anything is said about the intent: a suspended device learns no more by asking than by retrying.
  if (!_isCallerAllowed)
  {
    return LookUpDecision::RejectCaller;
  }
  if (_trace.record.isHeld)
  {
    return _trace.record.fingerprint == _request.fingerprint ? LookUpDecision::AnswerFromRecord : LookUpDecision::RejectDifferent;
  }
  // That there is no record means that it never happens only where all of this holds. An heir may lack what its
  // predecessor did, and another host never had it. Before the end a copy may still be started, and until the skew has
  // passed also by an heir whose clock is behind. And what was forgotten looks the same as what never came.
  if (_trace.isOpen || _role != ReceiverRole::Bound || !MayForget(_request.endSeconds, _time.nowSeconds, _skewSeconds) ||
      _request.endSeconds <= _time.forgottenThroughSeconds)
  {
    return LookUpDecision::StillUnknown;
  }
  return LookUpDecision::CloseThenNever;
}

} // namespace Neuron::Rules
