// Tests/CryptoTests/StepObserver.cpp
//
// Written from the Intel 64 manual, volume 2: chapter 2 for the prefixes, ModRM and SIB, and appendix A for which opcodes
// have a ModRM byte.
#include "pch.h"
#include "Tests/CryptoTests/StepObserver.h"

#include <bit>
#include <cstring>

namespace Neuron::CryptoTests
{

namespace
{

enum class OpcodeMap
{
  OneByte,
  TwoByte,
  ThreeByte
};

struct Instruction
{
  const std::uint8_t* afterOpcode = nullptr;
  OpcodeMap map = OpcodeMap::OneByte;
  std::uint8_t opcode = 0;
  bool isWide = false;
  bool isHalf = false;
  bool isVector = false;
  // REX.B and REX.X, or what VEX and EVEX hold in their place, as the 8 they add to a register's number.
  std::uint32_t baseHigh = 0;
  std::uint32_t indexHigh = 0;
};

bool IsLegacyPrefix(std::uint8_t _byte) noexcept
{
  switch (_byte)
  {
  case 0x26:
  case 0x2E:
  case 0x36:
  case 0x3E:
  case 0x64:
  case 0x65:
  case 0x66:
  case 0x67:
  case 0xF0:
  case 0xF2:
  case 0xF3:
    return true;
  default:
    return false;
  }
}

// VEX and EVEX hold the high bits inverted.
void TakeInvertedHighBits(std::uint8_t _byte, Instruction& _outInstruction) noexcept
{
  _outInstruction.indexHigh = (_byte & 0x40u) == 0 ? 8u : 0u;
  _outInstruction.baseHigh = (_byte & 0x20u) == 0 ? 8u : 0u;
}

Instruction ReadInstruction(const std::uint8_t* _bytes) noexcept
{
  Instruction instruction;
  const std::uint8_t* next = _bytes;
  while (IsLegacyPrefix(*next))
  {
    instruction.isHalf = instruction.isHalf || *next == 0x66;
    ++next;
  }
  if (*next == 0xC5)
  {
    instruction.isVector = true;
    instruction.map = OpcodeMap::TwoByte;
    instruction.opcode = next[2];
    instruction.afterOpcode = next + 3;
    return instruction;
  }
  if (*next == 0xC4 || *next == 0x62)
  {
    const std::size_t prefixBytes = *next == 0xC4 ? 3 : 4;
    instruction.isVector = true;
    TakeInvertedHighBits(next[1], instruction);
    instruction.map = (next[1] & 0x07u) == 1 ? OpcodeMap::TwoByte : OpcodeMap::ThreeByte;
    instruction.opcode = next[prefixBytes];
    instruction.afterOpcode = next + prefixBytes + 1;
    return instruction;
  }
  if ((*next & 0xF0u) == 0x40)
  {
    instruction.isWide = (*next & 0x08u) != 0;
    instruction.indexHigh = (*next & 0x02u) != 0 ? 8u : 0u;
    instruction.baseHigh = (*next & 0x01u) != 0 ? 8u : 0u;
    ++next;
  }
  if (*next == 0x0F)
  {
    ++next;
    instruction.map = OpcodeMap::TwoByte;
    if (*next == 0x38 || *next == 0x3A)
    {
      ++next;
      instruction.map = OpcodeMap::ThreeByte;
    }
  }
  instruction.opcode = *next;
  instruction.afterOpcode = next + 1;
  return instruction;
}

bool HasModRm(const Instruction& _instruction) noexcept
{
  const std::uint32_t opcode = _instruction.opcode;
  const std::uint32_t row = opcode >> 4u;
  const std::uint32_t column = opcode & 0x0Fu;
  switch (_instruction.map)
  {
  case OpcodeMap::ThreeByte:
    return true;
  case OpcodeMap::TwoByte:
    if (_instruction.isVector)
    {
      return opcode != 0x77;
    }
    // System instructions, the time-stamp counter's row, emms, the jumps, push and pop of fs and gs, cpuid, bswap.
    return !((opcode >= 0x04 && opcode <= 0x0B) || opcode == 0x0E || row == 0x3 || opcode == 0x77 || row == 0x8 ||
             ((row == 0xA) && (column <= 2 || (column >= 8 && column <= 0xA))) || (row == 0xC && column >= 8));
  case OpcodeMap::OneByte:
    break;
  }
  if (row < 0x4)
  {
    return (column & 0x7u) < 4;
  }
  switch (row)
  {
  case 0x6:
    return opcode == 0x63 || opcode == 0x69 || opcode == 0x6B;
  case 0x8:
    return true;
  case 0xC:
    return column <= 1 || column == 6 || column == 7;
  case 0xD:
    return column <= 3 || column >= 8;
  case 0xF:
    return column == 6 || column == 7 || column >= 0xE;
  default:
    return false;
  }
}

// movs, cmps, stos, lods and scas, which take their addresses from rsi and rdi.
bool IsString(const Instruction& _instruction) noexcept
{
  const std::uint8_t opcode = _instruction.opcode;
  return _instruction.map == OpcodeMap::OneByte && ((opcode >= 0xA4 && opcode <= 0xA7) || (opcode >= 0xAA && opcode <= 0xAF));
}

// lea works an address out and goes nowhere with it, and compilers do sums with it. The long nop has an address too.
bool UsesNoMemory(const Instruction& _instruction) noexcept
{
  return !_instruction.isVector && ((_instruction.map == OpcodeMap::OneByte && _instruction.opcode == 0x8D) ||
                                    (_instruction.map == OpcodeMap::TwoByte && _instruction.opcode == 0x1F));
}

std::uint64_t Fold(std::uint64_t _folded, std::uint64_t _value) noexcept
{
  // FNV-1a's prime. It only has to keep different steps apart, against nobody who tries to make them agree.
  return std::rotl((_folded ^ _value) * 0x100000001B3u, 23);
}

std::int64_t ReadDisplacement(const std::uint8_t* _bytes, std::uint32_t _mode) noexcept
{
  if (_mode == 1)
  {
    return std::bit_cast<std::int8_t>(*_bytes);
  }
  std::int32_t displacement = 0;
  if (_mode == 2)
  {
    std::memcpy(&displacement, _bytes, sizeof(displacement));
  }
  return displacement;
}

struct MemoryOperand
{
  // Zero for an address relative to the instruction, which can't vary.
  std::uint64_t address = 0;
  bool isRelative = false;
};

MemoryOperand ReadMemoryOperand(const Instruction& _instruction, const ProcessorState& _state) noexcept
{
  const std::uint32_t modRm = *_instruction.afterOpcode;
  const std::uint32_t mode = modRm >> 6u;
  const std::uint32_t low = modRm & 0x7u;
  const std::uint8_t* next = _instruction.afterOpcode + 1;
  if (low != 4)
  {
    if (mode == 0 && low == 5)
    {
      return {.address = 0, .isRelative = true};
    }
    return {.address = _state.registers[low + _instruction.baseHigh] + static_cast<std::uint64_t>(ReadDisplacement(next, mode))};
  }
  const std::uint32_t sib = *next++;
  const std::uint32_t index = ((sib >> 3u) & 0x7u) + _instruction.indexHigh;
  const std::uint32_t base = sib & 0x7u;
  std::uint64_t address = 0;
  // Register 4 as an index says that there is none.
  if (index != 4)
  {
    address = _state.registers[index] << (sib >> 6u);
  }
  if (base == 5 && mode == 0)
  {
    return {.address = address + static_cast<std::uint64_t>(ReadDisplacement(next, 2))};
  }
  return {.address = address + _state.registers[base + _instruction.baseHigh] + static_cast<std::uint64_t>(ReadDisplacement(next, mode))};
}

bool IsDivision(const Instruction& _instruction) noexcept
{
  return _instruction.map == OpcodeMap::OneByte && (_instruction.opcode == 0xF6 || _instruction.opcode == 0xF7) &&
         ((std::uint32_t{*_instruction.afterOpcode} >> 3u) & 0x7u) >= 6;
}

std::size_t DivisorBytes(const Instruction& _instruction) noexcept
{
  if (_instruction.opcode == 0xF6)
  {
    return 1;
  }
  if (_instruction.isWide)
  {
    return 8;
  }
  return _instruction.isHalf ? 2 : 4;
}

std::uint64_t LowBytes(std::uint64_t _value, std::size_t _byteCount) noexcept
{
  return _byteCount == 8 ? _value : _value & ((std::uint64_t{1} << (8 * _byteCount)) - 1);
}

// The numbers a division works on: rdx and rax hold the dividend, but for a division by a byte, which takes ax.
std::uint64_t FoldDivision(std::uint64_t _folded, const Instruction& _instruction, const MemoryOperand& _memory,
                           const ProcessorState& _state) noexcept
{
  const std::size_t byteCount = DivisorBytes(_instruction);
  const std::uint32_t modRm = *_instruction.afterOpcode;
  std::uint64_t divisor = 0;
  if ((modRm >> 6u) == 3)
  {
    divisor = LowBytes(_state.registers[(modRm & 0x7u) + _instruction.baseHigh], byteCount);
  }
  else if (!_memory.isRelative)
  {
    std::memcpy(&divisor, std::bit_cast<const void*>(_memory.address), byteCount);
  }
  const std::uint64_t low = LowBytes(_state.registers[0], byteCount == 1 ? 2 : byteCount);
  const std::uint64_t high = byteCount == 1 ? 0 : LowBytes(_state.registers[2], byteCount);
  return Fold(Fold(Fold(_folded, low), high), divisor);
}

} // namespace

Step ObserveStep(const ProcessorState& _state) noexcept
{
  Step step{.instruction = _state.instructionPointer};
  const Instruction instruction = ReadInstruction(std::bit_cast<const std::uint8_t*>(_state.instructionPointer));
  if (IsString(instruction))
  {
    step.data = Fold(Fold(1, _state.registers[6]), _state.registers[7]);
    return step;
  }
  if (!HasModRm(instruction) || UsesNoMemory(instruction))
  {
    return step;
  }
  MemoryOperand memory;
  if ((std::uint32_t{*instruction.afterOpcode} >> 6u) != 3)
  {
    memory = ReadMemoryOperand(instruction, _state);
    step.data = memory.isRelative ? 0 : Fold(1, memory.address);
  }
  if (IsDivision(instruction))
  {
    step.data = FoldDivision(step.data, instruction, memory, _state);
  }
  return step;
}

} // namespace Neuron::CryptoTests
