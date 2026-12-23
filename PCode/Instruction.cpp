// PCode/Instruction.cpp
#include "pch.h"
#include "PCode/Instruction.h"

#include <array>
#include <cstddef>

namespace Neuron::PCode
{

namespace
{

// Row n is instruction number n + 1, in the order of the tables in Design/Components.md.
constexpr std::array<InstructionInfo, OPCODE_LAST> INSTRUCTIONS{{
  {"mov", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},              // 1
  {"const32", InstructionForm::Constant, FieldUse::Slot, FieldUse::Unused, FieldUse::Unused, ConstantUse::Number},    // 2
  {"const64", InstructionForm::Constant, FieldUse::Slot, FieldUse::Unused, FieldUse::Unused, ConstantUse::Number},    // 3
  {"constw", InstructionForm::Constant, FieldUse::Slot, FieldUse::Unused, FieldUse::Unused, ConstantUse::Entry},      // 4
  {"add32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 5
  {"add64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 6
  {"sub32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 7
  {"sub64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 8
  {"mul32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 9
  {"mul64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 10
  {"divs32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},             // 11
  {"divs64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},             // 12
  {"divu32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},             // 13
  {"divu64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},             // 14
  {"rems32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},             // 15
  {"rems64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},             // 16
  {"remu32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},             // 17
  {"remu64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},             // 18
  {"and32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 19
  {"and64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 20
  {"or32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},               // 21
  {"or64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},               // 22
  {"xor32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 23
  {"xor64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 24
  {"shl32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 25
  {"shl64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 26
  {"shrs32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},             // 27
  {"shrs64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},             // 28
  {"shru32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},             // 29
  {"shru64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},             // 30
  {"addi32", InstructionForm::Constant, FieldUse::Slot, FieldUse::Unused, FieldUse::Unused, ConstantUse::Number},     // 31
  {"addi64", InstructionForm::Constant, FieldUse::Slot, FieldUse::Unused, FieldUse::Unused, ConstantUse::Number},     // 32
  {"clz32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},            // 33
  {"clz64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},            // 34
  {"ctz32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},            // 35
  {"ctz64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},            // 36
  {"popcnt32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},         // 37
  {"popcnt64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},         // 38
  {"mulhs64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},            // 39
  {"mulhu64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},            // 40
  {"sext8to32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},        // 41
  {"sext16to32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},       // 42
  {"sext8to64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},        // 43
  {"sext16to64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},       // 44
  {"sext32to64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},       // 45
  {"zext8", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},            // 46
  {"zext16", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},           // 47
  {"zext32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},           // 48
  {"eq32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},               // 49
  {"eq64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},               // 50
  {"ne32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},               // 51
  {"ne64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},               // 52
  {"lts32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 53
  {"lts64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 54
  {"ltu32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 55
  {"ltu64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 56
  {"les32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 57
  {"les64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 58
  {"leu32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 59
  {"leu64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 60
  {"feq32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 61
  {"feq64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 62
  {"fne32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 63
  {"fne64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 64
  {"flt32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 65
  {"flt64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 66
  {"fle32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 67
  {"fle64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},              // 68
  {"jmp", InstructionForm::Constant, FieldUse::Unused, FieldUse::Unused, FieldUse::Unused, ConstantUse::Jump},        // 69
  {"jz", InstructionForm::Constant, FieldUse::Slot, FieldUse::Unused, FieldUse::Unused, ConstantUse::Jump},           // 70
  {"jnz", InstructionForm::Constant, FieldUse::Slot, FieldUse::Unused, FieldUse::Unused, ConstantUse::Jump},          // 71
  {"call", InstructionForm::Fields, FieldUse::Function, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},           // 72
  {"callp", InstructionForm::Fields, FieldUse::Slot, FieldUse::Number, FieldUse::Slot, ConstantUse::None},            // 73
  {"callpv", InstructionForm::Fields, FieldUse::Slot, FieldUse::Number, FieldUse::Unused, ConstantUse::None},         // 74
  {"calli", InstructionForm::Constant, FieldUse::Slot, FieldUse::Unused, FieldUse::Unused, ConstantUse::Operation},   // 75
  {"retryi", InstructionForm::Constant, FieldUse::Slot, FieldUse::Unused, FieldUse::Unused, ConstantUse::Operation},  // 76
  {"ret", InstructionForm::Fields, FieldUse::Slot, FieldUse::Unused, FieldUse::Unused, ConstantUse::None},            // 77
  {"retv", InstructionForm::Fields, FieldUse::Unused, FieldUse::Unused, FieldUse::Unused, ConstantUse::None},         // 78
  {"stop", InstructionForm::Constant, FieldUse::Unused, FieldUse::Unused, FieldUse::Unused, ConstantUse::Number},     // 79
  {"end", InstructionForm::Fields, FieldUse::Slot, FieldUse::Unused, FieldUse::Unused, ConstantUse::None},            // 80
  {"ld8u", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Number, ConstantUse::None},             // 81
  {"ld8s", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Number, ConstantUse::None},             // 82
  {"ld16u", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Number, ConstantUse::None},            // 83
  {"ld16s", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Number, ConstantUse::None},            // 84
  {"ld32u", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Number, ConstantUse::None},            // 85
  {"ld32s", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Number, ConstantUse::None},            // 86
  {"ld64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Number, ConstantUse::None},             // 87
  {"st8", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Number, ConstantUse::None},              // 88
  {"st16", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Number, ConstantUse::None},             // 89
  {"st32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Number, ConstantUse::None},             // 90
  {"st64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Number, ConstantUse::None},             // 91
  {"copy", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},               // 92
  {"fill", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},               // 93
  {"compare", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},            // 94
  {"fadd32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},             // 95
  {"fadd64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},             // 96
  {"fsub32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},             // 97
  {"fsub64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},             // 98
  {"fmul32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},             // 99
  {"fmul64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},             // 100
  {"fdiv32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},             // 101
  {"fdiv64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Slot, ConstantUse::None},             // 102
  {"fsqrt32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},          // 103
  {"fsqrt64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},          // 104
  {"f32to64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},          // 105
  {"f64to32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},          // 106
  {"i32stof32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},        // 107
  {"i32utof32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},        // 108
  {"i64stof32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},        // 109
  {"i64utof32", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},        // 110
  {"i32stof64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},        // 111
  {"i32utof64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},        // 112
  {"i64stof64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},        // 113
  {"i64utof64", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},        // 114
  {"f32toi32s", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},        // 115
  {"f32toi32u", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},        // 116
  {"f32toi64s", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},        // 117
  {"f32toi64u", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},        // 118
  {"f64toi32s", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},        // 119
  {"f64toi32u", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},        // 120
  {"f64toi64s", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},        // 121
  {"f64toi64u", InstructionForm::Fields, FieldUse::Slot, FieldUse::Slot, FieldUse::Unused, ConstantUse::None},        // 122
  {"lookupi", InstructionForm::Constant, FieldUse::Slot, FieldUse::Unused, FieldUse::Unused, ConstantUse::Operation}, // 123
}};

} // namespace

const InstructionInfo* FindInstruction(std::uint16_t _opcode) noexcept
{
  if (_opcode < OPCODE_FIRST || _opcode > OPCODE_LAST)
  {
    return nullptr;
  }
  return &INSTRUCTIONS[static_cast<std::size_t>(_opcode) - OPCODE_FIRST];
}

bool FindOpcode(std::string_view _name, Opcode& _outOpcode) noexcept
{
  for (std::size_t index = 0; index < INSTRUCTIONS.size(); ++index)
  {
    if (INSTRUCTIONS[index].name == _name)
    {
      _outOpcode = static_cast<Opcode>(index + OPCODE_FIRST);
      return true;
    }
  }
  return false;
}

} // namespace Neuron::PCode
