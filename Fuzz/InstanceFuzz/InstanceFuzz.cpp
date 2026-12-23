// Fuzz/InstanceFuzz/InstanceFuzz.cpp
//
// The fuzz target of a running instance (AGENTS.md §3, R27; ADR-022, ADR-046): Runtime::Instance, which runs code that
// came from somewhere else, and takes messages, answers and handles that did too. An input is a component file, and
// then what the program that embeds the runtime does with it: which functions and operations it calls, with which
// values, and how it answers the calls that come out.
//
// The instance is two of that component, so that a fused import can be bound to what the other one exports. It is
// started twice, and everything is done to both: one runs each call in one piece and the other a few steps at a time.
// What is held:
//
//   - the two agree on every result, fault, call out, answer and step, and on every byte of memory (AGENTS.md R21);
//   - an answer that is refused, or a call into the instance that is, changes nothing, and it is refused for the reason
//     the header gives; one of no effect, or of unknown effect to a retry, is always taken;
//   - a write whose outcome is unknown can only be asked for again: the same operation, bytes, handles and numbers, and
//     nothing else is done with its handle; every other call has numbers of its own;
//   - a handle that was given away is never seen again;
//   - no deadline is later than that of the call being served, and an instance that stopped says whether a write of it
//     may have left.
//
// The model of the unresolved writes and the handles is this file's own, and keeps them by the tags it gave out.
// Anything else stops the process, and libFuzzer keeps the input that did it.
#include "pch.h"
#include "Crypto/Hash256.h"
#include "PCode/ComponentFile.h"
#include "PCode/InterfaceDescription.h"
#include "PCode/InterfaceEncoding.h"
#include "PCode/Outcome.h"
#include "Runtime/CallValues.h"
#include "Runtime/Component.h"
#include "Runtime/HandleTable.h"
#include "Runtime/Instance.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <span>
#include <utility>
#include <vector>

namespace Neuron::InstanceFuzz
{
namespace
{

using PCode::CallAttempt;
using PCode::Detail;
using PCode::Effect;
using PCode::InterfaceDescription;
using PCode::LinkKind;
using PCode::OperationDescription;
using PCode::Outcome;
using PCode::ValueDescription;
using PCode::ValueKind;
using PCode::ValueShape;
using Runtime::AnswerStatus;
using Runtime::Component;
using Runtime::ComponentInterface;
using Runtime::EnterStatus;
using Runtime::HandleValue;
using Runtime::ImportBinding;
using Runtime::ImportTarget;
using Runtime::InstanceState;
using Runtime::PassedHandle;
using Runtime::RunStatus;

using Bytes = std::vector<std::uint8_t>;

constexpr std::uint32_t MEMBER_COUNT = 2;
constexpr std::uint64_t MEMORY_BYTES_MAX = 16384;
constexpr std::uint64_t FRAME_SLOTS_MAX = 1024;
constexpr std::uint32_t RECEIVED_HANDLES_MAX = 4;
constexpr std::uint64_t MESSAGE_BYTES_MAX = 512;
constexpr std::size_t MADE_BYTES_MAX = 512;
constexpr std::size_t MADE_HANDLES_MAX = 8;
constexpr std::uint32_t ACTION_COUNT_MAX = 48;
constexpr std::uint64_t STEP_COUNT_MAX = 20000;
constexpr std::uint32_t TRIAL_COUNT_MAX = 8;

/// Stops the process when a promise does not hold: libFuzzer reports it and keeps the input.
void Require(bool _holds) noexcept
{
  if (!_holds)
  {
    std::abort();
  }
}

/// The input after its component, from the front. Once it is used up, every byte is zero.
class Input
{
public:
  explicit Input(std::span<const std::uint8_t> _bytes) noexcept
    : m_bytes(_bytes)
  {
  }

  [[nodiscard]] bool IsUsedUp() const noexcept
  {
    return m_bytes.empty();
  }

  [[nodiscard]] std::uint8_t TakeU8() noexcept
  {
    if (m_bytes.empty())
    {
      return 0;
    }
    const std::uint8_t byte = m_bytes.front();
    m_bytes = m_bytes.subspan(1);
    return byte;
  }

  [[nodiscard]] std::uint64_t TakeU64() noexcept
  {
    std::uint64_t value = 0;
    for (std::uint32_t shift = 0; shift < 64; shift += 8)
    {
      value |= std::uint64_t{TakeU8()} << shift;
    }
    return value;
  }

