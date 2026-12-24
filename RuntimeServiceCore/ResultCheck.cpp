// RuntimeServiceCore/ResultCheck.cpp
#include "pch.h"
#include "RuntimeServiceCore/ResultCheck.h"
#include "Encoding/OutsideMessages.h"
#include "PCode/CallAttempt.h"
#include "PCode/InterfaceEncoding.h"
#include "PCode/Outcome.h"

#include <utility>
#include <variant>

namespace Neuron::RuntimeServiceCore
{

std::optional<ResultCheck> ResultCheck::Make(Encoding::CheckResult _asked, ShapeReader _readShape) noexcept
{
  const auto shape = _readShape(_asked.component);
  if (!shape)
  {
    return std::nullopt;
  }
  ResultCheck check;
  Encoding::InstanceMember member;
  bool isExported = false;
  for (std::size_t index = 0; index < shape->interfaces.size(); ++index)
  {
    const InterfaceShape& entry = shape->interfaces[index];
    if (entry.role == PCode::InterfaceRole::Imported)
    {
      // The number of the handle says which interface it is of, and nothing else.
      member.imports.emplace_back(Encoding::ProvidedImport{.providedIndex = static_cast<std::uint32_t>(check.m_start.provided.size()),
                                                           .handle = check.m_start.provided.size() + 1});
      check.m_start.provided.push_back({.interfaceHash = entry.hash, .messageBytesMax = Encoding::RECORDED_BYTES_MAX});
    }
    else if (entry.role == PCode::InterfaceRole::Exported && entry.hash == _asked.interfaceHash)
    {
      isExported = _asked.operation < entry.operations.size();
      check.m_interfaceIndex = static_cast<std::uint32_t>(index);
    }
  }
  if (!isExported)
  {
    return std::nullopt;
  }
  member.component = std::exchange(_asked.component, {});
  check.m_start.members.push_back(std::move(member));
  check.m_start.memoryBytesMax = shape->memoryBytes;
  check.m_start.frameSlotCountMax = shape->frameSlotCount;
  check.m_start.receivedHandleCountMax = 0;
  check.m_asked = std::move(_asked);
  return check;
}

Encoding::StartInstance ResultCheck::TakeStart() noexcept
{
  // The interfaces are still needed, to know which one a handle is of.
  Encoding::StartInstance start{.members = std::exchange(m_start.members, {}),
                                .provided = m_start.provided,
                                .memoryBytesMax = m_start.memoryBytesMax,
                                .frameSlotCountMax = m_start.frameSlotCountMax,
                                .receivedHandleCountMax = m_start.receivedHandleCountMax};
  return start;
}

Encoding::EnterInstance ResultCheck::Entry() const noexcept
{
  return {.memberIndex = 0, .interfaceIndex = m_interfaceIndex, .operation = m_asked.operation, .handles = {}, .values = m_asked.values};
}

std::optional<Encoding::InstanceToRuntimeAnswer> ResultCheck::Answer(const Encoding::CallOut& _call) noexcept
{
  if (m_nextAnswer == m_asked.answers.size() || _call.handle == 0 || _call.handle > m_start.provided.size() ||
      _call.attempt != PCode::CallAttempt::First || !_call.passedHandles.empty())
  {
    return std::nullopt;
  }
  const Encoding::RecordedAnswer& recorded = m_asked.answers[m_nextAnswer];
  if (recorded.interfaceHash != m_start.provided[static_cast<std::size_t>(_call.handle - 1)].interfaceHash ||
      recorded.operation != _call.operation || recorded.values != _call.values)
  {
    return std::nullopt;
  }
  ++m_nextAnswer;
  Encoding::InstanceToRuntimeAnswer answer{.outcome = recorded.outcome, .detail = recorded.detail, .results = std::nullopt};
  if (PCode::EffectOf(recorded.outcome) == PCode::Effect::Done)
  {
    answer.results = Encoding::CallOutResults{.handles = {}, .values = recorded.results};
  }
  return answer;
}

bool ResultCheck::IsSame(const Encoding::InstanceEntered& _entered) const noexcept
{
  const auto* returned = std::get_if<Encoding::OperationReturned>(&_entered.end);
  if (returned == nullptr || !returned->handles.empty() || m_nextAnswer != m_asked.answers.size())
  {
    return false; // it ended or faulted, which is no result, or was not run on all that the result is said to rest on
  }
  // A detail of NeuronCore's own is no component's to give, here or there (Design/Components.md).
  const std::uint32_t detail = returned->detail < PCode::DETAIL_FIRST_OF_AN_INTERFACE ? 0 : returned->detail;
  return returned->outcome == m_asked.outcome && detail == m_asked.detail && returned->values == m_asked.result;
}

} // namespace Neuron::RuntimeServiceCore
