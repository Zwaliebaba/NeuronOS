// Tools/OutsideMock/ConfinedRun.cpp
#include "pch.h"
#include "Tools/OutsideMock/ConfinedRun.h"
#include "PCode/CallAttempt.h"
#include "PCode/InterfaceEncoding.h"
#include "Runtime/Component.h"
#include "Runtime/Instance.h"

#include <cstddef>

namespace Neuron::OutsideMock
{
namespace
{

/// A call across a splittable link needs a deadline. The component is never told it.
constexpr std::uint64_t ANY_DEADLINE = 1;

} // namespace

std::optional<Ran> RunConfined(std::span<const std::uint8_t> _component, const Crypto::Hash256& _interfaceHash, std::uint32_t _operation,
                               std::span<const std::uint8_t> _values, const OnConfinedCall& _onCall) noexcept
{
  const auto component = Runtime::Component::Verify(_component);
  if (!component || component->Header().memoryBytes > CONFINED_MEMORY_BYTES_MAX)
  {
    return std::nullopt;
  }
  std::optional<std::uint32_t> exported;
  std::vector<Runtime::ProvidedInterface> provided;
  std::vector<Runtime::ImportBinding> imports;
  for (std::size_t index = 0; index < component->Interfaces().size(); ++index)
  {
    const Runtime::ComponentInterface& entry = component->Interfaces()[index];
    if (entry.role == PCode::InterfaceRole::Imported)
    {
      imports.push_back(
        {.target = Runtime::ImportTarget::Provided, .index = static_cast<std::uint32_t>(provided.size()), .interfaceIndex = 0, .tag = 0});
      provided.push_back({.hash = entry.hash, .messageBytesMax = CONFINED_MESSAGE_BYTES_MAX});
    }
    else if (entry.role == PCode::InterfaceRole::Exported && entry.hash == _interfaceHash)
    {
      exported = static_cast<std::uint32_t>(index);
    }
  }
  if (!exported)
  {
    return std::nullopt;
  }
  std::vector<std::uint8_t> memory(static_cast<std::size_t>(component->Header().memoryBytes));
  const Runtime::InstanceComponent part{.component = &*component, .memory = memory, .imports = imports};
  auto instance =
    Runtime::Instance::Start({&part, 1}, provided, {.frameSlotCountMax = CONFINED_FRAME_SLOTS_MAX, .receivedHandleCountMax = 0});
  PCode::Detail detail = PCode::Detail::None;
  if (!instance || instance->Call(0, *exported, _operation, _values, detail, {.deadlineNanoseconds = ANY_DEADLINE, .handles = {}}) !=
                     Runtime::EnterStatus::Entered)
  {
    return std::nullopt;
  }
  while (instance->StepCount() < CONFINED_STEPS_MAX)
  {
    const Runtime::RunResult result = instance->Run(CONFINED_STEPS_MAX - instance->StepCount());
    if (result.status == Runtime::RunStatus::Returned && instance->AnswerHandles().empty())
    {
      return Ran{.outcome = static_cast<PCode::Outcome>(result.value & 0xFFFF'FFFFu),
                 .detail = static_cast<std::uint32_t>(result.value >> 32u),
                 .values = {instance->AnswerBytes().begin(), instance->AnswerBytes().end()}};
    }
    if (result.status != Runtime::RunStatus::CallsOut)
    {
      return std::nullopt;
    }
    const Runtime::OutgoingCall call = instance->PendingCall();
    const auto answer =
      call.handles.empty() && call.attempt == PCode::CallAttempt::First
        ? _onCall({.interfaceHash = provided[call.providedIndex].hash, .operation = call.operation, .values = call.message})
        : std::nullopt;
    if (!answer || instance->AnswerPending(answer->outcome, answer->detail, answer->values) != Runtime::AnswerStatus::Delivered)
    {
      return std::nullopt;
    }
  }
  return std::nullopt;
}

} // namespace Neuron::OutsideMock