  [[nodiscard]] Bytes TakeBytes(std::size_t _count) noexcept
  {
    const std::span<const std::uint8_t> taken = m_bytes.first(std::min(_count, m_bytes.size()));
    m_bytes = m_bytes.subspan(taken.size());
    return {taken.begin(), taken.end()};
  }

private:
  std::span<const std::uint8_t> m_bytes;
};

/// One byte says most values a program is called with: a small number, which is a count, a handle or an operation, or
/// an address in its memory. The highest bytes say that any 64 bits follow.
[[nodiscard]] std::uint64_t ArgumentFrom(Input& _input) noexcept
{
  constexpr std::uint8_t FIRST_ADDRESS = 0xD0;
  constexpr std::uint8_t FIRST_ANY_VALUE = 0xF8;
  constexpr std::uint64_t ADDRESS_STEP_BYTES = 8;
  const std::uint8_t chosen = _input.TakeU8();
  if (chosen >= FIRST_ANY_VALUE)
  {
    return _input.TakeU64();
  }
  constexpr std::uint8_t SMALL_COUNT = 16;
  return chosen >= FIRST_ADDRESS ? PCode::MEMORY_BASE_ADDRESS + ((chosen - FIRST_ADDRESS) * ADDRESS_STEP_BYTES)
                                 : std::uint64_t{chosen} % SMALL_COUNT;
}

/// True for one byte in thirty-two: for what is to be wrong now and then.
[[nodiscard]] bool IsOdd(Input& _input) noexcept
{
  constexpr std::uint8_t FIRST_ODD = 0xF8;
  return _input.TakeU8() >= FIRST_ODD;
}

[[nodiscard]] bool SameHandles(std::span<const PassedHandle> _left, std::span<const PassedHandle> _right) noexcept
{
  return std::ranges::equal(_left, _right,
                            [](const PassedHandle& _one, const PassedHandle& _other) noexcept
                            {
                              return _one.state == _other.state && _one.binding.target == _other.binding.target &&
                                     _one.binding.index == _other.binding.index &&
                                     _one.binding.interfaceIndex == _other.binding.interfaceIndex && _one.binding.tag == _other.binding.tag;
                            });
}

[[nodiscard]] bool SameCall(const Runtime::OutgoingCall& _left, const Runtime::OutgoingCall& _right) noexcept
{
  return _left.componentIndex == _right.componentIndex && _left.handleNumber == _right.handleNumber &&
         _left.providedIndex == _right.providedIndex && _left.tag == _right.tag && _left.operation == _right.operation &&
         std::ranges::equal(_left.message, _right.message) && SameHandles(_left.handles, _right.handles) &&
         _left.waitNanoseconds == _right.waitNanoseconds && _left.entryNumber == _right.entryNumber &&
         _left.callNumber == _right.callNumber && _left.attempt == _right.attempt;
}

[[nodiscard]] bool SameResult(const Runtime::RunResult& _left, const Runtime::RunResult& _right) noexcept
{
  return _left.status == _right.status && _left.value == _right.value && _left.fault.kind == _right.fault.kind &&
         _left.fault.componentIndex == _right.fault.componentIndex && _left.fault.functionNumber == _right.fault.functionNumber &&
         _left.fault.instructionIndex == _right.fault.instructionIndex && _left.fault.stopNumber == _right.fault.stopNumber;
}

/// What the embedding program hands an instance beside the bytes: the bindings, each with a tag of its own.
class Outside
{
public:
  explicit Outside(const Component& _component) noexcept
    : m_component(_component)
  {
    // Every interface of the component's list is provided, in the list's order, so a place in one is a place in the other.
    for (const ComponentInterface& entry : _component.Interfaces())
    {
      m_provided.push_back({.hash = entry.hash, .messageBytesMax = MESSAGE_BYTES_MAX});
    }
  }

  [[nodiscard]] std::span<const Runtime::ProvidedInterface> Provided() const noexcept
  {
    return m_provided;
  }

  /// A handle of this interface: to the component `_peer` when that exports it across a fused link and the input says
  /// so, and otherwise to this program.
  [[nodiscard]] ImportBinding Bind(std::uint32_t _interfaceIndex, std::uint32_t _peer, Input& _input)
  {
    const std::span<const ComponentInterface> interfaces = m_component.Interfaces();
    const ComponentInterface& wanted = interfaces[_interfaceIndex];
    const bool isInside = (_input.TakeU8() & 1u) == 0;
    for (std::uint32_t place = 0; isInside && place < interfaces.size(); ++place)
    {
      if (interfaces[place].role == PCode::InterfaceRole::Exported && interfaces[place].hash == wanted.hash &&
          wanted.description.linkKind == LinkKind::Fused)
      {
        return {.target = ImportTarget::Component, .index = _peer, .interfaceIndex = place};
      }
    }
    ++m_tagCount;
    return {.target = ImportTarget::Provided, .index = _interfaceIndex, .tag = m_tagCount};
  }

