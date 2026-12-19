// Tests/AssemblerTests/AssembleFaultTests.cpp
//
// Every way the assembler refuses a text, and the line it says the fault is on. The assembler writes a component
// the verifier will refuse when it is told to, so each of these is a fault of the text itself.
#include "pch.h"
#include "Tools/Assembler/AssembleFault.h"
#include "Tools/Assembler/Assembler.h"
#include "Tests/AssemblerTests/AssembleHelpers.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::AssemblerTests
{

namespace
{

using Assembler::AssembleFault;

// A fault on the third line: the one line of a function.
void ExpectInFunction(AssembleFault _expected, std::string_view _line)
{
  ExpectFault(_expected, 3, ".version 1\n.function F params 0 slots 8\n" + std::string(_line) + "\n.end\n");
}

// A fault on the fourth line: a line of an operation.
void ExpectInOperation(AssembleFault _expected, std::string_view _line)
{
  ExpectFault(_expected, 4, ".version 1\n.interface Journal fused import\n.operation Append write\n" + std::string(_line) + "\n.end\n");
}

// A fault on the third line: a line of data.
void ExpectInData(AssembleFault _expected, std::string_view _line)
{
  ExpectFault(_expected, 3, ".version 1\n.data\n" + std::string(_line) + "\n");
}

} // namespace

TEST_CLASS(AssembleFaultTests)
{
public:
  TEST_METHOD(ALineThatCanNotBeRead)
  {
    ExpectFault(AssembleFault::BadCharacter, 2, ".version 1\n.memory #\n");
    ExpectFault(AssembleFault::BadNumber, 2, ".version 1\n.memory 12abc\n");
    ExpectFault(AssembleFault::BadString, 3, ".version 1\n.data\n.bytes \"adder\n");
    ExpectFault(AssembleFault::BadCharacter, 1, "?\n.version 1\n");
  }

  TEST_METHOD(TheVersionComesFirst)
  {
    ExpectFault(AssembleFault::VersionNotFirst, 1, ".memory 4096\n.version 1\n");
    ExpectFault(AssembleFault::VersionNotFirst, 3, "; a comment\n\nlabel:\n.version 1\n");
    ExpectFault(AssembleFault::VersionNotFirst, 1, ".bogus\n.version 1\n"); // whatever stands first, it is not the version
    ExpectFault(AssembleFault::VersionNotFirst, 0, "");
    ExpectFault(AssembleFault::VersionNotFirst, 0, "; nothing but a comment\n\n");
    ExpectFault(AssembleFault::DuplicateDirective, 2, ".version 1\n.version 1\n");
    ExpectFault(AssembleFault::UnexpectedToken, 1, ".version\n");
    ExpectFault(AssembleFault::UnexpectedToken, 1, ".version one\n");
    ExpectFault(AssembleFault::UnexpectedToken, 1, ".version 1 2\n");
    ExpectFault(AssembleFault::NumberOutOfRange, 1, ".version 4294967296\n");
    ExpectFault(AssembleFault::NumberOutOfRange, 1, ".version -1\n");
  }

  TEST_METHOD(ADirectiveThatIsGivenOnce)
  {
    ExpectFault(AssembleFault::DuplicateDirective, 3, ".version 1\n.memory 1\n.memory 1\n");
    ExpectFault(AssembleFault::DuplicateDirective, 3, ".version 1\n.frames 1\n.frames 2\n");
    ExpectFault(AssembleFault::DuplicateDirective, 3, ".version 1\n.callarea 1\n.callarea 1\n");
    ExpectFault(AssembleFault::DuplicateDirective, 4, ".version 1\n.interface A fused import\n.states 2\n.states 2\n.end\n");
    ExpectInOperation(AssembleFault::NumberOutOfRange, ".protocol 1 0 0"); // one state, so there is no state 1
    ExpectFault(AssembleFault::DuplicateDirective, 5,
                ".version 1\n.interface A fused import\n.operation F read\n.protocol 0 0 0\n.protocol 0 0 0\n.end\n");
    ExpectFault(AssembleFault::DuplicateDirective, 5,
                ".version 1\n.interface A fused import\n.operation F read\n.protocol never\n.protocol 0 0 0\n.end\n");
    ExpectFault(AssembleFault::DuplicateDirective, 5,
                ".version 1\n.interface A fused import\n.operation F read\n.protocol 0 0 0\n.protocol never\n.end\n");
    ExpectFault(AssembleFault::DuplicateDirective, 5,
                ".version 1\n.interface A fused import\n.operation F read\n.protocol never\n.protocol never\n.end\n");
  }

  TEST_METHOD(ADirectiveThereIsNoneOf)
  {
    ExpectFault(AssembleFault::UnknownDirective, 2, ".version 1\n.bogus 1\n");
    ExpectFault(AssembleFault::UnknownDirective, 3, ".version 1\n.data\n.u128 1\n");
    ExpectFault(AssembleFault::UnknownDirective, 3, ".version 1\n.interface A fused import\n.bogus\n.end\n");
    ExpectInOperation(AssembleFault::UnknownDirective, ".bogus");
    ExpectFault(AssembleFault::UnknownDirective, 3, ".version 1\n.function F params 0 slots 1\n.bogus\n.end\n");
  }

  TEST_METHOD(ALineOutsideWhereItBelongs)
  {
    ExpectFault(AssembleFault::Misplaced, 2, ".version 1\nretv\n");
    ExpectFault(AssembleFault::Misplaced, 2, ".version 1\n.end\n");
    ExpectFault(AssembleFault::Misplaced, 2, ".version 1\n.word 0\n");
    ExpectFault(AssembleFault::Misplaced, 2, ".version 1\n.u8 1\n");  // data before `.rodata` or `.data`
    ExpectFault(AssembleFault::Misplaced, 2, ".version 1\nlabel:\n"); // and a label of none
    ExpectFault(AssembleFault::Misplaced, 2, ".version 1\n.operation F read\n");
    ExpectFault(AssembleFault::Misplaced, 2, ".version 1\n.export F\n");
    ExpectFault(AssembleFault::Misplaced, 2, ".version 1\n.states 2\n");
    ExpectInFunction(AssembleFault::Misplaced, ".u8 1");
    ExpectInFunction(AssembleFault::Misplaced, ".memory 4096");
    ExpectInFunction(AssembleFault::Misplaced, ".rodata");
    ExpectFault(AssembleFault::Misplaced, 3, ".version 1\n.interface A fused import\n.param value u8\n.end\n");
    ExpectFault(AssembleFault::Misplaced, 3, ".version 1\n.interface A fused import\n.protocol 0 0 0\n.end\n");
    ExpectFault(AssembleFault::Misplaced, 3, ".version 1\n.interface A fused import\n.export F\n.end\n");
    ExpectFault(AssembleFault::Misplaced, 3, ".version 1\n.interface A fused import\nretv\n.end\n");
    ExpectFault(AssembleFault::Misplaced, 3, ".version 1\n.interface A fused import\nlabel:\n.end\n");
    ExpectFault(AssembleFault::Misplaced, 3, ".version 1\n.interface A fused import\n.word 0\n.end\n");
    // The protocol is written against the number of states, so that number comes before any operation.
    ExpectFault(AssembleFault::Misplaced, 4, ".version 1\n.interface A fused import\n.operation F read\n.states 2\n.end\n");
  }

  TEST_METHOD(AFunctionOrAnInterfaceThatIsNotEnded)
  {
    ExpectFault(AssembleFault::MissingEnd, 3, ".version 1\n.function F params 0 slots 1\nretv\n");
    ExpectFault(AssembleFault::MissingEnd, 2, ".version 1\n.interface A fused import\n");
    ExpectFault(AssembleFault::MissingEnd, 3, ".version 1\n.function F params 0 slots 1\n.function G params 0 slots 1\n.end\n");
    ExpectFault(AssembleFault::MissingEnd, 3, ".version 1\n.interface A fused import\n.function G params 0 slots 1\n.end\n");
    ExpectFault(AssembleFault::MissingEnd, 3, ".version 1\n.function F params 0 slots 1\n.interface A fused import\n.end\n");
  }

  TEST_METHOD(AFunctionsFirstLine)
  {
    ExpectFault(AssembleFault::UnexpectedToken, 2, ".version 1\n.function\n.end\n");
    ExpectFault(AssembleFault::UnexpectedToken, 2, ".version 1\n.function F slots 1 params 0\n.end\n");
    ExpectFault(AssembleFault::UnexpectedToken, 2, ".version 1\n.function F params 0\n.end\n");
    ExpectFault(AssembleFault::UnexpectedToken, 2, ".version 1\n.function F params 0 slots\n.end\n");
    ExpectFault(AssembleFault::UnexpectedToken, 2, ".version 1\n.function F params 0 slots 1 returns\n.end\n");
    ExpectFault(AssembleFault::NumberOutOfRange, 2, ".version 1\n.function F params 65536 slots 1\n.end\n");
    ExpectFault(AssembleFault::NumberOutOfRange, 2, ".version 1\n.function F params 0 slots 4294967296\n.end\n");
    ExpectFault(AssembleFault::UnexpectedToken, 3, ".version 1\n.function F params 0 slots 1\n.end now\n");
  }

  TEST_METHOD(ANameThatIsTakenOrMayNotBeOne)
  {
    ExpectFault(AssembleFault::DuplicateName, 4, ".version 1\n.function F params 0 slots 1\n.end\n.function F params 0 slots 1\n.end\n");
    ExpectFault(AssembleFault::DuplicateName, 4, ".version 1\n.data\nhere: .u8 1\nhere: .u8 2\n");
    // Functions and data share their names, since either may stand where a number does.
    ExpectFault(AssembleFault::DuplicateName, 5, ".version 1\n.function F params 0 slots 1\n.end\n.data\nF: .u8 1\n");
    ExpectFault(AssembleFault::DuplicateName, 4, ".version 1\n.function F params 0 slots 1\nhere: retv\nhere: retv\n.end\n");
    ExpectFault(AssembleFault::ReservedName, 2, ".version 1\n.function s1 params 0 slots 1\n.end\n");
    ExpectFault(AssembleFault::ReservedName, 3, ".version 1\n.data\ns0: .u8 1\n");
    ExpectInFunction(AssembleFault::ReservedName, "s2: retv");
  }

  TEST_METHOD(ANameThatNothingHas)
  {
    ExpectInFunction(AssembleFault::UnknownName, "jmp nowhere");
    ExpectInFunction(AssembleFault::UnknownName, "call Missing, s0, s0");
    ExpectInFunction(AssembleFault::UnknownName, "const32 s1, missing");
    ExpectInFunction(AssembleFault::UnknownName, "constw s1, =missing");
    ExpectInFunction(AssembleFault::UnknownName, "calli s1, Missing.Write");
    ExpectInData(AssembleFault::UnknownName, ".address missing");
    ExpectFault(AssembleFault::UnknownName, 2, ".version 1\n.constant missing\n");
    ExpectFault(AssembleFault::UnknownName, 4, ".version 1\n.interface A fused export\n.operation F read\n.export Missing\n.end\n");
    ExpectInOperation(AssembleFault::UnknownName, ".param value handle lend Missing");
    ExpectInOperation(AssembleFault::UnknownName, ".param value handle lend 1"); // there is no interface at place 1
    ExpectFault(
      AssembleFault::UnknownName, 6,
      ".version 1\n.interface A fused import\n.operation F read\n.end\n.function G params 0 slots 2\ncalli s1, A.Missing\n.end\n");
    // A label of another function is not one of this function.
    ExpectFault(AssembleFault::UnknownName, 6,
                ".version 1\n.function F params 0 slots 1\nhere: retv\n.end\n.function G params 0 slots 1\njmp here\n.end\n");
    // And a jump goes to a label, not to a function or to data.
    ExpectFault(AssembleFault::UnknownName, 3, ".version 1\n.function F params 0 slots 1\njmp F\n.end\n");
  }

  TEST_METHOD(ANameThatTwoThingsHave)
  {
    const std::string twoLogs = ".version 1\n"
                                ".interface Log fused import\n.operation Write write\n.end\n"
                                ".interface Log splittable import\n.operation Write write\n.end\n";
    ExpectFault(AssembleFault::AmbiguousName, 9, twoLogs + ".function F params 0 slots 2\ncalli s1, Log.Write\n.end\n");
    ExpectFault(AssembleFault::AmbiguousName, 10,
                twoLogs + ".interface User fused import\n.operation Take write\n.param value handle lend Log\n.end\n");
    ExpectFault(AssembleFault::AmbiguousName, 7,
                ".version 1\n.interface A fused import\n.operation F read\n.operation F write\n.end\n"
                ".function G params 0 slots 2\ncalli s1, A.F\n.end\n");
  }

  TEST_METHOD(AnInstructionThereIsNoneOf)
  {
    ExpectInFunction(AssembleFault::UnknownInstruction, "bogus s1, s2");
    ExpectInFunction(AssembleFault::UnknownInstruction, "ADD64 s1, s2, s3");
    ExpectInFunction(AssembleFault::UnknownInstruction, "s1 s2");
  }

  TEST_METHOD(NotAsManyFieldsAsTheRowHas)
  {
    ExpectInFunction(AssembleFault::WrongOperandCount, "add64 s1, s2");
    ExpectInFunction(AssembleFault::WrongOperandCount, "add64");
    ExpectInFunction(AssembleFault::WrongOperandCount, "add64 s1, s2, s3, s4");
    ExpectInFunction(AssembleFault::WrongOperandCount, "retv s1");
    ExpectInFunction(AssembleFault::WrongOperandCount, "const32 s1");
    ExpectInFunction(AssembleFault::WrongOperandCount, "jmp");
    ExpectInFunction(AssembleFault::WrongOperandCount, "add64 s1, s2,");
    ExpectInFunction(AssembleFault::UnexpectedToken, "add64 s1 s2, s3");
    ExpectInFunction(AssembleFault::UnexpectedToken, "add64 s1, s2, s3 s4");
  }

  TEST_METHOD(ASlotWhereANumberBelongsOrTheOtherWayRound)
  {
    ExpectInFunction(AssembleFault::WrongOperand, "add64 1, s2, s3");
    ExpectInFunction(AssembleFault::WrongOperand, "add64 s1, s2, done");
    ExpectInFunction(AssembleFault::WrongOperand, "const32 s1, s2");
    ExpectInFunction(AssembleFault::WrongOperand, "ld64 s1, s2, s3");
    ExpectInFunction(AssembleFault::WrongOperand, "call s1, s0, s0");
    ExpectInFunction(AssembleFault::WrongOperand, "jmp s1");
    ExpectInFunction(AssembleFault::WrongOperand, "jmp 1.5");
    ExpectInFunction(AssembleFault::WrongOperand, "constw s1, s2");
    ExpectInFunction(AssembleFault::WrongOperand, "constw s1, =s2");
    ExpectInFunction(AssembleFault::WrongOperand, "calli s1, s2");
    ExpectInFunction(AssembleFault::WrongOperand, "calli s1, Write");
    ExpectInFunction(AssembleFault::WrongOperand, "end 4"); // `end` takes a slot (ADR-014)
    ExpectInFunction(AssembleFault::WrongOperand, "add64 s1, s2, \"text\"");
    ExpectInData(AssembleFault::WrongOperand, ".u32 1.5");
    ExpectFault(AssembleFault::WrongOperand, 2, ".version 1\n.constant s1\n");
  }

  TEST_METHOD(ANumberThatDoesNotFitItsField)
  {
    ExpectInFunction(AssembleFault::NumberOutOfRange, "add64 s65536, s2, s3");
    ExpectInFunction(AssembleFault::NumberOutOfRange, "ld64 s1, s2, 65536");
    ExpectInFunction(AssembleFault::NumberOutOfRange, "ld64 s1, s2, -1");
    ExpectInFunction(AssembleFault::NumberOutOfRange, "call 65536, s0, s0");
    ExpectInFunction(AssembleFault::NumberOutOfRange, "const32 s1, 4294967296");
    ExpectInFunction(AssembleFault::NumberOutOfRange, "const32 s1, -2147483649");
    ExpectInFunction(AssembleFault::NumberOutOfRange, "const32 s1, 1.5"); // a binary64 number is 64 bits
    ExpectInFunction(AssembleFault::NumberOutOfRange, "jmp 4294967296");
    ExpectInFunction(AssembleFault::NumberOutOfRange, "constw s1, 4294967296");
    ExpectInData(AssembleFault::NumberOutOfRange, ".u8 256");
    ExpectInData(AssembleFault::NumberOutOfRange, ".u8 -129");
    ExpectInData(AssembleFault::NumberOutOfRange, ".u16 65536");
    ExpectInData(AssembleFault::NumberOutOfRange, ".u32 4294967296");
    ExpectInData(AssembleFault::NumberOutOfRange, ".align 0");
    ExpectInData(AssembleFault::NumberOutOfRange, ".zero -1");
    ExpectFault(AssembleFault::NumberOutOfRange, 2, ".version 1\n.header version 4294967296\n");
    ExpectFault(AssembleFault::NumberOutOfRange, 3, ".version 1\n.interface A fused import\n.states 256\n.end\n");
    ExpectInOperation(AssembleFault::NumberOutOfRange, ".protocol 0 256 0");
    ExpectInOperation(AssembleFault::NumberOutOfRange, ".param block 4294967296 { u8*1 @0 }");
    ExpectInOperation(AssembleFault::NumberOutOfRange, ".param block 4 { u8*4294967296 @0 }");
    ExpectInOperation(AssembleFault::NumberOutOfRange, ".param block 4 { u8*1 @-1 }");
    ExpectFault(AssembleFault::NumberOutOfRange, 4, ".version 1\n.interface A fused export\n.operation F read\n.export -1\n.end\n");
  }

  TEST_METHOD(ANameLongerThanADescriptionCanHold)
  {
    const std::string longName(256, 'a');
    ExpectFault(AssembleFault::NumberOutOfRange, 2, ".version 1\n.interface " + longName + " fused import\n.end\n");
    ExpectFault(AssembleFault::NumberOutOfRange, 3, ".version 1\n.interface A fused import\n.operation " + longName + " read\n.end\n");
    const std::string longest(255, 'a');
    Assert::IsFalse(AssembleText(".version 1\n.interface " + longest + " fused import\n.operation " + longest + " read\n.end\n").empty());
  }

  TEST_METHOD(MoreParametersThanADescriptionCanCount)
  {
    std::string text = ".version 1\n.interface A fused import\n.operation F read\n";
    for (int index = 0; index < 255; ++index)
    {
      text += ".param value u8\n";
    }
    Assert::IsFalse(AssembleText(text + ".end\n").empty());
    ExpectFault(AssembleFault::NumberOutOfRange, 259, text + ".param value u8\n.end\n");
  }

  TEST_METHOD(AWordThatIsNotOneOfTheFew)
  {
    ExpectFault(AssembleFault::UnknownWord, 2, ".version 1\n.interface A welded import\n.end\n");
    ExpectFault(AssembleFault::UnknownWord, 2, ".version 1\n.interface A fused borrow\n.end\n");
    ExpectFault(AssembleFault::UnknownWord, 3, ".version 1\n.interface A fused import\n.operation F update\n.end\n");
    ExpectFault(AssembleFault::UnknownWord, 2, ".version 1\n.header checksum 1\n");
    ExpectInOperation(AssembleFault::UnknownWord, ".param scalar u8");
    ExpectInOperation(AssembleFault::UnknownWord, ".param value u128");
    ExpectInOperation(AssembleFault::UnknownWord, ".param value handle borrow self");
    ExpectInOperation(AssembleFault::UnknownWord, ".param block 8 { word*1 @0 }");
  }

  TEST_METHOD(AnInterfacesLinesThatEndTooSoonOrGoOn)
  {
    ExpectFault(AssembleFault::UnexpectedToken, 2, ".version 1\n.interface A fused\n.end\n");
    ExpectFault(AssembleFault::UnexpectedToken, 2, ".version 1\n.interface A fused import more\n.end\n");
    ExpectFault(AssembleFault::UnexpectedToken, 2, ".version 1\n.interface 7 fused import\n.end\n");
    ExpectFault(AssembleFault::UnexpectedToken, 3, ".version 1\n.interface A fused import\n.operation F\n.end\n");
    ExpectInOperation(AssembleFault::UnexpectedToken, ".protocol 0 0");
    ExpectInOperation(AssembleFault::UnexpectedToken, ".protocol 0 0 0 0");
    ExpectInOperation(AssembleFault::UnexpectedToken, ".protocol closed 0 0");
    ExpectInOperation(AssembleFault::UnexpectedToken, ".param");
    ExpectInOperation(AssembleFault::UnexpectedToken, ".param value");
    ExpectInOperation(AssembleFault::UnexpectedToken, ".param value u8 u8");
    ExpectInOperation(AssembleFault::UnexpectedToken, ".param value handle lend");
    ExpectInOperation(AssembleFault::UnexpectedToken, ".param block { u8*1 @0 }");
    ExpectInOperation(AssembleFault::UnexpectedToken, ".param block 8 u8*1 @0");
    ExpectInOperation(AssembleFault::UnexpectedToken, ".param block 8 { u8 1 @0 }");
    ExpectInOperation(AssembleFault::UnexpectedToken, ".param block 8 { u8*1 0 }");
    ExpectInOperation(AssembleFault::UnexpectedToken, ".param block 8 { u8*1 @0 u8*1 @1 }");
    ExpectInOperation(AssembleFault::UnexpectedToken, ".param block 8 { u8*1 @0");
    ExpectInOperation(AssembleFault::UnexpectedToken, ".param block 8 { u8*1 @0 } }");
    ExpectFault(AssembleFault::UnexpectedToken, 4, ".version 1\n.interface Journal fused export\n.operation Append write\n.export\n.end\n");
    ExpectFault(AssembleFault::UnexpectedToken, 4,
                ".version 1\n.interface Journal fused export\n.operation Append write\n.export 1 2\n.end\n");
  }

  TEST_METHOD(AnExportInAnInterfaceThatIsNotExported)
  {
    // Only an exported interface has functions that carry out its operations.
    ExpectInOperation(AssembleFault::Misplaced, ".export 1");
    ExpectInOperation(AssembleFault::Misplaced, ".export");
    ExpectFault(AssembleFault::Misplaced, 4, ".version 1\n.interface Journal fused named\n.operation Append write\n.export 1\n.end\n");
    ExpectFault(AssembleFault::Misplaced, 4,
                ".version 1\n.interface Journal splittable import\n.operation Append write\n.export Append\n.end\n");
    Assert::IsFalse(AssembleText(".version 1\n.interface Journal fused export\n.operation Append write\n.export 1\n.end\n").empty());
  }

  TEST_METHOD(AFloatingPointNumberWhereBitsAreNotWhatIsWanted)
  {
    // Its bits would fit each of these fields, and it is refused all the same.
    ExpectInFunction(AssembleFault::WrongOperand, "ld8u s1, s2, 0.0");
    ExpectInFunction(AssembleFault::WrongOperand, "ld8u s1, s2, 0.0f");
    ExpectInFunction(AssembleFault::WrongOperand, "addi64 s1, 1.5f");
    ExpectInFunction(AssembleFault::WrongOperand, "addi32 s1, 0.0f");
    ExpectInFunction(AssembleFault::WrongOperand, "const64 s1, 1.5f");
    ExpectInFunction(AssembleFault::WrongOperand, "stop 0.0f");
    ExpectInFunction(AssembleFault::WrongOperand, "end 0.0");
    ExpectInFunction(AssembleFault::WrongOperand, "call 0.0f, s0, s0");
    ExpectInFunction(AssembleFault::WrongOperand, "constw s1, 0.0f");
    ExpectInFunction(AssembleFault::WrongOperand, "calli s1, 0.0f");
    ExpectFault(AssembleFault::WrongOperand, 4,
                ".version 1\n.interface Journal fused export\n.operation Append write\n.export 0.0f\n.end\n");
    ExpectInData(AssembleFault::UnexpectedToken, ".address 0.0");
    ExpectInData(AssembleFault::UnexpectedToken, ".zero 0.0");
    // Where bits are what is wanted, it is taken: `const32`, an entry of the constants section, and the data.
    Assert::IsFalse(AssembleText(".version 1\n.constant 1.5\n.constant 1.5f\n.rodata\n.f32 1.5\n.f64 1.5\n"
                                 ".function F params 0 slots 2\n const32 s1, 1.5f\n constw s1, =1.5\n constw s1, =1.5f\n retv\n.end\n")
                      .empty());
  }

  TEST_METHOD(DataLinesThatEndTooSoonOrGoOn)
  {
    ExpectInData(AssembleFault::UnexpectedToken, ".u8");
    ExpectInData(AssembleFault::UnexpectedToken, ".u8 1,");
    ExpectInData(AssembleFault::UnexpectedToken, ".u8 1 2");
    ExpectInData(AssembleFault::UnexpectedToken, ".u8 here");
    ExpectInData(AssembleFault::UnexpectedToken, ".bytes 1");
    ExpectInData(AssembleFault::UnexpectedToken, ".bytes \"a\" \"b\"");
    ExpectInData(AssembleFault::UnexpectedToken, ".zero");
    ExpectInData(AssembleFault::UnexpectedToken, ".address");
    ExpectInData(AssembleFault::UnexpectedToken, ".address 65536 1");
    ExpectInData(AssembleFault::UnexpectedToken, ".address here there");
    ExpectInData(AssembleFault::NumberOutOfRange, ".address -1");
    ExpectInData(AssembleFault::UnexpectedToken, ".data 1");
    ExpectInData(AssembleFault::BadString, ".bytes \"\\q\"");
    ExpectInData(AssembleFault::BadNumber, ".f32 0x10");
    ExpectInData(AssembleFault::BadNumber, ".f64 0x10");
    // One line is one thing, and at most one label before it: a second name is read as an instruction, outside a function.
    ExpectInData(AssembleFault::Misplaced, "here: there: .u8 1");
    ExpectFault(AssembleFault::UnexpectedToken, 2, ".version 1\n.memory\n");
    ExpectFault(AssembleFault::UnexpectedToken, 2, ".version 1\n.header memory\n");
    ExpectFault(AssembleFault::UnexpectedToken, 2, ".version 1\n.header 16 1\n");
    ExpectFault(AssembleFault::UnexpectedToken, 2, ".version 1\n, \n");
  }

  TEST_METHOD(InterfacesThatPassHandlesOfEachOtherInACircle)
  {
    // Each would have to hold the other's hash, and so its own.
    ExpectFault(AssembleFault::InterfaceNamesItself, 6,
                ".version 1\n"
                ".interface A fused import\n.operation F write\n.param value handle lend B\n"
                ".end\n"
                ".interface B fused named\n.operation G write\n.param value handle lend A\n"
                ".end\n");
    // Three in a ring, found at the one that closes it.
    ExpectFault(AssembleFault::InterfaceNamesItself, 10,
                ".version 1\n"
                ".interface A fused import\n.operation F write\n.param value handle lend B\n"
                ".end\n"
                ".interface B fused named\n.operation G write\n.param value handle lend C\n"
                ".end\n"
                ".interface C fused named\n.operation H write\n.param value handle lend 0\n"
                ".end\n");
  }

  TEST_METHOD(AnInterfaceNamesItselfWithTheWordForItOrItsOwnNameOrPlace)
  {
    const auto withTarget = [](std::string_view _target)
    {
      return AssembleText(".version 1\n.interface Other fused named\n.operation G read\n.end\n"
                          ".interface A fused import\n.operation F write\n.param value handle lend " +
                          std::string(_target) + "\n.param value handle give Other\n.end\n");
    };
    // The three are one way of saying one thing: the same bytes, and so the same hash.
    const std::vector<std::uint8_t> bySelf = withTarget("self");
    Assert::IsFalse(bySelf.empty());
    Assert::IsTrue(bySelf == withTarget("A"));
    Assert::IsTrue(bySelf == withTarget("1"));
    // Another interface is another thing.
    Assert::IsFalse(bySelf == withTarget("Other"));
    Assert::IsFalse(bySelf == withTarget("0"));
    // A name that two interfaces have says nothing, the interface's own included.
    ExpectFault(AssembleFault::AmbiguousName, 7,
                ".version 1\n.interface A fused named\n.operation G read\n.end\n"
                ".interface A fused import\n.operation F write\n.param value handle lend A\n.end\n");
  }

  TEST_METHOD(ATextOrAComponentThatIsTooLarge)
  {
    // The image is not written out before its size is known to fit.
    ExpectInData(AssembleFault::TooLarge, ".zero 67108865");
    ExpectInData(AssembleFault::TooLarge, ".zero 18446744073709551615");
    ExpectInData(AssembleFault::TooLarge, ".align 4294967296");
    ExpectFault(AssembleFault::TooLarge, 4, ".version 1\n.data\n.zero 67108864\n.u8 1\n");
    const std::string tooLong(Assembler::ASSEMBLER_TEXT_BYTES_MAX + 1, '\n');
    ExpectFault(AssembleFault::TooLarge, 0, tooLong);
  }

  TEST_METHOD(ALineOrDescriptionsThatAreTooLarge)
  {
    // The fault is at the line that has too many tokens.
    const std::string commas(Assembler::ASSEMBLER_LINE_TOKEN_COUNT_MAX + 1, ',');
    ExpectFault(AssembleFault::TooLarge, 2, ".version 1\n" + commas + "\n");

    // A short line for an operation is three bytes for every state of its interface: 87,721 operations in 255
    // states are more than the largest component. The fault is at the interface that goes over.
    std::string text = ".version 1\n.interface A fused import\n.states 255\n";
    for (std::uint32_t operation = 0; operation < 65535; ++operation)
    {
      text += ".operation o read\n";
    }
    text += ".end\n.interface B fused import\n.states 255\n";
    for (std::uint32_t operation = 0; operation < 22186; ++operation)
    {
      text += ".operation o read\n";
    }
    text += ".end\n";
    ExpectFault(AssembleFault::TooLarge, 65540, text);
  }

  TEST_METHOD(AComponentOfTheLargestSizeIsRefusedAsAWholeNotInItsParts)
  {
    // The image alone fits, and with the header it does not. Its last byte is not zero, or it would not be written.
    ExpectFault(AssembleFault::TooLarge, 0, ".version 1\n.data\n.zero 67108863\n.u8 1\n");
  }

  TEST_METHOD(TheFirstFaultIsTheOneReported)
  {
    ExpectFault(AssembleFault::UnknownDirective, 2, ".version 1\n.bogus\n.memory #\n");
    // A fault of the lines themselves comes before one found when the instructions are encoded.
    ExpectFault(AssembleFault::UnknownDirective, 5, ".version 1\n.function F params 0 slots 1\nbogus\n.end\n.bogus\n");
  }

  TEST_METHOD(EveryFaultHasWordsOfItsOwn)
  {
    std::vector<std::string_view> seen;
    for (std::uint32_t number = 0; number <= static_cast<std::uint32_t>(AssembleFault::TooLarge); ++number)
    {
      const std::string_view words = Assembler::Describe(static_cast<AssembleFault>(number));
      Assert::IsFalse(words.empty());
      Assert::IsTrue(std::ranges::find(seen, words) == seen.end());
      seen.push_back(words);
    }
    Assert::IsTrue(std::ranges::find(seen, Assembler::Describe(static_cast<AssembleFault>(9999))) == seen.end());
  }
};

} // namespace Neuron::AssemblerTests
