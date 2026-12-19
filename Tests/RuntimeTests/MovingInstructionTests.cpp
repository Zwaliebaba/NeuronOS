// Tests/RuntimeTests/MovingInstructionTests.cpp
//
// Known answers for the instructions that move a value or load a constant, and for the two that add a constant
// written in the instruction (Design/Components.md, "The instructions").
#include "pch.h"
#include "Tests/RuntimeTests/RunHelpers.h"

#include <cstdint>
#include <string>
#include <string_view>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeTests
{

namespace
{

// What one instruction leaves in slot 0, which starts as `_before`.
std::uint64_t After(std::string_view _instruction, std::uint64_t _before)
{
  Program program(OneFunction("returns params 1 slots 1", std::string(_instruction) + "\nret s0"));
  return program.Returns(1, {_before});
}

constexpr std::uint64_t ALL_ONES = 0xFFFFFFFFFFFFFFFFu;

} // namespace

TEST_CLASS(MovingInstructionTests)
{
public:
  TEST_METHOD(MovCopiesAll64Bits)
  {
    ExpectUnary("mov", 0, 0);
    ExpectUnary("mov", 0x123456789ABCDEF0u, 0x123456789ABCDEF0u);
    ExpectUnary("mov", ALL_ONES, ALL_ONES);
  }

  TEST_METHOD(Const32LeavesTheUpperHalfZero)
  {
    Assert::AreEqual(std::uint64_t{0}, After("const32 s0, 0", ALL_ONES));
    Assert::AreEqual(std::uint64_t{0x7FFFFFFFu}, After("const32 s0, 0x7FFFFFFF", ALL_ONES));
    Assert::AreEqual(std::uint64_t{0x80000000u}, After("const32 s0, 0x80000000", ALL_ONES));
    Assert::AreEqual(std::uint64_t{0xFFFFFFFFu}, After("const32 s0, 0xFFFFFFFF", ALL_ONES));
    // The same bits, written as a negative number.
    Assert::AreEqual(std::uint64_t{0xFFFFFFFFu}, After("const32 s0, -1", ALL_ONES));
  }

  TEST_METHOD(Const64WidensItsConstantAsASignedNumber)
  {
    Assert::AreEqual(std::uint64_t{0}, After("const64 s0, 0", ALL_ONES));
    Assert::AreEqual(std::uint64_t{0x7FFFFFFFu}, After("const64 s0, 0x7FFFFFFF", ALL_ONES));
    Assert::AreEqual(std::uint64_t{0xFFFFFFFF80000000u}, After("const64 s0, 0x80000000", 0));
    Assert::AreEqual(std::uint64_t{0xFFFFFFFF80000000u}, After("const64 s0, -2147483648", 0));
    Assert::AreEqual(ALL_ONES, After("const64 s0, -1", 0));
    Assert::AreEqual(ALL_ONES, After("const64 s0, 0xFFFFFFFF", 0));
  }

  TEST_METHOD(ConstWLoadsAnEntryOfTheConstantsSection)
  {
    Assert::AreEqual(std::uint64_t{0x123456789ABCDEF0u}, After("constw s0, =0x123456789ABCDEF0", ALL_ONES));
    Assert::AreEqual(ALL_ONES, After("constw s0, =0xFFFFFFFFFFFFFFFF", 0));
    Assert::AreEqual(std::uint64_t{0}, After("constw s0, =0", ALL_ONES));
  }

  TEST_METHOD(ConstWTakesTheEntryItsIndexNames)
  {
    // Entries are first loaded in the order they are held, and loaded again in any order.
    Program program(".version 1\n.frames 4\n.constant 0x1111111111111111\n.constant 0x2222222222222222\n"
                    ".function F returns params 0 slots 2\n"
                    "  constw s1, 0\n  constw s0, 1\n  constw s1, =0x4444444444444444\n  xor64 s0, s0, s1\n"
                    "  constw s1, 0\n  xor64 s0, s0, s1\n  ret s0\n.end\n");
    Assert::AreEqual(std::uint64_t{0x7777777777777777u}, program.Returns(1, {}));
  }

  TEST_METHOD(AddI32AddsASignedConstantToTheLowHalf)
  {
    Assert::AreEqual(std::uint64_t{6}, After("addi32 s0, 1", 5));
    Assert::AreEqual(std::uint64_t{4}, After("addi32 s0, -1", 5));
    Assert::AreEqual(std::uint64_t{0}, After("addi32 s0, 1", 0xFFFFFFFFu));
    Assert::AreEqual(std::uint64_t{0xFFFFFFFFu}, After("addi32 s0, -1", 0));
    Assert::AreEqual(std::uint64_t{0x80000000u}, After("addi32 s0, 1", 0x7FFFFFFFu));
    Assert::AreEqual(std::uint64_t{0}, After("addi32 s0, 0x80000000", 0x80000000u));
    // The upper half is not read, and is zero afterwards.
    Assert::AreEqual(std::uint64_t{8}, After("addi32 s0, 3", 0xDEADBEEF00000005u));
  }

  TEST_METHOD(AddI64AddsASignedConstant)
  {
    Assert::AreEqual(std::uint64_t{6}, After("addi64 s0, 1", 5));
    Assert::AreEqual(ALL_ONES, After("addi64 s0, -1", 0));
    Assert::AreEqual(std::uint64_t{0x100000000u}, After("addi64 s0, 1", 0xFFFFFFFFu));
    Assert::AreEqual(std::uint64_t{0x8000000000000000u}, After("addi64 s0, 1", 0x7FFFFFFFFFFFFFFFu));
    Assert::AreEqual(std::uint64_t{0}, After("addi64 s0, 1", ALL_ONES));
    // A constant with its top bit set is a negative number: two to the power of 31 is taken off.
    Assert::AreEqual(std::uint64_t{0xFFFFFFFF80000000u}, After("addi64 s0, 0x80000000", 0));
    Assert::AreEqual(std::uint64_t{0x80000000u}, After("addi64 s0, -2147483648", 0x100000000u));
  }
};

} // namespace Neuron::RuntimeTests