  [[nodiscard]] bool GaveOut(std::uint64_t _tag) const noexcept
  {
    return _tag != 0 && _tag <= m_tagCount;
  }

private:
  const Component& m_component;
  std::vector<Runtime::ProvidedInterface> m_provided;
  std::uint64_t m_tagCount = 0;
};

/// A message or an answer from outside.
struct MadeValues
{
  Bytes bytes;
  std::vector<PassedHandle> handles;
};

/// The values of one side of a call, as the interface says they are, with small counts; and now and then with bytes, a
/// count or a handle that are not. `_rooms` are the results of the operation when the values are its parameters.
[[nodiscard]] MadeValues MakeValues(const Component& _component, std::uint32_t _interfaceIndex, std::span<const ValueDescription> _values,
                                    std::span<const ValueDescription> _rooms, Outside& _outside, Input& _input)
{
  constexpr std::uint32_t COUNT_CHOICES = 6;
  constexpr std::uint32_t COUNT_BYTES = 4;
  const ComponentInterface& entry = _component.Interfaces()[_interfaceIndex];
  MadeValues made;
  const auto addCount = [&made](std::uint32_t _count)
  {
    for (std::uint32_t place = 0; place < COUNT_BYTES; ++place)
    {
      made.bytes.push_back(static_cast<std::uint8_t>(_count >> (8 * place)));
    }
  };
  for (const ValueDescription& value : _values)
  {
    std::uint32_t count = 1;
    if (value.shape == ValueShape::CountedArray)
    {
      count = _input.TakeU8() % COUNT_CHOICES;
      addCount(count);
    }
    for (std::uint32_t element = 0; element < count; ++element)
    {
      for (const PCode::ValueRun& run : entry.description.RunsOf(value))
      {
        const bool isHandle = run.kind == ValueKind::Handle;
        const std::uint64_t byteCount = std::uint64_t{run.count} * PCode::CallBytesOf(run.kind);
        if (made.bytes.size() + byteCount > MADE_BYTES_MAX || (isHandle && made.handles.size() + run.count > MADE_HANDLES_MAX))
        {
          return made; // too much to make, and so not the operation's values
        }
        for (std::uint32_t place = 0; isHandle && place < run.count; ++place)
        {
          const std::uint32_t wanted = run.handleInterface == 0 ? _interfaceIndex : entry.namedInterfaces[run.handleInterface - 1u];
          const std::uint8_t state = IsOdd(_input) ? _input.TakeU8() : std::uint8_t{0};
          const std::uint32_t peer = _input.TakeU8() % MEMBER_COUNT;
          made.handles.push_back({.binding = _outside.Bind(wanted, peer, _input), .state = state});
        }
        const std::uint32_t numberBytes = PCode::CallBytesOf(run.kind);
        for (std::uint32_t place = 0; !isHandle && place < run.count; ++place)
        {
          const std::uint64_t number = run.kind == ValueKind::Bool ? _input.TakeU8() & 1u : ArgumentFrom(_input);
          for (std::uint32_t byte = 0; byte < numberBytes; ++byte)
          {
            made.bytes.push_back(static_cast<std::uint8_t>(number >> (8 * byte)));
          }
        }
      }
    }
  }
  for (const ValueDescription& room : _rooms)
  {
    if (room.shape == ValueShape::CountedArray)
    {
      addCount(_input.TakeU8() % COUNT_CHOICES);
    }
  }
  if (IsOdd(_input))
  {
    const std::uint8_t what = _input.TakeU8();
    const std::uint8_t change = _input.TakeU8();
    if (!made.handles.empty() && (what & 1u) != 0)
    {
      made.handles.pop_back();
    }
    else if (!made.bytes.empty() && change != 0)
    {
      made.bytes[what % made.bytes.size()] ^= change;
    }
    else
    {
      made.bytes.push_back(change);
    }
  }
  return made;
}

/// One instance and the memory of its members.
struct World
{
  std::array<Bytes, MEMBER_COUNT> memories;
  std::unique_ptr<Runtime::Instance> instance;
};

/// A write whose outcome is unknown, as the calls that came out say it was.
struct Write
{
  std::uint32_t operation = 0;
  Bytes message;
  std::vector<PassedHandle> handles;
  std::uint64_t entryNumber = 0;
  std::uint64_t callNumber = 0;
  bool isRetryAllowed = true;
};

/// The two instances, what is done to them, and what is known of them from outside.
class Trial
{
public:
  Trial(const Component& _component, Input& _input)
    : m_component(_component),
      m_input(_input),
      m_outside(_component)
  {
  }

  [[nodiscard]] bool Start()
  {
    m_stepBudget = std::uint64_t{1} + (m_input.TakeU8() % 32u);
    std::array<std::vector<ImportBinding>, MEMBER_COUNT> bindings;
    for (std::uint32_t member = 0; member < MEMBER_COUNT; ++member)
    {
      for (std::uint32_t place = 0; place < m_component.Interfaces().size(); ++place)
      {
        if (m_component.Interfaces()[place].role == PCode::InterfaceRole::Imported)
        {
          bindings[member].push_back(m_outside.Bind(place, MEMBER_COUNT - 1 - member, m_input));
        }
      }
    }
    return StartOne(m_whole, bindings) && StartOne(m_stepped, bindings);
  }

