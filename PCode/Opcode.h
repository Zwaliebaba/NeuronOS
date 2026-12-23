// PCode/Opcode.h
//
// The instructions of P-code and their numbers (Design/Components.md, "The instructions"). There are 123, numbered
// from 1 in the order of the design's tables, and number 0 is never an instruction. A number is part of this version
// of P-code: changing one changes PCODE_VERSION, and PCodeTests holds every number written out a second time so that
// a change here can't pass unnoticed.
#pragma once

#include <cstdint>

namespace Neuron::PCode
{

enum class Opcode : std::uint16_t
{
  // Moving and constants
  Mov = 1,
  Const32 = 2,
  Const64 = 3,
  ConstW = 4,

  // Integer arithmetic
  Add32 = 5,
  Add64 = 6,
  Sub32 = 7,
  Sub64 = 8,
  Mul32 = 9,
  Mul64 = 10,
  DivS32 = 11,
  DivS64 = 12,
  DivU32 = 13,
  DivU64 = 14,
  RemS32 = 15,
  RemS64 = 16,
  RemU32 = 17,
  RemU64 = 18,
  And32 = 19,
  And64 = 20,
  Or32 = 21,
  Or64 = 22,
  Xor32 = 23,
  Xor64 = 24,
  Shl32 = 25,
  Shl64 = 26,
  ShrS32 = 27,
  ShrS64 = 28,
  ShrU32 = 29,
  ShrU64 = 30,
  AddI32 = 31,
  AddI64 = 32,
  Clz32 = 33,
  Clz64 = 34,
  Ctz32 = 35,
  Ctz64 = 36,
  PopCnt32 = 37,
  PopCnt64 = 38,
  MulHS64 = 39,
  MulHU64 = 40,

  // Widening
  SExt8To32 = 41,
  SExt16To32 = 42,
  SExt8To64 = 43,
  SExt16To64 = 44,
  SExt32To64 = 45,
  ZExt8 = 46,
  ZExt16 = 47,
  ZExt32 = 48,

  // Comparing
  Eq32 = 49,
  Eq64 = 50,
  Ne32 = 51,
  Ne64 = 52,
  LtS32 = 53,
  LtS64 = 54,
  LtU32 = 55,
  LtU64 = 56,
  LeS32 = 57,
  LeS64 = 58,
  LeU32 = 59,
  LeU64 = 60,
  FEq32 = 61,
  FEq64 = 62,
  FNe32 = 63,
  FNe64 = 64,
  FLt32 = 65,
  FLt64 = 66,
  FLe32 = 67,
  FLe64 = 68,

  // Jumps, calls and stopping
  Jmp = 69,
  Jz = 70,
  Jnz = 71,
  Call = 72,
  CallP = 73,
  CallPV = 74,
  CallI = 75,
  RetryI = 76,
  Ret = 77,
  RetV = 78,
  Stop = 79,
  End = 80,

  // Memory
  Ld8U = 81,
  Ld8S = 82,
  Ld16U = 83,
  Ld16S = 84,
  Ld32U = 85,
  Ld32S = 86,
  Ld64 = 87,
  St8 = 88,
  St16 = 89,
  St32 = 90,
  St64 = 91,
  Copy = 92,
  Fill = 93,
  Compare = 94,

  // Floating-point arithmetic
  FAdd32 = 95,
  FAdd64 = 96,
  FSub32 = 97,
  FSub64 = 98,
  FMul32 = 99,
  FMul64 = 100,
  FDiv32 = 101,
  FDiv64 = 102,
  FSqrt32 = 103,
  FSqrt64 = 104,

  // Converting
  F32To64 = 105,
  F64To32 = 106,
  I32SToF32 = 107,
  I32UToF32 = 108,
  I64SToF32 = 109,
  I64UToF32 = 110,
  I32SToF64 = 111,
  I32UToF64 = 112,
  I64SToF64 = 113,
  I64UToF64 = 114,
  F32ToI32S = 115,
  F32ToI32U = 116,
  F32ToI64S = 117,
  F32ToI64U = 118,
  F64ToI32S = 119,
  F64ToI32U = 120,
  F64ToI64S = 121,
  F64ToI64U = 122,

  // Calling, numbered last because it came last (ADR-116)
  LookUpI = 123
};

inline constexpr std::uint16_t OPCODE_FIRST = 1;
inline constexpr std::uint16_t OPCODE_LAST = 123;

} // namespace Neuron::PCode
