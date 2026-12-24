// RuntimeServiceCore/AppCounter.cpp
//
// What the runtime does for Apps/Nc/NcCounter.h, the state of a merge object.
#include "pch.h"
#include "RuntimeServiceCore/RuntimeCore.h"
#include "RuntimeServiceCore/CallParts.h"

#include <cstdint>
#include <utility>
#include <vector>

namespace Neuron::RuntimeServiceCore
{
namespace
{

/// The places of the operations in the interface, which are part of its hash.
constexpr std::uint32_t COUNTER_ADD = 0;
constexpr std::uint32_t COUNTER_READ = 1;

} // namespace

void RuntimeCore::CounterCall(Serving& _serving) noexcept
{
  if (!_serving.callOut)
  {
    return;
  }
  const Encoding::CallOut& request = _serving.callOut->request;
  if (request.operation == COUNTER_ADD)
  {
    if (!_serving.intent)
    {
      AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::OutOfOrder));
      return;
    }
    if (request.values.size() != 8)
    {
      AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::BadValue));
      return;
    }
    // Staged, and committed with the answer in one step, or not at all.
    _serving.stagedAdd = SaturatingAdd(_serving.stagedAdd.value_or(0), static_cast<std::int64_t>(U64At(request.values, 0)));
    AnswerCallOut(_serving, PCode::Outcome::Done, 0);
    return;
  }
  if (request.operation != COUNTER_READ || !request.values.empty())
  {
    AnswerCallOut(_serving, PCode::Outcome::Rejected, DetailNumber(PCode::Detail::BadValue));
    return;
  }
  if (!_serving.base)
  {
    ReadBase(_serving);
    return;
  }
  std::vector<std::uint8_t> values;
  AppendU64(values, static_cast<std::uint64_t>(SaturatingAdd(_serving.base->counter, _serving.stagedAdd.value_or(0))));
  AnswerCallOut(_serving, PCode::Outcome::Done, 0, std::move(values));
}

} // namespace Neuron::RuntimeServiceCore
