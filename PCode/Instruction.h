// PCode/Instruction.h
//
// The instruction word and what each instruction does with its fields (Design/Components.md, "The P-code machine"
// and "The instructions"). An instruction is one 64-bit word, little-endian, in one of two forms:
//
//   bits  0-15  the opcode
//   bits 16-31  field a
//   bits 32-47  field b        or   bits 32-63  the constant k
//   bits 48-63  field c
//
// The verifier, the interpreter and the assembler all read this one table, so it has one source. That also means it
// proves nothing about itself: PCodeTests writes every row out a second time.
#pragma once

#include "PCode/Opcode.h"

#include <cstdint>
#include <string_view>

namespace Neuron::PCode
{

enum class InstructionForm : std::uint8_t
{
  Fields,  // a, b and c
  Constant // a and k
};

/// What a 16-bit field holds. A field an instruction does not use is zero, and the verifier checks that.
enum class FieldUse : std::uint8_t
{
  Unused,
  Slot,    // a slot of the function's frame
  Number,  // a number written in the instruction: a count of parameters, an offset
  Function // the number of a function, from 1
};

/// What the 32-bit constant holds, in the form that has one.
enum class ConstantUse : std::uint8_t
{
  None,     // the form with three fields
  Number,   // a number
  Jump,     // the index of an instruction in the same function
  Entry,    // the index of an entry of the constants section
  Operation // an interface's place, times 65,536, plus an operation's number
};

/// One row of the design's tables. Three instructions say more than a row can, and the verifier knows them by name:
/// `call`, whose b and c are slots only when the function called has parameters or a result and zero otherwise; and
/// `callp`, `callpv`, `calli`, `retryi` and `compare`, which read further slots after one they name.
struct InstructionInfo
{
  std::string_view name;
  InstructionForm form;
  FieldUse a;
  FieldUse b;
  FieldUse c;
  ConstantUse k;
};

/// The row for an opcode, or null for a number that is not an instruction.
[[nodiscard]] const InstructionInfo* FindInstruction(std::uint16_t _opcode) noexcept;

/// The opcode with this name, as the text form spells it. False when there is none.
[[nodiscard]] bool FindOpcode(std::string_view _name, Opcode& _outOpcode) noexcept;

[[nodiscard]] constexpr std::uint16_t OpcodeOf(std::uint64_t _word) noexcept
{
  return static_cast<std::uint16_t>(_word & 0xFFFFu);
}

[[nodiscard]] constexpr std::uint16_t FieldA(std::uint64_t _word) noexcept
{
  return static_cast<std::uint16_t>((_word >> 16u) & 0xFFFFu);
}

[[nodiscard]] constexpr std::uint16_t FieldB(std::uint64_t _word) noexcept
{
  return static_cast<std::uint16_t>((_word >> 32u) & 0xFFFFu);
}

[[nodiscard]] constexpr std::uint16_t FieldC(std::uint64_t _word) noexcept
{
  return static_cast<std::uint16_t>((_word >> 48u) & 0xFFFFu);
}

[[nodiscard]] constexpr std::uint32_t FieldK(std::uint64_t _word) noexcept
{
  return static_cast<std::uint32_t>(_word >> 32u);
}

[[nodiscard]] constexpr std::uint64_t MakeFieldsWord(Opcode _opcode, std::uint16_t _a, std::uint16_t _b, std::uint16_t _c) noexcept
{
  return static_cast<std::uint64_t>(_opcode) | (static_cast<std::uint64_t>(_a) << 16u) | (static_cast<std::uint64_t>(_b) << 32u) |
         (static_cast<std::uint64_t>(_c) << 48u);
}

[[nodiscard]] constexpr std::uint64_t MakeConstantWord(Opcode _opcode, std::uint16_t _a, std::uint32_t _k) noexcept
{
  return static_cast<std::uint64_t>(_opcode) | (static_cast<std::uint64_t>(_a) << 16u) | (static_cast<std::uint64_t>(_k) << 32u);
}

} // namespace Neuron::PCode
