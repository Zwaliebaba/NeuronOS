// Tests/RuntimeTests/AssembledComponentTests.cpp
//
// The assembler and the verifier, held against each other: the design's own example is assembled and accepted, a
// component that breaks a rule can be written as text, and whatever the verifier accepts prints as text that
// assembles to the same bytes (Design/Components.md, "The text form").
#include "pch.h"
#include "Tools/Assembler/Assembler.h"
#include "Tools/Assembler/Printer.h"
#include "Runtime/Component.h"
#include "Tests/RuntimeTests/ComponentBytes.h"
#include "Tests/RuntimeTests/VerifyHelpers.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeTests
{

namespace
{

// The example of Design/Components.md, "The text form", line for line.
constexpr std::string_view ADDER = R"pasm(
; A component that exports one fused interface and keeps a count of its calls.
.version 1
.memory 4096
.frames 64
.callarea 256

.interface Adder fused export
  .operation Add write           ; it counts its calls, so it is not a read
    .param value u64
    .param value u64
    .result value u64
    .export AdderAdd
  .operation SumBytes write
    .param array 1 { u8*1 @0 }
    .result value u64
    .export AdderSumBytes
.end

.rodata
banner:  .bytes "adder"
.data
         .align 8
calls:   .u64 0

; s0 the handle, s1 and s2 the numbers, s3 where the result goes
.function AdderAdd returns params 4 slots 6
    call    CountCall, s0, s0   ; no parameters and no result: both fields are zero
    add64   s4, s1, s2
    st64    s4, s3, 0
    const32 s5, 1               ; NcOutcomeDone, no detail
    ret     s5
.end

; s0 the handle, s1 the bytes' address, s2 their count, s3 where the result goes
.function AdderSumBytes returns params 4 slots 7
    call    CountCall, s0, s0
    const32 s4, 0
    jz      s2, done
next:
    ld8u    s5, s1, 0
    add64   s4, s4, s5
    addi64  s1, 1
    addi64  s2, -1
    jnz     s2, next
done:
    st64    s4, s3, 0
    const32 s6, 1
    ret     s6
.end

.function CountCall params 0 slots 2
    const32 s0, calls
    ld64    s1, s0, 0
    addi64  s1, 1
    st64    s1, s0, 0
    retv
.end
)pasm";

Bytes AssembleText(std::string_view _text)
{
  const auto component = Assembler::Assemble(_text);
  if (!component.has_value())
  {
    Assert::AreEqual(std::uint32_t{0}, static_cast<std::uint32_t>(component.error().fault), L"the text must assemble");
    return {};
  }
  return *component;
}

// A text whose one function has these lines, and one exported operation for it to carry out.
std::string WithCode(std::string_view _lines)
{
  return ".version 1\n.memory 4096\n.frames 16\n.callarea 64\n"
         ".interface T fused export\n  .operation F write\n    .export Run\n.end\n"
         ".function Run returns params 1 slots 4\n" +
         std::string(_lines) + "\n.end\n";
}

void ExpectTextRefused(Runtime::VerifyFault _expected, std::string_view _text)
{
  ExpectFault(_expected, AssembleText(_text));
}

// The verifier accepts it, and what the printer writes for it assembles to the same bytes.
void ExpectOneSpelling(const Bytes& _file)
{
  ExpectAccepted(_file);
  const auto printed = Assembler::Print(_file);
  Assert::IsTrue(printed.has_value(), L"a component the verifier accepts must print");
  if (printed.has_value())
  {
    Assert::IsTrue(AssembleText(*printed) == _file, L"what is printed must assemble to the same bytes");
  }
}

} // namespace

