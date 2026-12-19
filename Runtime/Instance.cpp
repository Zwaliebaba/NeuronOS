// Runtime/Instance.cpp
#include "pch.h"
#include "Runtime/Instance.h"

#include "Crypto/ConstantTime.h"
#include "PCode/ComponentFile.h"
#include "PCode/InterfaceDescription.h"
#include "PCode/InterfaceEncoding.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace Neuron::Runtime
{

namespace
{

using PCode::Detail;
using PCode::FaultKind;
using PCode::Outcome;

// What one parameter can add to a message beyond what it takes of a call area: a number takes up to 8 bytes of the
// message and none of the area, and an array's count takes 4. A result adds less to a message than to the area.
constexpr std::uint64_t MESSAGE_BYTES_BESIDE_THE_AREA = 8;

[[nodiscard]] constexpr std::uint64_t SaturatingAdd(std::uint64_t _left, std::uint64_t _right) noexcept
{
  return _right > std::numeric_limits<std::uint64_t>::max() - _left ? std::numeric_limits<std::uint64_t>::max() : _left + _right;
}

// Two interfaces are the same when their descriptions hash the same. The hashes are public names.
[[nodiscard]] bool SameInterface(const Crypto::Hash256& _left, const Crypto::Hash256& _right) noexcept
{
  return Crypto::ConstantTimeEqual(_left, _right);
}

[[nodiscard]] bool PassesHandles(const PCode::InterfaceDescription& _description) noexcept
{
  return std::ranges::any_of(_description.runs, [](const PCode::ValueRun& _run) noexcept { return _run.kind == PCode::ValueKind::Handle; });
}

// The detail a caller is given for a call the runtime refused while copying its values.
[[nodiscard]] Detail DetailOf(CallFault _fault) noexcept
{
  switch (_fault)
  {
  case CallFault::TooLarge:
    return Detail::TooLarge;
  case CallFault::ResultTooLarge:
    return Detail::ResultTooLarge;
  case CallFault::None:
  case CallFault::OutsideMemory:
  case CallFault::ReadOnlyMemory:
  case CallFault::BadValue:
    break;
  }
  return Detail::BadValue;
}

// The detail a component gives, as its caller sees it: an interface's own, or none. The numbers NeuronCore keeps for
// itself are not a component's to give (ADR-009); a provided interface is the runtime's own, and gives any.
[[nodiscard]] constexpr std::uint32_t PassedDetail(std::uint32_t _detail) noexcept
{
  return _detail >= PCode::DETAIL_FIRST_OF_AN_INTERFACE ? _detail : 0;
}

[[nodiscard]] constexpr std::uint64_t Refusal(Detail _detail) noexcept
{
  return PCode::MakeResultWord(Outcome::Rejected, static_cast<std::uint32_t>(_detail));
}

} // namespace

std::expected<Instance, StartFault> Instance::Start(std::span<const InstanceComponent> _components,
                                                    std::span<const ProvidedInterface> _provided, const InstanceLimits& _limits) noexcept
{
  if (_components.empty())
  {
    return std::unexpected(StartFault::NoComponent);
  }

  // Everything is checked before anything is written or set aside.
  for (const InstanceComponent& part : _components)
  {
    if (part.component == nullptr)
    {
      return std::unexpected(StartFault::NoComponent);
    }
    const PCode::ComponentHeader& header = part.component->Header();
    if (part.memory.size() != header.memoryBytes)
    {
      return std::unexpected(StartFault::MemoryWrongSize);
    }
    // Checked before anything is sized by it: the number is the component's (AGENTS.md R16).
    if (header.frameSlotCount > _limits.frameSlotCountMax)
    {
      return std::unexpected(StartFault::FrameSlotsOverLimit);
    }

    std::size_t importCount = 0;
    for (const ComponentInterface& entry : part.component->Interfaces())
    {
      // An interface that is only named is in the list because a value is a handle of it.
      if (entry.role == PCode::InterfaceRole::Named || PassesHandles(entry.description))
      {
        return std::unexpected(StartFault::HandleValuesNotBuilt);
      }
      if (entry.description.linkKind != PCode::LinkKind::Fused)
      {
        return std::unexpected(StartFault::SplittableNotBuilt);
      }
      if (entry.role != PCode::InterfaceRole::Imported)
      {
        continue;
      }
      if (importCount >= part.imports.size())
      {
        return std::unexpected(StartFault::WrongImportCount);
      }
      const ImportBinding& binding = part.imports[importCount];
      ++importCount;
      const Crypto::Hash256* offered = nullptr;
      if (binding.target == ImportTarget::Component && binding.index < _components.size() &&
          _components[binding.index].component != nullptr)
      {
        const std::span<const ComponentInterface> theirs = _components[binding.index].component->Interfaces();
        if (binding.interfaceIndex < theirs.size() && theirs[binding.interfaceIndex].role == PCode::InterfaceRole::Exported)
        {
          offered = &theirs[binding.interfaceIndex].hash;
        }
      }
      else if (binding.target == ImportTarget::Provided && binding.index < _provided.size() && binding.interfaceIndex == 0)
      {
        offered = &_provided[binding.index].hash;
      }
      if (offered == nullptr)
      {
        return std::unexpected(StartFault::NoSuchTarget);
      }
      if (!SameInterface(*offered, entry.hash))
      {
        return std::unexpected(StartFault::InterfaceMismatch);
      }
    }
    if (importCount != part.imports.size())
    {
      return std::unexpected(StartFault::WrongImportCount);
    }
  }

  Instance instance;
  instance.m_provided.assign(_provided.begin(), _provided.end());
  instance.m_members.reserve(_components.size());
  instance.m_handles.resize(_components.size());
  for (std::size_t index = 0; index < _components.size(); ++index)
  {
    const InstanceComponent& part = _components[index];
    instance.m_members.emplace_back(*part.component, part.memory);

    // One handle for each import, numbered from 1 in the order the imports stand, each in its protocol's first
    // state.
    const std::span<const ComponentInterface> interfaces = part.component->Interfaces();
    std::vector<Handle>& handles = instance.m_handles[index];
    handles.reserve(part.imports.size());
    for (std::size_t place = 0; place < interfaces.size(); ++place)
    {
      if (interfaces[place].role == PCode::InterfaceRole::Imported)
      {
        handles.push_back(Handle{.interfaceIndex = static_cast<std::uint32_t>(place), .binding = part.imports[handles.size()], .state = 0});
      }
    }

    // The verifier checked that the image is no larger than the memory.
    std::ranges::copy(part.component->MemoryImage(), part.memory.begin());
  }
  return instance;
}

InstanceState Instance::State() const noexcept
{
  return m_state;
}

std::uint64_t Instance::StepCount() const noexcept
{
  return m_stepCount;
}

std::span<const std::uint8_t> Instance::AnswerBytes() const noexcept
{
  return m_state == InstanceState::Idle ? std::span<const std::uint8_t>(m_bytes) : std::span<const std::uint8_t>();
}

OutgoingCall Instance::PendingCall() const noexcept
{
  if (m_state != InstanceState::CallingOut)
  {
    return OutgoingCall{};
  }
  const CallRecord& call = m_calls.back();
  return OutgoingCall{.componentIndex = call.caller,
                      .handleNumber = call.handleNumber,
                      .providedIndex = call.callee,
                      .operation = call.operation,
                      .message = m_bytes};
}

RunResult Instance::StopAsFault(std::uint32_t _componentIndex, FaultKind _kind, std::uint32_t _functionNumber,
                                std::uint32_t _instructionIndex, std::uint32_t _stopNumber) noexcept
{
  m_state = InstanceState::Faulted;
  m_fault = FaultReport{.kind = _kind,
                        .componentIndex = _componentIndex,
                        .functionNumber = _functionNumber,
                        .instructionIndex = _instructionIndex,
                        .stopNumber = _stopNumber};
  return RunResult{.status = RunStatus::Faulted, .value = 0, .fault = m_fault};
}

EnterStatus Instance::Enter(std::uint32_t _componentIndex, std::uint32_t _functionNumber,
                            std::span<const std::uint64_t> _arguments) noexcept
{
  if (m_state != InstanceState::Idle)
  {
    return EnterStatus::NotIdle;
  }
  if (_componentIndex >= m_members.size())
  {
    return EnterStatus::NoSuchComponent;
  }
  const Member& member = m_members[_componentIndex];
  const std::span<const PCode::FunctionRecord> functions = member.Definition().Functions();
  if (_functionNumber == 0 || _functionNumber > functions.size())
  {
    return EnterStatus::NoSuchFunction;
  }
  if (_arguments.size() != functions[_functionNumber - 1].parameterCount)
  {
    return EnterStatus::WrongArgumentCount;
  }
  m_bytes.clear();
  if (!EnterFunction(_componentIndex, _functionNumber, _arguments))
  {
    // The frame is held against the slots there are, as at any call, and the fault is at the function's first
    // instruction.
    static_cast<void>(StopAsFault(_componentIndex, FaultKind::FrameSlotsExceeded, _functionNumber, 0, 0));
    return EnterStatus::Faulted;
  }
  m_current = _componentIndex;
  m_state = InstanceState::InCall;
  return EnterStatus::Entered;
}

EnterStatus Instance::Call(std::uint32_t _componentIndex, std::uint32_t _interfaceIndex, std::uint32_t _operation,
                           std::span<const std::uint8_t> _message, Detail& _outDetail) noexcept
{
  _outDetail = Detail::None;
  if (m_state != InstanceState::Idle)
  {
    return EnterStatus::NotIdle;
  }
  if (_componentIndex >= m_members.size())
  {
    return EnterStatus::NoSuchComponent;
  }
  const Member& member = m_members[_componentIndex];
  const Component& component = member.Definition();
  const std::span<const ComponentInterface> interfaces = component.Interfaces();
  if (_interfaceIndex >= interfaces.size() || interfaces[_interfaceIndex].role != PCode::InterfaceRole::Exported ||
      _operation >= interfaces[_interfaceIndex].description.operations.size())
  {
    return EnterStatus::NoSuchOperation;
  }
  const ComponentInterface& entry = interfaces[_interfaceIndex];
  const PCode::OperationDescription& operation = entry.description.operations[_operation];

  // The exported function's first slot is the handle of whoever called, which is zero for now (ADR-009); the
  // values follow it.
  CallRecord call;
  call.operation = _operation;
  call.hasCallee = true;
  call.callee = _componentIndex;
  call.calleeInterface = _interfaceIndex;
  call.calleeSlots.resize(entry.operationSlotCounts[_operation]);
  std::uint64_t areaBytes = 0;
  const CallFault fault = DecodeMessage(entry.description, operation, _message, member.OwnMemory(), component.Header().callAreaBytes,
                                        std::span<std::uint64_t>(call.calleeSlots).subspan(1), areaBytes);
  if (fault != CallFault::None)
  {
    // Nothing was entered, so the answer in hand is still the last call's, and the count of steps is as it was.
    _outDetail = DetailOf(fault);
    return EnterStatus::Rejected;
  }
  // The call is made, and costs the bytes of its message and those of the call area that were written for it.
  m_stepCount = SaturatingAdd(m_stepCount, SaturatingAdd(_message.size(), areaBytes));
  const std::uint32_t functionNumber = component.ExportedFunction(entry.firstExport + _operation);
  if (!EnterFunction(_componentIndex, functionNumber, call.calleeSlots))
  {
    static_cast<void>(StopAsFault(_componentIndex, FaultKind::FrameSlotsExceeded, functionNumber, 0, 0));
    return EnterStatus::Faulted;
  }
  m_calls.push_back(std::move(call));
  m_current = _componentIndex;
  m_state = InstanceState::InCall;
  return EnterStatus::Entered;
}

RunResult Instance::Run(std::uint64_t _stepBudget) noexcept
{
  switch (m_state)
  {
  case InstanceState::Idle:
    return RunResult{.status = RunStatus::NotInCall, .value = 0, .fault = {}};
  case InstanceState::CallingOut:
    return RunResult{.status = RunStatus::CallsOut, .value = 0, .fault = {}};
  case InstanceState::Ended:
    return RunResult{.status = RunStatus::Ended, .value = m_endNumber, .fault = {}};
  case InstanceState::Faulted:
    return RunResult{.status = RunStatus::Faulted, .value = 0, .fault = m_fault};
  case InstanceState::InCall:
    break;
  }
  if (_stepBudget == 0)
  {
    return RunResult{.status = RunStatus::Paused, .value = 0, .fault = {}};
  }
  const std::uint64_t pauseAtSteps = SaturatingAdd(m_stepCount, _stepBudget);

  for (;;)
  {
    const MemberRun run = m_members[m_current].Run(m_stepCount, pauseAtSteps);
    m_stepCount = run.stepCount;
    RunResult result;
    switch (run.status)
    {
    case MemberStatus::Paused:
      return RunResult{.status = RunStatus::Paused, .value = 0, .fault = {}};
    case MemberStatus::Faulted:
      return StopAsFault(m_current, run.faultKind, run.functionNumber, run.instructionIndex, run.stopNumber);
    case MemberStatus::Ended:
      m_state = InstanceState::Ended;
      m_endNumber = static_cast<std::uint32_t>(run.value);
      return RunResult{.status = RunStatus::Ended, .value = m_endNumber, .fault = {}};
    case MemberStatus::Returned:
      if (!FinishCall(run, result))
      {
        return result;
      }
      break;
    case MemberStatus::CallsInterface:
      if (!BeginCall(run, result))
      {
        return result;
      }
      break;
    }
    // A call across an interface and the return from one charge steps like any call and return, so the budget is
    // looked at here as it is after those.
    if (m_stepCount >= pauseAtSteps)
    {
      return RunResult{.status = RunStatus::Paused, .value = 0, .fault = {}};
    }
  }
}

bool Instance::BeginCall(const MemberRun& _run, RunResult& _outResult) noexcept
{
  const std::uint32_t callerIndex = m_current;
  Member& caller = m_members[callerIndex];
  // The verifier checked that the instruction names an interface of the list that is not exported, an operation of
  // it, and slots that are all in the frame: the outcome's, the handle's and one for each value.
  const std::uint32_t interfaceIndex = _run.target >> 16u;
  const std::uint32_t operationIndex = _run.target & 0xFFFFu;
  const std::span<const ComponentInterface> interfaces = caller.Definition().Interfaces();
  const ComponentInterface& entry = interfaces[interfaceIndex];
  const PCode::OperationDescription& operation = entry.description.operations[operationIndex];
  const std::span<std::uint64_t> slots = caller.Slots();
  std::uint64_t& outcomeSlot = slots[_run.resultSlot];

  // What the runtime refuses before the call reaches anything, in this order. The handle's number is a pointer's
  // worth of bits, and all of them count.
  const std::uint64_t handleNumber = slots[_run.resultSlot + std::size_t{1}];
  std::vector<Handle>& handles = m_handles[callerIndex];
  if (handleNumber == 0 || handleNumber > handles.size())
  {
    outcomeSlot = Refusal(Detail::NoSuchHandle);
    return true;
  }
  Handle& handle = handles[static_cast<std::size_t>(handleNumber - 1)];
  if (!SameInterface(interfaces[handle.interfaceIndex].hash, entry.hash))
  {
    outcomeSlot = Refusal(Detail::WrongInterface);
    return true;
  }
  if (handle.state == PCode::STATE_CLOSED)
  {
    outcomeSlot = Refusal(Detail::Closed);
    return true;
  }
  if (_run.isRetry)
  {
    // No link here is splittable, so no write's outcome is ever unknown and there is never one to ask for again.
    outcomeSlot = Refusal(Detail::NothingToRetry);
    return true;
  }
  const PCode::ProtocolStep step = entry.description.ProtocolOf(operation)[handle.state];
  if (!step.allowed)
  {
    outcomeSlot = Refusal(Detail::OutOfOrder);
    return true;
  }

  // From here the call is one the protocol allows. A refusal below is a call with no effect, and the handle goes
  // to the state its protocol names for that.
  const std::span<const std::uint64_t> values =
    slots.subspan(_run.resultSlot + std::size_t{2}, entry.operationSlotCounts[operationIndex] - 1);

  CallRecord call;
  call.hasCaller = true;
  call.caller = callerIndex;
  call.callerFunction = _run.functionNumber;
  call.callerInstruction = _run.instructionIndex;
  call.resultSlot = _run.resultSlot;
  call.handleNumber = static_cast<std::uint32_t>(handleNumber);
  call.callerInterface = interfaceIndex;
  call.operation = operationIndex;
  call.callee = handle.binding.index;

  CallFault fault = CallFault::None;
  std::uint32_t functionNumber = 0;
  std::uint64_t areaBytes = 0;
  if (handle.binding.target == ImportTarget::Component)
  {
    // A component handles one call at a time. One that is in a call is running or waiting, this one included, and
    // across a fused link nothing would ever change that.
    Member& callee = m_members[handle.binding.index];
    if (callee.IsInCall())
    {
      _outResult = StopAsFault(callerIndex, FaultKind::CallBack, _run.functionNumber, _run.instructionIndex, 0);
      return false;
    }
    const Component& theirs = callee.Definition();
    const ComponentInterface& theirEntry = theirs.Interfaces()[handle.binding.interfaceIndex];
    const std::uint64_t callAreaBytes = theirs.Header().callAreaBytes;
    // A message larger than this can't fit the call area whatever it holds, so nothing is allocated for it.
    const std::uint64_t messageBytesMax = SaturatingAdd(callAreaBytes, MESSAGE_BYTES_BESIDE_THE_AREA * operation.parameterCount);
    fault = EncodeMessage(entry.description, operation, values, caller.OwnMemory(), messageBytesMax, m_bytes);
    if (fault == CallFault::None)
    {
      call.hasCallee = true;
      call.calleeInterface = handle.binding.interfaceIndex;
      call.calleeSlots.resize(theirEntry.operationSlotCounts[operationIndex]);
      fault = DecodeMessage(theirEntry.description, theirEntry.description.operations[operationIndex], m_bytes, callee.OwnMemory(),
                            callAreaBytes, std::span<std::uint64_t>(call.calleeSlots).subspan(1), areaBytes);
      functionNumber = theirs.ExportedFunction(theirEntry.firstExport + operationIndex);
    }
  }
  else
  {
    fault =
      EncodeMessage(entry.description, operation, values, caller.OwnMemory(), m_provided[handle.binding.index].messageBytesMax, m_bytes);
  }

  // What the runtime wrote for the call is counted whether or not the call goes on: the bytes of the message, and
  // those of the other side's call area. A call refused before a byte was copied adds nothing.
  m_stepCount = SaturatingAdd(m_stepCount, SaturatingAdd(m_bytes.size(), areaBytes));
  switch (fault)
  {
  case CallFault::None:
    break;
  case CallFault::OutsideMemory:
    _outResult = StopAsFault(callerIndex, FaultKind::OutsideMemory, _run.functionNumber, _run.instructionIndex, 0);
    return false;
  case CallFault::ReadOnlyMemory:
    _outResult = StopAsFault(callerIndex, FaultKind::ReadOnlyMemory, _run.functionNumber, _run.instructionIndex, 0);
    return false;
  case CallFault::BadValue:
  case CallFault::TooLarge:
  case CallFault::ResultTooLarge:
    m_bytes.clear();
    handle.state = step.stateWhenNone;
    outcomeSlot = Refusal(DetailOf(fault));
    return true;
  }

  if (!call.hasCallee)
  {
    m_calls.push_back(std::move(call));
    m_state = InstanceState::CallingOut;
    _outResult = RunResult{.status = RunStatus::CallsOut, .value = 0, .fault = {}};
    return false;
  }
  if (!EnterFunction(call.callee, functionNumber, call.calleeSlots))
  {
    _outResult = StopAsFault(call.callee, FaultKind::FrameSlotsExceeded, functionNumber, 0, 0);
    return false;
  }
  m_current = call.callee;
  m_calls.push_back(std::move(call));
  return true;
}

bool Instance::EnterFunction(std::uint32_t _componentIndex, std::uint32_t _functionNumber,
                             std::span<const std::uint64_t> _arguments) noexcept
{
  Member& member = m_members[_componentIndex];
  if (!member.Enter(_functionNumber, _arguments))
  {
    return false;
  }
  m_stepCount = SaturatingAdd(m_stepCount, member.Definition().Functions()[_functionNumber - 1].slotCount);
  return true;
}

bool Instance::FinishCall(const MemberRun& _run, RunResult& _outResult) noexcept
{
  if (m_calls.empty())
  {
    // A function that was entered by its number: what it returned is the answer, and it has no bytes. Those in
    // hand are of a call the function made, and are no one's to read.
    m_bytes.clear();
    m_state = InstanceState::Idle;
    _outResult = RunResult{.status = RunStatus::Returned, .value = _run.value, .fault = {}};
    return false;
  }

  // An exported function has returned. What it returns is an outcome in the low half and a detail in the upper
  // (ADR-009). The outcome is passed on when its effect is *none* or *done*: a component says what became of the
  // call it served, as a component in the middle must to hand on a failure from below. An outcome whose effect is
  // unknown leaves a write to resolve, which nothing here can, and a number that is no outcome says nothing.
  const CallRecord& call = m_calls.back();
  const Member& callee = m_members[call.callee];
  const ComponentInterface& entry = callee.Definition().Interfaces()[call.calleeInterface];
  const std::uint32_t outcomeNumber = static_cast<std::uint32_t>(_run.value);
  const std::uint32_t detail = static_cast<std::uint32_t>(_run.value >> 32u);
  const Outcome outcome = static_cast<Outcome>(outcomeNumber);
  const bool isOutcome = outcomeNumber >= PCode::OUTCOME_FIRST && outcomeNumber <= PCode::OUTCOME_LAST;
  CallFault fault = isOutcome && PCode::EffectOf(outcome) != PCode::Effect::Unknown ? CallFault::None : CallFault::BadValue;
  m_bytes.clear();
  if (fault == CallFault::None && PCode::EffectOf(outcome) == PCode::Effect::Done)
  {
    // Results come with an effect of *done*, and with no other.
    fault = EncodeAnswer(entry.description, entry.description.operations[call.operation],
                         std::span<const std::uint64_t>(call.calleeSlots).subspan(1), callee.OwnMemory(), m_bytes);
  }
  if (fault != CallFault::None)
  {
    // What the function returned is not an answer: an outcome it may not give, a `bool` that is neither 0 nor 1, or
    // more elements than the room it was told. It has broken the interface, and across a fused link that stops the
    // instance, at the instruction that returned.
    m_bytes.clear();
    _outResult = StopAsFault(call.callee, FaultKind::BadAnswer, _run.functionNumber, _run.instructionIndex, 0);
    return false;
  }
  // An answer costs its bytes, whoever it is for.
  m_stepCount = SaturatingAdd(m_stepCount, m_bytes.size());
  if (call.hasCaller)
  {
    const std::uint32_t calleeIndex = call.callee;
    const CallFault delivery = DeliverAnswer(outcome, PassedDetail(detail), m_bytes);
    if (delivery == CallFault::None)
    {
      return true;
    }
    // The runtime wrote these bytes from the description the caller reads them by, so this is not reached. It
    // stops the instance all the same.
    _outResult = delivery == CallFault::OutsideMemory || delivery == CallFault::ReadOnlyMemory
                   ? StopAtCaller(delivery)
                   : StopAsFault(calleeIndex, FaultKind::BadAnswer, _run.functionNumber, _run.instructionIndex, 0);
    return false;
  }

  // The call came from outside: the answer stays in hand for whoever made it.
  m_calls.pop_back();
  m_state = InstanceState::Idle;
  _outResult = RunResult{.status = RunStatus::Returned, .value = PCode::MakeResultWord(outcome, PassedDetail(detail)), .fault = {}};
  return false;
}

AnswerStatus Instance::AnswerPending(Outcome _outcome, std::uint32_t _detail, std::span<const std::uint8_t> _answer) noexcept
{
  if (m_state != InstanceState::CallingOut)
  {
    return AnswerStatus::NoCallPending;
  }
  const std::uint32_t number = static_cast<std::uint32_t>(_outcome);
  if (number < PCode::OUTCOME_FIRST || number > PCode::OUTCOME_LAST)
  {
    return AnswerStatus::NotAnOutcome;
  }
  switch (PCode::EffectOf(_outcome))
  {
  case PCode::Effect::Done:
    break;
  case PCode::Effect::None:
    if (!_answer.empty())
    {
      return AnswerStatus::BadAnswer;
    }
    break;
  case PCode::Effect::Unknown:
    // After such an outcome a handle allows only what resolves it, which is a splittable link's to carry.
    return AnswerStatus::UnknownNotBuilt;
  }

  // The detail is passed as it is: a provided interface is the runtime's own side, and may give NeuronCore's own
  // details as well as its interface's (ADR-009).
  switch (DeliverAnswer(_outcome, _detail, _answer))
  {
  case CallFault::None:
    m_stepCount = SaturatingAdd(m_stepCount, _answer.size());
    m_state = InstanceState::InCall;
    return AnswerStatus::Delivered;
  case CallFault::OutsideMemory:
    // The addresses were checked when the call was made and nothing has changed them, so this is not reached. It
    // stops the instance all the same, and the next Run says so.
    static_cast<void>(StopAtCaller(CallFault::OutsideMemory));
    return AnswerStatus::Delivered;
  case CallFault::ReadOnlyMemory:
    static_cast<void>(StopAtCaller(CallFault::ReadOnlyMemory));
    return AnswerStatus::Delivered;
  case CallFault::BadValue:
  case CallFault::TooLarge:
  case CallFault::ResultTooLarge:
    break;
  }
  return AnswerStatus::BadAnswer;
}

CallFault Instance::DeliverAnswer(Outcome _outcome, std::uint32_t _detail, std::span<const std::uint8_t> _answer) noexcept
{
  const CallRecord& call = m_calls.back();
  Member& caller = m_members[call.caller];
  const ComponentInterface& entry = caller.Definition().Interfaces()[call.callerInterface];
  const PCode::OperationDescription& operation = entry.description.operations[call.operation];
  // The caller has not run since it made the call, so its slots are as the call left them.
  const std::span<std::uint64_t> slots = caller.Slots();

  // Results come with an effect of *done* and with no other: otherwise the caller's memory is as it was.
  const bool isDone = PCode::EffectOf(_outcome) == PCode::Effect::Done;
  if (isDone)
  {
    const std::span<const std::uint64_t> values =
      slots.subspan(call.resultSlot + std::size_t{2}, entry.operationSlotCounts[call.operation] - 1);
    const CallFault fault = DecodeAnswer(entry.description, operation, _answer, values, caller.OwnMemory());
    if (fault != CallFault::None)
    {
      return fault;
    }
  }

  // The handle's protocol goes by the effect.
  Handle& handle = m_handles[call.caller][call.handleNumber - std::size_t{1}];
  const PCode::ProtocolStep step = entry.description.ProtocolOf(operation)[handle.state];
  handle.state = isDone ? step.stateWhenDone : step.stateWhenNone;
  slots[call.resultSlot] = PCode::MakeResultWord(_outcome, _detail);
  m_current = call.caller;
  m_calls.pop_back();
  return CallFault::None;
}

RunResult Instance::StopAtCaller(CallFault _fault) noexcept
{
  const CallRecord& call = m_calls.back();
  const FaultKind kind = _fault == CallFault::OutsideMemory ? FaultKind::OutsideMemory : FaultKind::ReadOnlyMemory;
  return StopAsFault(call.caller, kind, call.callerFunction, call.callerInstruction, 0);
}

} // namespace Neuron::Runtime
