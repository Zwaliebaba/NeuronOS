// RuntimeServiceCore/AppKeeper.cpp
//
// What the runtime does for Apps/Nc/NcKeeper.h: an object keeps a write that got no answer, to be sent again.
#include "pch.h"
#include "RuntimeServiceCore/RuntimeCore.h"
#include "RuntimeServiceCore/CallParts.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <variant>

namespace Neuron::RuntimeServiceCore
{
namespace
{

/// The place of the operation in the interface, which is part of its hash.
constexpr std::uint32_t KEEPER_KEEP = 0;
constexpr std::size_t KEPT_PER_ACTIVATION_MAX = 8;

} // namespace

void RuntimeCore::KeeperCall(Serving& _serving) noexcept
{
  if (!_serving.callOut)
  {
    return;
  }
  const Encoding::CallOut& request = _serving.callOut->request;
  if (!_serving.intent)
  {
    AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::OutOfOrder));
    return;
  }
  if (request.operation != KEEPER_KEEP || request.values.size() != 16)
  {
    AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::BadValue));
    return;
  }
  // What may be kept is a write that no receiver has given its word on.
  const bool isOpen =
    _serving.lastWrite && !_serving.lastWrite->isKept &&
    (_serving.lastWrite->outcome == PCode::Outcome::Unreachable || _serving.lastWrite->outcome == PCode::Outcome::TimedOut ||
     _serving.lastWrite->outcome == PCode::Outcome::Busy || _serving.lastWrite->outcome == PCode::Outcome::NotCommitted);
  if (!isOpen)
  {
    AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::NothingToRetry));
    return;
  }
  if (_serving.stagedKept.size() >= KEPT_PER_ACTIVATION_MAX)
  {
    AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::TooLarge));
    return;
  }
  LastWrite& write = *_serving.lastWrite;
  const RemoteBinding* const bound = std::get_if<RemoteBinding>(&_serving.handles[write.binding]);
  if (bound == nullptr)
  {
    AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::NothingToRetry));
    return;
  }
  const RemoteBinding& remote = *bound;
  KeptIntentRecord kept;
  kept.object = _serving.object;
  // The same request under the same ID, whenever it is sent (Design/ActiveObjects.md, "Calls").
  kept.intent = Encoding::DeriveIntent(*_serving.intent, write.callNumber);
  kept.attemptNanoseconds = std::max(U64At(request.values, 0), m_settings.attemptGapNanoseconds);
  kept.token = U64At(request.values, 8);
  kept.capability = remote.capability;
  kept.interfaceHash = remote.interfaceHash;
  kept.operation = write.operation;
  kept.values = write.values;
  kept.receiver = write.receiver;
  kept.wasSent = write.receiver.has_value();
  // Its end is set at the first attempt that is sent, and the activation's own attempt was one if it was sent.
  kept.endsAtNanoseconds = write.endsAtNanoseconds;
  _serving.stagedKept.push_back(std::move(kept));
  write.isKept = true;
  AnswerCallOut(_serving, PCode::Outcome::Done, 0);
}

} // namespace Neuron::RuntimeServiceCore
