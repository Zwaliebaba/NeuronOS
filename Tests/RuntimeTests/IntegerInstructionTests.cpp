// Tests/RuntimeTests/IntegerInstructionTests.cpp
//
// Known answers for the instructions that work on integers (Design/Components.md, "The instructions"): arithmetic,
// counting bits, widening and comparing. Each answer was worked out apart from the interpreter, from what the design
// says the instruction gives, and is written here as a number. The inputs are the edges: wrapping, counts at and past
// the width, the most negative number, and upper halves a 32-bit instruction must not read.
#include "pch.h"
#include "PCode/Fault.h"
#include "Tests/RuntimeTests/RunHelpers.h"

#include <cstdint>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeTests
{

TEST_CLASS(IntegerInstructionTests)
{
public:
  // Integer arithmetic.
  TEST_METHOD(Add32)
  {
    // Wraps, reads the low halves and leaves the upper half zero.
    ExpectBinary("add32", 0x0u, 0x0u, 0x0u);
    ExpectBinary("add32", 0x1u, 0xFFFFFFFFu, 0x0u);
    ExpectBinary("add32", 0x7FFFFFFFu, 0x1u, 0x80000000u);
    ExpectBinary("add32", 0x80000000u, 0x80000000u, 0x0u);
    ExpectBinary("add32", 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFEu);
    ExpectBinary("add32", 0x10000u, 0x10000u, 0x20000u);
    ExpectBinary("add32", 0x12345678u, 0x9ABCDEF0u, 0xACF13568u);
    ExpectBinary("add32", 0xDEADBEEF00000003u, 0xCAFEF00D00000004u, 0x7u);
  }

  TEST_METHOD(Add64)
  {
    // Wraps.
    ExpectBinary("add64", 0x0u, 0x0u, 0x0u);
    ExpectBinary("add64", 0x1u, 0xFFFFFFFFFFFFFFFFu, 0x0u);
    ExpectBinary("add64", 0x7FFFFFFFFFFFFFFFu, 0x1u, 0x8000000000000000u);
    ExpectBinary("add64", 0x8000000000000000u, 0x8000000000000000u, 0x0u);
    ExpectBinary("add64", 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFEu);
    ExpectBinary("add64", 0x100000000u, 0x100000000u, 0x200000000u);
    ExpectBinary("add64", 0xFFFFFFFFu, 0xFFFFFFFFu, 0x1FFFFFFFEu);
    ExpectBinary("add64", 0x123456789ABCDEF0u, 0xFEDCBA987654321u, 0x2222222222222211u);
  }

  TEST_METHOD(Sub32)
  {
    // Wraps.
    ExpectBinary("sub32", 0x0u, 0x0u, 0x0u);
    ExpectBinary("sub32", 0x1u, 0xFFFFFFFFu, 0x2u);
    ExpectBinary("sub32", 0x7FFFFFFFu, 0x1u, 0x7FFFFFFEu);
    ExpectBinary("sub32", 0x80000000u, 0x80000000u, 0x0u);
    ExpectBinary("sub32", 0xFFFFFFFFu, 0xFFFFFFFFu, 0x0u);
    ExpectBinary("sub32", 0x10000u, 0x10000u, 0x0u);
    ExpectBinary("sub32", 0x12345678u, 0x9ABCDEF0u, 0x77777788u);
    ExpectBinary("sub32", 0xDEADBEEF00000003u, 0xCAFEF00D00000004u, 0xFFFFFFFFu);
  }

  TEST_METHOD(Sub64)
  {
    // Wraps.
    ExpectBinary("sub64", 0x0u, 0x0u, 0x0u);
    ExpectBinary("sub64", 0x1u, 0xFFFFFFFFFFFFFFFFu, 0x2u);
    ExpectBinary("sub64", 0x7FFFFFFFFFFFFFFFu, 0x1u, 0x7FFFFFFFFFFFFFFEu);
    ExpectBinary("sub64", 0x8000000000000000u, 0x8000000000000000u, 0x0u);
    ExpectBinary("sub64", 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu, 0x0u);
    ExpectBinary("sub64", 0x100000000u, 0x100000000u, 0x0u);
    ExpectBinary("sub64", 0xFFFFFFFFu, 0xFFFFFFFFu, 0x0u);
    ExpectBinary("sub64", 0x123456789ABCDEF0u, 0xFEDCBA987654321u, 0x2468ACF13579BCFu);
  }

  TEST_METHOD(Mul32)
  {
    // Keeps the low bits.
    ExpectBinary("mul32", 0x0u, 0x0u, 0x0u);
    ExpectBinary("mul32", 0x1u, 0xFFFFFFFFu, 0xFFFFFFFFu);
    ExpectBinary("mul32", 0x7FFFFFFFu, 0x1u, 0x7FFFFFFFu);
    ExpectBinary("mul32", 0x80000000u, 0x80000000u, 0x0u);
    ExpectBinary("mul32", 0xFFFFFFFFu, 0xFFFFFFFFu, 0x1u);
    ExpectBinary("mul32", 0x10000u, 0x10000u, 0x0u);
    ExpectBinary("mul32", 0x12345678u, 0x9ABCDEF0u, 0x242D2080u);
    ExpectBinary("mul32", 0xDEADBEEF00000003u, 0xCAFEF00D00000004u, 0xCu);
  }

  TEST_METHOD(Mul64)
  {
    // Keeps the low bits.
    ExpectBinary("mul64", 0x0u, 0x0u, 0x0u);
    ExpectBinary("mul64", 0x1u, 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu);
    ExpectBinary("mul64", 0x7FFFFFFFFFFFFFFFu, 0x1u, 0x7FFFFFFFFFFFFFFFu);
    ExpectBinary("mul64", 0x8000000000000000u, 0x8000000000000000u, 0x0u);
    ExpectBinary("mul64", 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu, 0x1u);
    ExpectBinary("mul64", 0x100000000u, 0x100000000u, 0x0u);
    ExpectBinary("mul64", 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFE00000001u);
    ExpectBinary("mul64", 0x123456789ABCDEF0u, 0xFEDCBA987654321u, 0x2236D88FE5618CF0u);
  }

  TEST_METHOD(DivS32)
  {
    // Rounds towards zero, and the most negative number by minus one wraps to itself.
    ExpectBinary("divs32", 0x7u, 0x2u, 0x3u);
    ExpectBinary("divs32", 0xFFFFFFF9u, 0x2u, 0xFFFFFFFDu);
    ExpectBinary("divs32", 0x7u, 0xFFFFFFFEu, 0xFFFFFFFDu);
    ExpectBinary("divs32", 0xFFFFFFF9u, 0xFFFFFFFEu, 0x3u);
    ExpectBinary("divs32", 0x0u, 0x5u, 0x0u);
    ExpectBinary("divs32", 0x80000000u, 0xFFFFFFFFu, 0x80000000u);
    ExpectBinary("divs32", 0x80000000u, 0x1u, 0x80000000u);
    ExpectBinary("divs32", 0x7FFFFFFFu, 0xFFFFFFFFu, 0x80000001u);
    ExpectBinary("divs32", 0xFFFFFFFFu, 0xFFFFFFFFu, 0x1u);
    ExpectBinary("divs32", 0x1u, 0x80000000u, 0x0u);
    ExpectBinary("divs32", 0xDEADBEEF00000064u, 0xCAFEF00D00000007u, 0xEu);
    ExpectBinary("divs32", 0x80000000u, 0x2u, 0xC0000000u);
  }

  TEST_METHOD(DivS64)
  {
    // Rounds towards zero, and the most negative number by minus one wraps to itself.
    ExpectBinary("divs64", 0x7u, 0x2u, 0x3u);
    ExpectBinary("divs64", 0xFFFFFFFFFFFFFFF9u, 0x2u, 0xFFFFFFFFFFFFFFFDu);
    ExpectBinary("divs64", 0x7u, 0xFFFFFFFFFFFFFFFEu, 0xFFFFFFFFFFFFFFFDu);
    ExpectBinary("divs64", 0xFFFFFFFFFFFFFFF9u, 0xFFFFFFFFFFFFFFFEu, 0x3u);
    ExpectBinary("divs64", 0x0u, 0x5u, 0x0u);
    ExpectBinary("divs64", 0x8000000000000000u, 0xFFFFFFFFFFFFFFFFu, 0x8000000000000000u);
    ExpectBinary("divs64", 0x8000000000000000u, 0x1u, 0x8000000000000000u);
    ExpectBinary("divs64", 0x7FFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu, 0x8000000000000001u);
    ExpectBinary("divs64", 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu, 0x1u);
    ExpectBinary("divs64", 0x1u, 0x8000000000000000u, 0x0u);
    ExpectBinary("divs64", 0x5u, 0x100000000u, 0x0u);
    ExpectBinary("divs64", 0x8000000000000000u, 0x2u, 0xC000000000000000u);
    ExpectBinary("divs64", 0x123456789ABCDEF0u, 0x1000u, 0x123456789ABCDu);
  }

  TEST_METHOD(DivU32)
  {
    ExpectBinary("divu32", 0x7u, 0x2u, 0x3u);
    ExpectBinary("divu32", 0xFFFFFFF9u, 0x2u, 0x7FFFFFFCu);
    ExpectBinary("divu32", 0x7u, 0xFFFFFFFEu, 0x0u);
    ExpectBinary("divu32", 0xFFFFFFF9u, 0xFFFFFFFEu, 0x0u);
    ExpectBinary("divu32", 0x0u, 0x5u, 0x0u);
    ExpectBinary("divu32", 0x80000000u, 0xFFFFFFFFu, 0x0u);
    ExpectBinary("divu32", 0x80000000u, 0x1u, 0x80000000u);
    ExpectBinary("divu32", 0x7FFFFFFFu, 0xFFFFFFFFu, 0x0u);
    ExpectBinary("divu32", 0xFFFFFFFFu, 0xFFFFFFFFu, 0x1u);
    ExpectBinary("divu32", 0x1u, 0x80000000u, 0x0u);
    ExpectBinary("divu32", 0xDEADBEEF00000064u, 0xCAFEF00D00000007u, 0xEu);
    ExpectBinary("divu32", 0x80000000u, 0x2u, 0x40000000u);
  }

  TEST_METHOD(DivU64)
  {
    ExpectBinary("divu64", 0x7u, 0x2u, 0x3u);
    ExpectBinary("divu64", 0xFFFFFFFFFFFFFFF9u, 0x2u, 0x7FFFFFFFFFFFFFFCu);
    ExpectBinary("divu64", 0x7u, 0xFFFFFFFFFFFFFFFEu, 0x0u);
    ExpectBinary("divu64", 0xFFFFFFFFFFFFFFF9u, 0xFFFFFFFFFFFFFFFEu, 0x0u);
    ExpectBinary("divu64", 0x0u, 0x5u, 0x0u);
    ExpectBinary("divu64", 0x8000000000000000u, 0xFFFFFFFFFFFFFFFFu, 0x0u);
    ExpectBinary("divu64", 0x8000000000000000u, 0x1u, 0x8000000000000000u);
    ExpectBinary("divu64", 0x7FFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu, 0x0u);
    ExpectBinary("divu64", 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu, 0x1u);
    ExpectBinary("divu64", 0x1u, 0x8000000000000000u, 0x0u);
    ExpectBinary("divu64", 0x5u, 0x100000000u, 0x0u);
    ExpectBinary("divu64", 0x8000000000000000u, 0x2u, 0x4000000000000000u);
    ExpectBinary("divu64", 0x123456789ABCDEF0u, 0x1000u, 0x123456789ABCDu);
  }

  TEST_METHOD(RemS32)
  {
    // Has the sign of the number divided, and by minus one is zero.
    ExpectBinary("rems32", 0x7u, 0x2u, 0x1u);
    ExpectBinary("rems32", 0xFFFFFFF9u, 0x2u, 0xFFFFFFFFu);
    ExpectBinary("rems32", 0x7u, 0xFFFFFFFEu, 0x1u);
    ExpectBinary("rems32", 0xFFFFFFF9u, 0xFFFFFFFEu, 0xFFFFFFFFu);
    ExpectBinary("rems32", 0x0u, 0x5u, 0x0u);
    ExpectBinary("rems32", 0x80000000u, 0xFFFFFFFFu, 0x0u);
    ExpectBinary("rems32", 0x80000000u, 0x1u, 0x0u);
    ExpectBinary("rems32", 0x7FFFFFFFu, 0xFFFFFFFFu, 0x0u);
    ExpectBinary("rems32", 0xFFFFFFFFu, 0xFFFFFFFFu, 0x0u);
    ExpectBinary("rems32", 0x1u, 0x80000000u, 0x1u);
    ExpectBinary("rems32", 0xDEADBEEF00000064u, 0xCAFEF00D00000007u, 0x2u);
    ExpectBinary("rems32", 0x80000000u, 0x2u, 0x0u);
  }

  TEST_METHOD(RemS64)
  {
    // Has the sign of the number divided, and by minus one is zero.
    ExpectBinary("rems64", 0x7u, 0x2u, 0x1u);
    ExpectBinary("rems64", 0xFFFFFFFFFFFFFFF9u, 0x2u, 0xFFFFFFFFFFFFFFFFu);
    ExpectBinary("rems64", 0x7u, 0xFFFFFFFFFFFFFFFEu, 0x1u);
    ExpectBinary("rems64", 0xFFFFFFFFFFFFFFF9u, 0xFFFFFFFFFFFFFFFEu, 0xFFFFFFFFFFFFFFFFu);
    ExpectBinary("rems64", 0x0u, 0x5u, 0x0u);
    ExpectBinary("rems64", 0x8000000000000000u, 0xFFFFFFFFFFFFFFFFu, 0x0u);
    ExpectBinary("rems64", 0x8000000000000000u, 0x1u, 0x0u);
    ExpectBinary("rems64", 0x7FFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu, 0x0u);
    ExpectBinary("rems64", 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu, 0x0u);
    ExpectBinary("rems64", 0x1u, 0x8000000000000000u, 0x1u);
    ExpectBinary("rems64", 0x5u, 0x100000000u, 0x5u);
    ExpectBinary("rems64", 0x8000000000000000u, 0x2u, 0x0u);
    ExpectBinary("rems64", 0x123456789ABCDEF0u, 0x1000u, 0xEF0u);
  }

  TEST_METHOD(RemU32)
  {
    ExpectBinary("remu32", 0x7u, 0x2u, 0x1u);
    ExpectBinary("remu32", 0xFFFFFFF9u, 0x2u, 0x1u);
    ExpectBinary("remu32", 0x7u, 0xFFFFFFFEu, 0x7u);
    ExpectBinary("remu32", 0xFFFFFFF9u, 0xFFFFFFFEu, 0xFFFFFFF9u);
    ExpectBinary("remu32", 0x0u, 0x5u, 0x0u);
    ExpectBinary("remu32", 0x80000000u, 0xFFFFFFFFu, 0x80000000u);
    ExpectBinary("remu32", 0x80000000u, 0x1u, 0x0u);
    ExpectBinary("remu32", 0x7FFFFFFFu, 0xFFFFFFFFu, 0x7FFFFFFFu);
    ExpectBinary("remu32", 0xFFFFFFFFu, 0xFFFFFFFFu, 0x0u);
    ExpectBinary("remu32", 0x1u, 0x80000000u, 0x1u);
    ExpectBinary("remu32", 0xDEADBEEF00000064u, 0xCAFEF00D00000007u, 0x2u);
    ExpectBinary("remu32", 0x80000000u, 0x2u, 0x0u);
  }

  TEST_METHOD(RemU64)
  {
    ExpectBinary("remu64", 0x7u, 0x2u, 0x1u);
    ExpectBinary("remu64", 0xFFFFFFFFFFFFFFF9u, 0x2u, 0x1u);
    ExpectBinary("remu64", 0x7u, 0xFFFFFFFFFFFFFFFEu, 0x7u);
    ExpectBinary("remu64", 0xFFFFFFFFFFFFFFF9u, 0xFFFFFFFFFFFFFFFEu, 0xFFFFFFFFFFFFFFF9u);
    ExpectBinary("remu64", 0x0u, 0x5u, 0x0u);
    ExpectBinary("remu64", 0x8000000000000000u, 0xFFFFFFFFFFFFFFFFu, 0x8000000000000000u);
    ExpectBinary("remu64", 0x8000000000000000u, 0x1u, 0x0u);
    ExpectBinary("remu64", 0x7FFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu, 0x7FFFFFFFFFFFFFFFu);
    ExpectBinary("remu64", 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu, 0x0u);
    ExpectBinary("remu64", 0x1u, 0x8000000000000000u, 0x1u);
    ExpectBinary("remu64", 0x5u, 0x100000000u, 0x5u);
    ExpectBinary("remu64", 0x8000000000000000u, 0x2u, 0x0u);
    ExpectBinary("remu64", 0x123456789ABCDEF0u, 0x1000u, 0xEF0u);
  }

  TEST_METHOD(And32)
  {
    ExpectBinary("and32", 0x0u, 0x0u, 0x0u);
    ExpectBinary("and32", 0xFFFFFFFFu, 0x0u, 0x0u);
    ExpectBinary("and32", 0xF0F0F0F0u, 0xFF00FF0u, 0xF000F0u);
    ExpectBinary("and32", 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu);
    ExpectBinary("and32", 0xDEADBEEFFF00FF00u, 0xCAFEF00D0FF00FF0u, 0xF000F00u);
  }

  TEST_METHOD(And64)
  {
    ExpectBinary("and64", 0x0u, 0x0u, 0x0u);
    ExpectBinary("and64", 0xFFFFFFFFFFFFFFFFu, 0x0u, 0x0u);
    ExpectBinary("and64", 0xF0F0F0F0F0F0F0F0u, 0xFF00FF00FF00FF0u, 0xF000F000F000F0u);
    ExpectBinary("and64", 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu);
    ExpectBinary("and64", 0xFFFFFFFF00000000u, 0xFFFFFFFF0000u, 0xFFFF00000000u);
  }

  TEST_METHOD(Or32)
  {
    ExpectBinary("or32", 0x0u, 0x0u, 0x0u);
    ExpectBinary("or32", 0xFFFFFFFFu, 0x0u, 0xFFFFFFFFu);
    ExpectBinary("or32", 0xF0F0F0F0u, 0xFF00FF0u, 0xFFF0FFF0u);
    ExpectBinary("or32", 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu);
    ExpectBinary("or32", 0xDEADBEEFFF00FF00u, 0xCAFEF00D0FF00FF0u, 0xFFF0FFF0u);
  }

  TEST_METHOD(Or64)
  {
    ExpectBinary("or64", 0x0u, 0x0u, 0x0u);
    ExpectBinary("or64", 0xFFFFFFFFFFFFFFFFu, 0x0u, 0xFFFFFFFFFFFFFFFFu);
    ExpectBinary("or64", 0xF0F0F0F0F0F0F0F0u, 0xFF00FF00FF00FF0u, 0xFFF0FFF0FFF0FFF0u);
    ExpectBinary("or64", 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu);
    ExpectBinary("or64", 0xFFFFFFFF00000000u, 0xFFFFFFFF0000u, 0xFFFFFFFFFFFF0000u);
  }

  TEST_METHOD(Xor32)
  {
    ExpectBinary("xor32", 0x0u, 0x0u, 0x0u);
    ExpectBinary("xor32", 0xFFFFFFFFu, 0x0u, 0xFFFFFFFFu);
    ExpectBinary("xor32", 0xF0F0F0F0u, 0xFF00FF0u, 0xFF00FF00u);
    ExpectBinary("xor32", 0xFFFFFFFFu, 0xFFFFFFFFu, 0x0u);
    ExpectBinary("xor32", 0xDEADBEEFFF00FF00u, 0xCAFEF00D0FF00FF0u, 0xF0F0F0F0u);
  }

  TEST_METHOD(Xor64)
  {
    ExpectBinary("xor64", 0x0u, 0x0u, 0x0u);
    ExpectBinary("xor64", 0xFFFFFFFFFFFFFFFFu, 0x0u, 0xFFFFFFFFFFFFFFFFu);
    ExpectBinary("xor64", 0xF0F0F0F0F0F0F0F0u, 0xFF00FF00FF00FF0u, 0xFF00FF00FF00FF00u);
    ExpectBinary("xor64", 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu, 0x0u);
    ExpectBinary("xor64", 0xFFFFFFFF00000000u, 0xFFFFFFFF0000u, 0xFFFF0000FFFF0000u);
  }

  TEST_METHOD(Shl32)
  {
    // Takes its count modulo 32.
    ExpectBinary("shl32", 0x1u, 0x0u, 0x1u);
    ExpectBinary("shl32", 0x1u, 0x1u, 0x2u);
    ExpectBinary("shl32", 0x1u, 0x1Fu, 0x80000000u);
    ExpectBinary("shl32", 0x1u, 0x20u, 0x1u);
    ExpectBinary("shl32", 0x1u, 0x21u, 0x2u);
    ExpectBinary("shl32", 0x1u, 0x3Fu, 0x80000000u);
    ExpectBinary("shl32", 0x1u, 0x40u, 0x1u);
    ExpectBinary("shl32", 0x80000000u, 0x1u, 0x0u);
    ExpectBinary("shl32", 0x80000000u, 0x1Fu, 0x0u);
    ExpectBinary("shl32", 0x80000000u, 0x20u, 0x80000000u);
    ExpectBinary("shl32", 0xFFFFFFFFu, 0x4u, 0xFFFFFFF0u);
    ExpectBinary("shl32", 0x12345678u, 0x24u, 0x23456780u);
    ExpectBinary("shl32", 0x87654321u, 0xFFFFFFFFFFFFFFFFu, 0x80000000u);
    ExpectBinary("shl32", 0xDEADBEEF80000000u, 0xCAFEF00D00000004u, 0x0u);
    ExpectBinary("shl32", 0x7FFFFFFFu, 0x1Eu, 0xC0000000u);
  }

  TEST_METHOD(Shl64)
  {
    // Takes its count modulo 64.
    ExpectBinary("shl64", 0x1u, 0x0u, 0x1u);
    ExpectBinary("shl64", 0x1u, 0x1u, 0x2u);
    ExpectBinary("shl64", 0x1u, 0x3Fu, 0x8000000000000000u);
    ExpectBinary("shl64", 0x1u, 0x40u, 0x1u);
    ExpectBinary("shl64", 0x1u, 0x41u, 0x2u);
    ExpectBinary("shl64", 0x1u, 0x7Fu, 0x8000000000000000u);
    ExpectBinary("shl64", 0x1u, 0x80u, 0x1u);
    ExpectBinary("shl64", 0x8000000000000000u, 0x1u, 0x0u);
    ExpectBinary("shl64", 0x8000000000000000u, 0x3Fu, 0x0u);
    ExpectBinary("shl64", 0x8000000000000000u, 0x40u, 0x8000000000000000u);
    ExpectBinary("shl64", 0xFFFFFFFFFFFFFFFFu, 0x4u, 0xFFFFFFFFFFFFFFF0u);
    ExpectBinary("shl64", 0x123456789ABCDEF0u, 0x44u, 0x23456789ABCDEF00u);
    ExpectBinary("shl64", 0xFEDCBA9876543210u, 0xFFFFFFFFFFFFFFFFu, 0x0u);
    ExpectBinary("shl64", 0x8000000000000000u, 0x100000020u, 0x0u);
    ExpectBinary("shl64", 0x7FFFFFFFFFFFFFFFu, 0x3Eu, 0xC000000000000000u);
  }

  TEST_METHOD(ShrS32)
  {
    // Copies the sign bit of the low half.
    ExpectBinary("shrs32", 0x1u, 0x0u, 0x1u);
    ExpectBinary("shrs32", 0x1u, 0x1u, 0x0u);
    ExpectBinary("shrs32", 0x1u, 0x1Fu, 0x0u);
    ExpectBinary("shrs32", 0x1u, 0x20u, 0x1u);
    ExpectBinary("shrs32", 0x1u, 0x21u, 0x0u);
    ExpectBinary("shrs32", 0x1u, 0x3Fu, 0x0u);
    ExpectBinary("shrs32", 0x1u, 0x40u, 0x1u);
    ExpectBinary("shrs32", 0x80000000u, 0x1u, 0xC0000000u);
    ExpectBinary("shrs32", 0x80000000u, 0x1Fu, 0xFFFFFFFFu);
    ExpectBinary("shrs32", 0x80000000u, 0x20u, 0x80000000u);
    ExpectBinary("shrs32", 0xFFFFFFFFu, 0x4u, 0xFFFFFFFFu);
    ExpectBinary("shrs32", 0x12345678u, 0x24u, 0x1234567u);
    ExpectBinary("shrs32", 0x87654321u, 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFu);
    ExpectBinary("shrs32", 0xDEADBEEF80000000u, 0xCAFEF00D00000004u, 0xF8000000u);
    ExpectBinary("shrs32", 0x7FFFFFFFu, 0x1Eu, 0x1u);
  }

  TEST_METHOD(ShrS64)
  {
    // Copies the sign bit.
    ExpectBinary("shrs64", 0x1u, 0x0u, 0x1u);
    ExpectBinary("shrs64", 0x1u, 0x1u, 0x0u);
    ExpectBinary("shrs64", 0x1u, 0x3Fu, 0x0u);
    ExpectBinary("shrs64", 0x1u, 0x40u, 0x1u);
    ExpectBinary("shrs64", 0x1u, 0x41u, 0x0u);
    ExpectBinary("shrs64", 0x1u, 0x7Fu, 0x0u);
    ExpectBinary("shrs64", 0x1u, 0x80u, 0x1u);
    ExpectBinary("shrs64", 0x8000000000000000u, 0x1u, 0xC000000000000000u);
    ExpectBinary("shrs64", 0x8000000000000000u, 0x3Fu, 0xFFFFFFFFFFFFFFFFu);
    ExpectBinary("shrs64", 0x8000000000000000u, 0x40u, 0x8000000000000000u);
    ExpectBinary("shrs64", 0xFFFFFFFFFFFFFFFFu, 0x4u, 0xFFFFFFFFFFFFFFFFu);
    ExpectBinary("shrs64", 0x123456789ABCDEF0u, 0x44u, 0x123456789ABCDEFu);
    ExpectBinary("shrs64", 0xFEDCBA9876543210u, 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu);
    ExpectBinary("shrs64", 0x8000000000000000u, 0x100000020u, 0xFFFFFFFF80000000u);
    ExpectBinary("shrs64", 0x7FFFFFFFFFFFFFFFu, 0x3Eu, 0x1u);
  }

  TEST_METHOD(ShrU32)
  {
    // Fills with zero.
    ExpectBinary("shru32", 0x1u, 0x0u, 0x1u);
    ExpectBinary("shru32", 0x1u, 0x1u, 0x0u);
    ExpectBinary("shru32", 0x1u, 0x1Fu, 0x0u);
    ExpectBinary("shru32", 0x1u, 0x20u, 0x1u);
    ExpectBinary("shru32", 0x1u, 0x21u, 0x0u);
    ExpectBinary("shru32", 0x1u, 0x3Fu, 0x0u);
    ExpectBinary("shru32", 0x1u, 0x40u, 0x1u);
    ExpectBinary("shru32", 0x80000000u, 0x1u, 0x40000000u);
    ExpectBinary("shru32", 0x80000000u, 0x1Fu, 0x1u);
    ExpectBinary("shru32", 0x80000000u, 0x20u, 0x80000000u);
    ExpectBinary("shru32", 0xFFFFFFFFu, 0x4u, 0xFFFFFFFu);
    ExpectBinary("shru32", 0x12345678u, 0x24u, 0x1234567u);
    ExpectBinary("shru32", 0x87654321u, 0xFFFFFFFFFFFFFFFFu, 0x1u);
    ExpectBinary("shru32", 0xDEADBEEF80000000u, 0xCAFEF00D00000004u, 0x8000000u);
    ExpectBinary("shru32", 0x7FFFFFFFu, 0x1Eu, 0x1u);
  }

  TEST_METHOD(ShrU64)
  {
    // Fills with zero.
    ExpectBinary("shru64", 0x1u, 0x0u, 0x1u);
    ExpectBinary("shru64", 0x1u, 0x1u, 0x0u);
    ExpectBinary("shru64", 0x1u, 0x3Fu, 0x0u);
    ExpectBinary("shru64", 0x1u, 0x40u, 0x1u);
    ExpectBinary("shru64", 0x1u, 0x41u, 0x0u);
    ExpectBinary("shru64", 0x1u, 0x7Fu, 0x0u);
    ExpectBinary("shru64", 0x1u, 0x80u, 0x1u);
    ExpectBinary("shru64", 0x8000000000000000u, 0x1u, 0x4000000000000000u);
    ExpectBinary("shru64", 0x8000000000000000u, 0x3Fu, 0x1u);
    ExpectBinary("shru64", 0x8000000000000000u, 0x40u, 0x8000000000000000u);
    ExpectBinary("shru64", 0xFFFFFFFFFFFFFFFFu, 0x4u, 0xFFFFFFFFFFFFFFFu);
    ExpectBinary("shru64", 0x123456789ABCDEF0u, 0x44u, 0x123456789ABCDEFu);
    ExpectBinary("shru64", 0xFEDCBA9876543210u, 0xFFFFFFFFFFFFFFFFu, 0x1u);
    ExpectBinary("shru64", 0x8000000000000000u, 0x100000020u, 0x80000000u);
    ExpectBinary("shru64", 0x7FFFFFFFFFFFFFFFu, 0x3Eu, 0x1u);
  }

  TEST_METHOD(MulHS64)
  {
    // The upper half of the signed 128-bit product.
    ExpectBinary("mulhs64", 0x0u, 0x0u, 0x0u);
    ExpectBinary("mulhs64", 0x1u, 0x1u, 0x0u);
    ExpectBinary("mulhs64", 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu, 0x0u);
    ExpectBinary("mulhs64", 0xFFFFFFFFFFFFFFFFu, 0x1u, 0xFFFFFFFFFFFFFFFFu);
    ExpectBinary("mulhs64", 0xFFFFFFFFFFFFFFFFu, 0x2u, 0xFFFFFFFFFFFFFFFFu);
    ExpectBinary("mulhs64", 0x8000000000000000u, 0x8000000000000000u, 0x4000000000000000u);
    ExpectBinary("mulhs64", 0x8000000000000000u, 0xFFFFFFFFFFFFFFFFu, 0x0u);
    ExpectBinary("mulhs64", 0x8000000000000000u, 0x2u, 0xFFFFFFFFFFFFFFFFu);
    ExpectBinary("mulhs64", 0x7FFFFFFFFFFFFFFFu, 0x7FFFFFFFFFFFFFFFu, 0x3FFFFFFFFFFFFFFFu);
    ExpectBinary("mulhs64", 0x7FFFFFFFFFFFFFFFu, 0x8000000000000000u, 0xC000000000000000u);
    ExpectBinary("mulhs64", 0x100000000u, 0x100000000u, 0x1u);
    ExpectBinary("mulhs64", 0xFFFFFFFFu, 0xFFFFFFFFu, 0x0u);
    ExpectBinary("mulhs64", 0x123456789ABCDEF0u, 0xFEDCBA987654321u, 0x121FA00AD77D742u);
    ExpectBinary("mulhs64", 0xFEDCBA9876543210u, 0x123456789ABCDEF0u, 0xFFEB49923CC09532u);
    ExpectBinary("mulhs64", 0xFFFFFFFF00000001u, 0x1FFFFFFFFu, 0xFFFFFFFFFFFFFFFEu);
    ExpectBinary("mulhs64", 0xFFFFFFFFFFFFFFFDu, 0x5u, 0xFFFFFFFFFFFFFFFFu);
    ExpectBinary("mulhs64", 0x5u, 0xFFFFFFFFFFFFFFFDu, 0xFFFFFFFFFFFFFFFFu);
    ExpectBinary("mulhs64", 0xFFFFFFFFFFFFFFFDu, 0xFFFFFFFFFFFFFFFBu, 0x0u);
  }

  TEST_METHOD(MulHU64)
  {
    // The upper half of the unsigned 128-bit product.
    ExpectBinary("mulhu64", 0x0u, 0x0u, 0x0u);
    ExpectBinary("mulhu64", 0x1u, 0x1u, 0x0u);
    ExpectBinary("mulhu64", 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFEu);
    ExpectBinary("mulhu64", 0xFFFFFFFFFFFFFFFFu, 0x1u, 0x0u);
    ExpectBinary("mulhu64", 0xFFFFFFFFFFFFFFFFu, 0x2u, 0x1u);
    ExpectBinary("mulhu64", 0x8000000000000000u, 0x8000000000000000u, 0x4000000000000000u);
    ExpectBinary("mulhu64", 0x8000000000000000u, 0xFFFFFFFFFFFFFFFFu, 0x7FFFFFFFFFFFFFFFu);
    ExpectBinary("mulhu64", 0x8000000000000000u, 0x2u, 0x1u);
    ExpectBinary("mulhu64", 0x7FFFFFFFFFFFFFFFu, 0x7FFFFFFFFFFFFFFFu, 0x3FFFFFFFFFFFFFFFu);
    ExpectBinary("mulhu64", 0x7FFFFFFFFFFFFFFFu, 0x8000000000000000u, 0x3FFFFFFFFFFFFFFFu);
    ExpectBinary("mulhu64", 0x100000000u, 0x100000000u, 0x1u);
    ExpectBinary("mulhu64", 0xFFFFFFFFu, 0xFFFFFFFFu, 0x0u);
    ExpectBinary("mulhu64", 0x123456789ABCDEF0u, 0xFEDCBA987654321u, 0x121FA00AD77D742u);
    ExpectBinary("mulhu64", 0xFEDCBA9876543210u, 0x123456789ABCDEF0u, 0x121FA00AD77D7422u);
    ExpectBinary("mulhu64", 0xFFFFFFFF00000001u, 0x1FFFFFFFFu, 0x1FFFFFFFDu);
    ExpectBinary("mulhu64", 0xFFFFFFFFFFFFFFFDu, 0x5u, 0x4u);
    ExpectBinary("mulhu64", 0x5u, 0xFFFFFFFFFFFFFFFDu, 0x4u);
    ExpectBinary("mulhu64", 0xFFFFFFFFFFFFFFFDu, 0xFFFFFFFFFFFFFFFBu, 0xFFFFFFFFFFFFFFF8u);
  }

  // Comparing.
  TEST_METHOD(Eq32)
  {
    ExpectBinary("eq32", 0x0u, 0x0u, 0x1u);
    ExpectBinary("eq32", 0x1u, 0x2u, 0x0u);
    ExpectBinary("eq32", 0x2u, 0x1u, 0x0u);
    ExpectBinary("eq32", 0xFFFFFFFFu, 0x0u, 0x0u);
    ExpectBinary("eq32", 0x0u, 0xFFFFFFFFu, 0x0u);
    ExpectBinary("eq32", 0x80000000u, 0x7FFFFFFFu, 0x0u);
    ExpectBinary("eq32", 0x7FFFFFFFu, 0x80000000u, 0x0u);
    ExpectBinary("eq32", 0xFFFFFFFFu, 0xFFFFFFFFu, 0x1u);
    ExpectBinary("eq32", 0xDEADBEEF00000005u, 0xCAFEF00D00000005u, 0x1u);
    ExpectBinary("eq32", 0xDEADBEEF00000005u, 0x6u, 0x0u);
    ExpectBinary("eq32", 0x80000000u, 0x80000000u, 0x1u);
    ExpectBinary("eq32", 0xDEADBEEF00000006u, 0xCAFEF00D00000005u, 0x0u);
    ExpectBinary("eq32", 0xDEADBEEF00000005u, 0xCAFEF00D00000006u, 0x0u);
  }

  TEST_METHOD(Eq64)
  {
    ExpectBinary("eq64", 0x0u, 0x0u, 0x1u);
    ExpectBinary("eq64", 0x1u, 0x2u, 0x0u);
    ExpectBinary("eq64", 0x2u, 0x1u, 0x0u);
    ExpectBinary("eq64", 0xFFFFFFFFFFFFFFFFu, 0x0u, 0x0u);
    ExpectBinary("eq64", 0x0u, 0xFFFFFFFFFFFFFFFFu, 0x0u);
    ExpectBinary("eq64", 0x8000000000000000u, 0x7FFFFFFFFFFFFFFFu, 0x0u);
    ExpectBinary("eq64", 0x7FFFFFFFFFFFFFFFu, 0x8000000000000000u, 0x0u);
    ExpectBinary("eq64", 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu, 0x1u);
    ExpectBinary("eq64", 0x100000000u, 0x0u, 0x0u);
    ExpectBinary("eq64", 0x0u, 0x100000000u, 0x0u);
    ExpectBinary("eq64", 0x100000005u, 0x200000005u, 0x0u);
    ExpectBinary("eq64", 0x8000000000000000u, 0x8000000000000000u, 0x1u);
  }

  TEST_METHOD(Ne32)
  {
    ExpectBinary("ne32", 0x0u, 0x0u, 0x0u);
    ExpectBinary("ne32", 0x1u, 0x2u, 0x1u);
    ExpectBinary("ne32", 0x2u, 0x1u, 0x1u);
    ExpectBinary("ne32", 0xFFFFFFFFu, 0x0u, 0x1u);
    ExpectBinary("ne32", 0x0u, 0xFFFFFFFFu, 0x1u);
    ExpectBinary("ne32", 0x80000000u, 0x7FFFFFFFu, 0x1u);
    ExpectBinary("ne32", 0x7FFFFFFFu, 0x80000000u, 0x1u);
    ExpectBinary("ne32", 0xFFFFFFFFu, 0xFFFFFFFFu, 0x0u);
    ExpectBinary("ne32", 0xDEADBEEF00000005u, 0xCAFEF00D00000005u, 0x0u);
    ExpectBinary("ne32", 0xDEADBEEF00000005u, 0x6u, 0x1u);
    ExpectBinary("ne32", 0x80000000u, 0x80000000u, 0x0u);
    ExpectBinary("ne32", 0xDEADBEEF00000006u, 0xCAFEF00D00000005u, 0x1u);
    ExpectBinary("ne32", 0xDEADBEEF00000005u, 0xCAFEF00D00000006u, 0x1u);
  }

  TEST_METHOD(Ne64)
  {
    ExpectBinary("ne64", 0x0u, 0x0u, 0x0u);
    ExpectBinary("ne64", 0x1u, 0x2u, 0x1u);
    ExpectBinary("ne64", 0x2u, 0x1u, 0x1u);
    ExpectBinary("ne64", 0xFFFFFFFFFFFFFFFFu, 0x0u, 0x1u);
    ExpectBinary("ne64", 0x0u, 0xFFFFFFFFFFFFFFFFu, 0x1u);
    ExpectBinary("ne64", 0x8000000000000000u, 0x7FFFFFFFFFFFFFFFu, 0x1u);
    ExpectBinary("ne64", 0x7FFFFFFFFFFFFFFFu, 0x8000000000000000u, 0x1u);
    ExpectBinary("ne64", 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu, 0x0u);
    ExpectBinary("ne64", 0x100000000u, 0x0u, 0x1u);
    ExpectBinary("ne64", 0x0u, 0x100000000u, 0x1u);
    ExpectBinary("ne64", 0x100000005u, 0x200000005u, 0x1u);
    ExpectBinary("ne64", 0x8000000000000000u, 0x8000000000000000u, 0x0u);
  }

  TEST_METHOD(LtS32)
  {
    ExpectBinary("lts32", 0x0u, 0x0u, 0x0u);
    ExpectBinary("lts32", 0x1u, 0x2u, 0x1u);
    ExpectBinary("lts32", 0x2u, 0x1u, 0x0u);
    ExpectBinary("lts32", 0xFFFFFFFFu, 0x0u, 0x1u);
    ExpectBinary("lts32", 0x0u, 0xFFFFFFFFu, 0x0u);
    ExpectBinary("lts32", 0x80000000u, 0x7FFFFFFFu, 0x1u);
    ExpectBinary("lts32", 0x7FFFFFFFu, 0x80000000u, 0x0u);
    ExpectBinary("lts32", 0xFFFFFFFFu, 0xFFFFFFFFu, 0x0u);
    ExpectBinary("lts32", 0xDEADBEEF00000005u, 0xCAFEF00D00000005u, 0x0u);
    ExpectBinary("lts32", 0xDEADBEEF00000005u, 0x6u, 0x1u);
    ExpectBinary("lts32", 0x80000000u, 0x80000000u, 0x0u);
    ExpectBinary("lts32", 0xDEADBEEF00000006u, 0xCAFEF00D00000005u, 0x0u);
    ExpectBinary("lts32", 0xDEADBEEF00000005u, 0xCAFEF00D00000006u, 0x1u);
  }

  TEST_METHOD(LtS64)
  {
    ExpectBinary("lts64", 0x0u, 0x0u, 0x0u);
    ExpectBinary("lts64", 0x1u, 0x2u, 0x1u);
    ExpectBinary("lts64", 0x2u, 0x1u, 0x0u);
    ExpectBinary("lts64", 0xFFFFFFFFFFFFFFFFu, 0x0u, 0x1u);
    ExpectBinary("lts64", 0x0u, 0xFFFFFFFFFFFFFFFFu, 0x0u);
    ExpectBinary("lts64", 0x8000000000000000u, 0x7FFFFFFFFFFFFFFFu, 0x1u);
    ExpectBinary("lts64", 0x7FFFFFFFFFFFFFFFu, 0x8000000000000000u, 0x0u);
    ExpectBinary("lts64", 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu, 0x0u);
    ExpectBinary("lts64", 0x100000000u, 0x0u, 0x0u);
    ExpectBinary("lts64", 0x0u, 0x100000000u, 0x1u);
    ExpectBinary("lts64", 0x100000005u, 0x200000005u, 0x1u);
    ExpectBinary("lts64", 0x8000000000000000u, 0x8000000000000000u, 0x0u);
  }

  TEST_METHOD(LtU32)
  {
    ExpectBinary("ltu32", 0x0u, 0x0u, 0x0u);
    ExpectBinary("ltu32", 0x1u, 0x2u, 0x1u);
    ExpectBinary("ltu32", 0x2u, 0x1u, 0x0u);
    ExpectBinary("ltu32", 0xFFFFFFFFu, 0x0u, 0x0u);
    ExpectBinary("ltu32", 0x0u, 0xFFFFFFFFu, 0x1u);
    ExpectBinary("ltu32", 0x80000000u, 0x7FFFFFFFu, 0x0u);
    ExpectBinary("ltu32", 0x7FFFFFFFu, 0x80000000u, 0x1u);
    ExpectBinary("ltu32", 0xFFFFFFFFu, 0xFFFFFFFFu, 0x0u);
    ExpectBinary("ltu32", 0xDEADBEEF00000005u, 0xCAFEF00D00000005u, 0x0u);
    ExpectBinary("ltu32", 0xDEADBEEF00000005u, 0x6u, 0x1u);
    ExpectBinary("ltu32", 0x80000000u, 0x80000000u, 0x0u);
    ExpectBinary("ltu32", 0xDEADBEEF00000006u, 0xCAFEF00D00000005u, 0x0u);
    ExpectBinary("ltu32", 0xDEADBEEF00000005u, 0xCAFEF00D00000006u, 0x1u);
  }

  TEST_METHOD(LtU64)
  {
    ExpectBinary("ltu64", 0x0u, 0x0u, 0x0u);
    ExpectBinary("ltu64", 0x1u, 0x2u, 0x1u);
    ExpectBinary("ltu64", 0x2u, 0x1u, 0x0u);
    ExpectBinary("ltu64", 0xFFFFFFFFFFFFFFFFu, 0x0u, 0x0u);
    ExpectBinary("ltu64", 0x0u, 0xFFFFFFFFFFFFFFFFu, 0x1u);
    ExpectBinary("ltu64", 0x8000000000000000u, 0x7FFFFFFFFFFFFFFFu, 0x0u);
    ExpectBinary("ltu64", 0x7FFFFFFFFFFFFFFFu, 0x8000000000000000u, 0x1u);
    ExpectBinary("ltu64", 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu, 0x0u);
    ExpectBinary("ltu64", 0x100000000u, 0x0u, 0x0u);
    ExpectBinary("ltu64", 0x0u, 0x100000000u, 0x1u);
    ExpectBinary("ltu64", 0x100000005u, 0x200000005u, 0x1u);
    ExpectBinary("ltu64", 0x8000000000000000u, 0x8000000000000000u, 0x0u);
  }

  TEST_METHOD(LeS32)
  {
    ExpectBinary("les32", 0x0u, 0x0u, 0x1u);
    ExpectBinary("les32", 0x1u, 0x2u, 0x1u);
    ExpectBinary("les32", 0x2u, 0x1u, 0x0u);
    ExpectBinary("les32", 0xFFFFFFFFu, 0x0u, 0x1u);
    ExpectBinary("les32", 0x0u, 0xFFFFFFFFu, 0x0u);
    ExpectBinary("les32", 0x80000000u, 0x7FFFFFFFu, 0x1u);
    ExpectBinary("les32", 0x7FFFFFFFu, 0x80000000u, 0x0u);
    ExpectBinary("les32", 0xFFFFFFFFu, 0xFFFFFFFFu, 0x1u);
    ExpectBinary("les32", 0xDEADBEEF00000005u, 0xCAFEF00D00000005u, 0x1u);
    ExpectBinary("les32", 0xDEADBEEF00000005u, 0x6u, 0x1u);
    ExpectBinary("les32", 0x80000000u, 0x80000000u, 0x1u);
    ExpectBinary("les32", 0xDEADBEEF00000006u, 0xCAFEF00D00000005u, 0x0u);
    ExpectBinary("les32", 0xDEADBEEF00000005u, 0xCAFEF00D00000006u, 0x1u);
  }

  TEST_METHOD(LeS64)
  {
    ExpectBinary("les64", 0x0u, 0x0u, 0x1u);
    ExpectBinary("les64", 0x1u, 0x2u, 0x1u);
    ExpectBinary("les64", 0x2u, 0x1u, 0x0u);
    ExpectBinary("les64", 0xFFFFFFFFFFFFFFFFu, 0x0u, 0x1u);
    ExpectBinary("les64", 0x0u, 0xFFFFFFFFFFFFFFFFu, 0x0u);
    ExpectBinary("les64", 0x8000000000000000u, 0x7FFFFFFFFFFFFFFFu, 0x1u);
    ExpectBinary("les64", 0x7FFFFFFFFFFFFFFFu, 0x8000000000000000u, 0x0u);
    ExpectBinary("les64", 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu, 0x1u);
    ExpectBinary("les64", 0x100000000u, 0x0u, 0x0u);
    ExpectBinary("les64", 0x0u, 0x100000000u, 0x1u);
    ExpectBinary("les64", 0x100000005u, 0x200000005u, 0x1u);
    ExpectBinary("les64", 0x8000000000000000u, 0x8000000000000000u, 0x1u);
  }

  TEST_METHOD(LeU32)
  {
    ExpectBinary("leu32", 0x0u, 0x0u, 0x1u);
    ExpectBinary("leu32", 0x1u, 0x2u, 0x1u);
    ExpectBinary("leu32", 0x2u, 0x1u, 0x0u);
    ExpectBinary("leu32", 0xFFFFFFFFu, 0x0u, 0x0u);
    ExpectBinary("leu32", 0x0u, 0xFFFFFFFFu, 0x1u);
    ExpectBinary("leu32", 0x80000000u, 0x7FFFFFFFu, 0x0u);
    ExpectBinary("leu32", 0x7FFFFFFFu, 0x80000000u, 0x1u);
    ExpectBinary("leu32", 0xFFFFFFFFu, 0xFFFFFFFFu, 0x1u);
    ExpectBinary("leu32", 0xDEADBEEF00000005u, 0xCAFEF00D00000005u, 0x1u);
    ExpectBinary("leu32", 0xDEADBEEF00000005u, 0x6u, 0x1u);
    ExpectBinary("leu32", 0x80000000u, 0x80000000u, 0x1u);
    ExpectBinary("leu32", 0xDEADBEEF00000006u, 0xCAFEF00D00000005u, 0x0u);
    ExpectBinary("leu32", 0xDEADBEEF00000005u, 0xCAFEF00D00000006u, 0x1u);
  }

  TEST_METHOD(LeU64)
  {
    ExpectBinary("leu64", 0x0u, 0x0u, 0x1u);
    ExpectBinary("leu64", 0x1u, 0x2u, 0x1u);
    ExpectBinary("leu64", 0x2u, 0x1u, 0x0u);
    ExpectBinary("leu64", 0xFFFFFFFFFFFFFFFFu, 0x0u, 0x0u);
    ExpectBinary("leu64", 0x0u, 0xFFFFFFFFFFFFFFFFu, 0x1u);
    ExpectBinary("leu64", 0x8000000000000000u, 0x7FFFFFFFFFFFFFFFu, 0x0u);
    ExpectBinary("leu64", 0x7FFFFFFFFFFFFFFFu, 0x8000000000000000u, 0x1u);
    ExpectBinary("leu64", 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu, 0x1u);
    ExpectBinary("leu64", 0x100000000u, 0x0u, 0x0u);
    ExpectBinary("leu64", 0x0u, 0x100000000u, 0x1u);
    ExpectBinary("leu64", 0x100000005u, 0x200000005u, 0x1u);
    ExpectBinary("leu64", 0x8000000000000000u, 0x8000000000000000u, 0x1u);
  }

  // Counting bits.
  TEST_METHOD(Clz32)
  {
    // The width for zero.
    ExpectUnary("clz32", 0x0u, 0x20u);
    ExpectUnary("clz32", 0x1u, 0x1Fu);
    ExpectUnary("clz32", 0x80000000u, 0x0u);
    ExpectUnary("clz32", 0xFFFFFFFFu, 0x0u);
    ExpectUnary("clz32", 0x10000u, 0xFu);
    ExpectUnary("clz32", 0xF00000u, 0x8u);
    ExpectUnary("clz32", 0x7FFFFFFFu, 0x1u);
    ExpectUnary("clz32", 0xDEADBEEF00000000u, 0x20u);
    ExpectUnary("clz32", 0xDEADBEEF00008000u, 0x10u);
    ExpectUnary("clz32", 0x55555555u, 0x1u);
    ExpectUnary("clz32", 0xAAAAAAAAu, 0x0u);
  }

  TEST_METHOD(Clz64)
  {
    // The width for zero.
    ExpectUnary("clz64", 0x0u, 0x40u);
    ExpectUnary("clz64", 0x1u, 0x3Fu);
    ExpectUnary("clz64", 0x8000000000000000u, 0x0u);
    ExpectUnary("clz64", 0xFFFFFFFFFFFFFFFFu, 0x0u);
    ExpectUnary("clz64", 0x100000000u, 0x1Fu);
    ExpectUnary("clz64", 0xF0000000000000u, 0x8u);
    ExpectUnary("clz64", 0x7FFFFFFFFFFFFFFFu, 0x1u);
    ExpectUnary("clz64", 0x80000000u, 0x20u);
    ExpectUnary("clz64", 0x5555555555555555u, 0x1u);
    ExpectUnary("clz64", 0x10000u, 0x2Fu);
  }

  TEST_METHOD(Ctz32)
  {
    // The width for zero.
    ExpectUnary("ctz32", 0x0u, 0x20u);
    ExpectUnary("ctz32", 0x1u, 0x0u);
    ExpectUnary("ctz32", 0x80000000u, 0x1Fu);
    ExpectUnary("ctz32", 0xFFFFFFFFu, 0x0u);
    ExpectUnary("ctz32", 0x10000u, 0x10u);
    ExpectUnary("ctz32", 0xF00000u, 0x14u);
    ExpectUnary("ctz32", 0x7FFFFFFFu, 0x0u);
    ExpectUnary("ctz32", 0xDEADBEEF00000000u, 0x20u);
    ExpectUnary("ctz32", 0xDEADBEEF00008000u, 0xFu);
    ExpectUnary("ctz32", 0x55555555u, 0x0u);
    ExpectUnary("ctz32", 0xAAAAAAAAu, 0x1u);
  }

  TEST_METHOD(Ctz64)
  {
    // The width for zero.
    ExpectUnary("ctz64", 0x0u, 0x40u);
    ExpectUnary("ctz64", 0x1u, 0x0u);
    ExpectUnary("ctz64", 0x8000000000000000u, 0x3Fu);
    ExpectUnary("ctz64", 0xFFFFFFFFFFFFFFFFu, 0x0u);
    ExpectUnary("ctz64", 0x100000000u, 0x20u);
    ExpectUnary("ctz64", 0xF0000000000000u, 0x34u);
    ExpectUnary("ctz64", 0x7FFFFFFFFFFFFFFFu, 0x0u);
    ExpectUnary("ctz64", 0x80000000u, 0x1Fu);
    ExpectUnary("ctz64", 0x5555555555555555u, 0x0u);
    ExpectUnary("ctz64", 0x10000u, 0x10u);
  }

  TEST_METHOD(PopCnt32)
  {
    ExpectUnary("popcnt32", 0x0u, 0x0u);
    ExpectUnary("popcnt32", 0x1u, 0x1u);
    ExpectUnary("popcnt32", 0x80000000u, 0x1u);
    ExpectUnary("popcnt32", 0xFFFFFFFFu, 0x20u);
    ExpectUnary("popcnt32", 0x10000u, 0x1u);
    ExpectUnary("popcnt32", 0xF00000u, 0x4u);
    ExpectUnary("popcnt32", 0x7FFFFFFFu, 0x1Fu);
    ExpectUnary("popcnt32", 0xDEADBEEF00000000u, 0x0u);
    ExpectUnary("popcnt32", 0xDEADBEEF00008000u, 0x1u);
    ExpectUnary("popcnt32", 0x55555555u, 0x10u);
    ExpectUnary("popcnt32", 0xAAAAAAAAu, 0x10u);
  }

  TEST_METHOD(PopCnt64)
  {
    ExpectUnary("popcnt64", 0x0u, 0x0u);
    ExpectUnary("popcnt64", 0x1u, 0x1u);
    ExpectUnary("popcnt64", 0x8000000000000000u, 0x1u);
    ExpectUnary("popcnt64", 0xFFFFFFFFFFFFFFFFu, 0x40u);
    ExpectUnary("popcnt64", 0x100000000u, 0x1u);
    ExpectUnary("popcnt64", 0xF0000000000000u, 0x4u);
    ExpectUnary("popcnt64", 0x7FFFFFFFFFFFFFFFu, 0x3Fu);
    ExpectUnary("popcnt64", 0x80000000u, 0x1u);
    ExpectUnary("popcnt64", 0x5555555555555555u, 0x20u);
    ExpectUnary("popcnt64", 0x10000u, 0x1u);
  }

  // Widening.
  TEST_METHOD(SExt8To32)
  {
    ExpectUnary("sext8to32", 0x0u, 0x0u);
    ExpectUnary("sext8to32", 0x7Fu, 0x7Fu);
    ExpectUnary("sext8to32", 0x80u, 0xFFFFFF80u);
    ExpectUnary("sext8to32", 0xFFu, 0xFFFFFFFFu);
    ExpectUnary("sext8to32", 0x100u, 0x0u);
    ExpectUnary("sext8to32", 0x7FFFu, 0xFFFFFFFFu);
    ExpectUnary("sext8to32", 0x8000u, 0x0u);
    ExpectUnary("sext8to32", 0xFFFFu, 0xFFFFFFFFu);
    ExpectUnary("sext8to32", 0x10000u, 0x0u);
    ExpectUnary("sext8to32", 0x7FFFFFFFu, 0xFFFFFFFFu);
    ExpectUnary("sext8to32", 0x80000000u, 0x0u);
    ExpectUnary("sext8to32", 0xFFFFFFFFu, 0xFFFFFFFFu);
    ExpectUnary("sext8to32", 0x100000000u, 0x0u);
    ExpectUnary("sext8to32", 0x123456789ABCDEF0u, 0xFFFFFFF0u);
    ExpectUnary("sext8to32", 0xFEDCBA98765432FFu, 0xFFFFFFFFu);
    ExpectUnary("sext8to32", 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFu);
  }

  TEST_METHOD(SExt16To32)
  {
    ExpectUnary("sext16to32", 0x0u, 0x0u);
    ExpectUnary("sext16to32", 0x7Fu, 0x7Fu);
    ExpectUnary("sext16to32", 0x80u, 0x80u);
    ExpectUnary("sext16to32", 0xFFu, 0xFFu);
    ExpectUnary("sext16to32", 0x100u, 0x100u);
    ExpectUnary("sext16to32", 0x7FFFu, 0x7FFFu);
    ExpectUnary("sext16to32", 0x8000u, 0xFFFF8000u);
    ExpectUnary("sext16to32", 0xFFFFu, 0xFFFFFFFFu);
    ExpectUnary("sext16to32", 0x10000u, 0x0u);
    ExpectUnary("sext16to32", 0x7FFFFFFFu, 0xFFFFFFFFu);
    ExpectUnary("sext16to32", 0x80000000u, 0x0u);
    ExpectUnary("sext16to32", 0xFFFFFFFFu, 0xFFFFFFFFu);
    ExpectUnary("sext16to32", 0x100000000u, 0x0u);
    ExpectUnary("sext16to32", 0x123456789ABCDEF0u, 0xFFFFDEF0u);
    ExpectUnary("sext16to32", 0xFEDCBA98765432FFu, 0x32FFu);
    ExpectUnary("sext16to32", 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFu);
  }

  TEST_METHOD(SExt8To64)
  {
    ExpectUnary("sext8to64", 0x0u, 0x0u);
    ExpectUnary("sext8to64", 0x7Fu, 0x7Fu);
    ExpectUnary("sext8to64", 0x80u, 0xFFFFFFFFFFFFFF80u);
    ExpectUnary("sext8to64", 0xFFu, 0xFFFFFFFFFFFFFFFFu);
    ExpectUnary("sext8to64", 0x100u, 0x0u);
    ExpectUnary("sext8to64", 0x7FFFu, 0xFFFFFFFFFFFFFFFFu);
    ExpectUnary("sext8to64", 0x8000u, 0x0u);
    ExpectUnary("sext8to64", 0xFFFFu, 0xFFFFFFFFFFFFFFFFu);
    ExpectUnary("sext8to64", 0x10000u, 0x0u);
    ExpectUnary("sext8to64", 0x7FFFFFFFu, 0xFFFFFFFFFFFFFFFFu);
    ExpectUnary("sext8to64", 0x80000000u, 0x0u);
    ExpectUnary("sext8to64", 0xFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu);
    ExpectUnary("sext8to64", 0x100000000u, 0x0u);
    ExpectUnary("sext8to64", 0x123456789ABCDEF0u, 0xFFFFFFFFFFFFFFF0u);
    ExpectUnary("sext8to64", 0xFEDCBA98765432FFu, 0xFFFFFFFFFFFFFFFFu);
    ExpectUnary("sext8to64", 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu);
  }

  TEST_METHOD(SExt16To64)
  {
    ExpectUnary("sext16to64", 0x0u, 0x0u);
    ExpectUnary("sext16to64", 0x7Fu, 0x7Fu);
    ExpectUnary("sext16to64", 0x80u, 0x80u);
    ExpectUnary("sext16to64", 0xFFu, 0xFFu);
    ExpectUnary("sext16to64", 0x100u, 0x100u);
    ExpectUnary("sext16to64", 0x7FFFu, 0x7FFFu);
    ExpectUnary("sext16to64", 0x8000u, 0xFFFFFFFFFFFF8000u);
    ExpectUnary("sext16to64", 0xFFFFu, 0xFFFFFFFFFFFFFFFFu);
    ExpectUnary("sext16to64", 0x10000u, 0x0u);
    ExpectUnary("sext16to64", 0x7FFFFFFFu, 0xFFFFFFFFFFFFFFFFu);
    ExpectUnary("sext16to64", 0x80000000u, 0x0u);
    ExpectUnary("sext16to64", 0xFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu);
    ExpectUnary("sext16to64", 0x100000000u, 0x0u);
    ExpectUnary("sext16to64", 0x123456789ABCDEF0u, 0xFFFFFFFFFFFFDEF0u);
    ExpectUnary("sext16to64", 0xFEDCBA98765432FFu, 0x32FFu);
    ExpectUnary("sext16to64", 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu);
  }

  TEST_METHOD(SExt32To64)
  {
    ExpectUnary("sext32to64", 0x0u, 0x0u);
    ExpectUnary("sext32to64", 0x7Fu, 0x7Fu);
    ExpectUnary("sext32to64", 0x80u, 0x80u);
    ExpectUnary("sext32to64", 0xFFu, 0xFFu);
    ExpectUnary("sext32to64", 0x100u, 0x100u);
    ExpectUnary("sext32to64", 0x7FFFu, 0x7FFFu);
    ExpectUnary("sext32to64", 0x8000u, 0x8000u);
    ExpectUnary("sext32to64", 0xFFFFu, 0xFFFFu);
    ExpectUnary("sext32to64", 0x10000u, 0x10000u);
    ExpectUnary("sext32to64", 0x7FFFFFFFu, 0x7FFFFFFFu);
    ExpectUnary("sext32to64", 0x80000000u, 0xFFFFFFFF80000000u);
    ExpectUnary("sext32to64", 0xFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu);
    ExpectUnary("sext32to64", 0x100000000u, 0x0u);
    ExpectUnary("sext32to64", 0x123456789ABCDEF0u, 0xFFFFFFFF9ABCDEF0u);
    ExpectUnary("sext32to64", 0xFEDCBA98765432FFu, 0x765432FFu);
    ExpectUnary("sext32to64", 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFFFFFFFFFu);
  }

  TEST_METHOD(ZExt8)
  {
    ExpectUnary("zext8", 0x0u, 0x0u);
    ExpectUnary("zext8", 0x7Fu, 0x7Fu);
    ExpectUnary("zext8", 0x80u, 0x80u);
    ExpectUnary("zext8", 0xFFu, 0xFFu);
    ExpectUnary("zext8", 0x100u, 0x0u);
    ExpectUnary("zext8", 0x7FFFu, 0xFFu);
    ExpectUnary("zext8", 0x8000u, 0x0u);
    ExpectUnary("zext8", 0xFFFFu, 0xFFu);
    ExpectUnary("zext8", 0x10000u, 0x0u);
    ExpectUnary("zext8", 0x7FFFFFFFu, 0xFFu);
    ExpectUnary("zext8", 0x80000000u, 0x0u);
    ExpectUnary("zext8", 0xFFFFFFFFu, 0xFFu);
    ExpectUnary("zext8", 0x100000000u, 0x0u);
    ExpectUnary("zext8", 0x123456789ABCDEF0u, 0xF0u);
    ExpectUnary("zext8", 0xFEDCBA98765432FFu, 0xFFu);
    ExpectUnary("zext8", 0xFFFFFFFFFFFFFFFFu, 0xFFu);
  }

  TEST_METHOD(ZExt16)
  {
    ExpectUnary("zext16", 0x0u, 0x0u);
    ExpectUnary("zext16", 0x7Fu, 0x7Fu);
    ExpectUnary("zext16", 0x80u, 0x80u);
    ExpectUnary("zext16", 0xFFu, 0xFFu);
    ExpectUnary("zext16", 0x100u, 0x100u);
    ExpectUnary("zext16", 0x7FFFu, 0x7FFFu);
    ExpectUnary("zext16", 0x8000u, 0x8000u);
    ExpectUnary("zext16", 0xFFFFu, 0xFFFFu);
    ExpectUnary("zext16", 0x10000u, 0x0u);
    ExpectUnary("zext16", 0x7FFFFFFFu, 0xFFFFu);
    ExpectUnary("zext16", 0x80000000u, 0x0u);
    ExpectUnary("zext16", 0xFFFFFFFFu, 0xFFFFu);
    ExpectUnary("zext16", 0x100000000u, 0x0u);
    ExpectUnary("zext16", 0x123456789ABCDEF0u, 0xDEF0u);
    ExpectUnary("zext16", 0xFEDCBA98765432FFu, 0x32FFu);
    ExpectUnary("zext16", 0xFFFFFFFFFFFFFFFFu, 0xFFFFu);
  }

  TEST_METHOD(ZExt32)
  {
    ExpectUnary("zext32", 0x0u, 0x0u);
    ExpectUnary("zext32", 0x7Fu, 0x7Fu);
    ExpectUnary("zext32", 0x80u, 0x80u);
    ExpectUnary("zext32", 0xFFu, 0xFFu);
    ExpectUnary("zext32", 0x100u, 0x100u);
    ExpectUnary("zext32", 0x7FFFu, 0x7FFFu);
    ExpectUnary("zext32", 0x8000u, 0x8000u);
    ExpectUnary("zext32", 0xFFFFu, 0xFFFFu);
    ExpectUnary("zext32", 0x10000u, 0x10000u);
    ExpectUnary("zext32", 0x7FFFFFFFu, 0x7FFFFFFFu);
    ExpectUnary("zext32", 0x80000000u, 0x80000000u);
    ExpectUnary("zext32", 0xFFFFFFFFu, 0xFFFFFFFFu);
    ExpectUnary("zext32", 0x100000000u, 0x0u);
    ExpectUnary("zext32", 0x123456789ABCDEF0u, 0x9ABCDEF0u);
    ExpectUnary("zext32", 0xFEDCBA98765432FFu, 0x765432FFu);
    ExpectUnary("zext32", 0xFFFFFFFFFFFFFFFFu, 0xFFFFFFFFu);
  }

  // Division by zero stops the instance, and a 32-bit division looks at the low half of its divisor only.
  TEST_METHOD(ADivisionByZeroStopsTheInstance)
  {
    for (const char* instruction : {"divs32", "divu32", "rems32", "remu32", "divs64", "divu64", "rems64", "remu64"})
    {
      ExpectBinaryFault(instruction, 1, 0, PCode::FaultKind::DivisionByZero);
      ExpectBinaryFault(instruction, 0, 0, PCode::FaultKind::DivisionByZero);
      ExpectBinaryFault(instruction, 0x8000000000000000u, 0, PCode::FaultKind::DivisionByZero);
    }
  }

  TEST_METHOD(A32BitDivisionLooksAtTheLowHalfOfItsDivisor)
  {
    for (const char* instruction : {"divs32", "divu32", "rems32", "remu32"})
    {
      ExpectBinaryFault(instruction, 1, 0xFFFFFFFF00000000u, PCode::FaultKind::DivisionByZero);
    }
    // The same divisor is not zero to a 64-bit division.
    ExpectBinary("divu64", 0xFFFFFFFF00000000u, 0xFFFFFFFF00000000u, 1);
    ExpectBinary("remu64", 1, 0xFFFFFFFF00000000u, 1);
  }
};

} // namespace Neuron::RuntimeTests