  void Go()
  {
    for (std::uint32_t action = 0; action < ACTION_COUNT_MAX && !m_input.IsUsedUp(); ++action)
    {
      if (!Act())
      {
        continue;
      }
      if (!Serve())
      {
        return;
      }
    }
  }

private:
  [[nodiscard]] bool StartOne(World& _world, const std::array<std::vector<ImportBinding>, MEMBER_COUNT>& _bindings) const
  {
    std::array<Runtime::InstanceComponent, MEMBER_COUNT> parts;
    for (std::uint32_t member = 0; member < MEMBER_COUNT; ++member)
    {
      _world.memories[member].assign(static_cast<std::size_t>(m_component.Header().memoryBytes), 0);
      parts[member] = {.component = &m_component, .memory = _world.memories[member], .imports = _bindings[member]};
    }
    auto started = Runtime::Instance::Start(parts, m_outside.Provided(),
                                            {.frameSlotCountMax = FRAME_SLOTS_MAX, .receivedHandleCountMax = RECEIVED_HANDLES_MAX});
    if (!started.has_value())
    {
      // Every binding is right, so what is left is what an interface says of the handles it passes.
      Require(started.error() == Runtime::StartFault::FusedAcrossSplittable || started.error() == Runtime::StartFault::LentResult);
      return false;
    }
    _world.instance = std::make_unique<Runtime::Instance>(std::move(*started));
    Require(_world.instance->State() == InstanceState::Idle && _world.instance->StepCount() == 0);
    return true;
  }

  [[nodiscard]] Runtime::Instance& Whole() noexcept
  {
    return *m_whole.instance;
  }

  [[nodiscard]] Runtime::Instance& Stepped() noexcept
  {
    return *m_stepped.instance;
  }

  void RequireAgreement()
  {
    Require(Whole().State() == Stepped().State() && Whole().StepCount() == Stepped().StepCount());
    Require(m_whole.memories == m_stepped.memories);
    Require(SameCall(Whole().PendingCall(), Stepped().PendingCall()));
    Require(std::ranges::equal(Whole().AnswerBytes(), Stepped().AnswerBytes()));
    Require(SameHandles(Whole().AnswerHandles(), Stepped().AnswerHandles()));
    Require(Whole().StoppedAnswer() == Stepped().StoppedAnswer());
  }

  void BeginEntry(std::uint64_t _deadlineNanoseconds) noexcept
  {
    ++m_entryNumber;
    m_writeCount = 0;
    m_hasSentWrite = false;
    m_deadlineNanoseconds = _deadlineNanoseconds;
  }

  /// One thing the embedding program does. True when something runs, or has stopped.
  [[nodiscard]] bool Act()
  {
    switch (m_input.TakeU8() % 8u)
    {
    case 0:
    case 1:
    case 2:
      return Call();
    case 3: // the same again
      return Enter(m_lastEntered);
    case 4: // the function after it, with the same arguments: in the seeds that asks for the same call again
    case 5:
      ++m_lastEntered.functionNumber;
      return Enter(m_lastEntered);
    default:
      return Enter(EnteredFrom(m_input));
    }
  }

  struct Entered
  {
    std::uint32_t member = 0;
    std::uint32_t functionNumber = 0;
    std::vector<std::uint64_t> arguments;
  };

  [[nodiscard]] Entered EnteredFrom(Input& _input) const
  {
    Entered entered{.member = _input.TakeU8() % MEMBER_COUNT, .functionNumber = 0, .arguments = {}};
    // Zero is no function's number, and neither is one past the last.
    entered.functionNumber = static_cast<std::uint32_t>(_input.TakeU8() % (m_component.Functions().size() + 2));
    if (entered.functionNumber != 0 && entered.functionNumber <= m_component.Functions().size())
    {
      entered.arguments.resize(m_component.Functions()[entered.functionNumber - 1].parameterCount);
      std::ranges::generate(entered.arguments, [&_input]() noexcept { return ArgumentFrom(_input); });
    }
    return entered;
  }

  /// Enters a function by its number. True when it runs, or has stopped.
  [[nodiscard]] bool Enter(Entered _entered)
  {
    const std::uint64_t stepsBefore = Whole().StepCount();
    const EnterStatus status = Whole().Enter(_entered.member, _entered.functionNumber, _entered.arguments);
    Require(Stepped().Enter(_entered.member, _entered.functionNumber, _entered.arguments) == status);
    Require(status == EnterStatus::Entered || status == EnterStatus::NoSuchFunction || status == EnterStatus::WrongArgumentCount ||
            status == EnterStatus::Faulted);
    m_enteredOperation = nullptr;
    m_lastEntered = std::move(_entered);
    return HasBegun(status, stepsBefore, Runtime::DEADLINE_NONE);
  }

