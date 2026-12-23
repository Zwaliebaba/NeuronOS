// Tests/PCodeTests/InstructionTests.cpp
//
// Every instruction's number, name and fields, written out a second time (Design/Components.md, "The compiler": the
// assembler shares the runtime's headers, so it proves nothing about the numbers in them). The rows below were taken
// from the tables in Design/Components.md, not from PCode/Opcode.h, and a test here fails when either moves.
#include "pch.h"
#include "PCode/Instruction.h"
#include "PCode/Opcode.h"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::PCodeTests
{

namespace
{

struct ExpectedInstruction
{
  PCode::Opcode opcode;
  std::uint16_t number;
  std::string_view name;
  std::string_view fields; // as the design's table shows them
};

constexpr std::array<ExpectedInstruction, 123> EXPECTED{{
  {PCode::Opcode::Mov, 1, "mov", "a b"},
  {PCode::Opcode::Const32, 2, "const32", "a k"},
  {PCode::Opcode::Const64, 3, "const64", "a k"},
  {PCode::Opcode::ConstW, 4, "constw", "a k"},
  {PCode::Opcode::Add32, 5, "add32", "a b c"},
  {PCode::Opcode::Add64, 6, "add64", "a b c"},
  {PCode::Opcode::Sub32, 7, "sub32", "a b c"},
  {PCode::Opcode::Sub64, 8, "sub64", "a b c"},
  {PCode::Opcode::Mul32, 9, "mul32", "a b c"},
  {PCode::Opcode::Mul64, 10, "mul64", "a b c"},
  {PCode::Opcode::DivS32, 11, "divs32", "a b c"},
  {PCode::Opcode::DivS64, 12, "divs64", "a b c"},
  {PCode::Opcode::DivU32, 13, "divu32", "a b c"},
  {PCode::Opcode::DivU64, 14, "divu64", "a b c"},
  {PCode::Opcode::RemS32, 15, "rems32", "a b c"},
  {PCode::Opcode::RemS64, 16, "rems64", "a b c"},
  {PCode::Opcode::RemU32, 17, "remu32", "a b c"},
  {PCode::Opcode::RemU64, 18, "remu64", "a b c"},
  {PCode::Opcode::And32, 19, "and32", "a b c"},
  {PCode::Opcode::And64, 20, "and64", "a b c"},
  {PCode::Opcode::Or32, 21, "or32", "a b c"},
  {PCode::Opcode::Or64, 22, "or64", "a b c"},
  {PCode::Opcode::Xor32, 23, "xor32", "a b c"},
  {PCode::Opcode::Xor64, 24, "xor64", "a b c"},
  {PCode::Opcode::Shl32, 25, "shl32", "a b c"},
  {PCode::Opcode::Shl64, 26, "shl64", "a b c"},
  {PCode::Opcode::ShrS32, 27, "shrs32", "a b c"},
  {PCode::Opcode::ShrS64, 28, "shrs64", "a b c"},
  {PCode::Opcode::ShrU32, 29, "shru32", "a b c"},
  {PCode::Opcode::ShrU64, 30, "shru64", "a b c"},
  {PCode::Opcode::AddI32, 31, "addi32", "a k"},
  {PCode::Opcode::AddI64, 32, "addi64", "a k"},
  {PCode::Opcode::Clz32, 33, "clz32", "a b"},
  {PCode::Opcode::Clz64, 34, "clz64", "a b"},
  {PCode::Opcode::Ctz32, 35, "ctz32", "a b"},
  {PCode::Opcode::Ctz64, 36, "ctz64", "a b"},
  {PCode::Opcode::PopCnt32, 37, "popcnt32", "a b"},
  {PCode::Opcode::PopCnt64, 38, "popcnt64", "a b"},
  {PCode::Opcode::MulHS64, 39, "mulhs64", "a b c"},
  {PCode::Opcode::MulHU64, 40, "mulhu64", "a b c"},
  {PCode::Opcode::SExt8To32, 41, "sext8to32", "a b"},
  {PCode::Opcode::SExt16To32, 42, "sext16to32", "a b"},
  {PCode::Opcode::SExt8To64, 43, "sext8to64", "a b"},
  {PCode::Opcode::SExt16To64, 44, "sext16to64", "a b"},
  {PCode::Opcode::SExt32To64, 45, "sext32to64", "a b"},
  {PCode::Opcode::ZExt8, 46, "zext8", "a b"},
  {PCode::Opcode::ZExt16, 47, "zext16", "a b"},
  {PCode::Opcode::ZExt32, 48, "zext32", "a b"},
  {PCode::Opcode::Eq32, 49, "eq32", "a b c"},
  {PCode::Opcode::Eq64, 50, "eq64", "a b c"},
  {PCode::Opcode::Ne32, 51, "ne32", "a b c"},
  {PCode::Opcode::Ne64, 52, "ne64", "a b c"},
  {PCode::Opcode::LtS32, 53, "lts32", "a b c"},
  {PCode::Opcode::LtS64, 54, "lts64", "a b c"},
  {PCode::Opcode::LtU32, 55, "ltu32", "a b c"},
  {PCode::Opcode::LtU64, 56, "ltu64", "a b c"},
  {PCode::Opcode::LeS32, 57, "les32", "a b c"},
  {PCode::Opcode::LeS64, 58, "les64", "a b c"},
  {PCode::Opcode::LeU32, 59, "leu32", "a b c"},
  {PCode::Opcode::LeU64, 60, "leu64", "a b c"},
  {PCode::Opcode::FEq32, 61, "feq32", "a b c"},
  {PCode::Opcode::FEq64, 62, "feq64", "a b c"},
  {PCode::Opcode::FNe32, 63, "fne32", "a b c"},
  {PCode::Opcode::FNe64, 64, "fne64", "a b c"},
  {PCode::Opcode::FLt32, 65, "flt32", "a b c"},
  {PCode::Opcode::FLt64, 66, "flt64", "a b c"},
  {PCode::Opcode::FLe32, 67, "fle32", "a b c"},
  {PCode::Opcode::FLe64, 68, "fle64", "a b c"},
  {PCode::Opcode::Jmp, 69, "jmp", "k"},
  {PCode::Opcode::Jz, 70, "jz", "a k"},
  {PCode::Opcode::Jnz, 71, "jnz", "a k"},
  {PCode::Opcode::Call, 72, "call", "a b c"},
  {PCode::Opcode::CallP, 73, "callp", "a b c"},
  {PCode::Opcode::CallPV, 74, "callpv", "a b"},
  {PCode::Opcode::CallI, 75, "calli", "a k"},
  {PCode::Opcode::RetryI, 76, "retryi", "a k"},
  {PCode::Opcode::Ret, 77, "ret", "a"},
  {PCode::Opcode::RetV, 78, "retv", ""},
  {PCode::Opcode::Stop, 79, "stop", "k"},
  {PCode::Opcode::End, 80, "end", "a"},
  {PCode::Opcode::Ld8U, 81, "ld8u", "a b n"},
  {PCode::Opcode::Ld8S, 82, "ld8s", "a b n"},
  {PCode::Opcode::Ld16U, 83, "ld16u", "a b n"},
  {PCode::Opcode::Ld16S, 84, "ld16s", "a b n"},
  {PCode::Opcode::Ld32U, 85, "ld32u", "a b n"},
  {PCode::Opcode::Ld32S, 86, "ld32s", "a b n"},
  {PCode::Opcode::Ld64, 87, "ld64", "a b n"},
  {PCode::Opcode::St8, 88, "st8", "a b n"},
  {PCode::Opcode::St16, 89, "st16", "a b n"},
  {PCode::Opcode::St32, 90, "st32", "a b n"},
  {PCode::Opcode::St64, 91, "st64", "a b n"},
  {PCode::Opcode::Copy, 92, "copy", "a b c"},
  {PCode::Opcode::Fill, 93, "fill", "a b c"},
  {PCode::Opcode::Compare, 94, "compare", "a b c"},
  {PCode::Opcode::FAdd32, 95, "fadd32", "a b c"},
  {PCode::Opcode::FAdd64, 96, "fadd64", "a b c"},
  {PCode::Opcode::FSub32, 97, "fsub32", "a b c"},
  {PCode::Opcode::FSub64, 98, "fsub64", "a b c"},
  {PCode::Opcode::FMul32, 99, "fmul32", "a b c"},
  {PCode::Opcode::FMul64, 100, "fmul64", "a b c"},
  {PCode::Opcode::FDiv32, 101, "fdiv32", "a b c"},
  {PCode::Opcode::FDiv64, 102, "fdiv64", "a b c"},
  {PCode::Opcode::FSqrt32, 103, "fsqrt32", "a b"},
  {PCode::Opcode::FSqrt64, 104, "fsqrt64", "a b"},
  {PCode::Opcode::F32To64, 105, "f32to64", "a b"},
  {PCode::Opcode::F64To32, 106, "f64to32", "a b"},
  {PCode::Opcode::I32SToF32, 107, "i32stof32", "a b"},
  {PCode::Opcode::I32UToF32, 108, "i32utof32", "a b"},
  {PCode::Opcode::I64SToF32, 109, "i64stof32", "a b"},
  {PCode::Opcode::I64UToF32, 110, "i64utof32", "a b"},
  {PCode::Opcode::I32SToF64, 111, "i32stof64", "a b"},
  {PCode::Opcode::I32UToF64, 112, "i32utof64", "a b"},
  {PCode::Opcode::I64SToF64, 113, "i64stof64", "a b"},
  {PCode::Opcode::I64UToF64, 114, "i64utof64", "a b"},
  {PCode::Opcode::F32ToI32S, 115, "f32toi32s", "a b"},
  {PCode::Opcode::F32ToI32U, 116, "f32toi32u", "a b"},
  {PCode::Opcode::F32ToI64S, 117, "f32toi64s", "a b"},
  {PCode::Opcode::F32ToI64U, 118, "f32toi64u", "a b"},
  {PCode::Opcode::F64ToI32S, 119, "f64toi32s", "a b"},
  {PCode::Opcode::F64ToI32U, 120, "f64toi32u", "a b"},
  {PCode::Opcode::F64ToI64S, 121, "f64toi64s", "a b"},
  {PCode::Opcode::F64ToI64U, 122, "f64toi64u", "a b"},
  {PCode::Opcode::LookUpI, 123, "lookupi", "a k"},
}};

// The fields a row uses, spelled as the design's tables spell them: `n` is a number in the third field.
std::string FieldsOf(const PCode::InstructionInfo& _info)
{
  std::string fields;
  const auto add = [&fields](std::string_view _letter)
  {
    if (!fields.empty())
    {
      fields += ' ';
    }
    fields += _letter;
  };
  if (_info.a != PCode::FieldUse::Unused)
  {
    add("a");
  }
  if (_info.form == PCode::InstructionForm::Constant)
  {
    add("k");
    return fields;
  }
  if (_info.b != PCode::FieldUse::Unused)
  {
    add("b");
  }
  if (_info.c != PCode::FieldUse::Unused)
  {
    add(_info.c == PCode::FieldUse::Number ? "n" : "c");
  }
  return fields;
}

const PCode::InstructionInfo& InfoOf(PCode::Opcode _opcode)
{
  const PCode::InstructionInfo* info = PCode::FindInstruction(static_cast<std::uint16_t>(_opcode));
  Assert::IsTrue(info != nullptr);
  return *info;
}

} // namespace

TEST_CLASS(InstructionTests)
{
public:
  TEST_METHOD(EveryInstructionHasItsNumberNameAndFields)
  {
    std::uint16_t expectedNumber = 1;
    for (const ExpectedInstruction& expected : EXPECTED)
    {
      Assert::IsTrue(expected.number == expectedNumber);
      Assert::IsTrue(static_cast<std::uint16_t>(expected.opcode) == expected.number);
      const PCode::InstructionInfo* info = PCode::FindInstruction(expected.number);
      Assert::IsTrue(info != nullptr);
      Assert::IsTrue(info->name == expected.name);
      Assert::IsTrue(FieldsOf(*info) == expected.fields);
      // A form with a constant has no b or c, and the other form has no constant.
      const bool hasConstant = info->form == PCode::InstructionForm::Constant;
      Assert::IsTrue(hasConstant == (info->k != PCode::ConstantUse::None));
      Assert::IsTrue(!hasConstant || (info->b == PCode::FieldUse::Unused && info->c == PCode::FieldUse::Unused));
      ++expectedNumber;
    }
    Assert::IsTrue(expectedNumber == 124);
  }

  TEST_METHOD(ThereAre123AndZeroIsNotOne)
  {
    Assert::IsTrue(PCode::OPCODE_FIRST == 1);
    Assert::IsTrue(PCode::OPCODE_LAST == 123);
    Assert::IsTrue(PCode::FindInstruction(0) == nullptr);
    Assert::IsTrue(PCode::FindInstruction(124) == nullptr);
    Assert::IsTrue(PCode::FindInstruction(0xFFFF) == nullptr);
  }

  TEST_METHOD(EveryNameFindsItsOpcode)
  {
    for (const ExpectedInstruction& expected : EXPECTED)
    {
      PCode::Opcode opcode = PCode::Opcode::Mov;
      Assert::IsTrue(PCode::FindOpcode(expected.name, opcode));
      Assert::IsTrue(opcode == expected.opcode);
    }
    PCode::Opcode opcode = PCode::Opcode::End;
    Assert::IsFalse(PCode::FindOpcode("", opcode));
    Assert::IsFalse(PCode::FindOpcode("MOV", opcode));
    Assert::IsFalse(PCode::FindOpcode("mov ", opcode));
    Assert::IsFalse(PCode::FindOpcode("jgt", opcode));
    Assert::IsTrue(opcode == PCode::Opcode::End);
  }

  TEST_METHOD(FieldsThatAreNotSlots)
  {
    using PCode::FieldUse;
    using PCode::Opcode;
    Assert::IsTrue(InfoOf(Opcode::Call).a == FieldUse::Function);
    Assert::IsTrue(InfoOf(Opcode::Call).b == FieldUse::Slot);
    Assert::IsTrue(InfoOf(Opcode::Call).c == FieldUse::Slot);
    Assert::IsTrue(InfoOf(Opcode::CallP).a == FieldUse::Slot);
    Assert::IsTrue(InfoOf(Opcode::CallP).b == FieldUse::Number);
    Assert::IsTrue(InfoOf(Opcode::CallP).c == FieldUse::Slot);
    Assert::IsTrue(InfoOf(Opcode::CallPV).a == FieldUse::Slot);
    Assert::IsTrue(InfoOf(Opcode::CallPV).b == FieldUse::Number);
    for (const Opcode opcode : {Opcode::Ld8U, Opcode::Ld8S, Opcode::Ld16U, Opcode::Ld16S, Opcode::Ld32U, Opcode::Ld32S, Opcode::Ld64,
                                Opcode::St8, Opcode::St16, Opcode::St32, Opcode::St64})
    {
      Assert::IsTrue(InfoOf(opcode).a == FieldUse::Slot);
      Assert::IsTrue(InfoOf(opcode).b == FieldUse::Slot);
      Assert::IsTrue(InfoOf(opcode).c == FieldUse::Number);
    }
    // Everywhere else a field that is used is a slot.
    for (const ExpectedInstruction& expected : EXPECTED)
    {
      const PCode::InstructionInfo& info = InfoOf(expected.opcode);
      const bool isCall = expected.opcode == Opcode::Call || expected.opcode == Opcode::CallP || expected.opcode == Opcode::CallPV;
      if (!isCall)
      {
        Assert::IsTrue(info.a == FieldUse::Slot || info.a == FieldUse::Unused);
        Assert::IsTrue(info.b == FieldUse::Slot || info.b == FieldUse::Unused);
        Assert::IsTrue(info.c != FieldUse::Function);
      }
    }
  }

  TEST_METHOD(WhatEachConstantIs)
  {
    using PCode::ConstantUse;
    using PCode::Opcode;
    for (const Opcode opcode : {Opcode::Const32, Opcode::Const64, Opcode::AddI32, Opcode::AddI64, Opcode::Stop})
    {
      Assert::IsTrue(InfoOf(opcode).k == ConstantUse::Number);
    }
    Assert::IsTrue(InfoOf(Opcode::ConstW).k == ConstantUse::Entry);
    for (const Opcode opcode : {Opcode::Jmp, Opcode::Jz, Opcode::Jnz})
    {
      Assert::IsTrue(InfoOf(opcode).k == ConstantUse::Jump);
    }
    for (const Opcode opcode : {Opcode::CallI, Opcode::RetryI, Opcode::LookUpI})
    {
      Assert::IsTrue(InfoOf(opcode).k == ConstantUse::Operation);
    }
    std::uint32_t constantCount = 0;
    for (const ExpectedInstruction& expected : EXPECTED)
    {
      if (InfoOf(expected.opcode).k != ConstantUse::None)
      {
        ++constantCount;
      }
    }
    Assert::AreEqual<std::uint32_t>(12u, constantCount);
  }

  TEST_METHOD(TheWordIsOpcodeThenThreeFields)
  {
    // 0x4444'3333'2222'0005: opcode 5 in the low 16 bits, then a, b and c.
    const std::uint64_t word = PCode::MakeFieldsWord(PCode::Opcode::Add32, 0x2222, 0x3333, 0x4444);
    Assert::AreEqual<std::uint64_t>(0x4444333322220005u, word);
    Assert::IsTrue(PCode::OpcodeOf(word) == 5);
    Assert::IsTrue(PCode::FieldA(word) == 0x2222);
    Assert::IsTrue(PCode::FieldB(word) == 0x3333);
    Assert::IsTrue(PCode::FieldC(word) == 0x4444);
  }

  TEST_METHOD(TheWordIsOpcodeOneFieldAndAConstant)
  {
    const std::uint64_t word = PCode::MakeConstantWord(PCode::Opcode::Const32, 0xFFFF, 0x89ABCDEFu);
    Assert::AreEqual<std::uint64_t>(0x89ABCDEFFFFF0002u, word);
    Assert::IsTrue(PCode::OpcodeOf(word) == 2);
    Assert::IsTrue(PCode::FieldA(word) == 0xFFFF);
    Assert::AreEqual<std::uint32_t>(0x89ABCDEFu, PCode::FieldK(word));
    // The constant is the same bits as b and c together, b the lower.
    Assert::IsTrue(PCode::FieldB(word) == 0xCDEF);
    Assert::IsTrue(PCode::FieldC(word) == 0x89AB);
  }

  TEST_METHOD(AWordOfZerosIsNotCode)
  {
    Assert::IsTrue(PCode::FindInstruction(PCode::OpcodeOf(0)) == nullptr);
  }
};

} // namespace Neuron::PCodeTests
