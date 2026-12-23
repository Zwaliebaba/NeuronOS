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

using PCode::CallAttempt;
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

// The place in the component's list of the interface that a handle among a call's values is of.
[[nodiscard]] std::uint32_t InterfaceOfHandle(const Component& _component, std::uint32_t _interfaceIndex,
                                              std::uint16_t _handleInterface) noexcept
{
  return _handleInterface == 0 ? _interfaceIndex : _component.Interfaces()[_interfaceIndex].namedInterfaces[_handleInterface - 1u];
}

// What an interface may not say of the handles it passes, whichever side of it the component is on.
[[nodiscard]] StartFault HandlesFault(const Component& _component, const ComponentInterface& _entry) noexcept
{
  const PCode::InterfaceDescription& description = _entry.description;
  for (const PCode::OperationDescription& operation : description.operations)
  {
    for (const PCode::ValueDescription& result : description.ResultsOf(operation))
    {
      if (std::ranges::any_of(description.RunsOf(result),
                              [](const PCode::ValueRun& _run) noexcept { return _run.handleMode == PCode::HandleMode::Lent; }))
      {
        return StartFault::LentResult;
      }
    }
  }
  if (description.linkKind == PCode::LinkKind::Splittable &&
      std::ranges::any_of(_entry.namedInterfaces, [&_component](std::uint32_t _named) noexcept
                          { return _component.Interfaces()[_named].description.linkKind == PCode::LinkKind::Fused; }))
  {
    return StartFault::FusedAcrossSplittable;
  }
  return StartFault::None;
}

// True for an outcome that a retry can only have met itself: it was not sent, or was turned away before the receiver
// looked for the intent. It says nothing of the attempt before it (Design/Failure.md, "Intents and safe retries").
[[nodiscard]] constexpr bool IsOnlyTheAttempt(Outcome _outcome, std::uint32_t _detail) noexcept
{
  switch (_outcome)
  {
  case Outcome::WaitingForApproval:
  case Outcome::Busy:
  case Outcome::Unreachable:
  case Outcome::UnsupportedVersion:
    return true;
  case Outcome::Rejected:
    // The receiver checks the caller's authority afresh before it looks for a stored answer.
    return _detail >= static_cast<std::uint32_t>(Detail::CapabilityInvalid) &&
           _detail <= static_cast<std::uint32_t>(Detail::CapabilityRevoked);
  default:
    return false;
  }
}

// True for the three answers a lookup has (ADR-116). Anything else either speaks of the attempt, or would leave the write
// open to a retry that *needs checking* has ruled out.
[[nodiscard]] constexpr bool AnswersALookUp(Outcome _outcome, std::uint32_t _detail) noexcept
{
  return PCode::EffectOf(_outcome) == PCode::Effect::Done || _outcome == Outcome::NeedsChecking ||
         (_outcome == Outcome::NotCommitted && _detail == static_cast<std::uint32_t>(Detail::NeverHappened));
}

// True unless the outcome promises that the request never left.
[[nodiscard]] constexpr bool MayHaveBeenSent(Outcome _outcome) noexcept
{
  return _outcome != Outcome::Unreachable && _outcome != Outcome::WaitingForApproval;
}

[[nodiscard]] constexpr std::uint64_t HandleBytes(std::size_t _handleCount) noexcept
{
  return HANDLE_VALUE_BYTES * _handleCount;
}