  /// Calls an operation the component exports. True when something runs, or has stopped.
  [[nodiscard]] bool Call()
  {
    const std::span<const ComponentInterface> interfaces = m_component.Interfaces();
    const std::uint32_t member = m_input.TakeU8() % MEMBER_COUNT;
    const std::uint32_t choice = m_input.TakeU8();
    const std::uint8_t operationChoice = m_input.TakeU8();
    std::vector<std::uint32_t> exported;
    for (std::uint32_t place = 0; place < interfaces.size(); ++place)
    {
      if (interfaces[place].role == PCode::InterfaceRole::Exported && !interfaces[place].description.operations.empty())
      {
        exported.push_back(place);
      }
    }
    if (exported.empty())
    {
      return false;
    }
    const std::uint32_t interfaceIndex = exported[choice % exported.size()];
    const InterfaceDescription& description = interfaces[interfaceIndex].description;
    const auto operationIndex = static_cast<std::uint32_t>(operationChoice % description.operations.size());
    const OperationDescription& operation = description.operations[operationIndex];
    const MadeValues made =
      MakeValues(m_component, interfaceIndex, description.ParametersOf(operation), description.ResultsOf(operation), m_outside, m_input);
    const std::uint64_t deadline = IsOdd(m_input) ? Runtime::DEADLINE_NONE : ArgumentFrom(m_input);
    const Runtime::CallTerms terms{.deadlineNanoseconds = deadline, .handles = made.handles};

    const std::uint64_t stepsBefore = Whole().StepCount();
    const std::array<Bytes, MEMBER_COUNT> memoriesBefore = m_whole.memories;
    Detail detail = Detail::None;
    Detail steppedDetail = Detail::None;
    const EnterStatus status = Whole().Call(member, interfaceIndex, operationIndex, made.bytes, detail, terms);
    Require(Stepped().Call(member, interfaceIndex, operationIndex, made.bytes, steppedDetail, terms) == status);
    Require(detail == steppedDetail && (detail != Detail::None) == (status == EnterStatus::Rejected));
    Require((status == EnterStatus::NoDeadline) == (description.linkKind == LinkKind::Splittable && deadline == Runtime::DEADLINE_NONE));
    Require(status == EnterStatus::Entered || status == EnterStatus::NoDeadline || status == EnterStatus::Rejected ||
            status == EnterStatus::Faulted);
    Require(status == EnterStatus::Entered || status == EnterStatus::Faulted || m_whole.memories == memoriesBefore);
    // The component may hold no more than this, whatever it holds already.
    Require(made.handles.size() <= RECEIVED_HANDLES_MAX || (status != EnterStatus::Entered && status != EnterStatus::Faulted));
    m_enteredInterface = &description;
    m_enteredOperation = &operation;
    m_enteredHandles = made.handles;
    m_enteredValues.clear();
    if (status == EnterStatus::Entered)
    {
      Require(Runtime::ListMessageHandles(description, operation, made.bytes, made.handles.size(), m_enteredValues) ==
              Runtime::CallFault::None);
    }
    return HasBegun(status, stepsBefore, deadline);
  }

  [[nodiscard]] bool HasBegun(EnterStatus _status, std::uint64_t _stepsBefore, std::uint64_t _deadlineNanoseconds)
  {
    const bool hasBegun = _status == EnterStatus::Entered || _status == EnterStatus::Faulted;
    Require(hasBegun || (Whole().State() == InstanceState::Idle && Whole().StepCount() == _stepsBefore));
    if (hasBegun)
    {
      BeginEntry(_deadlineNanoseconds);
    }
    RequireAgreement();
    return hasBegun;
  }

  /// Runs what was entered to its end, answering what it calls. True when the instance can be called again.
  [[nodiscard]] bool Serve()
  {
    for (;;)
    {
      const std::uint64_t stepsBefore = Whole().StepCount();
      if (stepsBefore >= STEP_COUNT_MAX)
      {
        return false;
      }
      const Runtime::RunResult result = Whole().Run(STEP_COUNT_MAX - stepsBefore);
      if (result.status == RunStatus::Paused)
      {
        return false; // a loop, most likely; where the other would pause is not where this one did
      }
      Require(SameResult(RunInSteps(), result));
      RequireAgreement();
      switch (result.status)
      {
      case RunStatus::CallsOut:
        CheckCallOut();
        Answer();
        break;
      case RunStatus::Returned:
        CheckReturned(result.value);
        return true;
      case RunStatus::Ended:
      case RunStatus::Faulted:
        CheckStopped(result);
        return false;
      case RunStatus::Paused:
      case RunStatus::NotInCall:
        Require(false);
        break;
      }
    }
  }

  [[nodiscard]] Runtime::RunResult RunInSteps()
  {
    for (;;)
    {
      const std::uint64_t stepsBefore = Stepped().StepCount();
      const Runtime::RunResult result = Stepped().Run(m_stepBudget);
      if (result.status != RunStatus::Paused)
      {
        return result;
      }
      // Each run gets somewhere, and none gets past where the other ended.
      Require(Stepped().StepCount() - stepsBefore >= m_stepBudget && Stepped().StepCount() <= Whole().StepCount());
    }
  }

