// Runtime/Instance.cpp
#include "pch.h"
#include "Runtime/Instance.h"

#include "CoreLibrary/Machine.h"
#include "PCode/ComponentFile.h"
#include "PCode/Instruction.h"
#include "PCode/Opcode.h"
#include "PCode/Outcome.h"
#include "Runtime/Arithmetic.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

namespace Neuron::Runtime
{

namespace
{

using PCode::FaultKind;
using PCode::Opcode;

// A number read from the component's bytes or from the instance's memory, where it lies. Both are little-endian and
// so is the machine (CoreLibrary/Machine.h), and std::memcpy needs no alignment.
template <std::unsigned_integral T> [[nodiscard]] T LoadAt(const std::uint8_t* _bytes) noexcept
{
  T value{};
  std::memcpy(&value, _bytes, sizeof(T));
  return value;
}

template <std::unsigned_integral T> void StoreAt(std::uint8_t* _bytes, T _value) noexcept
{
  std::memcpy(_bytes, &_value, sizeof(T));
}

[[nodiscard]] constexpr std::uint32_t Low(std::uint64_t _slot) noexcept
{
  return static_cast<std::uint32_t>(_slot);
}

[[nodiscard]] constexpr std::int32_t Signed32(std::uint64_t _slot) noexcept
{
  return static_cast<std::int32_t>(Low(_slot));
}

[[nodiscard]] constexpr std::int64_t Signed64(std::uint64_t _slot) noexcept
{
  return static_cast<std::int64_t>(_slot);
}

[[nodiscard]] constexpr std::uint64_t Flag(bool _isTrue) noexcept
{
  return _isTrue ? 1u : 0u;
}

[[nodiscard]] constexpr std::uint64_t SaturatingAdd(std::uint64_t _left, std::uint64_t _right) noexcept
{
  return _right > std::numeric_limits<std::uint64_t>::max() - _left ? std::numeric_limits<std::uint64_t>::max() : _left + _right;
}

// A binary64 number rounded to binary32. One too large for binary32 is infinity, and is found here: the conversion
// itself is only defined for a number the smaller format can hold.
[[nodiscard]] float RoundToFloat32(double _value) noexcept
{
  // Halfway from the largest binary32 number to the next power of two. From there on, rounding gives infinity.
  constexpr double ROUNDS_TO_INFINITY = 0x1.ffffffp+127;
  if (_value >= ROUNDS_TO_INFINITY)
  {
    return std::numeric_limits<float>::infinity();
  }
  if (_value <= -ROUNDS_TO_INFINITY)
  {
    return -std::numeric_limits<float>::infinity();
  }
  return static_cast<float>(_value);
}

} // namespace

std::expected<Instance, StartFault> Instance::Start(const Component& _component, std::span<std::uint8_t> _memory,
                                                    const InstanceLimits& _limits) noexcept
{
  const PCode::ComponentHeader& header = _component.Header();
  if (_memory.size() != header.memoryBytes)
  {
    return std::unexpected(StartFault::MemoryWrongSize);
  }
  // Checked before anything is sized by it: the number is the component's (AGENTS.md R16).
  if (header.frameSlotCount > _limits.frameSlotCountMax)
  {
    return std::unexpected(StartFault::FrameSlotsOverLimit);
  }

  Instance instance;
  instance.m_component = &_component;
  instance.m_memory = _memory;
  instance.m_readOnlyBytes = header.readOnlyBytes;
  instance.m_frameSlots.resize(header.frameSlotCount);

  // The verifier checked that the image is no larger than the memory.
  const std::span<const std::uint8_t> image = _component.MemoryImage();
  std::ranges::copy(image, _memory.begin());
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

bool Instance::IsInsideMemory(std::uint64_t _address, std::uint64_t _byteCount) const noexcept
{
  // Written so that nothing can wrap into a pass: an address below the memory's start becomes a huge number in the
  // subtraction and fails the comparison like one past the end.
  return _byteCount <= m_memory.size() && _address - PCode::MEMORY_BASE_ADDRESS <= m_memory.size() - _byteCount;
}

bool Instance::IsWritable(std::uint64_t _address) const noexcept
{
  return _address - PCode::MEMORY_BASE_ADDRESS >= m_readOnlyBytes;
}

bool Instance::PushFrame(std::uint32_t _functionNumber, const std::uint64_t* _arguments, std::uint32_t _returnInstruction,
                         std::uint16_t _resultSlot) noexcept
{
  const PCode::FunctionRecord& function = m_component->Functions()[_functionNumber - 1];
  if (function.slotCount > m_frameSlots.size() - m_usedSlotCount)
  {
    return false;
  }
  // The parameters are copied and every other slot starts as zero, whatever an earlier call left there. The
  // arguments, when they are a caller's slots, lie below the new frame and never in it.
  std::uint64_t* const slots = m_frameSlots.data() + m_usedSlotCount;
  std::copy_n(_arguments, function.parameterCount, slots);
  std::fill_n(slots + function.parameterCount, function.slotCount - function.parameterCount, std::uint64_t{0});

  m_frames.push_back(Frame{
    .firstSlot = m_usedSlotCount, .functionNumber = _functionNumber, .returnInstruction = _returnInstruction, .resultSlot = _resultSlot});
  m_usedSlotCount += function.slotCount;
  return true;
}

EnterStatus Instance::Enter(std::uint32_t _functionNumber, std::span<const std::uint64_t> _arguments) noexcept
{
  if (m_state != InstanceState::Idle)
  {
    return EnterStatus::NotIdle;
  }
  const std::span<const PCode::FunctionRecord> functions = m_component->Functions();
  if (_functionNumber == 0 || _functionNumber > functions.size())
  {
    return EnterStatus::NoSuchFunction;
  }
  if (_arguments.size() != functions[_functionNumber - 1].parameterCount)
  {
    return EnterStatus::WrongArgumentCount;
  }
  if (!PushFrame(_functionNumber, _arguments.data(), 0, 0))
  {
    m_state = InstanceState::Faulted;
    m_fault = FaultReport{.kind = FaultKind::FrameSlotsExceeded, .functionNumber = _functionNumber, .instructionIndex = 0, .stopNumber = 0};
    return EnterStatus::Faulted;
  }
  m_instruction = 0;
  m_state = InstanceState::InCall;
  return EnterStatus::Entered;
}

RunResult Instance::Run(std::uint64_t _stepBudget) noexcept
{
  switch (m_state)
  {
  case InstanceState::Idle:
    return RunResult{.status = RunStatus::NotInCall, .value = 0, .fault = {}};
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

  const std::span<const PCode::FunctionRecord> functions = m_component->Functions();
  const std::uint8_t* const code = m_component->Code().data();
  const std::uint8_t* const constants = m_component->Constants().data();
  std::uint8_t* const memory = m_memory.data();

  // Where the instance is: the function running, its code, its slots and the instruction it has reached.
  std::uint32_t functionNumber = 0;
  const std::uint8_t* functionCode = nullptr;
  std::uint64_t* slots = nullptr;
  std::uint32_t pc = m_instruction;
  const auto bindInnermostFrame = [&]() noexcept
  {
    const Frame& frame = m_frames.back();
    functionNumber = frame.functionNumber;
    functionCode = code + (functions[functionNumber - 1].firstInstruction * PCode::INSTRUCTION_BYTES);
    slots = m_frameSlots.data() + frame.firstSlot;
  };
  bindInnermostFrame();

  std::uint64_t steps = m_stepCount;
  const std::uint64_t pauseAtSteps = SaturatingAdd(steps, _stepBudget);

  // The ways out of the loop. Each leaves the instance as whoever looks at it next must find it.
  const auto fault = [&](FaultKind _kind, std::uint32_t _stopNumber = 0) noexcept
  {
    m_stepCount = steps;
    m_instruction = pc;
    m_state = InstanceState::Faulted;
    m_fault = FaultReport{.kind = _kind, .functionNumber = functionNumber, .instructionIndex = pc, .stopNumber = _stopNumber};
    return RunResult{.status = RunStatus::Faulted, .value = 0, .fault = m_fault};
  };
  // An address of the memory as a place in it. The caller has checked the address.
  const auto at = [memory](std::uint64_t _address) noexcept { return memory + (_address - PCode::MEMORY_BASE_ADDRESS); };

  for (;;)
  {
    // The verifier checked every slot, jump, function and constant this word names, and that a function's last
    // instruction never lets the next one be read. What is checked below is what only a run can know.
    const std::uint64_t word = LoadAt<std::uint64_t>(functionCode + (std::uint64_t{pc} * PCode::INSTRUCTION_BYTES));
    const std::uint16_t a = PCode::FieldA(word);
    const std::uint16_t b = PCode::FieldB(word);
    const std::uint16_t c = PCode::FieldC(word);
    const std::uint32_t k = PCode::FieldK(word);

    ++steps;
    std::uint32_t next = pc + 1;
    bool isCharged = false; // true for an instruction after which the budget is looked at

    switch (static_cast<Opcode>(PCode::OpcodeOf(word)))
    {
    // Moving and constants.
    case Opcode::Mov:
      slots[a] = slots[b];
      break;
    case Opcode::Const32:
      slots[a] = k;
      break;
    case Opcode::Const64:
      slots[a] = SignExtend<std::uint64_t, std::uint32_t>(k);
      break;
    case Opcode::ConstW:
      slots[a] = LoadAt<std::uint64_t>(constants + (std::uint64_t{k} * PCode::CONSTANT_BYTES));
      break;

    // Integer arithmetic. A 32-bit result is assigned as 32 bits, which leaves the slot's upper half zero.
    case Opcode::Add32:
      slots[a] = Low(slots[b]) + Low(slots[c]);
      break;
    case Opcode::Add64:
      slots[a] = slots[b] + slots[c];
      break;
    case Opcode::Sub32:
      slots[a] = Low(slots[b]) - Low(slots[c]);
      break;
    case Opcode::Sub64:
      slots[a] = slots[b] - slots[c];
      break;
    case Opcode::Mul32:
    {
      // The low 32 bits of the product, and not the 64-bit product of the two halves.
      const std::uint32_t product = Low(slots[b]) * Low(slots[c]);
      slots[a] = product;
      break;
    }
    case Opcode::Mul64:
      slots[a] = slots[b] * slots[c];
      break;
    case Opcode::DivS32:
      if (Low(slots[c]) == 0)
      {
        return fault(FaultKind::DivisionByZero);
      }
      slots[a] = DivideSigned<std::uint32_t>(Low(slots[b]), Low(slots[c]));
      break;
    case Opcode::DivS64:
      if (slots[c] == 0)
      {
        return fault(FaultKind::DivisionByZero);
      }
      slots[a] = DivideSigned<std::uint64_t>(slots[b], slots[c]);
      break;
    case Opcode::DivU32:
      if (Low(slots[c]) == 0)
      {
        return fault(FaultKind::DivisionByZero);
      }
      slots[a] = Low(slots[b]) / Low(slots[c]);
      break;
    case Opcode::DivU64:
      if (slots[c] == 0)
      {
        return fault(FaultKind::DivisionByZero);
      }
      slots[a] = slots[b] / slots[c];
      break;
    case Opcode::RemS32:
      if (Low(slots[c]) == 0)
      {
        return fault(FaultKind::DivisionByZero);
      }
      slots[a] = RemainderSigned<std::uint32_t>(Low(slots[b]), Low(slots[c]));
      break;
    case Opcode::RemS64:
      if (slots[c] == 0)
      {
        return fault(FaultKind::DivisionByZero);
      }
      slots[a] = RemainderSigned<std::uint64_t>(slots[b], slots[c]);
      break;
    case Opcode::RemU32:
      if (Low(slots[c]) == 0)
      {
        return fault(FaultKind::DivisionByZero);
      }
      slots[a] = Low(slots[b]) % Low(slots[c]);
      break;
    case Opcode::RemU64:
      if (slots[c] == 0)
      {
        return fault(FaultKind::DivisionByZero);
      }
      slots[a] = slots[b] % slots[c];
      break;
    case Opcode::And32:
      slots[a] = Low(slots[b]) & Low(slots[c]);
      break;
    case Opcode::And64:
      slots[a] = slots[b] & slots[c];
      break;
    case Opcode::Or32:
      slots[a] = Low(slots[b]) | Low(slots[c]);
      break;
    case Opcode::Or64:
      slots[a] = slots[b] | slots[c];
      break;
    case Opcode::Xor32:
      slots[a] = Low(slots[b]) ^ Low(slots[c]);
      break;
    case Opcode::Xor64:
      slots[a] = slots[b] ^ slots[c];
      break;
    case Opcode::Shl32:
      slots[a] = ShiftLeft<std::uint32_t>(Low(slots[b]), slots[c]);
      break;
    case Opcode::Shl64:
      slots[a] = ShiftLeft<std::uint64_t>(slots[b], slots[c]);
      break;
    case Opcode::ShrS32:
      slots[a] = ShiftRightSigned<std::uint32_t>(Low(slots[b]), slots[c]);
      break;
    case Opcode::ShrS64:
      slots[a] = ShiftRightSigned<std::uint64_t>(slots[b], slots[c]);
      break;
    case Opcode::ShrU32:
      slots[a] = ShiftRightUnsigned<std::uint32_t>(Low(slots[b]), slots[c]);
      break;
    case Opcode::ShrU64:
      slots[a] = ShiftRightUnsigned<std::uint64_t>(slots[b], slots[c]);
      break;
    case Opcode::AddI32:
      slots[a] = Low(slots[a]) + k;
      break;
    case Opcode::AddI64:
      slots[a] += SignExtend<std::uint64_t, std::uint32_t>(k);
      break;
    case Opcode::Clz32:
      slots[a] = static_cast<std::uint64_t>(std::countl_zero(Low(slots[b])));
      break;
    case Opcode::Clz64:
      slots[a] = static_cast<std::uint64_t>(std::countl_zero(slots[b]));
      break;
    case Opcode::Ctz32:
      slots[a] = static_cast<std::uint64_t>(std::countr_zero(Low(slots[b])));
      break;
    case Opcode::Ctz64:
      slots[a] = static_cast<std::uint64_t>(std::countr_zero(slots[b]));
      break;
    case Opcode::PopCnt32:
      slots[a] = static_cast<std::uint64_t>(std::popcount(Low(slots[b])));
      break;
    case Opcode::PopCnt64:
      slots[a] = static_cast<std::uint64_t>(std::popcount(slots[b]));
      break;
    case Opcode::MulHS64:
      slots[a] = MultiplyHighSigned(slots[b], slots[c]);
      break;
    case Opcode::MulHU64:
      slots[a] = MultiplyHighUnsigned(slots[b], slots[c]);
      break;

    // Widening.
    case Opcode::SExt8To32:
      slots[a] = SignExtend<std::uint32_t, std::uint8_t>(slots[b]);
      break;
    case Opcode::SExt16To32:
      slots[a] = SignExtend<std::uint32_t, std::uint16_t>(slots[b]);
      break;
    case Opcode::SExt8To64:
      slots[a] = SignExtend<std::uint64_t, std::uint8_t>(slots[b]);
      break;
    case Opcode::SExt16To64:
      slots[a] = SignExtend<std::uint64_t, std::uint16_t>(slots[b]);
      break;
    case Opcode::SExt32To64:
      slots[a] = SignExtend<std::uint64_t, std::uint32_t>(slots[b]);
      break;
    case Opcode::ZExt8:
      slots[a] = static_cast<std::uint8_t>(slots[b]);
      break;
    case Opcode::ZExt16:
      slots[a] = static_cast<std::uint16_t>(slots[b]);
      break;
    case Opcode::ZExt32:
      slots[a] = Low(slots[b]);
      break;

    // Comparing. A comparison with a number that is not a number is false, and so `fne` alone gives 1 for one.
    case Opcode::Eq32:
      slots[a] = Flag(Low(slots[b]) == Low(slots[c]));
      break;
    case Opcode::Eq64:
      slots[a] = Flag(slots[b] == slots[c]);
      break;
    case Opcode::Ne32:
      slots[a] = Flag(Low(slots[b]) != Low(slots[c]));
      break;
    case Opcode::Ne64:
      slots[a] = Flag(slots[b] != slots[c]);
      break;
    case Opcode::LtS32:
      slots[a] = Flag(Signed32(slots[b]) < Signed32(slots[c]));
      break;
    case Opcode::LtS64:
      slots[a] = Flag(Signed64(slots[b]) < Signed64(slots[c]));
      break;
    case Opcode::LtU32:
      slots[a] = Flag(Low(slots[b]) < Low(slots[c]));
      break;
    case Opcode::LtU64:
      slots[a] = Flag(slots[b] < slots[c]);
      break;
    case Opcode::LeS32:
      slots[a] = Flag(Signed32(slots[b]) <= Signed32(slots[c]));
      break;
    case Opcode::LeS64:
      slots[a] = Flag(Signed64(slots[b]) <= Signed64(slots[c]));
      break;
    case Opcode::LeU32:
      slots[a] = Flag(Low(slots[b]) <= Low(slots[c]));
      break;
    case Opcode::LeU64:
      slots[a] = Flag(slots[b] <= slots[c]);
      break;
    case Opcode::FEq32:
      slots[a] = Flag(Float32Of(slots[b]) == Float32Of(slots[c]));
      break;
    case Opcode::FEq64:
      slots[a] = Flag(Float64Of(slots[b]) == Float64Of(slots[c]));
      break;
    case Opcode::FNe32:
      slots[a] = Flag(Float32Of(slots[b]) != Float32Of(slots[c]));
      break;
    case Opcode::FNe64:
      slots[a] = Flag(Float64Of(slots[b]) != Float64Of(slots[c]));
      break;
    case Opcode::FLt32:
      slots[a] = Flag(Float32Of(slots[b]) < Float32Of(slots[c]));
      break;
    case Opcode::FLt64:
      slots[a] = Flag(Float64Of(slots[b]) < Float64Of(slots[c]));
      break;
    case Opcode::FLe32:
      slots[a] = Flag(Float32Of(slots[b]) <= Float32Of(slots[c]));
      break;
    case Opcode::FLe64:
      slots[a] = Flag(Float64Of(slots[b]) <= Float64Of(slots[c]));
      break;

    // Jumps, calls and stopping. Each charges the step counter.
    case Opcode::Jmp:
      next = k;
      isCharged = true;
      break;
    case Opcode::Jz:
      if (slots[a] == 0)
      {
        next = k;
      }
      isCharged = true;
      break;
    case Opcode::Jnz:
      if (slots[a] != 0)
      {
        next = k;
      }
      isCharged = true;
      break;

    case Opcode::Call:
      // Function a, its parameters from the slots at b, its result to c.
      if (!PushFrame(a, slots + b, next, c))
      {
        return fault(FaultKind::FrameSlotsExceeded);
      }
      bindInnermostFrame();
      next = 0;
      isCharged = true;
      break;

    case Opcode::CallP:
    case Opcode::CallPV:
    {
      // The function whose number is in slot a, with b parameters from the slots after a. It must be in the table,
      // take that many, and return a value for `callp` and none for `callpv`: that much keeps the frames sound.
      const std::uint64_t pointer = slots[a];
      const bool returnsValue = static_cast<Opcode>(PCode::OpcodeOf(word)) == Opcode::CallP;
      if (pointer == 0 || pointer > functions.size())
      {
        return fault(FaultKind::BadFunctionPointer);
      }
      const PCode::FunctionRecord& callee = functions[pointer - 1];
      if (callee.parameterCount != b || (callee.returnsValue != 0) != returnsValue)
      {
        return fault(FaultKind::BadFunctionPointer);
      }
      if (!PushFrame(static_cast<std::uint32_t>(pointer), slots + a + 1, next, c))
      {
        return fault(FaultKind::FrameSlotsExceeded);
      }
      bindInnermostFrame();
      next = 0;
      isCharged = true;
      break;
    }

    case Opcode::CallI:
    case Opcode::RetryI:
      // An instance is handed nothing yet, so whatever number the slot after a holds names no handle, and the call
      // is refused before anything is read (Design/Components.md, "Handles and protocol state").
      slots[a] = PCode::MakeResultWord(PCode::Outcome::Rejected, static_cast<std::uint32_t>(PCode::Detail::NoSuchHandle));
      isCharged = true;
      break;

    case Opcode::Ret:
    case Opcode::RetV:
    {
      // `ret` is only in a function that returns a value and `retv` only in one that does not, so the caller's
      // slot is written exactly when its call named one.
      const bool returnsValue = static_cast<Opcode>(PCode::OpcodeOf(word)) == Opcode::Ret;
      const std::uint64_t value = returnsValue ? slots[a] : 0;
      const Frame returning = m_frames.back();
      m_frames.pop_back();
      m_usedSlotCount = returning.firstSlot;
      if (m_frames.empty())
      {
        m_stepCount = steps;
        m_state = InstanceState::Idle;
        return RunResult{.status = RunStatus::Returned, .value = value, .fault = {}};
      }
      bindInnermostFrame();
      if (returnsValue)
      {
        slots[returning.resultSlot] = value;
      }
      next = returning.returnInstruction;
      isCharged = true;
      break;
    }

    case Opcode::Stop:
      return fault(FaultKind::Stopped, k);

    case Opcode::End:
      m_stepCount = steps;
      m_instruction = pc;
      m_state = InstanceState::Ended;
      m_endNumber = k;
      return RunResult{.status = RunStatus::Ended, .value = k, .fault = {}};

    // Memory. The address is slot b and the number c; a sum that wraps is below the memory's start and stops there.
    case Opcode::Ld8U:
    case Opcode::Ld8S:
    {
      const std::uint64_t address = slots[b] + c;
      if (!IsInsideMemory(address, sizeof(std::uint8_t)))
      {
        return fault(FaultKind::OutsideMemory);
      }
      const std::uint8_t value = *at(address);
      slots[a] = static_cast<Opcode>(PCode::OpcodeOf(word)) == Opcode::Ld8U ? value : SignExtend<std::uint64_t, std::uint8_t>(value);
      break;
    }
    case Opcode::Ld16U:
    case Opcode::Ld16S:
    {
      const std::uint64_t address = slots[b] + c;
      if (!IsInsideMemory(address, sizeof(std::uint16_t)))
      {
        return fault(FaultKind::OutsideMemory);
      }
      const std::uint16_t value = LoadAt<std::uint16_t>(at(address));
      slots[a] = static_cast<Opcode>(PCode::OpcodeOf(word)) == Opcode::Ld16U ? value : SignExtend<std::uint64_t, std::uint16_t>(value);
      break;
    }
    case Opcode::Ld32U:
    case Opcode::Ld32S:
    {
      const std::uint64_t address = slots[b] + c;
      if (!IsInsideMemory(address, sizeof(std::uint32_t)))
      {
        return fault(FaultKind::OutsideMemory);
      }
      const std::uint32_t value = LoadAt<std::uint32_t>(at(address));
      slots[a] = static_cast<Opcode>(PCode::OpcodeOf(word)) == Opcode::Ld32U ? value : SignExtend<std::uint64_t, std::uint32_t>(value);
      break;
    }
    case Opcode::Ld64:
    {
      const std::uint64_t address = slots[b] + c;
      if (!IsInsideMemory(address, sizeof(std::uint64_t)))
      {
        return fault(FaultKind::OutsideMemory);
      }
      slots[a] = LoadAt<std::uint64_t>(at(address));
      break;
    }

    // A store is checked against the memory first and against the part that can't be written second, so an address
    // outside the memory is always the first kind of fault.
    case Opcode::St8:
    {
      const std::uint64_t address = slots[b] + c;
      if (!IsInsideMemory(address, sizeof(std::uint8_t)))
      {
        return fault(FaultKind::OutsideMemory);
      }
      if (!IsWritable(address))
      {
        return fault(FaultKind::ReadOnlyMemory);
      }
      StoreAt(at(address), static_cast<std::uint8_t>(slots[a]));
      break;
    }
    case Opcode::St16:
    {
      const std::uint64_t address = slots[b] + c;
      if (!IsInsideMemory(address, sizeof(std::uint16_t)))
      {
        return fault(FaultKind::OutsideMemory);
      }
      if (!IsWritable(address))
      {
        return fault(FaultKind::ReadOnlyMemory);
      }
      StoreAt(at(address), static_cast<std::uint16_t>(slots[a]));
      break;
    }
    case Opcode::St32:
    {
      const std::uint64_t address = slots[b] + c;
      if (!IsInsideMemory(address, sizeof(std::uint32_t)))
      {
        return fault(FaultKind::OutsideMemory);
      }
      if (!IsWritable(address))
      {
        return fault(FaultKind::ReadOnlyMemory);
      }
      StoreAt(at(address), Low(slots[a]));
      break;
    }
    case Opcode::St64:
    {
      const std::uint64_t address = slots[b] + c;
      if (!IsInsideMemory(address, sizeof(std::uint64_t)))
      {
        return fault(FaultKind::OutsideMemory);
      }
      if (!IsWritable(address))
      {
        return fault(FaultKind::ReadOnlyMemory);
      }
      StoreAt(at(address), slots[a]);
      break;
    }

    // The three that work on a block. Each checks its ranges once, before a byte is touched, adds its length to the
    // steps, and with a length of zero touches nothing and never stops, whatever its addresses are.
    case Opcode::Copy:
    {
      const std::uint64_t to = slots[a];
      const std::uint64_t from = slots[b];
      const std::uint64_t byteCount = slots[c];
      isCharged = true;
      if (byteCount == 0)
      {
        break;
      }
      if (!IsInsideMemory(from, byteCount) || !IsInsideMemory(to, byteCount))
      {
        return fault(FaultKind::OutsideMemory);
      }
      if (!IsWritable(to))
      {
        return fault(FaultKind::ReadOnlyMemory);
      }
      // The two may overlap, and the result is what copying through a third place would give.
      std::memmove(at(to), at(from), byteCount);
      steps = SaturatingAdd(steps, byteCount);
      break;
    }
    case Opcode::Fill:
    {
      const std::uint64_t to = slots[a];
      const std::uint64_t byteCount = slots[c];
      isCharged = true;
      if (byteCount == 0)
      {
        break;
      }
      if (!IsInsideMemory(to, byteCount))
      {
        return fault(FaultKind::OutsideMemory);
      }
      if (!IsWritable(to))
      {
        return fault(FaultKind::ReadOnlyMemory);
      }
      std::memset(at(to), static_cast<std::uint8_t>(slots[b]), byteCount);
      steps = SaturatingAdd(steps, byteCount);
      break;
    }
    case Opcode::Compare:
    {
      // The second address is in the slot after b.
      const std::uint64_t first = slots[b];
      const std::uint64_t second = slots[b + 1];
      const std::uint64_t byteCount = slots[c];
      isCharged = true;
      if (byteCount == 0)
      {
        slots[a] = 0;
        break;
      }
      if (!IsInsideMemory(first, byteCount) || !IsInsideMemory(second, byteCount))
      {
        return fault(FaultKind::OutsideMemory);
      }
      // std::memcmp compares as unsigned bytes and says only which way the first difference went.
      const int difference = std::memcmp(at(first), at(second), byteCount);
      slots[a] = difference == 0 ? 0u : (difference > 0 ? 1u : std::numeric_limits<std::uint32_t>::max());
      steps = SaturatingAdd(steps, byteCount);
      break;
    }

    // Floating-point arithmetic: the processor's, with a result that is not a number rewritten to the one pattern.
    case Opcode::FAdd32:
      slots[a] = SlotOfFloat32(Float32Of(slots[b]) + Float32Of(slots[c]));
      break;
    case Opcode::FAdd64:
      slots[a] = SlotOfFloat64(Float64Of(slots[b]) + Float64Of(slots[c]));
      break;
    case Opcode::FSub32:
      slots[a] = SlotOfFloat32(Float32Of(slots[b]) - Float32Of(slots[c]));
      break;
    case Opcode::FSub64:
      slots[a] = SlotOfFloat64(Float64Of(slots[b]) - Float64Of(slots[c]));
      break;
    case Opcode::FMul32:
      slots[a] = SlotOfFloat32(Float32Of(slots[b]) * Float32Of(slots[c]));
      break;
    case Opcode::FMul64:
      slots[a] = SlotOfFloat64(Float64Of(slots[b]) * Float64Of(slots[c]));
      break;
    case Opcode::FDiv32:
      slots[a] = SlotOfFloat32(Float32Of(slots[b]) / Float32Of(slots[c]));
      break;
    case Opcode::FDiv64:
      slots[a] = SlotOfFloat64(Float64Of(slots[b]) / Float64Of(slots[c]));
      break;
    case Opcode::FSqrt32:
      slots[a] = SlotOfFloat32(std::sqrt(Float32Of(slots[b])));
      break;
    case Opcode::FSqrt64:
      slots[a] = SlotOfFloat64(std::sqrt(Float64Of(slots[b])));
      break;

    // Converting. An integer becomes a floating-point number through the signed 64-bit conversion or, for an
    // unsigned 64-bit one, through FloatOfUnsigned64: each rounds once.
    case Opcode::F32To64:
      slots[a] = SlotOfFloat64(static_cast<double>(Float32Of(slots[b])));
      break;
    case Opcode::F64To32:
      slots[a] = SlotOfFloat32(RoundToFloat32(Float64Of(slots[b])));
      break;
    case Opcode::I32SToF32:
      slots[a] = SlotOfFloat32(static_cast<float>(Signed32(slots[b])));
      break;
    case Opcode::I32UToF32:
      slots[a] = SlotOfFloat32(static_cast<float>(static_cast<std::int64_t>(Low(slots[b]))));
      break;
    case Opcode::I64SToF32:
      slots[a] = SlotOfFloat32(static_cast<float>(Signed64(slots[b])));
      break;
    case Opcode::I64UToF32:
      slots[a] = SlotOfFloat32(FloatOfUnsigned64<float>(slots[b]));
      break;
    case Opcode::I32SToF64:
      slots[a] = SlotOfFloat64(static_cast<double>(Signed32(slots[b])));
      break;
    case Opcode::I32UToF64:
      slots[a] = SlotOfFloat64(static_cast<double>(static_cast<std::int64_t>(Low(slots[b]))));
      break;
    case Opcode::I64SToF64:
      slots[a] = SlotOfFloat64(static_cast<double>(Signed64(slots[b])));
      break;
    case Opcode::I64UToF64:
      slots[a] = SlotOfFloat64(FloatOfUnsigned64<double>(slots[b]));
      break;
    case Opcode::F32ToI32S:
      slots[a] = static_cast<std::uint32_t>(SaturateToSigned<std::int32_t>(Float32Of(slots[b])));
      break;
    case Opcode::F32ToI32U:
      slots[a] = SaturateToUnsigned<std::uint32_t>(Float32Of(slots[b]));
      break;
    case Opcode::F32ToI64S:
      slots[a] = static_cast<std::uint64_t>(SaturateToSigned<std::int64_t>(Float32Of(slots[b])));
      break;
    case Opcode::F32ToI64U:
      slots[a] = SaturateToUnsigned<std::uint64_t>(Float32Of(slots[b]));
      break;
    case Opcode::F64ToI32S:
      slots[a] = static_cast<std::uint32_t>(SaturateToSigned<std::int32_t>(Float64Of(slots[b])));
      break;
    case Opcode::F64ToI32U:
      slots[a] = SaturateToUnsigned<std::uint32_t>(Float64Of(slots[b]));
      break;
    case Opcode::F64ToI64S:
      slots[a] = static_cast<std::uint64_t>(SaturateToSigned<std::int64_t>(Float64Of(slots[b])));
      break;
    case Opcode::F64ToI64U:
      slots[a] = SaturateToUnsigned<std::uint64_t>(Float64Of(slots[b]));
      break;
    }

    pc = next;
    if (isCharged && steps >= pauseAtSteps)
    {
      m_stepCount = steps;
      m_instruction = pc;
      return RunResult{.status = RunStatus::Paused, .value = 0, .fault = {}};
    }
  }
}

} // namespace Neuron::Runtime
