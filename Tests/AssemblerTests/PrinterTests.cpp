// Tests/AssemblerTests/PrinterTests.cpp
//
// The printer: a component back in the text form (Design/Components.md, "The text form"). What it prints assembles
// to the bytes it was given, and it refuses bytes that have no text form.
#include "pch.h"
#include "Tools/Assembler/Assembler.h"
#include "Tools/Assembler/Printer.h"
#include "PCode/Instruction.h"
#include "PCode/Opcode.h"
#include "Tests/AssemblerTests/AssembleHelpers.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::AssemblerTests
{

namespace
{

using Assembler::PrintFault;

std::string PrintBytes(const Bytes& _file)
{
  const auto text = Assembler::Print(_file);
  if (!text.has_value())
  {
    Assert::AreEqual(std::uint32_t{0}, static_cast<std::uint32_t>(text.error()), L"the component must print");
    return {};
  }
  return *text;
}

void ExpectPrintFault(PrintFault _expected, const Bytes& _file)
{
  const auto text = Assembler::Print(_file);
  Assert::IsFalse(text.has_value(), L"the bytes must be refused");
  if (!text.has_value())
  {
    Assert::AreEqual(static_cast<std::uint32_t>(_expected), static_cast<std::uint32_t>(text.error()));
  }
}

// What the text assembles to prints as text that assembles to the same bytes. Gives back what was printed.
std::string ExpectRoundTrip(std::string_view _text)
{
  const Bytes file = AssembleText(_text);
  const std::string printed = PrintBytes(file);
  Assert::IsTrue(AssembleText(printed) == file, L"what is printed must assemble to the same bytes");
  return printed;
}

bool Contains(std::string_view _text, std::string_view _part)
{
  return _text.find(_part) != std::string_view::npos;
}

// A component with one of everything a test below changes a byte of.
constexpr std::string_view SMALL_COMPONENT = ".version 1\n"
                                             ".memory 4096\n"
                                             ".interface User fused export\n"
                                             "  .operation Take write\n"
                                             "    .param value handle lend Log\n"
                                             "    .export F\n"
                                             ".end\n"
                                             ".interface Log fused named\n"
                                             "  .operation Write write\n"
                                             ".end\n"
                                             ".data\n"
                                             "  .u8 1\n"
                                             ".function F returns params 2 slots 2\n"
                                             "  ret s0\n"
                                             ".end\n";

} // namespace

TEST_CLASS(PrinterTests)
{
public:
  TEST_METHOD(AComponentIsPrintedLineForLine)
  {
    // The text as the printer writes it: assembled, and printed back, it is the same text.
    const std::string_view text = ".version 1\n"
                                  ".memory 4096\n"
                                  ".frames 16\n"
                                  ".callarea 64\n"
                                  "\n"
                                  ".interface Journal splittable import\n"
                                  "  .states 2\n"
                                  "  .operation Open write\n"
                                  "    .protocol 0 1 0\n"
                                  "    .param array 1 { u8*1 @0 }\n"
                                  "    .param block 24 { u32*2 @0, handle give self*1 @8, f64*1 @16 }\n"
                                  "    .result value handle lend Reader\n"
                                  "  .operation Close write\n"
                                  "    .protocol 1 closed 1\n"
                                  "  .operation Count read\n"
                                  "    .result value u64\n"
                                  "  .operation Never read\n"
                                  "    .protocol never\n"
                                  ".end\n"
                                  "\n"
                                  ".interface Reader fused named\n"
                                  "  .operation Next read\n"
                                  "    .result value i16\n"
                                  ".end\n"
                                  "\n"
                                  ".interface Adder fused export\n"
                                  "  .operation Add write\n"
                                  "    .param value u64\n"
                                  "    .result value bool\n"
                                  "    .export f1\n"
                                  ".end\n"
                                  "\n"
                                  ".rodata\n"
                                  "    .u8 0x61, 0x64, 0x64, 0x65, 0x72\n"
                                  "\n"
                                  ".data\n"
                                  "    .u8 0x00, 0x00, 0x00, 0x07, 0xff\n"
                                  "    .zero 16\n"
                                  "    .u8 0x01\n"
                                  "\n"
                                  ".function f1 returns params 3 slots 6\n"
                                  "    call f2, s0, s0\n"
                                  "    constw s4, =0x1122334455667788\n"
                                  "    jz s1, L5\n"
                                  "    calli s5, Journal.Count\n"
                                  "    addi64 s4, -1\n"
                                  "L5:\n"
                                  "    st64 s4, s2, 0\n"
                                  "    constw s5, =0x1\n"
                                  "    ret s5\n"
                                  ".end\n"
                                  "\n"
                                  ".function f2 params 0 slots 2\n"
                                  "L0:\n"
                                  "    constw s1, =0x1122334455667788\n"
                                  "    jnz s1, L0\n"
                                  "    retv\n"
                                  ".end\n";
    Assert::AreEqual(std::string(text), PrintBytes(AssembleText(text)));
  }

  TEST_METHOD(AComponentOfNothingPrintsItsFourNumbers)
  {
    Assert::AreEqual(std::string(".version 1\n.memory 0\n.frames 0\n.callarea 0\n"), PrintBytes(AssembleText(".version 1\n")));
    Assert::AreEqual(std::string(".version 7\n.memory 18446744073709551615\n.frames 2\n.callarea 3\n"),
                     PrintBytes(AssembleText(".version 7\n.memory 18446744073709551615\n.frames 2\n.callarea 3\n")));
  }

  TEST_METHOD(NamesAreNotInAComponentSoFunctionsAndLabelsAreNumbered)
  {
    const std::string printed = ExpectRoundTrip(".version 1\n"
                                                ".data\n"
                                                "counter: .u64 5\n"
                                                ".function Main params 0 slots 2\n"
                                                "    const32 s0, counter\n"
                                                "again:\n"
                                                "    call Helper, s0, s0\n"
                                                "    jmp again\n"
                                                ".end\n"
                                                ".function Helper params 0 slots 1\n"
                                                "    retv\n"
                                                ".end\n");
    Assert::IsTrue(Contains(printed, ".function f1 params 0 slots 2\n"));
    Assert::IsTrue(Contains(printed, "    const32 s0, 65536\n"));
    Assert::IsTrue(Contains(printed, "L1:\n    call f2, s0, s0\n    jmp L1\n"));
    Assert::IsTrue(Contains(printed, ".function f2 params 0 slots 1\n"));
    Assert::IsFalse(Contains(printed, "counter"));
  }

  TEST_METHOD(AWordThatNoLineGivesIsPrintedAsAWord)
  {
    const std::string printed = ExpectRoundTrip(".version 1\n"
                                                ".function F params 0 slots 4\n"
                                                "    .word 0\n"                  // instruction 0: there is none
                                                "    .word 0xFFFF\n"             // nor this one
                                                "    .word 0x0001000000000001\n" // mov with something in the field it does not use
                                                "    .word 0x000000010001004E\n" // retv with something in its fields
                                                "    .word 0x0000000000010045\n" // jmp with something in the field before its k
                                                "    .word 0x0000000000010001\n" // mov s1, s0, as the instruction it is
                                                ".end\n");
    Assert::IsTrue(Contains(printed, "    .word 0x0000000000000000\n"));
    Assert::IsTrue(Contains(printed, "    .word 0x000000000000ffff\n"));
    Assert::IsTrue(Contains(printed, "    .word 0x0001000000000001\n"));
    Assert::IsTrue(Contains(printed, "    .word 0x000000010001004e\n"));
    Assert::IsTrue(Contains(printed, "    .word 0x0000000000010045\n"));
    Assert::IsTrue(Contains(printed, "    mov s1, s0\n"));
  }

  TEST_METHOD(AJumpOrACallToNowhereIsPrintedAsItsNumber)
  {
    const std::string printed = ExpectRoundTrip(".version 1\n"
                                                ".function F params 0 slots 2\n"
                                                "    jmp 2\n" // past the last instruction
                                                "    jz s1, 4000000000\n"
                                                ".end\n"
                                                ".function G params 0 slots 2\n"
                                                "    call 0, s0, s0\n"
                                                "    call 3, s0, s1\n" // there are two functions
                                                "    call 2, s0, s1\n"
                                                ".end\n");
    Assert::IsTrue(Contains(printed, "    jmp 2\n    jz s1, 4000000000\n"));
    Assert::IsTrue(Contains(printed, "    call 0, s0, s0\n    call 3, s0, s1\n    call f2, s0, s1\n"));
    Assert::IsFalse(Contains(printed, "L"));
  }

  TEST_METHOD(ANumberIsPrintedSignedWhereItsTopBitIsSet)
  {
    const std::string printed = ExpectRoundTrip(".version 1\n.function F params 0 slots 2\n"
                                                "    const32 s1, 4294967295\n"
                                                "    const32 s1, 0x80000000\n"
                                                "    const32 s1, 2147483647\n"
                                                "    ld64 s1, s1, 65535\n"
                                                ".end\n");
    Assert::IsTrue(
      Contains(printed, "    const32 s1, -1\n    const32 s1, -2147483648\n    const32 s1, 2147483647\n    ld64 s1, s1, 65535\n"));
  }

  TEST_METHOD(ConstantsThatAreNotWhatTheAssemblerWouldMakeAreListed)
  {
    // Each of these has a constants section that `=` alone would not have written.
    const std::string_view texts[] = {
      ".version 1\n.constant 5\n",                                                                                // an entry nothing uses
      ".version 1\n.constant 5\n.constant 5\n.function F params 0 slots 2\n constw s1, 0\n constw s1, 1\n.end\n", // one number twice
      ".version 1\n.constant 5\n.constant 6\n.function F params 0 slots 2\n constw s1, 1\n constw s1, 0\n.end\n", // not in order of use
      ".version 1\n.function F params 0 slots 2\n constw s1, =5\n constw s1, 9\n.end\n", // an entry that is not there
    };
    for (const std::string_view text : texts)
    {
      const std::string printed = ExpectRoundTrip(text);
      Assert::IsTrue(Contains(printed, ".constant 0x5\n"));
      Assert::IsFalse(Contains(printed, "="));
    }
    Assert::IsTrue(Contains(ExpectRoundTrip(texts[2]), ".constant 0x5\n.constant 0x6\n"));
    Assert::IsTrue(Contains(ExpectRoundTrip(texts[2]), "    constw s1, 1\n    constw s1, 0\n"));
  }

  TEST_METHOD(ConstantsInOrderOfFirstUseArePrintedWhereTheyAreUsed)
  {
    const std::string printed = ExpectRoundTrip(".version 1\n"
                                                ".function F params 0 slots 2\n constw s1, =7\n constw s1, =-1\n constw s1, =7\n.end\n"
                                                ".function G params 0 slots 2\n constw s1, =0\n constw s1, =-1\n.end\n");
    Assert::IsFalse(Contains(printed, ".constant"));
    Assert::IsTrue(Contains(printed, "    constw s1, =0x7\n    constw s1, =0xffffffffffffffff\n    constw s1, =0x7\n"));
    Assert::IsTrue(Contains(printed, "    constw s1, =0x0\n    constw s1, =0xffffffffffffffff\n"));
  }

  TEST_METHOD(ACallIsPrintedByNameOnlyWhenTheNameSaysWhichIsMeant)
  {
    const std::string printed = ExpectRoundTrip(".version 1\n"
                                                ".interface Log fused import\n  .operation Write write\n.end\n"
                                                ".interface Log splittable import\n  .operation Write write\n.end\n"
                                                ".interface Pair fused import\n  .operation Do write\n  .operation Other read\n.end\n"
                                                ".function F params 0 slots 2\n"
                                                "    calli s1, 0\n"      // Log, the first of two
                                                "    calli s1, 65536\n"  // Log, the second
                                                "    calli s1, 131072\n" // Pair.Do
                                                "    calli s1, 131073\n" // Pair.Other
                                                "    retryi s1, 131073\n"
                                                "    calli s1, 131074\n" // an operation Pair does not have
                                                "    calli s1, 196608\n" // an interface that is not there
                                                ".end\n");
    Assert::IsTrue(Contains(printed, "    calli s1, 0\n    calli s1, 65536\n    calli s1, Pair.Do\n    calli s1, Pair.Other\n"
                                     "    retryi s1, Pair.Other\n    calli s1, 131074\n    calli s1, 196608\n"));
  }

  TEST_METHOD(AnInterfaceWithTwoOperationsOfOneNameIsNotPrinted)
  {
    // The assembler writes it, for the verifier to refuse, and the description is not one the reader takes.
    ExpectPrintFault(PrintFault::InterfaceDescriptionBad,
                     AssembleText(".version 1\n.interface Twice fused import\n  .operation Do write\n  .operation Do read\n.end\n"));
  }

  TEST_METHOD(AHandlesInterfaceIsPrintedByNameOrByPlace)
  {
    const std::string printed = ExpectRoundTrip(".version 1\n"
                                                ".interface User fused import\n"
                                                "  .operation Take write\n"
                                                "    .param value handle lend 2\n"
                                                "    .param value handle give Reader\n"
                                                "    .param value handle lend self\n"
                                                "    .param value handle give 4\n"
                                                ".end\n"
                                                ".interface Log fused named\n  .operation Write write\n.end\n"
                                                ".interface Log splittable named\n  .operation Write write\n.end\n"
                                                ".interface Reader fused named\n  .operation Next read\n.end\n"
                                                ".interface self fused named\n  .operation Odd read\n.end\n");
    Assert::IsTrue(Contains(printed, "    .param value handle lend 2\n    .param value handle give Reader\n"
                                     "    .param value handle lend self\n    .param value handle give 4\n"));
  }

  TEST_METHOD(AnExportOfAFunctionThatIsNotThereIsPrintedAsItsNumber)
  {
    const std::string printed = ExpectRoundTrip(".version 1\n"
                                                ".interface A fused export\n"
                                                "  .operation F write\n    .export 0\n"
                                                "  .operation G write\n    .export 9\n"
                                                "  .operation H write\n    .export Only\n"
                                                ".end\n"
                                                ".function Only returns params 1 slots 1\n ret s0\n.end\n");
    Assert::IsTrue(Contains(printed, "    .export 0\n"));
    Assert::IsTrue(Contains(printed, "    .export 9\n"));
    Assert::IsTrue(Contains(printed, "    .export f1\n"));
  }

  TEST_METHOD(TheMemoryImageIsPrintedInItsTwoParts)
  {
    Assert::IsFalse(Contains(ExpectRoundTrip(".version 1\n.data\n.u8 1\n"), ".rodata"));
    Assert::IsFalse(Contains(ExpectRoundTrip(".version 1\n.rodata\n.u8 1\n"), ".data"));
    const std::string printed =
      ExpectRoundTrip(".version 1\n.rodata\n.zero 15\n.u8 1\n.zero 16\n.data\n.zero 40\n.bytes \"0123456789abcdefg\"\n.zero 3\n");
    Assert::IsTrue(
      Contains(printed, ".rodata\n    .u8 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01\n"
                        "    .zero 16\n"));
    Assert::IsTrue(Contains(printed,
                            ".data\n    .zero 40\n"
                            "    .u8 0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66\n"
                            "    .u8 0x67\n"));
    // The three zeros after it were not written: the memory is zero there anyway.
    Assert::IsFalse(Contains(printed, "0x67, "));
  }

  TEST_METHOD(AnEmptyFunctionAndOneOfEveryNumberPrint)
  {
    const std::string printed =
      ExpectRoundTrip(".version 1\n.function F params 65535 slots 4294967295\n.end\n.function G returns params 0 slots 0\n.end\n");
    Assert::IsTrue(Contains(printed, ".function f1 params 65535 slots 4294967295\n.end\n"));
    Assert::IsTrue(Contains(printed, ".function f2 returns params 0 slots 0\n.end\n"));
  }

  TEST_METHOD(EveryInstructionPrintsAsALineThatGivesItBack)
  {
    std::string text = ".version 1\n.interface A fused import\n  .operation F read\n.end\n.function F params 0 slots 8\n";
    for (std::uint16_t number = PCode::OPCODE_FIRST; number <= PCode::OPCODE_LAST; ++number)
    {
      const PCode::InstructionInfo& info = *PCode::FindInstruction(number);
      const bool hasFields = info.form == PCode::InstructionForm::Fields;
      text += "    .word " +
              std::to_string(
                hasFields ? PCode::MakeFieldsWord(static_cast<PCode::Opcode>(number), info.a == PCode::FieldUse::Unused ? 0 : 1,
                                                  info.b == PCode::FieldUse::Unused ? 0 : 2, info.c == PCode::FieldUse::Unused ? 0 : 3)
                          : PCode::MakeConstantWord(static_cast<PCode::Opcode>(number), info.a == PCode::FieldUse::Unused ? 0 : 1, 0)) +
              "\n";
    }
    text += ".end\n";
    const std::string printed = ExpectRoundTrip(text);
    Assert::IsFalse(Contains(printed, ".word"));
    for (std::uint16_t number = PCode::OPCODE_FIRST; number <= PCode::OPCODE_LAST; ++number)
    {
      const std::string line = "    " + std::string(PCode::FindInstruction(number)->name);
      Assert::IsTrue(Contains(printed, line + " ") || Contains(printed, line + "\n"));
    }
  }

  TEST_METHOD(BytesThatAreNoComponent)
  {
    const Bytes whole = AssembleText(SMALL_COMPONENT);
    ExpectPrintFault(PrintFault::TooShort, {});
    ExpectPrintFault(PrintFault::TooShort, Bytes(whole.begin(), whole.begin() + 87));
    ExpectPrintFault(PrintFault::WrongFileSize, Bytes(whole.begin(), whole.end() - 1));
    Bytes longer = whole;
    longer.push_back(0);
    ExpectPrintFault(PrintFault::WrongFileSize, longer);
    ExpectPrintFault(PrintFault::BadMark, AssembleText(std::string(SMALL_COMPONENT) + ".header mark 0\n"));
    ExpectPrintFault(PrintFault::HeaderZeroNotZero, AssembleText(std::string(SMALL_COMPONENT) + ".header zero 1\n"));
    ExpectPrintFault(PrintFault::SizesOverflow, AssembleText(std::string(SMALL_COMPONENT) + ".header image 0xFFFFFFFFFFFFFFFF\n"));
    ExpectPrintFault(PrintFault::WrongFileSize, AssembleText(std::string(SMALL_COMPONENT) + ".header image 2\n"));
    ExpectPrintFault(PrintFault::WrongFileSize, AssembleText(std::string(SMALL_COMPONENT) + ".header exports 0\n"));
    ExpectPrintFault(PrintFault::ReadOnlyExceedsImage, AssembleText(std::string(SMALL_COMPONENT) + ".header readonly 2\n"));
  }

  TEST_METHOD(PaddingThatIsNotZero)
  {
    Bytes file = AssembleText(SMALL_COMPONENT);
    // One export of 4 bytes, and then 4 that only fill up to a multiple of 8.
    file[static_cast<std::size_t>(LayoutOf(file).exportsOffset) + 5] = 1;
    ExpectPrintFault(PrintFault::PaddingNotZero, file);
  }

  TEST_METHOD(AnInterfaceSectionThatCanNotBeRead)
  {
    const Bytes whole = AssembleText(SMALL_COMPONENT);
    const std::size_t section = static_cast<std::size_t>(LayoutOf(whole).interfaceOffset);
    Bytes file = whole;
    file[section + 8] = 9; // the first interface's role
    ExpectPrintFault(PrintFault::InterfaceSectionBad, file);
    file = whole;
    file[section + 4] = 1; // the field that must be zero
    ExpectPrintFault(PrintFault::InterfaceSectionBad, file);
    file = whole;
    file[section + 16] = 2; // the first description's encoding version
    ExpectPrintFault(PrintFault::InterfaceDescriptionBad, file);
    file = whole;
    file[section + 16 + 10] = '-'; // the first letter of its name
    ExpectPrintFault(PrintFault::InterfaceDescriptionBad, file);
  }

  TEST_METHOD(AnInterfaceThatNamesOneTheFileDoesNotList)
  {
    Bytes file = AssembleText(SMALL_COMPONENT);
    // User's description: nine bytes, its name's length and four letters, and then the hash of Log.
    const std::size_t hash = static_cast<std::size_t>(LayoutOf(file).interfaceOffset) + 16 + 9 + 1 + 4;
    file[hash + 31] = static_cast<std::uint8_t>(file[hash + 31] + 1);
    ExpectPrintFault(PrintFault::NamedInterfaceMissing, file);
  }

  TEST_METHOD(ExportsThatAreNotOneForEachOperation)
  {
    ExpectPrintFault(PrintFault::WrongExportCount, AssembleText(".version 1\n.interface A fused export\n.operation F write\n.end\n"));
    ExpectPrintFault(PrintFault::WrongExportCount,
                     AssembleText(".version 1\n.interface A fused export\n.operation F write\n.export 1\n.export 1\n.end\n"));
    // The operations of an interface that is not exported have none: two here where one is wanted.
    ExpectPrintFault(PrintFault::WrongExportCount,
                     AssembleText(".version 1\n.interface A fused import\n.operation F write\n.end\n"
                                  ".interface B fused export\n.operation G write\n.export 1\n.export 1\n.end\n"));
  }

  TEST_METHOD(FunctionsThatDoNotFollowOneAnother)
  {
    const Bytes whole =
      AssembleText(".version 1\n.function F params 0 slots 1\n retv\n retv\n.end\n.function G params 0 slots 1\n retv\n.end\n");
    const std::size_t records = static_cast<std::size_t>(LayoutOf(whole).functionsOffset);
    Bytes file = whole;
    file[records] = 1; // the first function's first instruction
    ExpectPrintFault(PrintFault::FunctionsNotInOrder, file);
    file = whole;
    file[records + 16] = 1; // the second begins inside the first
    ExpectPrintFault(PrintFault::FunctionsNotInOrder, file);
    file = whole;
    file[records + 16 + 4] = 2; // the second runs past the end of the code
    ExpectPrintFault(PrintFault::FunctionsNotInOrder, file);
    file = whole;
    file[records + 16 + 4] = 0; // and here the code runs past the end of the second
    ExpectPrintFault(PrintFault::FunctionsNotInOrder, file);
    file = whole;
    file[records + 7] = 0xFF; // a count so large that it is past everything
    ExpectPrintFault(PrintFault::FunctionsNotInOrder, file);
    file = whole;
    file[records + 14] = 2; // returns a value: neither yes nor no
    ExpectPrintFault(PrintFault::BadReturnsValue, file);
  }

  TEST_METHOD(AComponentOrATextThatIsTooLarge)
  {
    ExpectPrintFault(PrintFault::TooLarge, Bytes(Assembler::ASSEMBLER_COMPONENT_BYTES_MAX + 1, 0));
    // Four million bytes that are not zero print as six characters each, which is more text than the assembler takes.
    // The last is not zero, or the image would end where its zeros begin.
    Bytes file = AssembleText(".version 1\n.data\n.zero 3999999\n.u8 1\n");
    std::fill(file.end() - 4000000, file.end(), std::uint8_t{0x55});
    ExpectPrintFault(PrintFault::TooLarge, file);
  }

  TEST_METHOD(EveryPrintFaultHasWordsOfItsOwn)
  {
    std::vector<std::string_view> seen;
    for (std::uint32_t number = 0; number <= static_cast<std::uint32_t>(PrintFault::BadReturnsValue); ++number)
    {
      const std::string_view words = Assembler::Describe(static_cast<PrintFault>(number));
      Assert::IsFalse(words.empty());
      Assert::IsTrue(std::ranges::find(seen, words) == seen.end());
      seen.push_back(words);
    }
    Assert::IsTrue(std::ranges::find(seen, Assembler::Describe(static_cast<PrintFault>(9999))) == seen.end());
  }
};

} // namespace Neuron::AssemblerTests