  void CheckReturned(std::uint64_t _value)
  {
    const std::span<const std::uint8_t> bytes = Whole().AnswerBytes();
    const std::span<const PassedHandle> handles = Whole().AnswerHandles();
    Require(Whole().State() == InstanceState::Idle && Whole().StoppedAnswer() == 0);
    if (m_enteredOperation == nullptr)
    {
      Require(bytes.empty() && handles.empty());
      return;
    }
    const auto outcome = static_cast<Outcome>(static_cast<std::uint32_t>(_value));
    Require(static_cast<std::uint32_t>(_value) >= PCode::OUTCOME_FIRST && static_cast<std::uint32_t>(_value) <= PCode::OUTCOME_LAST);
    const Effect effect = PCode::EffectOf(outcome);
    // What was lent for the call is over with it, and so is what was given when the call was not done.
    for (std::size_t index = 0; index < m_enteredValues.size(); ++index)
    {
      if ((m_enteredValues[index].mode == PCode::HandleMode::Lent || effect != Effect::Done) &&
          m_enteredHandles[index].binding.target == ImportTarget::Provided)
      {
        // A write on it that is unresolved is the embedding program's to settle from here.
        m_unresolved.erase(m_enteredHandles[index].binding.tag);
        GiveAway(m_enteredHandles[index].binding);
      }
    }
    Require(effect != Effect::Unknown || m_enteredInterface->linkKind == LinkKind::Splittable);
    if (effect != Effect::Done)
    {
      Require(bytes.empty() && handles.empty());
      return;
    }
    std::vector<HandleValue> listed;
    Require(Runtime::ListAnswerHandles(*m_enteredInterface, *m_enteredOperation, bytes, handles.size(), listed) ==
            Runtime::CallFault::None);
    for (const PassedHandle& handle : handles)
    {
      RequireHeld(handle.binding);
      GiveAway(handle.binding);
    }
  }

  void CheckStopped(const Runtime::RunResult& _result)
  {
    const bool isFault = _result.status == RunStatus::Faulted;
    Require(Whole().State() == (isFault ? InstanceState::Faulted : InstanceState::Ended));
    Require((_result.fault.kind != PCode::FaultKind::None) == isFault && _result.fault.componentIndex < MEMBER_COUNT);
    Require(Whole().StoppedAnswer() == PCode::MakeResultWord(m_hasSentWrite ? Outcome::NeedsChecking : Outcome::NotCommitted,
                                                             static_cast<std::uint32_t>(isFault ? Detail::Faulted : Detail::None)));
    // It stays stopped.
    Require(SameResult(Whole().Run(1), _result) && Whole().Enter(0, 1, {}) == EnterStatus::NotIdle);
    Require(Whole().AnswerPending(Outcome::Done, 0, {}) == AnswerStatus::NoCallPending);
  }

  /// A handle leads to a component of the instance, or to something this program gave out and has not got back.
  void RequireHeld(const ImportBinding& _binding) const
  {
    Require(_binding.target == ImportTarget::Component ? _binding.index < MEMBER_COUNT
                                                       : m_outside.GaveOut(_binding.tag) && !m_gone.contains(_binding.tag));
  }

  void GiveAway(const ImportBinding& _binding)
  {
    if (_binding.target == ImportTarget::Provided)
    {
      Require(!m_unresolved.contains(_binding.tag) && m_gone.insert(_binding.tag).second);
    }
  }

  void CheckCallOut()
  {
    const Runtime::OutgoingCall call = Whole().PendingCall();
    Require(call.componentIndex < MEMBER_COUNT && call.providedIndex < m_component.Interfaces().size());
    const InterfaceDescription& description = m_component.Interfaces()[call.providedIndex].description;
    Require(call.operation < description.operations.size());
    Require(call.message.size() + (call.handles.size() * Runtime::HANDLE_VALUE_BYTES) <= MESSAGE_BYTES_MAX);
    RequireHeld({.target = ImportTarget::Provided, .index = call.providedIndex, .tag = call.tag});
    std::vector<HandleValue> listed;
    Require(Runtime::ListMessageHandles(description, description.operations[call.operation], call.message, call.handles.size(), listed) ==
            Runtime::CallFault::None);

    // What is given is given once, and is not the handle the call is made on.
    std::set<std::uint64_t> given{call.tag};
    for (std::size_t index = 0; index < listed.size(); ++index)
    {
      const ImportBinding& binding = call.handles[index].binding;
      Require(listed[index].mode != PCode::HandleMode::Given || binding.target == ImportTarget::Component ||
              given.insert(binding.tag).second);
    }

    const auto write = m_unresolved.find(call.tag);
    const bool isFirst = call.attempt == CallAttempt::First;
    Require(isFirst == (write == m_unresolved.end()));
    for (const PassedHandle& handle : call.handles)
    {
      RequireHeld(handle.binding);
      Require(!isFirst || handle.binding.target == ImportTarget::Component || !m_unresolved.contains(handle.binding.tag));
    }
    if (description.linkKind != LinkKind::Splittable)
    {
      Require(isFirst && call.waitNanoseconds == 0 && call.entryNumber == 0 && call.callNumber == 0);
    }
    else if (!isFirst)
    {
      // Asked again while that is allowed, and only asked about once it is not.
      Require(write->second.isRetryAllowed == (call.attempt == CallAttempt::Retry) && write->second.operation == call.operation);
      Require(write->second.entryNumber == call.entryNumber && write->second.callNumber == call.callNumber);
      Require(std::ranges::equal(write->second.message, call.message) && SameHandles(write->second.handles, call.handles));
    }
    else
    {
      Require(call.entryNumber == m_entryNumber && call.callNumber == m_writeCount);
      m_writeCount += description.operations[call.operation].kind == PCode::OperationKind::Write ? 1 : 0;
    }
    CheckDeadline(description, call);
  }

