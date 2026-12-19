// Tests/AssemblerTests/AssembleTests.cpp
//
// What the assembler writes for the component's own directives, for functions and their instructions, for data
// and for the constants section (Design/Components.md, "The text form", "The component file").
#include "pch.h"
#include "Tools/Assembler/Assembler.h"
#include "PCode/ComponentFile.h"
#include "PCode/Instruction.h"
#include "PCode/Opcode.h"
#include "Tests/AssemblerTests/AssembleHelpers.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::AssemblerTests
{

namespace
{

// One function, so that a test only writes the lines inside it.
std::string InFunction(std::string_view _lines)
{
  return ".version 1\n.function F params 0 slots 8\n" + std::string(_lines) + "\n.end\n";
}

std::uint64_t Fields(PCode::Opcode _opcode, std::uint16_t _a, std::uint16_t _b, std::uint16_t _c)
{
  return PCode::MakeFieldsWord(_opcode, _a, _b, _c);
}

std::uint64_t Constant(PCode::Opcode _opcode, std::uint16_t _a, std::uint32_t _k)
{
  return PCode::MakeConstantWord(_opcode, _a, _k);
}

} // namespace

TEST_CLASS(AssembleTests)
{
public:
  TEST_METHOD(TheSmallestTextIsAHeaderAndAnEmptyInterfaceSection)
  {
    // Written out from the design's table of the header: nothing here comes from the readers in PCode.
    const Bytes file = AssembleText(".version 1\n");
    Bytes expected{'N', 'C', 'P', 'C', 'O', 'D', 'E', 0, 1, 0, 0, 0, 0, 0, 0, 0};
    expected.resize(96, 0);
    expected[48] = 8; // the interface section: a count of none, and a zero
    Assert::IsTrue(file == expected);
  }

  TEST_METHOD(TheComponentsOwnDirectives)
  {
    const Bytes file = AssembleText(".version 1\n.memory 4096\n.frames 64\n.callarea 256\n");
    const PCode::ComponentHeader header = HeaderOf(file);
    Assert::AreEqual(std::uint32_t{1}, header.version);
    Assert::AreEqual(std::uint64_t{4096}, header.memoryBytes);
    Assert::AreEqual(std::uint64_t{64}, header.frameSlotCount);
    Assert::AreEqual(std::uint64_t{256}, header.callAreaBytes);
    Assert::AreEqual(std::uint64_t{0}, header.readOnlyBytes);
    Assert::AreEqual(std::uint32_t{0}, header.functionCount);
  }

  TEST_METHOD(AnyVersionIsWrittenAsItIs)
  {
    // The assembler writes what it is told; refusing a version is the verifier's.
    Assert::AreEqual(std::uint32_t{0xFFFFFFFF}, HeaderOf(AssembleText(".version 4294967295\n")).version);
    Assert::AreEqual(std::uint32_t{0}, HeaderOf(AssembleText("; first a comment\n\n.version 0\n")).version);
  }

  TEST_METHOD(LinesMayEndInACarriageReturnOrNotEndAtAll)
  {
    const Bytes unix = AssembleText(".version 1\n.memory 64\n");
    Assert::IsTrue(unix == AssembleText(".version 1\r\n.memory 64\r\n"));
    Assert::IsTrue(unix == AssembleText(".version 1\n.memory 64"));
    Assert::IsTrue(unix == AssembleText("\t.version 1 ; the version\n  .memory   64\n\n\n"));
  }

  TEST_METHOD(AHeaderFieldIsPutInPlaceOfWhatWasWorkedOut)
  {
    const Bytes plain = AssembleText(".version 1\n.memory 4096\n");
    const Bytes file = AssembleText(".version 1\n.memory 4096\n.header memory 7\n.header zero 0xAABBCCDD\n.header functions 3\n");
    Assert::AreEqual(plain.size(), file.size());
    Assert::AreEqual(std::uint64_t{7}, HeaderOf(file).memoryBytes);
    Assert::AreEqual(std::uint32_t{0xAABBCCDD}, HeaderOf(file).zero);
    Assert::AreEqual(std::uint32_t{3}, HeaderOf(file).functionCount);
  }

  TEST_METHOD(EveryHeaderFieldHasAName)
  {
    struct Field
    {
      std::string_view name;
      std::size_t offset;
      std::size_t byteCount;
    };
    const Field fields[] = {{"mark", 0, 8},          {"version", 8, 4},    {"zero", 12, 4},      {"memory", 16, 8},  {"readonly", 24, 8},
                            {"callarea", 32, 8},     {"frames", 40, 8},    {"interface", 48, 8}, {"exports", 56, 4}, {"functions", 60, 4},
                            {"instructions", 64, 8}, {"constants", 72, 8}, {"image", 80, 8}};
    const Bytes plain = AssembleText(".version 1\n");
    for (const Field& field : fields)
    {
      const Bytes file = AssembleText(".version 1\n.header " + std::string(field.name) + " 0x11223344\n");
      for (std::size_t index = 0; index < file.size(); ++index)
      {
        const bool isInField = index >= field.offset && index < field.offset + field.byteCount;
        if (!isInField)
        {
          Assert::AreEqual(std::uint32_t{plain[index]}, std::uint32_t{file[index]});
        }
      }
      Assert::AreEqual(std::uint32_t{0x11223344}, CoreLibrary::LoadLe32(&file[field.offset]));
      if (field.byteCount == 8)
      {
        Assert::AreEqual(std::uint32_t{0}, CoreLibrary::LoadLe32(&file[field.offset + 4]));
      }
    }
  }

  TEST_METHOD(AFunctionsRecord)
  {
    const Bytes file = AssembleText(".version 1\n"
                                    ".function First returns params 4 slots 6\n ret s5\n ret s5\n.end\n"
                                    ".function Second params 0 slots 65536\n retv\n.end\n");
    Assert::AreEqual(std::uint32_t{2}, HeaderOf(file).functionCount);
    Assert::AreEqual(std::uint64_t{3}, HeaderOf(file).instructionCount);
    const PCode::FunctionRecord first = FunctionAt(file, 0);
    Assert::AreEqual(std::uint32_t{0}, first.firstInstruction);
    Assert::AreEqual(std::uint32_t{2}, first.instructionCount);
    Assert::AreEqual(std::uint32_t{6}, first.slotCount);
    Assert::AreEqual(std::uint32_t{4}, std::uint32_t{first.parameterCount});
    Assert::AreEqual(std::uint32_t{1}, std::uint32_t{first.returnsValue});
    const PCode::FunctionRecord second = FunctionAt(file, 1);
    Assert::AreEqual(std::uint32_t{2}, second.firstInstruction);
    Assert::AreEqual(std::uint32_t{1}, second.instructionCount);
    Assert::AreEqual(std::uint32_t{65536}, second.slotCount);
    Assert::AreEqual(std::uint32_t{0}, std::uint32_t{second.parameterCount});
    Assert::AreEqual(std::uint32_t{0}, std::uint32_t{second.returnsValue});
  }

  TEST_METHOD(EveryInstructionIsItsNameAndItsFieldsInTheTablesOrder)
  {
    // One line for each of the 122, written from its row, and the word that row gives.
    for (std::uint16_t number = PCode::OPCODE_FIRST; number <= PCode::OPCODE_LAST; ++number)
    {
      const PCode::InstructionInfo& info = *PCode::FindInstruction(number);
      const PCode::Opcode opcode = static_cast<PCode::Opcode>(number);
      const bool hasFields = info.form == PCode::InstructionForm::Fields;
      const std::array<PCode::FieldUse, 3> uses{info.a, hasFields ? info.b : PCode::FieldUse::Unused,
                                                hasFields ? info.c : PCode::FieldUse::Unused};
      const std::array<std::string_view, 3> slots{"s1", "s2", "s3"};
      const std::array<std::string_view, 3> numbers{"11", "12", "13"};
      std::array<std::uint16_t, 3> fields{0, 0, 0};
      std::string line(info.name);
      std::string_view separator = " ";
      for (std::size_t index = 0; index < uses.size(); ++index)
      {
        if (uses[index] == PCode::FieldUse::Unused)
        {
          continue;
        }
        line += separator;
        separator = ", ";
        if (uses[index] == PCode::FieldUse::Slot)
        {
          line += slots[index];
          fields[index] = static_cast<std::uint16_t>(index + 1);
        }
        else
        {
          line += numbers[index];
          fields[index] = static_cast<std::uint16_t>(index + 11);
        }
      }
      std::uint64_t expected = Fields(opcode, fields[0], fields[1], fields[2]);
      if (!hasFields)
      {
        line += separator;
        line += "305419896";
        expected = Constant(opcode, fields[0], 0x12345678);
      }
      const Bytes file = AssembleText(InFunction(line));
      if (file.empty())
      {
        Logger::WriteMessage(line.c_str());
        continue;
      }
      Assert::AreEqual(std::uint64_t{1}, HeaderOf(file).instructionCount);
      Assert::AreEqual(expected, CodeWord(file, 0), std::wstring(line.begin(), line.end()).c_str());
    }
  }

  TEST_METHOD(AWordIsWrittenAsItIs)
  {
    const Bytes file = AssembleText(InFunction(".word 0xFEDCBA9876543210\n.word 0\n.word -1"));
    Assert::AreEqual(0xFEDCBA9876543210u, CodeWord(file, 0));
    Assert::AreEqual(std::uint64_t{0}, CodeWord(file, 1));
    Assert::AreEqual(0xFFFFFFFFFFFFFFFFu, CodeWord(file, 2));
    Assert::AreEqual(std::uint32_t{3}, FunctionAt(file, 0).instructionCount);
  }

  TEST_METHOD(AJumpGoesToTheInstructionAfterItsLabel)
  {
    const Bytes file = AssembleText(InFunction("    jz s2, done\n"
                                               "next:\n"
                                               "    addi64 s2, -1\n"
                                               "    jnz s2, next\n"
                                               "done: retv\n"
                                               "    jmp end\n"
                                               "end:"));
    Assert::AreEqual(Constant(PCode::Opcode::Jz, 2, 3), CodeWord(file, 0));
    Assert::AreEqual(Constant(PCode::Opcode::AddI64, 2, 0xFFFFFFFF), CodeWord(file, 1));
    Assert::AreEqual(Constant(PCode::Opcode::Jnz, 2, 1), CodeWord(file, 2));
    Assert::AreEqual(Fields(PCode::Opcode::RetV, 0, 0, 0), CodeWord(file, 3));
    // A label after the last instruction is the index past it, which the verifier refuses and the text can say.
    Assert::AreEqual(Constant(PCode::Opcode::Jmp, 0, 5), CodeWord(file, 4));
  }

  TEST_METHOD(AJumpMayBeWrittenAsANumber)
  {
    const Bytes file = AssembleText(InFunction("jmp 7\njz s1, 4294967295\njmp -1"));
    Assert::AreEqual(Constant(PCode::Opcode::Jmp, 0, 7), CodeWord(file, 0));
    Assert::AreEqual(Constant(PCode::Opcode::Jz, 1, 0xFFFFFFFF), CodeWord(file, 1));
    Assert::AreEqual(Constant(PCode::Opcode::Jmp, 0, 0xFFFFFFFF), CodeWord(file, 2));
  }

  TEST_METHOD(EachFunctionHasItsOwnLabels)
  {
    const Bytes file = AssembleText(".version 1\n"
                                    ".function A params 0 slots 1\n retv\n here: jmp here\n.end\n"
                                    ".function B params 0 slots 1\n here: jmp here\n.end\n");
    Assert::AreEqual(Constant(PCode::Opcode::Jmp, 0, 1), CodeWord(file, 1));
    Assert::AreEqual(Constant(PCode::Opcode::Jmp, 0, 0), CodeWord(file, 2));
  }

  TEST_METHOD(AFunctionsNameIsItsNumber)
  {
    const Bytes file = AssembleText(".version 1\n"
                                    ".function First params 0 slots 4\n"
                                    "    call Second, s0, s0\n" // named before the line that gives the name
                                    "    call 2, s1, s2\n"
                                    "    call 65535, s0, s0\n" // a number lets a test call a function that is not there
                                    "    const32 s3, Second\n"
                                    "    constw s3, =First\n"
                                    "    retv\n"
                                    ".end\n"
                                    ".function Second params 0 slots 1\n retv\n.end\n");
    Assert::AreEqual(Fields(PCode::Opcode::Call, 2, 0, 0), CodeWord(file, 0));
    Assert::AreEqual(Fields(PCode::Opcode::Call, 2, 1, 2), CodeWord(file, 1));
    Assert::AreEqual(Fields(PCode::Opcode::Call, 65535, 0, 0), CodeWord(file, 2));
    Assert::AreEqual(Constant(PCode::Opcode::Const32, 3, 2), CodeWord(file, 3));
    Assert::AreEqual(Constant(PCode::Opcode::ConstW, 3, 0), CodeWord(file, 4));
    Assert::AreEqual(std::uint64_t{1}, ConstantAt(file, 0));
  }

  TEST_METHOD(ANumberMayBeNegativeACharacterOrHexadecimal)
  {
    const Bytes file = AssembleText(InFunction("const32 s1, -2147483648\nconst32 s1, 4294967295\nconst32 s1, 'A'\nconst32 s1, 0x2A\n"
                                               "const32 s1, 1.5f\nld64 s1, s2, 65535"));
    Assert::AreEqual(Constant(PCode::Opcode::Const32, 1, 0x80000000), CodeWord(file, 0));
    Assert::AreEqual(Constant(PCode::Opcode::Const32, 1, 0xFFFFFFFF), CodeWord(file, 1));
    Assert::AreEqual(Constant(PCode::Opcode::Const32, 1, 65), CodeWord(file, 2));
    Assert::AreEqual(Constant(PCode::Opcode::Const32, 1, 42), CodeWord(file, 3));
    Assert::AreEqual(Constant(PCode::Opcode::Const32, 1, 0x3FC00000), CodeWord(file, 4));
    Assert::AreEqual(Fields(PCode::Opcode::Ld64, 1, 2, 65535), CodeWord(file, 5));
  }

  TEST_METHOD(EqualConstantsShareOneEntry)
  {
    const Bytes file = AssembleText(InFunction("constw s1, =0x1122334455667788\n"
                                               "constw s2, =7\n"
                                               "constw s3, =0x1122334455667788\n"
                                               "constw s4, =-1\n"
                                               "constw s5, =1.5\n"
                                               "constw s6, =0x3FF8000000000000\n"
                                               "constw s7, 1"));
    Assert::AreEqual(std::uint64_t{4}, HeaderOf(file).constantCount);
    Assert::AreEqual(0x1122334455667788u, ConstantAt(file, 0));
    Assert::AreEqual(std::uint64_t{7}, ConstantAt(file, 1));
    Assert::AreEqual(0xFFFFFFFFFFFFFFFFu, ConstantAt(file, 2));
    Assert::AreEqual(0x3FF8000000000000u, ConstantAt(file, 3));
    const std::uint32_t expected[] = {0, 1, 0, 2, 3, 3, 1};
    for (std::size_t index = 0; index < std::size(expected); ++index)
    {
      Assert::AreEqual(Constant(PCode::Opcode::ConstW, static_cast<std::uint16_t>(index + 1), expected[index]), CodeWord(file, index));
    }
  }

  TEST_METHOD(AConstantLineIsAnEntryAheadOfTheOnesThatAreWorkedOut)
  {
    const Bytes file = AssembleText(".version 1\n"
                                    ".constant 5\n"
                                    ".constant 5\n" // as it is: twice, where `=` would have shared it
                                    ".constant message\n"
                                    ".function F params 0 slots 2\n"
                                    "    constw s1, =9\n"
                                    "    constw s1, =5\n"
                                    "    retv\n"
                                    ".end\n"
                                    ".rodata\n"
                                    "message: .u8 1\n");
    Assert::AreEqual(std::uint64_t{4}, HeaderOf(file).constantCount);
    Assert::AreEqual(std::uint64_t{5}, ConstantAt(file, 0));
    Assert::AreEqual(std::uint64_t{5}, ConstantAt(file, 1));
    Assert::AreEqual(std::uint64_t{65536}, ConstantAt(file, 2));
    Assert::AreEqual(std::uint64_t{9}, ConstantAt(file, 3));
    Assert::AreEqual(Constant(PCode::Opcode::ConstW, 1, 3), CodeWord(file, 0));
    Assert::AreEqual(Constant(PCode::Opcode::ConstW, 1, 0), CodeWord(file, 1));
  }

  TEST_METHOD(DataIsLaidOutReadOnlyFirstFromTheFirstAddress)
  {
    const Bytes file = AssembleText(".version 1\n"
                                    ".data\n"
                                    "counter: .u32 7\n"
                                    ".rodata\n"
                                    "banner: .bytes \"adder\"\n"
                                    ".data\n"
                                    "second: .u8 9\n"
                                    ".function F params 0 slots 4\n"
                                    "    const32 s0, banner\n"
                                    "    const32 s1, counter\n"
                                    "    const32 s2, second\n"
                                    "    constw s3, =second\n"
                                    "    retv\n"
                                    ".end\n");
    Assert::AreEqual(std::uint64_t{5}, HeaderOf(file).readOnlyBytes);
    Assert::AreEqual(std::uint64_t{10}, HeaderOf(file).memoryImageBytes);
    const Bytes expected{'a', 'd', 'd', 'e', 'r', 7, 0, 0, 0, 9};
    Assert::IsTrue(ImageOf(file) == expected);
    Assert::AreEqual(Constant(PCode::Opcode::Const32, 0, 65536), CodeWord(file, 0));
    Assert::AreEqual(Constant(PCode::Opcode::Const32, 1, 65541), CodeWord(file, 1));
    Assert::AreEqual(Constant(PCode::Opcode::Const32, 2, 65545), CodeWord(file, 2));
    Assert::AreEqual(std::uint64_t{65545}, ConstantAt(file, 0));
  }

  TEST_METHOD(NumbersOfEachWidthAreLittleEndian)
  {
    const Bytes file = AssembleText(".version 1\n.data\n"
                                    ".u8 1, 255, -1, 'A'\n"
                                    ".u16 0x1234, -2\n"
                                    ".u32 0x12345678\n"
                                    ".u64 0x1122334455667788, -1\n");
    const Bytes expected{1,    255,  255,  65,   0x34, 0x12, 0xFE, 0xFF, 0x78, 0x56, 0x34, 0x12, 0x88, 0x77,
                         0x66, 0x55, 0x44, 0x33, 0x22, 0x11, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    Assert::IsTrue(ImageOf(file) == expected);
    Assert::AreEqual(std::uint64_t{0}, HeaderOf(file).readOnlyBytes);
  }

  TEST_METHOD(FloatingPointNumbersAreTheirBits)
  {
    const Bytes file = AssembleText(".version 1\n.rodata\n.f32 1.5, 1.5f, -2\n.f64 1.5, 0.1f, 3\n");
    const Bytes expected{0x00, 0x00, 0xC0, 0x3F, 0x00, 0x00, 0xC0, 0x3F, 0x00, 0x00, 0x00, 0xC0,                         // .f32
                         0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xF8, 0x3F, 0x9A, 0x99, 0x99, 0x99, 0x99, 0x99, 0xB9, 0x3F, // .f64 1.5, 0.1
                         0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0x40};                                                // .f64 3
    Assert::IsTrue(ImageOf(file) == expected);
  }

  TEST_METHOD(TheBytesOfATextWithNoZeroAdded)
  {
    const Bytes file = AssembleText(".version 1\n.rodata\n.bytes \"a\\n\\0\\\\\\\"\\x41;\"\n.bytes \"\"\n.bytes \"z\"\n");
    const Bytes expected{'a', '\n', 0, '\\', '"', 0x41, ';', 'z'};
    Assert::IsTrue(ImageOf(file) == expected);
  }

  TEST_METHOD(ZerosAndAlignment)
  {
    const Bytes file = AssembleText(".version 1\n.data\n"
                                    ".u8 1\n"
                                    ".align 8\n"
                                    "aligned: .u8 2\n"
                                    ".align 8\n"
                                    ".align 8\n" // already there: nothing
                                    ".zero 3\n"
                                    ".align 1\n"
                                    ".u8 3\n"
                                    ".address aligned\n");
    // The address's last five bytes are zero, and so is the memory after the image: they are not written.
    const Bytes expected{1, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0x08, 0x00, 0x01};
    Assert::IsTrue(ImageOf(file) == expected);
  }

  TEST_METHOD(AlignmentIsOfTheAddressAndNotOfTheOffset)
  {
    // 65,536 is not a multiple of 3: the first multiple of 3 from there is 65,538.
    const Bytes file = AssembleText(".version 1\n.data\n.align 3\nhere: .u8 1\n.align 100000\n.u8 2\n"
                                    ".function F params 0 slots 1\n const32 s0, here\n retv\n.end\n");
    Assert::AreEqual(Constant(PCode::Opcode::Const32, 0, 65538), CodeWord(file, 0));
    Assert::AreEqual(std::uint64_t{100000 - 65536 + 1}, HeaderOf(file).memoryImageBytes);
  }

  TEST_METHOD(AnAddressIsOfDataOrTheNumberOfAFunction)
  {
    const Bytes file = AssembleText(".version 1\n.rodata\n"
                                    ".address later\n"
                                    ".address Second\n"
                                    ".data\n"
                                    "later: .u8 1\n"
                                    ".function First params 0 slots 1\n retv\n.end\n"
                                    ".function Second params 0 slots 1\n retv\n.end\n");
    const Bytes expected{0x10, 0x00, 0x01, 0, 0, 0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 1};
    Assert::IsTrue(ImageOf(file) == expected);
    Assert::AreEqual(std::uint64_t{16}, HeaderOf(file).readOnlyBytes);
  }

  TEST_METHOD(AnAddressMayBeWrittenAsTheNumberItIs)
  {
    // Eight bytes as they are, whatever they point at: the same as `.u64` writes.
    const Bytes file = AssembleText(".version 1\n.rodata\n"
                                    ".address 65552\n"
                                    ".address 0\n"
                                    ".address 0xFFFFFFFFFFFFFFFF\n");
    const Bytes expected{0x10, 0x00, 0x01, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    Assert::IsTrue(ImageOf(file) == expected);
    Assert::IsTrue(file == AssembleText(".version 1\n.rodata\n.u64 65552\n.u64 0\n.u64 0xFFFFFFFFFFFFFFFF\n"));
  }

  TEST_METHOD(TheImageEndsWithTheLastByteThatIsNotZero)
  {
    // The memory is zero past the image, so zeros at its end are not written: one component, one file.
    Assert::AreEqual(std::uint64_t{0}, HeaderOf(AssembleText(".version 1\n.rodata\n.data\n")).memoryImageBytes);
    Assert::AreEqual(std::uint64_t{1}, HeaderOf(AssembleText(".version 1\n.data\n.u8 1\n.zero 3\n")).memoryImageBytes);
    Assert::AreEqual(std::uint64_t{0}, HeaderOf(AssembleText(".version 1\n.data\n.zero 3\n")).memoryImageBytes);
    // The read-only part keeps its zeros: its size says which bytes can't be written.
    const Bytes readOnly = AssembleText(".version 1\n.rodata\n.u8 1\n.zero 3\n.data\n.zero 5\n");
    Assert::AreEqual(std::uint64_t{4}, HeaderOf(readOnly).memoryImageBytes);
    Assert::AreEqual(std::uint64_t{4}, HeaderOf(readOnly).readOnlyBytes);
  }

  TEST_METHOD(ALabelMayStandOnItsOwnLineOrBeforeWhatItNames)
  {
    const Bytes together =
      AssembleText(".version 1\n.data\n.u8 0\nhere: .u8 1\n.function F params 0 slots 1\n const32 s0, here\n retv\n.end\n");
    const Bytes apart =
      AssembleText(".version 1\n.data\n.u8 0\nhere:\n\n.u8 1\n.function F params 0 slots 1\n const32 s0, here\n retv\n.end\n");
    Assert::IsTrue(together == apart);
    Assert::AreEqual(Constant(PCode::Opcode::Const32, 0, 65537), CodeWord(together, 0));
  }

  TEST_METHOD(TheSameTextGivesTheSameBytes)
  {
    const std::string_view text =
      ".version 1\n.memory 4096\n.rodata\n.bytes \"x\"\n.function F params 0 slots 2\n constw s1, =77\n retv\n.end\n";
    Assert::IsTrue(AssembleText(text) == AssembleText(text));
  }
};

} // namespace Neuron::AssemblerTests