TEST_CLASS(AssembledComponentTests)
{
public:
  TEST_METHOD(TheDesignsExampleIsAssembledAndAccepted)
  {
    const auto verified = Runtime::Component::Verify(AssembleText(ADDER));
    Assert::IsTrue(verified.has_value());
    const Runtime::Component& component = *verified;
    Assert::AreEqual<std::uint64_t>(4096, component.Header().memoryBytes);
    Assert::AreEqual<std::uint64_t>(64, component.Header().frameSlotCount);
    Assert::AreEqual<std::uint64_t>(256, component.Header().callAreaBytes);
    // "adder" and nothing after it: the count of calls starts at zero, and so does the memory past the image.
    Assert::AreEqual<std::uint64_t>(5, component.Header().readOnlyBytes);
    Assert::AreEqual<std::size_t>(5, component.MemoryImage().size());

    Assert::AreEqual<std::size_t>(1, component.Interfaces().size());
    const Runtime::ComponentInterface& adder = component.Interfaces()[0];
    Assert::IsTrue(adder.role == PCode::InterfaceRole::Exported);
    Assert::AreEqual<std::size_t>(2, adder.description.operations.size());
    // The handle, and a slot for each number and for where the result goes; an array is its address and its count.
    Assert::AreEqual<std::uint32_t>(4, adder.operationSlotCounts[0]);
    Assert::AreEqual<std::uint32_t>(4, adder.operationSlotCounts[1]);
    Assert::AreEqual<std::uint32_t>(1, component.ExportedFunction(0));
    Assert::AreEqual<std::uint32_t>(2, component.ExportedFunction(1));

    Assert::AreEqual<std::size_t>(3, component.Functions().size());
    Assert::AreEqual<std::uint32_t>(5, component.Functions()[0].instructionCount);
    Assert::AreEqual<std::uint32_t>(11, component.Functions()[1].instructionCount);
    Assert::AreEqual<std::uint32_t>(5, component.Functions()[2].instructionCount);
    Assert::AreEqual<std::uint32_t>(0, component.Functions()[2].returnsValue);
  }

  TEST_METHOD(TheDesignsExampleHasOneSpelling)
  {
    ExpectOneSpelling(AssembleText(ADDER));
  }

  TEST_METHOD(AComponentTheVerifierRefusesCanBeWrittenAsText)
  {
    // What `.header` and `.word` are for: one text for a rule of each part of the verifier.
    const std::string good = WithCode("    const32 s1, 1\n    ret s1");
    ExpectAccepted(AssembleText(good));
    ExpectTextRefused(Runtime::VerifyFault::UnsupportedVersion, ".version 2\n");
    ExpectTextRefused(Runtime::VerifyFault::BadMark, good + ".header mark 0\n");
    ExpectTextRefused(Runtime::VerifyFault::HeaderZeroNotZero, good + ".header zero 1\n");
    ExpectTextRefused(Runtime::VerifyFault::WrongFileSize, good + ".header image 8\n");
    ExpectTextRefused(Runtime::VerifyFault::CallAreaExceedsMemory, good + ".header callarea 4097\n");
    ExpectTextRefused(Runtime::VerifyFault::ReadOnlyExceedsImage, good + ".header readonly 1\n");
    ExpectTextRefused(Runtime::VerifyFault::ImageExceedsMemory, ".version 1\n.memory 4\n.data\n.zero 4\n.u8 1\n");
    ExpectTextRefused(Runtime::VerifyFault::InterfaceDescriptionBad, ".version 1\n.interface T fused import\n  .states 0\n.end\n");
    ExpectTextRefused(Runtime::VerifyFault::WrongExportCount, ".version 1\n.interface T fused export\n  .operation F write\n.end\n");
    ExpectTextRefused(Runtime::VerifyFault::ExportNoSuchFunction,
                      ".version 1\n.interface T fused export\n  .operation F write\n    .export 1\n.end\n");
    ExpectTextRefused(Runtime::VerifyFault::ExportWrongSignature,
                      ".version 1\n.interface T fused export\n  .operation F write\n    .export Run\n.end\n"
                      ".function Run params 1 slots 1\n    retv\n.end\n");
    ExpectTextRefused(Runtime::VerifyFault::FunctionEmpty, ".version 1\n.function F params 0 slots 1\n.end\n");
    ExpectTextRefused(Runtime::VerifyFault::BadSlotCount, ".version 1\n.function F params 0 slots 0\n    retv\n.end\n");
    ExpectTextRefused(Runtime::VerifyFault::ParametersExceedSlots, ".version 1\n.function F params 2 slots 1\n    retv\n.end\n");
    ExpectTextRefused(Runtime::VerifyFault::UnknownInstruction, WithCode("    .word 0\n    ret s1"));
    ExpectTextRefused(Runtime::VerifyFault::UnusedFieldNotZero, WithCode("    .word 0x0001000000000001\n    ret s1"));
    ExpectTextRefused(Runtime::VerifyFault::SlotOutsideFrame, WithCode("    const32 s4, 1\n    ret s1"));
    ExpectTextRefused(Runtime::VerifyFault::NoSuchFunction, WithCode("    call 2, s0, s0\n    ret s1"));
    ExpectTextRefused(Runtime::VerifyFault::JumpOutsideFunction, WithCode("    jmp end\n    ret s1\nend:"));
    ExpectTextRefused(Runtime::VerifyFault::NoSuchConstant, WithCode("    constw s1, 0\n    ret s1"));
    ExpectTextRefused(Runtime::VerifyFault::NoSuchInterface, WithCode("    calli s1, 65536\n    ret s1"));
    ExpectTextRefused(Runtime::VerifyFault::InterfaceNotCallable, WithCode("    calli s1, T.F\n    ret s1"));
    ExpectTextRefused(Runtime::VerifyFault::WrongReturn, WithCode("    retv"));
    ExpectTextRefused(Runtime::VerifyFault::FunctionDoesNotEnd, WithCode("    const32 s1, 1"));
  }

  TEST_METHOD(WhereAFaultIsInTheCodeIsWhereTheTextPutIt)
  {
    const Bytes file =
      AssembleText(".version 1\n"
                   ".function First params 0 slots 2\n    retv\n.end\n"
                   ".function Second params 0 slots 2\n    const32 s1, 1\n    mov s1, s0\n    mov s2, s0\n    retv\n.end\n");
    ExpectFaultAt(Runtime::VerifyFault::SlotOutsideFrame, 2, 2, file);
  }

  TEST_METHOD(TheSmallestComponentsHaveOneSpelling)
  {
    ExpectOneSpelling(AssembleText(".version 1\n"));
    ExpectOneSpelling(AssembleText(".version 1\n.memory 65536\n.frames 1\n.callarea 65536\n"));
  }

  TEST_METHOD(AComponentWithEverythingHasOneSpelling)
  {
    // Interfaces of every role, a protocol, handles by name and of the interface itself, a call and a retry.
    ExpectOneSpelling(AssembleText(R"pasm(
.version 1
.memory 4096
.frames 64
.callarea 256

.interface Journal fused import
  .states 2
  .operation Open write
    .protocol 0 1 0
    .param array 1 { u8*1 @0 }
    .result value handle give Reader
  .operation Close write
    .protocol 1 closed 1
  .operation Count read
    .result value u64
  .operation Never read
    .protocol never
  .operation Pass write
    .param block 16 { u32*2 @0, handle lend self*1 @8 }
.end

.interface Reader fused named
  .operation Next read
    .result value i16
.end

.interface Adder fused export
  .operation Add write
    .param value u64
    .result value bool
    .export Add
.end

.rodata
    .bytes "adder"
.data
    .zero 40
    .u8 1

.function Add returns params 3 slots 8
    call    Helper, s0, s0
    constw  s4, =0x1122334455667788
    jz      s1, skip
    calli   s5, Journal.Count
    retryi  s5, Journal.Close
    addi64  s4, -1
skip:
    st64    s4, s2, 0
    constw  s5, =1
    ret     s5
.end

.function Helper params 0 slots 2
again:
    constw  s1, =0x1122334455667788
    jnz     s1, again
    retv
.end
)pasm"));
  }

  TEST_METHOD(AnInterfaceImportedTwiceHasOneSpelling)
  {
    // Its name does not say which of the two is meant, so the text says it by number.
    ExpectOneSpelling(AssembleText(R"pasm(
.version 1
.memory 4096
.frames 8
.callarea 64
.interface Log fused import
  .operation Write write
    .param value u64
.end
.interface Log fused import
  .operation Write write
    .param value u64
.end
.function F params 0 slots 4
    calli s1, 0
    calli s1, 65536
    retv
.end
)pasm"));
  }

  TEST_METHOD(AnInterfaceListedTwiceAndNamedThroughBothPlacesIsNamedOnce)
  {
    // An interface is its hash, so Taker names one other interface here, not two. Named twice, its description
    // would hold one hash twice, which the verifier refuses.
    const Bytes file = AssembleText(R"pasm(
.version 1
.interface Log fused import
.end
.interface Log fused import
.end
.interface Taker fused import
  .operation Take read
    .param value handle lend 0
    .param value handle lend 1
.end
)pasm");
    ExpectAccepted(file);
    ExpectOneSpelling(file);
  }

  TEST_METHOD(ConstantsThatAreNotWhatTheAssemblerWouldMakeAreRefused)
  {
    // `=` writes each number once, in the order the code first loads it; `.constant` is for writing the rest.
    const std::string_view head = ".version 1\n.function F params 0 slots 2\n";
    ExpectOneSpelling(AssembleText(std::string(head) + "    constw s1, =3\n    constw s1, =9\n    constw s1, =3\n    retv\n.end\n"));
    ExpectFaultAt(Runtime::VerifyFault::ConstantOutOfOrder, 1, 0,
                  AssembleText(".version 1\n.constant 9\n.constant 3\n" + std::string(head.substr(11)) +
                               "    constw s1, 1\n    constw s1, 0\n    retv\n.end\n"));
    ExpectConstantFault(
      Runtime::VerifyFault::ConstantUnused, 1,
      AssembleText(".version 1\n.constant 9\n.constant 3\n" + std::string(head.substr(11)) + "    constw s1, 0\n    retv\n.end\n"));
    ExpectConstantFault(Runtime::VerifyFault::ConstantRepeated, 1,
                        AssembleText(".version 1\n.constant 9\n.constant 9\n" + std::string(head.substr(11)) +
                                     "    constw s1, 0\n    constw s1, 1\n    retv\n.end\n"));
  }

  TEST_METHOD(AComponentWrittenAsBytesHasOneSpellingToo)
  {
    // Not from the assembler: the bytes are put together by this suite's own writer.
    ComponentBytes component;
    component.callAreaBytes = 64;
    component.readOnlyBytes = 2;
    component.memoryImage = {'h', 'i', 0, 0, 7};
    component.constants = {5, 7, 0xFFFFFFFFFFFFFFFFu};
    component.interfaces.push_back({1, Join({Start(1, 1, 1, 0, "Console"), Operation("Write", 1, 0), Allowed(), ArrayOfU8()})});
    component.interfaces.push_back({2, Join({Start(1, 1, 1, 0, "Service"), Operation("Run", 0, 0), Allowed()})});
    component.exports = {1};
    // The call's result goes to s1, and the handle and the array's address and count are in the three slots after it.
    // Before it, `constw s1, 0`, `constw s1, 1` and `constw s1, 2`: each entry is loaded, and in its order.
    component.functions.push_back(
      {5, 1, 1, {0x0000000000010004u, 0x0000000100010004u, 0x0000000200010004u, 0x000000000001004Bu, 0x000000000000004Du}});
    ExpectOneSpelling(component.Build());
  }
};

} // namespace Neuron::RuntimeTests