// Where a call's values begin, counted from the slot that receives the outcome: after the handle, and after the time to
// wait on a splittable interface.
[[nodiscard]] constexpr std::size_t ValueSlotOffset(bool _isSplittable) noexcept
{
  return _isSplittable ? 3 : 2;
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
      const StartFault handlesFault = HandlesFault(*part.component, entry);
      if (handlesFault != StartFault::None)
      {
        return std::unexpected(handlesFault);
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
      if (binding.target == ImportTarget::Component && entry.description.linkKind == PCode::LinkKind::Splittable)
      {
        return std::unexpected(StartFault::SplittableInside);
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
  instance.m_handles.reserve(_components.size());
  for (std::size_t index = 0; index < _components.size(); ++index)
  {
    const InstanceComponent& part = _components[index];
    instance.m_members.emplace_back(*part.component, part.memory);

    // One handle for each import, numbered from 1 in the order the imports stand, each in its protocol's first
    // state.
    const std::span<const ComponentInterface> interfaces = part.component->Interfaces();
    HandleTable& handles = instance.m_handles.emplace_back(_limits.receivedHandleCountMax);
    std::size_t importCount = 0;
    for (std::size_t place = 0; place < interfaces.size(); ++place)
    {
      if (interfaces[place].role == PCode::InterfaceRole::Imported)
      {
        ++instance.m_endpointCount;
        handles.Add(Handle{.endpoint = std::make_shared<Endpoint>(
                             Endpoint{.id = instance.m_endpointCount, .binding = part.imports[importCount], .unresolved = nullptr}),
                           .interfaceIndex = static_cast<std::uint32_t>(place),
                           .holding = HandleHolding::Own,
                           .isImport = true});
        ++importCount;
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

std::span<const PassedHandle> Instance::AnswerHandles() const noexcept
{
  return m_state == InstanceState::Idle ? std::span<const PassedHandle>(m_outgoingHandles) : std::span<const PassedHandle>();
}

std::uint64_t Instance::StoppedAnswer() const noexcept
{
  if (m_state != InstanceState::Ended && m_state != InstanceState::Faulted)
  {
    return 0;
  }
  const Detail detail = m_state == InstanceState::Faulted ? Detail::Faulted : Detail::None;
  return PCode::MakeResultWord(m_hasSentWrite ? Outcome::NeedsChecking : Outcome::NotCommitted, static_cast<std::uint32_t>(detail));
}

std::uint64_t Instance::PendingDeadline(std::uint64_t _nowNanoseconds) const noexcept
{
  if (m_state != InstanceState::CallingOut || !m_calls.back().isSplittable)
  {
    return m_deadlineNanoseconds;
  }
  return std::min(SaturatingAdd(_nowNanoseconds, m_calls.back().waitNanoseconds), m_deadlineNanoseconds);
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
                      .tag = call.tag,
                      .operation = call.operation,
                      .message = m_bytes,
                      .handles = m_outgoingHandles,
                      .waitNanoseconds = call.waitNanoseconds,
                      .entryNumber = call.entryNumber,
                      .callNumber = call.callNumber,
                      .attempt = call.attempt};
}

void Instance::BeginServing(std::uint64_t _deadlineNanoseconds) noexcept
{
  ++m_entryNumber;
  m_writeCount = 0;
  m_hasSentWrite = false;
  m_deadlineNanoseconds = _deadlineNanoseconds;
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
  m_outgoingHandles.clear();
  BeginServing(DEADLINE_NONE);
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
                           std::span<const std::uint8_t> _message, Detail& _outDetail, const CallTerms& _terms) noexcept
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
  const bool isSplittable = entry.description.linkKind == PCode::LinkKind::Splittable;
  if (isSplittable && _terms.deadlineNanoseconds == DEADLINE_NONE)
  {
    return EnterStatus::NoDeadline;
  }

  // The handles that came are held against what the operation passes before the values are, since their numbers are
  // among what is written.
  std::vector<ArrivingHandle> arriving;
  if (ListMessageHandles(entry.description, operation, _message, _terms.handles.size(), m_handleValues) != CallFault::None)
  {
    _outDetail = Detail::BadValue;
    return EnterStatus::Rejected;
  }
  _outDetail = TakeFromOutside(component, _interfaceIndex, _terms.handles, arriving);
  if (_outDetail == Detail::None && !m_handles[_componentIndex].HasRoomFor(arriving.size()))
  {
    _outDetail = Detail::TooLarge;
  }
  if (_outDetail != Detail::None)
  {
    return EnterStatus::Rejected;
  }
  const std::vector<std::uint64_t> numbers = NumbersFor(_componentIndex, arriving.size());

  // The exported function's first slot is the handle of whoever called, which is zero for now (ADR-009); the
  // values follow it.
  CallRecord call;
  call.isSplittable = isSplittable;
  call.operation = _operation;
  call.hasCallee = true;
  call.callee = _componentIndex;
  call.calleeInterface = _interfaceIndex;
  call.calleeSlots.resize(entry.operationSlotCounts[_operation]);
  std::uint64_t areaBytes = 0;
  const CallFault fault = DecodeMessage(entry.description, operation, _message, numbers, member.OwnMemory(),
                                        component.Header().callAreaBytes, std::span<std::uint64_t>(call.calleeSlots).subspan(1), areaBytes);
  if (fault != CallFault::None)
  {
    // Nothing was entered, so the answer in hand is still the last call's, and the count of steps is as it was.
    _outDetail = DetailOf(fault);
    return EnterStatus::Rejected;
  }
  // The call is made, and costs the bytes of its message, those of the numbers of its handles and those of the call
  // area that were written for it.
  BeginServing(_terms.deadlineNanoseconds);
  m_outgoingHandles.clear();
  m_stepCount = SaturatingAdd(m_stepCount, SaturatingAdd(_message.size() + HandleBytes(numbers.size()), areaBytes));
  for (std::size_t index = 0; index < numbers.size(); ++index)
  {
    call.passed.push_back(PassedNumbers{.callerNumber = 0, .calleeNumber = numbers[index], .mode = m_handleValues[index].mode});
  }
  Receive(_componentIndex, _interfaceIndex, arriving);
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

std::uint64_t Instance::RefusalBeforeValues(std::uint32_t _callerIndex, std::uint64_t _handleNumber, std::uint32_t _interfaceIndex,
                                            std::uint32_t _operationIndex, CallAttempt _attempt) noexcept
{
  // In this order. The handle's number is a pointer's worth of bits, and all of them count.
  HandleTable& handles = m_handles[_callerIndex];
  const Handle* const handle = handles.Find(_handleNumber);
  if (handle == nullptr)
  {
    return Refusal(handles.WasHanded(_handleNumber) ? Detail::Closed : Detail::NoSuchHandle);
  }
  const std::span<const ComponentInterface> interfaces = m_members[_callerIndex].Definition().Interfaces();
  const ComponentInterface& entry = interfaces[_interfaceIndex];
  if (!SameInterface(interfaces[handle->interfaceIndex].hash, entry.hash))
  {
    return Refusal(Detail::WrongInterface);
  }
  const Endpoint& endpoint = *handle->endpoint;
  if (endpoint.state == PCode::STATE_CLOSED)
  {
    return Refusal(Detail::Closed);
  }
  if (_attempt != CallAttempt::First)
  {
    if (endpoint.unresolved == nullptr)
    {
      return Refusal(Detail::NothingToRetry);
    }
    if (_attempt == CallAttempt::LookUp && endpoint.unresolved->isRetryAllowed)
    {
      // A retry gets the answer if there is one, and does the work if there is none. A lookup would do less.
      return Refusal(Detail::RetryAllowed);
    }
    if (_attempt == CallAttempt::Retry && !endpoint.unresolved->isRetryAllowed)
    {
      // *Needs checking* means that the write is never sent again by itself, so asking again changes nothing.
      return PCode::MakeResultWord(Outcome::NeedsChecking, endpoint.unresolved->detail);
    }
    return endpoint.unresolved->operation == _operationIndex ? 0 : Refusal(Detail::RetryDiffers);
  }
  if (endpoint.unresolved != nullptr || endpoint.heldBy != 0)
  {
    return Refusal(Detail::Unresolved);
  }
  const PCode::OperationDescription& operation = entry.description.operations[_operationIndex];
  return entry.description.ProtocolOf(operation)[endpoint.state].allowed ? 0 : Refusal(Detail::OutOfOrder);
}

bool Instance::RepeatsUnresolvedWrite(std::uint32_t _callerIndex, const Endpoint& _called) noexcept
{
  const UnresolvedWrite& write = *_called.unresolved;
  HandleTable& handles = m_handles[_callerIndex];
  return write.message == m_bytes && std::ranges::equal(m_handleValues, write.endpointIds,
                                                        [&handles](const HandleValue& _value, std::uint64_t _endpointId) noexcept
                                                        {
                                                          const Handle* const handle = handles.Find(_value.number);
                                                          return handle != nullptr && handle->endpoint->id == _endpointId;
                                                        });
}

Detail Instance::CheckPassedHandles(std::uint32_t _callerIndex, std::uint32_t _interfaceIndex, const Endpoint& _called,
                                    std::uint64_t _handleNumber, bool _isOfUnresolvedWrite) noexcept
{
  const Component& component = m_members[_callerIndex].Definition();
  const std::span<const ComponentInterface> interfaces = component.Interfaces();
  HandleTable& handles = m_handles[_callerIndex];
  std::vector<std::uint64_t> numbers;
  numbers.reserve(m_handleValues.size());
  for (const HandleValue& value : m_handleValues)
  {
    numbers.push_back(value.number);
  }
  std::ranges::sort(numbers);

  for (const HandleValue& value : m_handleValues)
  {
    const Handle* const handle = handles.Find(value.number);
    if (handle == nullptr)
    {
      return handles.WasHanded(value.number) ? Detail::Closed : Detail::NoSuchHandle;
    }
    const std::uint32_t expected = InterfaceOfHandle(component, _interfaceIndex, value.handleInterface);
    if (!SameInterface(interfaces[handle->interfaceIndex].hash, interfaces[expected].hash))
    {
      return Detail::WrongInterface;
    }
    const Endpoint& endpoint = *handle->endpoint;
    if (endpoint.state == PCode::STATE_CLOSED)
    {
      return Detail::Closed;
    }
    // What the write that is asked for again, or about, held, it may pass again.
    const bool isOfThisWrite = _isOfUnresolvedWrite && (endpoint.heldBy == _called.id || endpoint.id == _called.id);
    if (!isOfThisWrite && (endpoint.unresolved != nullptr || endpoint.heldBy != 0))
    {
      return Detail::Unresolved;
    }
    // Only what is the component's own is its to give, once, and not the handle it is making the call on.
    if (value.mode == PCode::HandleMode::Given && (handle->holding != HandleHolding::Own || value.number == _handleNumber ||
                                                   std::ranges::equal_range(numbers, value.number).size() != 1))
    {
      return Detail::BadValue;
    }
  }
  return Detail::None;
}

Detail Instance::TakeFromOutside(const Component& _component, std::uint32_t _interfaceIndex, std::span<const PassedHandle> _handles,
                                 std::vector<ArrivingHandle>& _outArriving) noexcept
{
  _outArriving.reserve(_handles.size());
  for (std::size_t index = 0; index < _handles.size(); ++index)
  {
    const PassedHandle& passed = _handles[index];
    const HandleValue& value = m_handleValues[index];
    const ComponentInterface& expected = _component.Interfaces()[InterfaceOfHandle(_component, _interfaceIndex, value.handleInterface)];
    const ImportBinding& binding = passed.binding;
    const Crypto::Hash256* offered = nullptr;
    if (binding.target == ImportTarget::Provided && binding.index < m_provided.size() && binding.interfaceIndex == 0)
    {
      offered = &m_provided[binding.index].hash;
    }
    else if (binding.target == ImportTarget::Component && binding.index < m_members.size())
    {
      // As at the start: only across a fused link does a handle lead to a component of this instance.
      const std::span<const ComponentInterface> theirs = m_members[binding.index].Definition().Interfaces();
      if (binding.interfaceIndex < theirs.size() && theirs[binding.interfaceIndex].role == PCode::InterfaceRole::Exported &&
          theirs[binding.interfaceIndex].description.linkKind == PCode::LinkKind::Fused)
      {
        offered = &theirs[binding.interfaceIndex].hash;
      }
    }
    if (offered == nullptr)
    {
      return Detail::NoSuchHandle;
    }
    if (!SameInterface(*offered, expected.hash))
    {
      return Detail::WrongInterface;
    }
    if (passed.state >= expected.description.stateCount)
    {
      return Detail::Closed;
    }
    ++m_endpointCount;
    _outArriving.push_back(ArrivingHandle{
      .endpoint =
        std::make_shared<Endpoint>(Endpoint{.id = m_endpointCount, .binding = binding, .state = passed.state, .unresolved = nullptr}),
      .handleInterface = value.handleInterface,
      .holding = value.mode == PCode::HandleMode::Given ? HandleHolding::Pending : HandleHolding::Lent});
  }
  return Detail::None;
}

bool Instance::TakeResults(const CallRecord& _call, std::vector<ArrivingHandle>& _outArriving) noexcept
{
  const Component& component = m_members[_call.callee].Definition();
  const std::span<const ComponentInterface> interfaces = component.Interfaces();
  HandleTable& handles = m_handles[_call.callee];
  std::vector<std::uint64_t> numbers;
  numbers.reserve(m_handleValues.size());
  _outArriving.reserve(m_handleValues.size());
  for (const HandleValue& value : m_handleValues)
  {
    const Handle* const handle = handles.Find(value.number);
    // What was given with this call is the component's own by the time its answer counts.
    if (handle == nullptr || handle->holding == HandleHolding::Lent ||
        !SameInterface(interfaces[handle->interfaceIndex].hash,
                       interfaces[InterfaceOfHandle(component, _call.calleeInterface, value.handleInterface)].hash))
    {
      return false;
    }
    const Endpoint& endpoint = *handle->endpoint;
    if (endpoint.state == PCode::STATE_CLOSED || endpoint.unresolved != nullptr || endpoint.heldBy != 0)
    {
      return false;
    }
    numbers.push_back(value.number);
    _outArriving.push_back(
      ArrivingHandle{.endpoint = handle->endpoint, .handleInterface = value.handleInterface, .holding = HandleHolding::Own});
  }
  // A handle is given once.
  std::ranges::sort(numbers);
  return std::ranges::adjacent_find(numbers) == numbers.end();
}

std::vector<std::uint64_t> Instance::NumbersFor(std::uint32_t _componentIndex, std::size_t _count) const noexcept
{
  std::vector<std::uint64_t> numbers(_count);
  std::uint64_t next = m_handles[_componentIndex].NextNumber();
  for (std::uint64_t& number : numbers)
  {
    number = next;
    ++next;
  }
  return numbers;
}

void Instance::Receive(std::uint32_t _componentIndex, std::uint32_t _interfaceIndex, std::span<ArrivingHandle> _arriving) noexcept
{
  const Component& component = m_members[_componentIndex].Definition();
  for (ArrivingHandle& arriving : _arriving)
  {
    m_handles[_componentIndex].Add(Handle{.endpoint = std::move(arriving.endpoint),
                                          .interfaceIndex = InterfaceOfHandle(component, _interfaceIndex, arriving.handleInterface),
                                          .holding = arriving.holding,
                                          .isImport = false});
  }
}

void Instance::MoveHandle(std::uint32_t _componentIndex, std::uint64_t _number, std::uint8_t _state) noexcept
{
  const Handle* const handle = m_handles[_componentIndex].Find(_number);
  if (handle == nullptr)
  {
    return;
  }
  handle->endpoint->state = _state;
  if (_state == PCode::STATE_CLOSED && !handle->isImport)
  {
    m_handles[_componentIndex].Remove(_number);
  }
}

void Instance::SettleCallee(const CallRecord& _call, bool _isDone) noexcept
{
  HandleTable& handles = m_handles[_call.callee];
  for (const PassedNumbers& passed : _call.passed)
  {
    Handle* const handle = handles.Find(passed.calleeNumber);
    if (handle == nullptr)
    {
      continue; // closed meanwhile
    }
    if (passed.mode == PCode::HandleMode::Given && _isDone)
    {
      handle->holding = HandleHolding::Own;
      continue;
    }
    // The component can name it no longer, so a write of its own that held it does so no more.
    handle->endpoint->heldBy = 0;
    handles.Remove(passed.calleeNumber);
  }
}

void Instance::KeepUnresolved(const CallRecord& _call, Endpoint& _called, Outcome _outcome, std::uint32_t _detail) noexcept
{
  HandleTable& handles = m_handles[_call.caller];
  if (_called.unresolved == nullptr)
  {
    _called.unresolved = std::make_unique<UnresolvedWrite>(UnresolvedWrite{.operation = _call.operation,
                                                                           .message = std::move(m_bytes),
                                                                           .endpointIds = {},
                                                                           .entryNumber = _call.entryNumber,
                                                                           .callNumber = _call.callNumber});
    for (const PassedNumbers& passed : _call.passed)
    {
      _called.unresolved->endpointIds.push_back(handles.Find(passed.callerNumber)->endpoint->id);
    }
  }
  _called.unresolved->isRetryAllowed = _outcome != Outcome::NeedsChecking;
  _called.unresolved->detail = _detail;
  for (const PassedNumbers& passed : _call.passed)
  {
    handles.Find(passed.callerNumber)->endpoint->heldBy = _called.id;
  }
}

void Instance::SettleCaller(const CallRecord& _call, Outcome _outcome, std::uint32_t _detail) noexcept
{
  // The caller has not run since it made the call, so every handle it passed is still in its table.
  HandleTable& handles = m_handles[_call.caller];
  const std::shared_ptr<Endpoint> called = handles.Find(_call.handleNumber)->endpoint;
  const PCode::Effect effect = PCode::EffectOf(_outcome);
  if (effect == PCode::Effect::Unknown && _call.isWrite)
  {
    KeepUnresolved(_call, *called, _outcome, _detail);
    return;
  }

  called->unresolved.reset();
  for (const PassedNumbers& passed : _call.passed)
  {
    const Handle* const handle = handles.Find(passed.callerNumber);
    if (handle == nullptr)
    {
      continue; // passed twice, and closed
    }
    if (handle->endpoint->heldBy == called->id)
    {
      handle->endpoint->heldBy = 0;
    }
    const bool isGone = passed.mode == PCode::HandleMode::Given && effect == PCode::Effect::Done;
    if (isGone || (handle->endpoint->state == PCode::STATE_CLOSED && !handle->isImport))
    {
      handles.Remove(passed.callerNumber);
    }
  }
  // A read has no effect to be unknown, so one that was not answered leaves the handle as one that did nothing.
  MoveHandle(_call.caller, _call.handleNumber, effect == PCode::Effect::Done ? _call.step.stateWhenDone : _call.step.stateWhenNone);
}

bool Instance::BeginCall(const MemberRun& _run, RunResult& _outResult) noexcept
{
  const std::uint32_t callerIndex = m_current;
  Member& caller = m_members[callerIndex];
  // The verifier checked that the instruction names an interface of the list that is not exported, an operation of
  // it, and slots that are all in the frame: the outcome's, the handle's, the time to wait on a splittable interface,
  // and one for each value.
  const std::uint32_t interfaceIndex = _run.target >> 16u;
  const std::uint32_t operationIndex = _run.target & 0xFFFFu;
  const ComponentInterface& entry = caller.Definition().Interfaces()[interfaceIndex];
  const PCode::OperationDescription& operation = entry.description.operations[operationIndex];
  const bool isSplittable = entry.description.linkKind == PCode::LinkKind::Splittable;
  const std::span<std::uint64_t> slots = caller.Slots();
  std::uint64_t& outcomeSlot = slots[_run.resultSlot];

  // What the runtime refuses before the call reaches anything.
  const std::uint64_t handleNumber = slots[_run.resultSlot + std::size_t{1}];
  const std::uint64_t refusal = RefusalBeforeValues(callerIndex, handleNumber, interfaceIndex, operationIndex, _run.attempt);
  if (refusal != 0)
  {
    outcomeSlot = refusal;
    return true;
  }
  // The endpoint is held here: the handle may leave the table when the call is refused below.
  const std::shared_ptr<Endpoint> called = m_handles[callerIndex].Find(handleNumber)->endpoint;

  // From here the call is one the protocol allows. A refusal below is a call with no effect, and the handle goes
  // to the state its protocol names for that. A retry or a lookup that is refused leaves the handle as it was, since
  // the write it asked for is as unknown as before.
  const bool isOfUnresolvedWrite = _run.attempt != CallAttempt::First;
  const std::size_t firstValueSlot = ValueSlotOffset(isSplittable);
  const std::span<const std::uint64_t> values =
    slots.subspan(_run.resultSlot + firstValueSlot, entry.operationSlotCounts[operationIndex] - 1);

  CallRecord call;
  call.hasCaller = true;
  call.caller = callerIndex;
  call.callerFunction = _run.functionNumber;
  call.callerInstruction = _run.instructionIndex;
  call.resultSlot = _run.resultSlot;
  call.handleNumber = handleNumber;
  call.step = entry.description.ProtocolOf(operation)[called->state];
  call.callerInterface = interfaceIndex;
  call.operation = operationIndex;
  call.callee = called->binding.index;
  call.tag = called->binding.tag;
  call.isSplittable = isSplittable;
  call.isWrite = operation.kind == PCode::OperationKind::Write;
  call.attempt = _run.attempt;
  call.waitNanoseconds = isSplittable ? slots[_run.resultSlot + std::size_t{2}] : 0;
  call.hasCallee = called->binding.target == ImportTarget::Component;

  // A component handles one call at a time. One that is in a call is running or waiting, this one included, and across
  // a fused link nothing would ever change that.
  if (call.hasCallee && m_members[call.callee].IsInCall())
  {
    _outResult = StopAsFault(callerIndex, FaultKind::CallBack, _run.functionNumber, _run.instructionIndex, 0);
    return false;
  }
  // A message larger than this can't fit the call area whatever it holds, so nothing is allocated for it.
  const std::uint64_t messageBytesMax = call.hasCallee ? SaturatingAdd(m_members[call.callee].Definition().Header().callAreaBytes,
                                                                       MESSAGE_BYTES_BESIDE_THE_AREA * operation.parameterCount)
                                                       : m_provided[call.callee].messageBytesMax;
  const CallFault fault = EncodeMessage(entry.description, operation, values, caller.OwnMemory(), messageBytesMax, m_bytes, m_handleValues);
  // What the runtime wrote for the call is counted whether or not the call goes on: the bytes of the message, the
  // numbers of the handles, and those of the other side's call area. A call refused before a byte was copied adds
  // nothing.
  m_stepCount = SaturatingAdd(m_stepCount, m_bytes.size() + HandleBytes(m_handleValues.size()));
  Detail detail = Detail::None;
  switch (fault)
  {
  case CallFault::None:
    if (isOfUnresolvedWrite && !RepeatsUnresolvedWrite(callerIndex, *called))
    {
      detail = Detail::RetryDiffers;
      break;
    }
    detail = CheckPassedHandles(callerIndex, interfaceIndex, *called, handleNumber, isOfUnresolvedWrite);
    if (detail == Detail::None && !m_handles[callerIndex].HasRoomFor(ResultHandleCountMax(entry.description, operation, values)))
    {
      // As with the addresses of the results: room for what comes back is asked for before the other side runs.
      detail = Detail::TooLarge;
    }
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
    // The write that is unresolved was none of these, so one that is asked about or for again is another call.
    detail = isOfUnresolvedWrite ? Detail::RetryDiffers : DetailOf(fault);
    break;
  }
  for (const HandleValue& value : m_handleValues)
  {
    call.passed.push_back(PassedNumbers{.callerNumber = value.number, .calleeNumber = 0, .mode = value.mode});
  }
  std::uint32_t functionNumber = 0;
  if (detail == Detail::None && call.hasCallee)
  {
    detail = PassToCallee(call, functionNumber);
  }
  if (detail != Detail::None)
  {
    m_bytes.clear();
    if (!isOfUnresolvedWrite)
    {
      MoveHandle(callerIndex, handleNumber, call.step.stateWhenNone);
    }
    outcomeSlot = Refusal(detail);
    return true;
  }

  if (!call.hasCallee)
  {
    CallOut(std::move(call), *called);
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

Detail Instance::PassToCallee(CallRecord& _call, std::uint32_t& _outFunctionNumber) noexcept
{
  HandleTable& handles = m_handles[_call.caller];
  std::vector<ArrivingHandle> arriving;
  arriving.reserve(m_handleValues.size());
  for (const HandleValue& value : m_handleValues)
  {
    // The far side gets a number of its own for the same endpoint, so what it does through it is seen here.
    arriving.push_back(ArrivingHandle{.endpoint = handles.Find(value.number)->endpoint,
                                      .handleInterface = value.handleInterface,
                                      .holding = value.mode == PCode::HandleMode::Given ? HandleHolding::Pending : HandleHolding::Lent});
  }
  if (!m_handles[_call.callee].HasRoomFor(arriving.size()))
  {
    return Detail::TooLarge;
  }

  const Member& callee = m_members[_call.callee];
  const Component& theirs = callee.Definition();
  const std::vector<std::uint64_t> numbers = NumbersFor(_call.callee, arriving.size());
  _call.calleeInterface = handles.Find(_call.handleNumber)->endpoint->binding.interfaceIndex;
  const ComponentInterface& entry = theirs.Interfaces()[_call.calleeInterface];
  _call.calleeSlots.resize(entry.operationSlotCounts[_call.operation]);
  std::uint64_t areaBytes = 0;
  const CallFault fault =
    DecodeMessage(entry.description, entry.description.operations[_call.operation], m_bytes, numbers, callee.OwnMemory(),
                  theirs.Header().callAreaBytes, std::span<std::uint64_t>(_call.calleeSlots).subspan(1), areaBytes);
  m_stepCount = SaturatingAdd(m_stepCount, areaBytes);
  if (fault != CallFault::None)
  {
    return DetailOf(fault);
  }
  for (std::size_t index = 0; index < numbers.size(); ++index)
  {
    _call.passed[index].calleeNumber = numbers[index];
  }
  Receive(_call.callee, _call.calleeInterface, arriving);
  _outFunctionNumber = theirs.ExportedFunction(entry.firstExport + _call.operation);
  return Detail::None;
}

void Instance::CallOut(CallRecord _call, const Endpoint& _called) noexcept
{
  m_outgoingHandles.clear();
  for (const PassedNumbers& passed : _call.passed)
  {
    const Endpoint& endpoint = *m_handles[_call.caller].Find(passed.callerNumber)->endpoint;
    m_outgoingHandles.push_back(PassedHandle{.binding = endpoint.binding, .state = endpoint.state});
  }
  if (_call.attempt != CallAttempt::First)
  {
    // It is the call it repeats or asks about, and not a new one, so the calls after it are numbered as they would have been.
    _call.entryNumber = _called.unresolved->entryNumber;
    _call.callNumber = _called.unresolved->callNumber;
  }
  else if (_call.isSplittable)
  {
    _call.entryNumber = m_entryNumber;
    _call.callNumber = m_writeCount;
    // How often a component reads or waits may differ when the same call is served again. Its writes must not get other
    // numbers by that (ADR-116).
    m_writeCount += _call.isWrite ? 1 : 0;
  }
  m_calls.push_back(std::move(_call));
  m_state = InstanceState::CallingOut;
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
    m_outgoingHandles.clear();
    m_state = InstanceState::Idle;
    _outResult = RunResult{.status = RunStatus::Returned, .value = _run.value, .fault = {}};
    return false;
  }

  // An exported function has returned. What it returns is an outcome in the low half and a detail in the upper
  // (ADR-009). The outcome is passed on: a component says what became of the call it served, as a component in the
  // middle must to hand on a failure from below. Across a fused link that is so when its effect is *none* or *done*:
  // one whose effect is unknown leaves a write to resolve, which only a splittable link has a retry for. A number that
  // is no outcome says nothing.
  const CallRecord& call = m_calls.back();
  const std::uint32_t calleeIndex = call.callee;
  const Member& callee = m_members[calleeIndex];
  const ComponentInterface& entry = callee.Definition().Interfaces()[call.calleeInterface];
  const std::uint32_t outcomeNumber = static_cast<std::uint32_t>(_run.value);
  std::uint32_t detail = PassedDetail(static_cast<std::uint32_t>(_run.value >> 32u));
  Outcome outcome = static_cast<Outcome>(outcomeNumber);
  const bool isOutcome = outcomeNumber >= PCode::OUTCOME_FIRST && outcomeNumber <= PCode::OUTCOME_LAST;
  const bool isTaken = isOutcome && (call.isSplittable || PCode::EffectOf(outcome) != PCode::Effect::Unknown);
  CallFault fault = isTaken ? CallFault::None : CallFault::BadValue;
  std::vector<ArrivingHandle> arriving;
  m_bytes.clear();
  m_handleValues.clear();
  if (fault == CallFault::None && PCode::EffectOf(outcome) == PCode::Effect::Done)
  {
    // Results come with an effect of *done*, and with no other.
    fault = EncodeAnswer(entry.description, entry.description.operations[call.operation],
                         std::span<const std::uint64_t>(call.calleeSlots).subspan(1), callee.OwnMemory(), m_bytes, m_handleValues);
    if (fault == CallFault::None && !TakeResults(call, arriving))
    {
      fault = CallFault::BadValue;
    }
  }
  if (fault != CallFault::None)
  {
    // What the function returned is not an answer: an outcome it may not give, a `bool` that is neither 0 nor 1, a
    // handle that is not its to give, or more elements than the room it was told. It has broken the interface.
    m_bytes.clear();
    m_handleValues.clear();
    arriving.clear();
    if (!call.isSplittable)
    {
      // Across a fused link that stops the instance, at the instruction that returned.
      _outResult = StopAsFault(calleeIndex, FaultKind::BadAnswer, _run.functionNumber, _run.instructionIndex, 0);
      return false;
    }
    // Across a splittable link the caller is told, and by an outcome that is true: *rejected* promises that nothing
    // happened, which is so only when the call sent no write of its own (ADR-046).
    outcome = m_hasSentWrite ? Outcome::NeedsChecking : Outcome::Rejected;
    detail = static_cast<std::uint32_t>(DetailOf(fault));
  }
  // An answer costs its bytes and the numbers of its handles, whoever it is for.
  m_stepCount = SaturatingAdd(m_stepCount, m_bytes.size() + HandleBytes(m_handleValues.size()));
  SettleCallee(call, PCode::EffectOf(outcome) == PCode::Effect::Done);
  for (const HandleValue& value : m_handleValues)
  {
    m_handles[calleeIndex].Remove(value.number);
  }
  if (call.hasCaller)
  {
    const CallFault delivery = DeliverAnswer(outcome, detail, m_bytes, arriving);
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
  m_outgoingHandles.clear();
  for (const ArrivingHandle& given : arriving)
  {
    m_outgoingHandles.push_back(PassedHandle{.binding = given.endpoint->binding, .state = given.endpoint->state});
  }
  m_calls.pop_back();
  m_state = InstanceState::Idle;
  _outResult = RunResult{.status = RunStatus::Returned, .value = PCode::MakeResultWord(outcome, detail), .fault = {}};
  return false;
}

AnswerStatus Instance::AnswerPending(Outcome _outcome, std::uint32_t _detail, std::span<const std::uint8_t> _answer,
                                     std::span<const PassedHandle> _handles) noexcept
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
  const CallRecord& call = m_calls.back();
  const PCode::Effect effect = PCode::EffectOf(_outcome);
  if (effect == PCode::Effect::Unknown && !call.isSplittable)
  {
    // After such an outcome a handle allows only what resolves it, and a fused link has nothing that does.
    return AnswerStatus::UnknownOnFused;
  }
  if ((call.attempt == CallAttempt::Retry && IsOnlyTheAttempt(_outcome, _detail)) ||
      (call.attempt == CallAttempt::LookUp && !AnswersALookUp(_outcome, _detail)))
  {
    return AnswerStatus::OnlyTheAttempt;
  }
  if (effect != PCode::Effect::Done && !(_answer.empty() && _handles.empty()))
  {
    return AnswerStatus::BadAnswer;
  }
  std::vector<ArrivingHandle> arriving;
  if (effect == PCode::Effect::Done)
  {
    const Component& component = m_members[call.caller].Definition();
    const ComponentInterface& entry = component.Interfaces()[call.callerInterface];
    if (ListAnswerHandles(entry.description, entry.description.operations[call.operation], _answer, _handles.size(), m_handleValues) !=
          CallFault::None ||
        TakeFromOutside(component, call.callerInterface, _handles, arriving) != Detail::None)
    {
      return AnswerStatus::BadAnswer;
    }
    for (ArrivingHandle& handle : arriving)
    {
      handle.holding = HandleHolding::Own;
    }
  }
  // A lookup asks for no write. The one it asks about was counted when it was sent.
  const bool isSentWrite = call.isSplittable && call.isWrite && call.attempt != CallAttempt::LookUp && MayHaveBeenSent(_outcome);

  // The detail is passed as it is: a provided interface is the runtime's own side, and may give NeuronCore's own
  // details as well as its interface's (ADR-009).
  switch (DeliverAnswer(_outcome, _detail, _answer, arriving))
  {
  case CallFault::None:
    m_stepCount = SaturatingAdd(m_stepCount, _answer.size() + HandleBytes(_handles.size()));
    m_hasSentWrite = m_hasSentWrite || isSentWrite;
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

CallFault Instance::DeliverAnswer(Outcome _outcome, std::uint32_t _detail, std::span<const std::uint8_t> _answer,
                                  std::span<ArrivingHandle> _arriving) noexcept
{
  const CallRecord& call = m_calls.back();
  Member& caller = m_members[call.caller];
  const ComponentInterface& entry = caller.Definition().Interfaces()[call.callerInterface];
  const PCode::OperationDescription& operation = entry.description.operations[call.operation];
  // The caller has not run since it made the call, so its slots are as the call left them.
  const std::span<std::uint64_t> slots = caller.Slots();

  // Results come with an effect of *done* and with no other: otherwise the caller's memory is as it was.
  if (PCode::EffectOf(_outcome) == PCode::Effect::Done)
  {
    const std::span<const std::uint64_t> values =
      slots.subspan(call.resultSlot + ValueSlotOffset(call.isSplittable), entry.operationSlotCounts[call.operation] - 1);
    const CallFault fault =
      DecodeAnswer(entry.description, operation, _answer, NumbersFor(call.caller, _arriving.size()), values, caller.OwnMemory());
    if (fault != CallFault::None)
    {
      return fault;
    }
  }

  SettleCaller(call, _outcome, _detail);
  Receive(call.caller, call.callerInterface, _arriving);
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
