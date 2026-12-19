// Tests/RuntimeTests/WholeComponentTests.cpp
//
// One small whole component, written out byte by byte from the design's tables and from nothing in this tree
// (Design/Components.md, "The compiler"; ADR-001). The verifier, the interpreter and the assembler share one list of
// numbers, so they can agree with each other and still be wrong: this is what they are held against.
#include "pch.h"
#include "Tools/Assembler/Assembler.h"
#include "Tools/Assembler/Printer.h"
#include "CoreLibrary/LittleEndian.h"
#include "Runtime/Component.h"
#include "Tests/RuntimeTests/ComponentBytes.h"
#include "Tests/RuntimeTests/VerifyHelpers.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeTests
{

namespace
{

// A component that exports the interface T, whose one operation F takes and returns nothing, and carries it out
// with a function of three instructions.
constexpr std::array<std::uint8_t, 187> WHOLE_COMPONENT{
  // The header: 88 bytes.
  'N',
  'C',
  'P',
  'C',
  'O',
  'D',
  'E',
  0x00, // the mark
  0x01,
  0x00,
  0x00,
  0x00, // P-code version 1
  0x00,
  0x00,
  0x00,
  0x00, // zero
  0x00,
  0x10,
  0x00,
  0x00,
  0x00,
  0x00,
  0x00,
  0x00, // memory: 4096 bytes
  0x02,
  0x00,
  0x00,
  0x00,
  0x00,
  0x00,
  0x00,
  0x00, // read-only: 2 bytes
  0x40,
  0x00,
  0x00,
  0x00,
  0x00,
  0x00,
  0x00,
  0x00, // call area: 64 bytes
  0x10,
  0x00,
  0x00,
  0x00,
  0x00,
  0x00,
  0x00,
  0x00, // frame slots: 16
  0x28,
  0x00,
  0x00,
  0x00,
  0x00,
  0x00,
  0x00,
  0x00, // interface section: 40 bytes
  0x01,
  0x00,
  0x00,
  0x00, // 1 export
  0x01,
  0x00,
  0x00,
  0x00, // 1 function
  0x03,
  0x00,
  0x00,
  0x00,
  0x00,
  0x00,
  0x00,
  0x00, // 3 instructions
  0x01,
  0x00,
  0x00,
  0x00,
  0x00,
  0x00,
  0x00,
  0x00, // 1 constant
  0x03,
  0x00,
  0x00,
  0x00,
  0x00,
  0x00,
  0x00,
  0x00, // memory image: 3 bytes

  // The interface section: 40 bytes.
  0x01,
  0x00,
  0x00,
  0x00, // 1 interface
  0x00,
  0x00,
  0x00,
  0x00, // zero
  0x02,
  0x00,
  0x00,
  0x00, // role: exported
  0x13,
  0x00,
  0x00,
  0x00, // its description: 19 bytes
  0x01,
  0x00,
  0x00,
  0x00, //   encoding version 1
  0x01, //   a fused link
  0x01, //   1 state
  0x01,
  0x00, //   1 operation
  0x00, //   names no other interface
  0x01,
  'T', //   its name
  0x01,
  'F',  //   the operation's name
  0x02, //   a write
  0x00, //   no parameters
  0x00, //   no results
  0x01,
  0x00,
  0x00, //   in state 0: allowed, and the handle stays in state 0
  0x00,
  0x00,
  0x00,
  0x00,
  0x00, // zeros up to a multiple of 8

  // The exports: 4 bytes, and 4 of zeros.
  0x01,
  0x00,
  0x00,
  0x00, // F is carried out by function 1
  0x00,
  0x00,
  0x00,
  0x00,

  // The functions: one record of 16 bytes.
  0x00,
  0x00,
  0x00,
  0x00, // its first instruction
  0x03,
  0x00,
  0x00,
  0x00, // 3 instructions
  0x02,
  0x00,
  0x00,
  0x00, // a frame of 2 slots
  0x01,
  0x00, // 1 parameter: the handle
  0x01,
  0x00, // returns a value

  // The code: three words.
  0x04,
  0x00,
  0x01,
  0x00,
  0x00,
  0x00,
  0x00,
  0x00, // constw s1, 0   (instruction 4; a = 1; k = 0)
  0x01,
  0x00,
  0x00,
  0x00,
  0x01,
  0x00,
  0x00,
  0x00, // mov s0, s1     (instruction 1; a = 0; b = 1; c = 0)
  0x4D,
  0x00,
  0x00,
  0x00,
  0x00,
  0x00,
  0x00,
  0x00, // ret s0         (instruction 77; a = 0)

  // The constants: one, which is *done* with a detail of 0x11223344.
  0x01,
  0x00,
  0x00,
  0x00,
  0x44,
  0x33,
  0x22,
  0x11,

  // The memory image: 3 bytes.
  'A',
  'B',
  'C',
};

// The same component in the text form, as the printer writes it.
constexpr std::string_view WHOLE_COMPONENT_TEXT = ".version 1\n"
                                                  ".memory 4096\n"
                                                  ".frames 16\n"
                                                  ".callarea 64\n"
                                                  "\n"
                                                  ".interface T fused export\n"
                                                  "  .operation F write\n"
                                                  "    .export f1\n"
                                                  ".end\n"
                                                  "\n"
                                                  ".rodata\n"
                                                  "    .u8 0x41, 0x42\n"
                                                  "\n"
                                                  ".data\n"
                                                  "    .u8 0x43\n"
                                                  "\n"
                                                  ".function f1 returns params 1 slots 2\n"
                                                  "    constw s1, =0x1122334400000001\n"
                                                  "    mov s0, s1\n"
                                                  "    ret s0\n"
                                                  ".end\n";

} // namespace

TEST_CLASS(WholeComponentTests)
{
public:
  TEST_METHOD(TheComponentWrittenOutByHandIsAccepted)
  {
    const auto verified = Runtime::Component::Verify(WHOLE_COMPONENT);
    Assert::IsTrue(verified.has_value());
    const Runtime::Component& component = *verified;

    Assert::AreEqual<std::uint64_t>(4096, component.Header().memoryBytes);
    Assert::AreEqual<std::uint64_t>(2, component.Header().readOnlyBytes);
    Assert::AreEqual<std::uint64_t>(64, component.Header().callAreaBytes);
    Assert::AreEqual<std::uint64_t>(16, component.Header().frameSlotCount);
    Assert::AreEqual<std::size_t>(187, component.File().size());

    Assert::AreEqual<std::size_t>(1, component.Interfaces().size());
    const Runtime::ComponentInterface& exported = component.Interfaces()[0];
    Assert::IsTrue(exported.role == PCode::InterfaceRole::Exported);
    Assert::AreEqual<std::size_t>(1, exported.description.operations.size());
    Assert::AreEqual<std::size_t>(1, exported.operationSlotCounts.size());
    Assert::AreEqual<std::uint32_t>(1, exported.operationSlotCounts[0]);
    Assert::AreEqual<std::uint32_t>(0, exported.firstExport);
    Assert::AreEqual<std::uint32_t>(1, component.ExportedFunction(0));
    Assert::AreEqual<std::uint32_t>(0, component.ExportedFunction(1));

    Assert::AreEqual<std::size_t>(1, component.Functions().size());
    Assert::AreEqual<std::uint32_t>(0, component.Functions()[0].firstInstruction);
    Assert::AreEqual<std::uint32_t>(3, component.Functions()[0].instructionCount);
    Assert::AreEqual<std::uint32_t>(2, component.Functions()[0].slotCount);
    Assert::AreEqual<std::uint32_t>(1, component.Functions()[0].parameterCount);
    Assert::AreEqual<std::uint32_t>(1, component.Functions()[0].returnsValue);

    Assert::AreEqual<std::size_t>(24, component.Code().size());
    Assert::AreEqual<std::uint64_t>(0x0000000000010004u, CoreLibrary::LoadLe64(component.Code().data()));
    Assert::AreEqual<std::uint64_t>(0x000000000000004Du, CoreLibrary::LoadLe64(component.Code().subspan(16).data()));
    Assert::AreEqual<std::size_t>(8, component.Constants().size());
    Assert::AreEqual<std::uint64_t>(0x1122334400000001u, CoreLibrary::LoadLe64(component.Constants().data()));
    Assert::AreEqual<std::size_t>(3, component.MemoryImage().size());
    Assert::AreEqual<std::uint32_t>('A', component.MemoryImage()[0]);
    Assert::AreEqual<std::uint32_t>('C', component.MemoryImage()[2]);
  }

  TEST_METHOD(TheInterfacesNameIsTheHashOfItsKindAndItsDescription)
  {
    // BLAKE2b with a 32-byte result over the kind for an interface, which is 08 00 00 00, followed by the 19 bytes
    // of T's description (AGENTS.md R28, ADR-008), worked out with CPython's hashlib.
    constexpr std::array<std::uint8_t, 32> EXPECTED{
      0x0B, 0xBD, 0x42, 0xB3, 0xC5, 0x1C, 0xC3, 0x54, 0x24, 0x55, 0x84, 0x91, 0x18, 0xED, 0x5F, 0x2D,
      0x27, 0xA8, 0x84, 0xB0, 0xBF, 0xAE, 0x70, 0x1E, 0xCF, 0xE0, 0xF1, 0x6C, 0x85, 0xEC, 0xFA, 0x16,
    };
    const auto verified = Runtime::Component::Verify(WHOLE_COMPONENT);
    Assert::IsTrue(verified.has_value());
    for (std::size_t index = 0; index < EXPECTED.size(); ++index)
    {
      Assert::AreEqual<std::uint32_t>(EXPECTED[index], verified->Interfaces()[0].hash[index]);
    }
  }

  TEST_METHOD(TheAssemblerWritesTheseBytesFromTheirText)
  {
    // The assembler shares its list of instructions with the verifier, and nothing else: the header, the sections
    // and the interface's description it writes on its own, and here they are held against the bytes above.
    const auto assembled = Assembler::Assemble(WHOLE_COMPONENT_TEXT);
    Assert::IsTrue(assembled.has_value());
    Assert::AreEqual<std::size_t>(WHOLE_COMPONENT.size(), assembled->size());
    for (std::size_t index = 0; index < WHOLE_COMPONENT.size() && index < assembled->size(); ++index)
    {
      Assert::AreEqual<std::uint32_t>(WHOLE_COMPONENT[index], (*assembled)[index]);
    }
  }

  TEST_METHOD(ThePrinterWritesTheseBytesAsTheirText)
  {
    const auto printed = Assembler::Print(WHOLE_COMPONENT);
    Assert::IsTrue(printed.has_value());
    Assert::AreEqual(std::string(WHOLE_COMPONENT_TEXT), *printed);
  }

  TEST_METHOD(TheComponentKeepsItsOwnCopyOfTheBytes)
  {
    Bytes file(WHOLE_COMPONENT.begin(), WHOLE_COMPONENT.end());
    const auto verified = Runtime::Component::Verify(file);
    Assert::IsTrue(verified.has_value());
    // What the caller does to its bytes afterwards changes nothing that was verified.
    for (std::uint8_t& byte : file)
    {
      byte = 0xFF;
    }
    Assert::AreEqual<std::uint64_t>(0x0000000000010004u, CoreLibrary::LoadLe64(verified->Code().data()));
    Assert::AreEqual<std::uint32_t>('T', verified->Interfaces()[0].description.name[0]);
  }

  TEST_METHOD(TheTestsOwnWriterGivesTheSameBytes)
  {
    // The other tests write their components with ComponentBytes. This holds that writer against the bytes above.
    ComponentBytes parts;
    parts.readOnlyBytes = 2;
    parts.callAreaBytes = 64;
    parts.frameSlotCount = 16;
    parts.interfaces.push_back({2, Join({Start(1, 1, 1, 0, "T"), Operation("F", 0, 0), Allowed()})});
    parts.exports = {1};
    parts.functions.push_back({2, 1, 1, {0x0000000000010004u, 0x0000000100000001u, 0x000000000000004Du}});
    parts.constants = {0x1122334400000001u};
    parts.memoryImage = {'A', 'B', 'C'};
    const Bytes written = parts.Build();
    Assert::AreEqual<std::size_t>(WHOLE_COMPONENT.size(), written.size());
    for (std::size_t index = 0; index < written.size(); ++index)
    {
      Assert::AreEqual<std::uint32_t>(WHOLE_COMPONENT[index], written[index]);
    }
  }

  TEST_METHOD(EveryWayOfCuttingItShortIsRefused)
  {
    for (std::size_t length = 0; length < WHOLE_COMPONENT.size(); ++length)
    {
      const std::span<const std::uint8_t> prefix(WHOLE_COMPONENT.data(), length);
      const auto verified = Runtime::Component::Verify(prefix);
      Assert::IsFalse(verified.has_value());
      const Runtime::VerifyFault expected = length < 88 ? Runtime::VerifyFault::TooShort : Runtime::VerifyFault::WrongFileSize;
      Assert::AreEqual(static_cast<std::uint32_t>(expected), static_cast<std::uint32_t>(verified.error().fault));
    }
  }

  TEST_METHOD(AByteAfterTheEndIsRefused)
  {
    Bytes file(WHOLE_COMPONENT.begin(), WHOLE_COMPONENT.end());
    file.push_back(0);
    ExpectFault(Runtime::VerifyFault::WrongFileSize, file);
  }

  TEST_METHOD(TheBytesThatMeanNothingAcceptNoChange)
  {
    // One component has one spelling: the mark, the version, the two fields that must be zero and every byte that
    // only fills up to a multiple of 8 can't change by one bit. The constant and the memory image are the
    // component's own, and any change to them is another component the verifier accepts as well.
    for (std::size_t index = 0; index < WHOLE_COMPONENT.size(); ++index)
    {
      const bool meansNothing = index < 16 || (index >= 92 && index < 96) || (index >= 123 && index < 128) || (index >= 132 && index < 136);
      const bool isTheComponentsOwn = index >= 176;
      for (std::uint32_t bit = 0; bit < 8; ++bit)
      {
        Bytes file(WHOLE_COMPONENT.begin(), WHOLE_COMPONENT.end());
        file[index] = static_cast<std::uint8_t>(file[index] ^ (1u << bit));
        const bool refused = VerifyBytes(file).fault != Runtime::VerifyFault::None;
        if (meansNothing)
        {
          Assert::IsTrue(refused);
        }
        if (isTheComponentsOwn)
        {
          Assert::IsFalse(refused);
        }
      }
    }
  }
};

} // namespace Neuron::RuntimeTests