  void CheckDeadline(const InterfaceDescription& _description, const Runtime::OutgoingCall& _call)
  {
    const std::uint64_t now = ArgumentFrom(m_input);
    std::uint64_t expected = m_deadlineNanoseconds;
    if (_description.linkKind == LinkKind::Splittable && _call.waitNanoseconds <= std::numeric_limits<std::uint64_t>::max() - now)
    {
      expected = std::min(expected, now + _call.waitNanoseconds);
    }
    Require(Whole().PendingDeadline(now) == expected && Stepped().PendingDeadline(now) == expected);
  }

  /// Answers the pending call with what the input says, and when that is refused with an outcome that never is.
  void Answer()
  {
    const Runtime::OutgoingCall call = Whole().PendingCall();
    const InterfaceDescription& description = m_component.Interfaces()[call.providedIndex].description;
    const OperationDescription& operation = description.operations[call.operation];
    const bool isSplittable = description.linkKind == LinkKind::Splittable;

    // Outcome 0 and 15 are none. Half the time it is *done*, so that a program gets on with what it does.
    constexpr std::uint8_t OUTCOME_CHOICES = 32;
    const std::uint8_t chosen = m_input.TakeU8() % OUTCOME_CHOICES;
    const auto outcome = chosen <= PCode::OUTCOME_LAST + 1 ? static_cast<Outcome>(chosen) : Outcome::Done;
    const std::uint32_t detail = m_input.TakeU8() % 32u;
    const bool isOutcome = chosen != 0 && chosen != PCode::OUTCOME_LAST + 1;
    MadeValues made;
    if ((isOutcome && PCode::EffectOf(outcome) == Effect::Done) || IsOdd(m_input))
    {
      made = MakeValues(m_component, call.providedIndex, description.ResultsOf(operation), {}, m_outside, m_input);
    }

    const AnswerStatus status = AnswerBoth(outcome, detail, made);
    if (call.attempt == CallAttempt::LookUp && status == AnswerStatus::Delivered)
    {
      // Three answers, and nothing else frees the handle or is told to the component.
      Require(PCode::EffectOf(outcome) == Effect::Done || outcome == Outcome::NeedsChecking ||
              (outcome == Outcome::NotCommitted && detail == static_cast<std::uint32_t>(Detail::NeverHappened)));
    }
    const Effect effect = PCode::EffectOf(outcome);
    if (!isOutcome)
    {
      Require(status == AnswerStatus::NotAnOutcome);
    }
    else if (effect == Effect::Unknown && !isSplittable)
    {
      Require(status == AnswerStatus::UnknownOnFused);
    }
    else if (status != AnswerStatus::OnlyTheAttempt)
    {
      const bool isEmpty = made.bytes.empty() && made.handles.empty();
      Require(status == AnswerStatus::Delivered || (status == AnswerStatus::BadAnswer && (effect == Effect::Done || !isEmpty)));
      Require(status != AnswerStatus::Delivered || effect == Effect::Done || isEmpty);
    }
    else
    {
      Require(m_answered.attempt != CallAttempt::First);
    }
    if (status == AnswerStatus::Delivered)
    {
      Note(outcome);
      return;
    }
    // *Rejected* without a detail says that nothing happened, and speaks of the write as well as of the attempt. It is no
    // answer to a lookup, which may have been turned away itself.
    const bool isUnknown = m_answered.attempt == CallAttempt::LookUp || (m_answered.attempt == CallAttempt::Retry && (detail & 1u) != 0);
    const Outcome refusal = isUnknown ? Outcome::NeedsChecking : Outcome::Rejected;
    Require(AnswerBoth(refusal, 0, {}) == AnswerStatus::Delivered);
    Note(refusal);
  }

  [[nodiscard]] AnswerStatus AnswerBoth(Outcome _outcome, std::uint32_t _detail, const MadeValues& _made)
  {
    // The call's message is the instance's, and gone once it is answered.
    const Runtime::OutgoingCall call = Whole().PendingCall();
    m_answered = Answered{.tag = call.tag, .providedIndex = call.providedIndex, .attempt = call.attempt};
    m_answeredWrite = Write{.operation = call.operation,
                            .message = {call.message.begin(), call.message.end()},
                            .handles = {call.handles.begin(), call.handles.end()},
                            .entryNumber = call.entryNumber,
                            .callNumber = call.callNumber};
    const std::uint64_t stepsBefore = Whole().StepCount();
    const std::array<Bytes, MEMBER_COUNT> memoriesBefore = m_whole.memories;

    const AnswerStatus status = Whole().AnswerPending(_outcome, _detail, _made.bytes, _made.handles);
    Require(Stepped().AnswerPending(_outcome, _detail, _made.bytes, _made.handles) == status);
    const Runtime::OutgoingCall after = Whole().PendingCall();
    if (status == AnswerStatus::Delivered)
    {
      Require(Whole().State() == InstanceState::InCall);
      Require(PCode::EffectOf(_outcome) == Effect::Done || m_whole.memories == memoriesBefore);
    }
    else
    {
      Require(Whole().State() == InstanceState::CallingOut && Whole().StepCount() == stepsBefore && m_whole.memories == memoriesBefore);
      Require(after.tag == call.tag && after.operation == m_answeredWrite.operation && after.attempt == m_answered.attempt);
      Require(std::ranges::equal(after.message, m_answeredWrite.message) && SameHandles(after.handles, m_answeredWrite.handles));
    }
    RequireAgreement();
    return status;
  }

