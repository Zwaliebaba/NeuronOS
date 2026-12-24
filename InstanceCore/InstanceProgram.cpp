// InstanceCore/InstanceProgram.cpp
#include "pch.h"
#include "InstanceCore/InstanceProgram.h"

#include "PCode/CallAttempt.h"
#include "PCode/Fault.h"
#include "PCode/Outcome.h"
#include "Runtime/ComponentShape.h"

#include <limits>
#include <span>
#include <utility>
#include <variant>

namespace Neuron::InstanceCore
{

namespace
{

/// The call in hand, and one more, which is refused as busy. Its answers are the two records at their largest.
constexpr Ipc::Window WINDOW{.callCountMax = 2,
                             .callBytesMax = 2 * std::uint64_t{Encoding::SERVICE_RECORD_BYTES_MAX},
                             .answerBytesMax = 2 * std::uint64_t{Encoding::SERVICE_RECORD_BYTES_MAX}};

[[nodiscard]] Runtime::PassedHandle FromRuntime(const Encoding::InstanceHandle& _handle) noexcept
{
  return Runtime::PassedHandle{
    .binding = {.target = Runtime::ImportTarget::Provided, .index = _handle.providedIndex, .interfaceIndex = 0, .tag = _handle.handle},
    .state = _handle.state};
}

[[nodiscard]] std::vector<Runtime::PassedHandle> FromRuntime(const std::vector<Encoding::InstanceHandle>& _handles) noexcept
{
  std::vector<Runtime::PassedHandle> handles;
  handles.reserve(_handles.size());
  for (const Encoding::InstanceHandle& handle : _handles)
  {
    handles.push_back(FromRuntime(handle));
  }
  return handles;
}

/// The runtime's numbers for handles on their way out. None when one of them leads to a component of this instance,
/// which the runtime has no number for (ADR-058).
[[nodiscard]] std::optional<std::vector<std::uint64_t>> NumbersOf(std::span<const Runtime::PassedHandle> _handles) noexcept
{
  std::vector<std::uint64_t> numbers;
  numbers.reserve(_handles.size());
  for (const Runtime::PassedHandle& handle : _handles)
  {
    if (handle.binding.target != Runtime::ImportTarget::Provided)
    {
      return std::nullopt;
    }
    numbers.push_back(handle.binding.tag);
  }
  return numbers;
}

/// What an attempt that was turned away or got no answer tells the component. Of a retry or a lookup, an outcome that
/// promises that nothing happened would speak of the write, which this says nothing about (ADR-046, ADR-116).
[[nodiscard]] PCode::Outcome OutcomeOfAttempt(PCode::CallAttempt _attempt, PCode::Outcome _ofAFirst) noexcept
{
  switch (_attempt)
  {
  case PCode::CallAttempt::First:
    return _ofAFirst;
  case PCode::CallAttempt::Retry:
    return PCode::Outcome::TimedOut;
  case PCode::CallAttempt::LookUp:
    break;
  }
  return PCode::Outcome::NeedsChecking;
}

/// A result that can't be told to the runtime stops the call as a fault, so that nothing false is said about it.
[[nodiscard]] Encoding::InstanceFaulted Unsayable(std::uint32_t _memberIndex) noexcept
{
  return Encoding::InstanceFaulted{.kind = static_cast<std::uint32_t>(PCode::FaultKind::BadAnswer), .memberIndex = _memberIndex};
}

} // namespace

InstanceProgram::InstanceProgram(Platform::Port& _port) noexcept
  : m_port(_port)
{
}

Platform::NextTurn InstanceProgram::Start() noexcept
{
  const std::span<const Platform::ChannelId> channels = m_port.StartupChannels();
  if (channels.size() != 1)
  {
    return {.exitStatus = static_cast<std::uint32_t>(InstanceExit::NoChannel)};
  }
  m_link = std::make_unique<Ipc::ChannelLink>(m_port, channels.front(), WINDOW);
  m_link->SendWaiting();
  return Next();
}

Platform::NextTurn InstanceProgram::OnEvent(const Platform::Event& _event) noexcept
{
  if (std::holds_alternative<Platform::StopAsked>(_event))
  {
    return {.exitStatus = static_cast<std::uint32_t>(InstanceExit::Closed)};
  }
  static_cast<void>(m_link->Handle(_event));
  while (!m_exit)
  {
    auto event = m_link->Calls().NextEvent();
    if (!event)
    {
      break;
    }
    Take(*event);
  }
  if (!m_exit && m_isCallWaiting)
  {
    SendCallOut();
  }
  if (!m_exit && m_isRunnable)
  {
    RunSlice();
  }
  m_link->SendWaiting();
  return Next();
}

Platform::NextTurn InstanceProgram::Next() noexcept
{
  if (m_exit)
  {
    return {.exitStatus = static_cast<std::uint32_t>(*m_exit)};
  }
  // With more to run, the deadline is one that has passed: what waits on the channel comes first, and then TimedOut.
  return {.deadlineNanoseconds = m_isRunnable ? m_port.MonotonicNanoseconds() : m_link->Calls().NextDeadlineNanoseconds()};
}

void InstanceProgram::Take(Ipc::CallEvent& _event) noexcept
{
  if (const auto* call = std::get_if<Ipc::CallArrived>(&_event))
  {
    TakeCall(*call);
  }
  else if (const auto* answer = std::get_if<Ipc::AnswerArrived>(&_event))
  {
    TakeAnswer(*answer);
  }
  else if (const auto* ended = std::get_if<Ipc::CallEnded>(&_event))
  {
    TakeCallEnd(*ended);
  }
  else if (const auto* closed = std::get_if<Ipc::ConnectionClosed>(&_event))
  {
    switch (closed->reason)
    {
    case Ipc::CloseReason::OtherEndGone:
      m_exit = InstanceExit::Closed;
      break;
    case Ipc::CloseReason::ChannelFailed:
      m_exit = InstanceExit::ChannelFailed;
      break;
    case Ipc::CloseReason::ClosedHere:
    case Ipc::CloseReason::BrokenByOtherEnd:
      m_exit = InstanceExit::BrokenRuntime;
      break;
    }
  }
  // CancelAsked: the runtime ends the process if it wants the work stopped, and otherwise the call is answered with what
  // became of it. RoomAgain: the pending call is tried again after the events.
}

void InstanceProgram::TakeCall(const Ipc::CallArrived& _call) noexcept
{
  Ipc::Connection& calls = m_link->Calls();
  if (m_served || (_call.deadlineNanoseconds != Ipc::NO_DEADLINE && _call.deadlineNanoseconds <= m_port.MonotonicNanoseconds()))
  {
    // Busy, or too late to start (AGENTS.md R22).
    if (!calls.Refuse(_call.call))
    {
      Break(); // a call that has just arrived can be refused unless the connection is closed
    }
    return;
  }
  const auto request = Encoding::ReadRuntimeToInstance(_call.record);
  if (!request)
  {
    Break();
    return;
  }
  m_served = _call.call;
  if (const auto* start = std::get_if<Encoding::StartInstance>(&*request))
  {
    StartMembers(*start);
  }
  else if (const auto* entry = std::get_if<Encoding::EnterInstance>(&*request))
  {
    Enter(_call, *entry);
  }
}

void InstanceProgram::StartMembers(const Encoding::StartInstance& _start) noexcept
{
  if (m_wasStarted)
  {
    Refuse(Encoding::ServiceDetail::None);
    return;
  }
  m_wasStarted = true;

  // The runtime took none of them apart: it went by what the app's manifest says (ADR-142). So each is verified here
  // (AGENTS.md R27) and held against that, and all of them before any memory is taken.
  std::uint64_t memoryBytes = 0;
  m_components.reserve(_start.members.size());
  for (const Encoding::InstanceMember& member : _start.members)
  {
    auto component = Runtime::Component::Verify(member.component);
    if (!component || component->Header().memoryBytes > _start.memoryBytesMax - memoryBytes)
    {
      Refuse(Encoding::ServiceDetail::None);
      return;
    }
    if (Runtime::ShapeOf(*component) != member.shape)
    {
      Refuse(Encoding::ServiceDetail::ShapeDiffers);
      return;
    }
    memoryBytes += component->Header().memoryBytes;
    m_components.push_back(std::move(*component));
  }

  std::vector<Runtime::ProvidedInterface> provided;
  provided.reserve(_start.provided.size());
  for (const Encoding::InstanceProvision& provision : _start.provided)
  {
    provided.push_back({.hash = provision.interfaceHash, .messageBytesMax = provision.messageBytesMax});
  }

  std::vector<std::vector<Runtime::ImportBinding>> imports(_start.members.size());
  std::vector<Runtime::InstanceComponent> parts(_start.members.size());
  for (std::size_t index = 0; index < parts.size(); ++index)
  {
    for (const Encoding::InstanceImport& entry : _start.members[index].imports)
    {
      if (const auto* member = std::get_if<Encoding::MemberImport>(&entry))
      {
        imports[index].push_back(
          {.target = Runtime::ImportTarget::Component, .index = member->memberIndex, .interfaceIndex = member->interfaceIndex});
      }
      else if (const auto* outside = std::get_if<Encoding::ProvidedImport>(&entry))
      {
        imports[index].push_back(
          {.target = Runtime::ImportTarget::Provided, .index = outside->providedIndex, .interfaceIndex = 0, .tag = outside->handle});
      }
    }
    // The port's region is zero, and is this component's own for as long as the process lives (AGENTS.md R16).
    std::span<std::uint8_t> memory;
    const std::uint64_t sizeBytes = m_components[index].Header().memoryBytes;
    if (sizeBytes != 0)
    {
      const auto region = m_port.ReserveRegion(sizeBytes);
      if (!region)
      {
        Refuse(Encoding::ServiceDetail::None);
        return;
      }
      memory = m_port.RegionBytes(*region);
    }
    parts[index] = {.component = &m_components[index], .memory = memory, .imports = imports[index]};
  }

  auto instance = Runtime::Instance::Start(
    parts, provided, {.frameSlotCountMax = _start.frameSlotCountMax, .receivedHandleCountMax = _start.receivedHandleCountMax});
  if (!instance)
  {
    Refuse(Encoding::ServiceDetail::None);
    return;
  }
  m_instance = std::make_unique<Runtime::Instance>(std::move(*instance));
  AnswerServed({.results = Encoding::InstanceStarted{}});
}

void InstanceProgram::Enter(const Ipc::CallArrived& _call, const Encoding::EnterInstance& _entry) noexcept
{
  if (!m_instance)
  {
    Refuse(Encoding::ServiceDetail::NotHere);
    return;
  }
  const std::vector<Runtime::PassedHandle> handles = FromRuntime(_entry.handles);
  PCode::Detail detail = PCode::Detail::None;
  const Runtime::EnterStatus status = m_instance->Call(_entry.memberIndex, _entry.interfaceIndex, _entry.operation, _entry.values, detail,
                                                       {.deadlineNanoseconds = _call.deadlineNanoseconds, .handles = handles});
  switch (status)
  {
  case Runtime::EnterStatus::Entered:
    m_isRunnable = true;
    return;
  case Runtime::EnterStatus::Faulted:
    // The frame did not fit, and Run says where.
    RunSlice();
    return;
  case Runtime::EnterStatus::NotIdle:
    // It has ended or faulted: nothing is in a call, since none is served.
    Refuse(Encoding::ServiceDetail::NotHere);
    return;
  default:
    AnswerCall(PCode::Outcome::Rejected, static_cast<std::uint32_t>(detail));
    return;
  }
}

void InstanceProgram::RunSlice() noexcept
{
  const Runtime::RunResult result = m_instance->Run(INSTANCE_STEPS_PER_TURN);
  m_isRunnable = false;
  switch (result.status)
  {
  case Runtime::RunStatus::Paused:
    m_isRunnable = true;
    return;
  case Runtime::RunStatus::CallsOut:
    SendCallOut();
    return;
  case Runtime::RunStatus::Returned:
  {
    const auto outcome = static_cast<PCode::Outcome>(result.value & 0xFFFF'FFFFu);
    auto handles = NumbersOf(m_instance->AnswerHandles());
    if (!handles)
    {
      AnswerEntered({.end = Unsayable(0)});
      return;
    }
    const std::span<const std::uint8_t> values = m_instance->AnswerBytes();
    AnswerEntered({.end = Encoding::OperationReturned{.outcome = outcome,
                                                      .detail = static_cast<std::uint32_t>(result.value >> 32u),
                                                      .handles = std::move(*handles),
                                                      .values = {values.begin(), values.end()}}});
    return;
  }
  case Runtime::RunStatus::Ended:
    AnswerEntered({.end = Encoding::InstanceEnded{.number = result.value}});
    return;
  case Runtime::RunStatus::Faulted:
    AnswerEntered({.end = Encoding::InstanceFaulted{.kind = static_cast<std::uint32_t>(result.fault.kind),
                                                    .memberIndex = result.fault.componentIndex,
                                                    .functionNumber = result.fault.functionNumber,
                                                    .instructionIndex = result.fault.instructionIndex,
                                                    .stopNumber = result.fault.stopNumber}});
    return;
  case Runtime::RunStatus::NotInCall:
    return;
  }
}

void InstanceProgram::SendCallOut() noexcept
{
  const Runtime::OutgoingCall pending = m_instance->PendingCall();
  // Calls across splittable links are the ones that count which call into the instance is served, from 1.
  const bool isSplittable = pending.entryNumber != 0;
  auto handles = NumbersOf(pending.handles);
  std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault> record = std::unexpected(Encoding::EncodingFault{});
  if (handles)
  {
    record = Encoding::WriteInstanceToRuntime(Encoding::CallOut{.handle = pending.tag,
                                                                .operation = pending.operation,
                                                                .attempt = pending.attempt,
                                                                .entryNumber = pending.entryNumber,
                                                                .callNumber = pending.callNumber,
                                                                .passedHandles = std::move(*handles),
                                                                .values = {pending.message.begin(), pending.message.end()}});
  }

  Ipc::CallFault fault = Ipc::CallFault::TooLarge;
  if (record)
  {
    // A fused link waits on nothing outside this machine, so it takes no deadline (AGENTS.md R20).
    const std::uint64_t deadline = isSplittable ? m_instance->PendingDeadline(m_port.MonotonicNanoseconds()) : Ipc::NO_DEADLINE;
    const auto call = m_link->Calls().Call(std::move(*record), INSTANCE_ANSWER_BYTES_MAX, deadline);
    if (call)
    {
      m_callOut = *call;
      m_isCallWaiting = false;
      return;
    }
    fault = call.error();
  }

  switch (fault)
  {
  case Ipc::CallFault::Full:
    m_isCallWaiting = true;
    return;
  case Ipc::CallFault::Closed:
    m_isCallWaiting = false; // ConnectionClosed says why
    return;
  default:
  {
    // Nothing was sent. The call is turned away with what is true of it.
    m_isCallWaiting = false;
    const PCode::Detail detail = handles ? PCode::Detail::TooLarge : PCode::Detail::WrongInterface;
    const PCode::Outcome outcome = OutcomeOfAttempt(pending.attempt, PCode::Outcome::Rejected);
    if (m_instance->AnswerPending(outcome, static_cast<std::uint32_t>(detail), {}) == Runtime::AnswerStatus::Delivered)
    {
      m_isRunnable = true;
    }
    else
    {
      Break();
    }
    return;
  }
  }
}

void InstanceProgram::TakeAnswer(const Ipc::AnswerArrived& _answer) noexcept
{
  if (!m_callOut || _answer.call != *m_callOut)
  {
    return;
  }
  m_callOut.reset();
  const auto answer = Encoding::ReadInstanceToRuntimeAnswer(_answer.record);
  if (!answer)
  {
    Break();
    return;
  }
  std::vector<Runtime::PassedHandle> handles;
  std::span<const std::uint8_t> values;
  if (answer->results)
  {
    // The one kind of results there is, for the one kind of call.
    const auto* results = std::get_if<Encoding::CallOutResults>(&*answer->results);
    if (results == nullptr)
    {
      Break();
      return;
    }
    handles = FromRuntime(results->handles);
    values = results->values;
  }
  if (m_instance->AnswerPending(answer->outcome, answer->detail, values, handles) != Runtime::AnswerStatus::Delivered)
  {
    Break();
    return;
  }
  m_isRunnable = true;
}

void InstanceProgram::TakeCallEnd(const Ipc::CallEnded& _ended) noexcept
{
  if (!m_callOut || _ended.call != *m_callOut)
  {
    return;
  }
  m_callOut.reset();
  if (_ended.end == Ipc::CallEnd::NotSent || _ended.end == Ipc::CallEnd::Lost)
  {
    return; // the channel is gone, and ConnectionClosed follows
  }
  const PCode::CallAttempt attempt = m_instance->PendingCall().attempt;
  const PCode::Outcome outcome = OutcomeOfAttempt(attempt, Ipc::OutcomeOf(_ended.end));
  const PCode::Detail detail = attempt == PCode::CallAttempt::LookUp ? PCode::Detail::StillUnknown : PCode::Detail::None;
  if (m_instance->AnswerPending(outcome, static_cast<std::uint32_t>(detail), {}) != Runtime::AnswerStatus::Delivered)
  {
    Break();
    return;
  }
  m_isRunnable = true;
}

void InstanceProgram::Refuse(Encoding::ServiceDetail _detail) noexcept
{
  AnswerCall(PCode::Outcome::Rejected, static_cast<std::uint32_t>(_detail));
}

void InstanceProgram::AnswerCall(PCode::Outcome _outcome, std::uint32_t _detail) noexcept
{
  AnswerServed({.outcome = _outcome, .detail = _detail, .results = {}});
}

void InstanceProgram::AnswerEntered(Encoding::InstanceEntered _entered) noexcept
{
  AnswerServed({.results = std::move(_entered)});
}

void InstanceProgram::AnswerServed(const Encoding::RuntimeToInstanceAnswer& _answer) noexcept
{
  if (!m_served)
  {
    return;
  }
  const Ipc::IncomingCallId call = *m_served;
  Ipc::Connection& calls = m_link->Calls();
  auto record = Encoding::WriteRuntimeToInstanceAnswer(_answer);
  if (record)
  {
    const auto answered = calls.Answer(call, std::move(*record));
    if (answered || answered.error() != Ipc::CallFault::TooLarge)
    {
      m_served.reset();
      return;
    }
  }
  // The results do not fit a record, or the room the runtime left for them.
  auto fault = Encoding::WriteRuntimeToInstanceAnswer({.results = Encoding::InstanceEntered{.end = Unsayable(0)}});
  if (!fault || !calls.Answer(call, std::move(*fault)))
  {
    Break();
  }
  m_served.reset();
}

void InstanceProgram::Break() noexcept
{
  m_isRunnable = false;
  m_isCallWaiting = false;
  m_link->Close();
  m_exit = InstanceExit::BrokenRuntime;
}

} // namespace Neuron::InstanceCore