  /// Notes what an answer that was taken makes of the write and of the handles that went with the call.
  void Note(Outcome _outcome)
  {
    const InterfaceDescription& description = m_component.Interfaces()[m_answered.providedIndex].description;
    const OperationDescription& operation = description.operations[m_answeredWrite.operation];
    const Effect effect = PCode::EffectOf(_outcome);
    const bool isWrite = operation.kind == PCode::OperationKind::Write;
    if (isWrite && description.linkKind == LinkKind::Splittable)
    {
      m_hasSentWrite = m_hasSentWrite || (m_answered.attempt != CallAttempt::LookUp && _outcome != Outcome::Unreachable &&
                                          _outcome != Outcome::WaitingForApproval);
      if (effect == Effect::Unknown)
      {
        m_answeredWrite.isRetryAllowed = _outcome != Outcome::NeedsChecking;
        m_unresolved.insert_or_assign(m_answered.tag, m_answeredWrite);
        return;
      }
    }
    m_unresolved.erase(m_answered.tag);
    if (effect != Effect::Done)
    {
      return;
    }
    std::vector<HandleValue> listed;
    Require(Runtime::ListMessageHandles(description, operation, m_answeredWrite.message, m_answeredWrite.handles.size(), listed) ==
            Runtime::CallFault::None);
    for (std::size_t index = 0; index < listed.size(); ++index)
    {
      if (listed[index].mode == PCode::HandleMode::Given)
      {
        GiveAway(m_answeredWrite.handles[index].binding);
      }
    }
  }

  struct Answered
  {
    std::uint64_t tag = 0;
    std::uint32_t providedIndex = 0;
    CallAttempt attempt = CallAttempt::First;
  };

  const Component& m_component;
  Input& m_input;
  Outside m_outside;
  World m_whole;
  World m_stepped;
  std::uint64_t m_stepBudget = 1;
  Entered m_lastEntered; // the function that was entered last by its number
  const InterfaceDescription* m_enteredInterface = nullptr;
  const OperationDescription* m_enteredOperation = nullptr; // null for a function that was entered by its number
  std::vector<PassedHandle> m_enteredHandles;               // what went with the call of that operation
  std::vector<HandleValue> m_enteredValues;                 // and what the operation says of each

  // What the calls into the instance and out of it say it must do from here.
  std::uint64_t m_entryNumber = 0;
  std::uint64_t m_writeCount = 0;
  std::uint64_t m_deadlineNanoseconds = Runtime::DEADLINE_NONE;
  bool m_hasSentWrite = false;
  std::map<std::uint64_t, Write> m_unresolved; // by the tag of the handle
  std::set<std::uint64_t> m_gone;              // the tags of the handles that were given to this program
  Answered m_answered;                         // the call that is being answered, or was last
  Write m_answeredWrite;
};

} // namespace
} // namespace Neuron::InstanceFuzz

// libFuzzer's entry, with the name and the signature it calls (R4). It returns 0, as libFuzzer asks. An input is the
// component file's size in four bytes, the file, and what Trial takes.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* _data, std::size_t _size)
{
  namespace Fuzz = Neuron::InstanceFuzz;

  Fuzz::Input input(std::span<const std::uint8_t>(_data, _size));
  std::size_t fileBytes = 0;
  for (std::uint32_t shift = 0; shift < 32; shift += 8)
  {
    fileBytes |= std::size_t{input.TakeU8()} << shift;
  }
  const Fuzz::Bytes file = input.TakeBytes(fileBytes);
  const auto component = Neuron::Runtime::Component::Verify(file);
  if (!component.has_value() || component->Header().memoryBytes > Fuzz::MEMORY_BYTES_MAX ||
      component->Header().frameSlotCount > Fuzz::FRAME_SLOTS_MAX)
  {
    return 0;
  }
  // An instance that stopped is followed by a new one, so that a fault early in the input is not the end of it.
  for (std::uint32_t count = 0; count < Fuzz::TRIAL_COUNT_MAX && !input.IsUsedUp(); ++count)
  {
    Fuzz::Trial trial(*component, input);
    if (!trial.Start())
    {
      break;
    }
    trial.Go();
  }
  return 0;
}
