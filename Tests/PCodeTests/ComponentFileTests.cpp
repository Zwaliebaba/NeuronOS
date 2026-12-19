// Tests/PCodeTests/ComponentFileTests.cpp
//
// The header and the layout of a component file, against bytes written out by hand.
#include "pch.h"
#include "PCode/ComponentFile.h"

#include <array>
#include <cstdint>
#include <limits>
#include <span>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::PCodeTests
{

namespace
{

// A header whose every field holds a different number, so a field read from the wrong place shows.
constexpr std::array<std::uint8_t, 88> HEADER_BYTES{
  'N',  'C',  'P',  'C',  'O',  'D',  'E',  0x00, // mark
  0x01, 0x00, 0x00, 0x00,                         // version 1
  0x0A, 0x0B, 0x0C, 0x0D,                         // "zero", here 0x0D0C0B0A
  0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, // memory 4096
  0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, // read-only 5
  0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, // call area 256
  0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, // frame slots 64
  0x2B, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, // interface 43 bytes
  0x03, 0x00, 0x00, 0x00,                         // 3 exports
  0x02, 0x00, 0x00, 0x00,                         // 2 functions
  0x07, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, // 7 instructions
  0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, // 1 constant
  0x11, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, // image 0x8000000000000011 bytes
};

} // namespace

TEST_CLASS(ComponentFileTests)
{
public:
  TEST_METHOD(TheConstantsAreTheDesigns)
  {
    Assert::AreEqual<std::uint32_t>(1u, PCode::PCODE_VERSION);
    Assert::AreEqual<std::uint64_t>(88u, PCode::COMPONENT_HEADER_BYTES);
    Assert::AreEqual<std::uint64_t>(65536u, PCode::MEMORY_BASE_ADDRESS);
    Assert::AreEqual<std::uint64_t>(16u, PCode::FUNCTION_RECORD_BYTES);
    Assert::AreEqual<std::uint64_t>(4u, PCode::EXPORT_ENTRY_BYTES);
    Assert::AreEqual<std::uint64_t>(8u, PCode::INSTRUCTION_BYTES);
    Assert::AreEqual<std::uint64_t>(8u, PCode::CONSTANT_BYTES);
    Assert::AreEqual<std::uint32_t>(65535u, PCode::FUNCTION_COUNT_MAX);
    Assert::AreEqual<std::uint32_t>(65536u, PCode::FUNCTION_SLOT_COUNT_MAX);
    Assert::IsTrue(PCode::COMPONENT_MARK == std::array<std::uint8_t, 8>{0x4E, 0x43, 0x50, 0x43, 0x4F, 0x44, 0x45, 0x00});
  }

  TEST_METHOD(ReadsEveryFieldFromItsPlace)
  {
    PCode::ComponentHeader header{};
    Assert::IsTrue(PCode::HasComponentMark(HEADER_BYTES));
    Assert::IsTrue(PCode::ReadComponentHeader(HEADER_BYTES, header));
    Assert::AreEqual<std::uint32_t>(1u, header.version);
    Assert::AreEqual<std::uint32_t>(0x0D0C0B0Au, header.zero);
    Assert::AreEqual<std::uint64_t>(4096u, header.memoryBytes);
    Assert::AreEqual<std::uint64_t>(5u, header.readOnlyBytes);
    Assert::AreEqual<std::uint64_t>(256u, header.callAreaBytes);
    Assert::AreEqual<std::uint64_t>(64u, header.frameSlotCount);
    Assert::AreEqual<std::uint64_t>(43u, header.interfaceBytes);
    Assert::AreEqual<std::uint32_t>(3u, header.exportCount);
    Assert::AreEqual<std::uint32_t>(2u, header.functionCount);
    Assert::AreEqual<std::uint64_t>(7u, header.instructionCount);
    Assert::AreEqual<std::uint64_t>(1u, header.constantCount);
    Assert::AreEqual<std::uint64_t>(0x8000000000000011u, header.memoryImageBytes);
  }

  TEST_METHOD(AFileShorterThanAHeaderIsNotRead)
  {
    PCode::ComponentHeader header{};
    header.version = 77;
    Assert::IsFalse(PCode::ReadComponentHeader(std::span<const std::uint8_t>(HEADER_BYTES).first(87), header));
    Assert::IsFalse(PCode::ReadComponentHeader({}, header));
    Assert::AreEqual<std::uint32_t>(77u, header.version);
  }

  TEST_METHOD(TheMarkIsAllEightBytes)
  {
    Assert::IsFalse(PCode::HasComponentMark(std::span<const std::uint8_t>(HEADER_BYTES).first(7)));
    Assert::IsFalse(PCode::HasComponentMark({}));
    for (std::size_t index = 0; index < 8; ++index)
    {
      std::array<std::uint8_t, 88> changed = HEADER_BYTES;
      changed[index] = static_cast<std::uint8_t>(changed[index] ^ 0x20u);
      Assert::IsFalse(PCode::HasComponentMark(changed));
    }
  }

  TEST_METHOD(EachSectionBeginsWhereTheLastEndsRoundedUpToEight)
  {
    PCode::ComponentHeader header{};
    header.interfaceBytes = 43;  // 88 + 43 = 131, rounded up to 136
    header.exportCount = 3;      // 136 + 12 = 148, rounded up to 152
    header.functionCount = 2;    // 152 + 32 = 184
    header.instructionCount = 7; // 184 + 56 = 240
    header.constantCount = 1;    // 240 + 8 = 248
    header.memoryImageBytes = 5; // 248 + 5 = 253, and the file ends there, not rounded
    PCode::ComponentLayout layout{};
    Assert::IsTrue(PCode::ComputeComponentLayout(header, layout));
    Assert::AreEqual<std::uint64_t>(88u, layout.interfaceOffset);
    Assert::AreEqual<std::uint64_t>(136u, layout.exportsOffset);
    Assert::AreEqual<std::uint64_t>(152u, layout.functionsOffset);
    Assert::AreEqual<std::uint64_t>(184u, layout.codeOffset);
    Assert::AreEqual<std::uint64_t>(240u, layout.constantsOffset);
    Assert::AreEqual<std::uint64_t>(248u, layout.memoryImageOffset);
    Assert::AreEqual<std::uint64_t>(253u, layout.fileBytes);
  }

  TEST_METHOD(AnEmptyComponentIsJustItsHeader)
  {
    const PCode::ComponentHeader header{};
    PCode::ComponentLayout layout{};
    Assert::IsTrue(PCode::ComputeComponentLayout(header, layout));
    Assert::AreEqual<std::uint64_t>(88u, layout.interfaceOffset);
    Assert::AreEqual<std::uint64_t>(88u, layout.memoryImageOffset);
    Assert::AreEqual<std::uint64_t>(88u, layout.fileBytes);
  }

  TEST_METHOD(ASizeThatWrapsDescribesNoFile)
  {
    constexpr std::uint64_t MAX_U64 = std::numeric_limits<std::uint64_t>::max();
    PCode::ComponentLayout layout{};
    layout.fileBytes = 99;

    PCode::ComponentHeader interfaceTooLarge{};
    interfaceTooLarge.interfaceBytes = MAX_U64 - 87; // 88 + this wraps to zero
    Assert::IsFalse(PCode::ComputeComponentLayout(interfaceTooLarge, layout));

    PCode::ComponentHeader interfacePaddingWraps{};
    interfacePaddingWraps.interfaceBytes = MAX_U64 - 88; // ends at the last byte; rounding up wraps
    Assert::IsFalse(PCode::ComputeComponentLayout(interfacePaddingWraps, layout));

    PCode::ComponentHeader codeTooLarge{};
    codeTooLarge.instructionCount = 0x2000000000000000u; // times 8 wraps
    Assert::IsFalse(PCode::ComputeComponentLayout(codeTooLarge, layout));

    PCode::ComponentHeader constantsTooLarge{};
    constantsTooLarge.constantCount = 0x1FFFFFFFFFFFFFFFu; // times 8 fits, plus the header does not
    Assert::IsFalse(PCode::ComputeComponentLayout(constantsTooLarge, layout));

    PCode::ComponentHeader imageTooLarge{};
    imageTooLarge.memoryImageBytes = MAX_U64 - 87;
    Assert::IsFalse(PCode::ComputeComponentLayout(imageTooLarge, layout));

    Assert::AreEqual<std::uint64_t>(99u, layout.fileBytes);

    // The largest image that still fits is accepted.
    PCode::ComponentHeader imageJustFits{};
    imageJustFits.memoryImageBytes = MAX_U64 - 88;
    Assert::IsTrue(PCode::ComputeComponentLayout(imageJustFits, layout));
    Assert::AreEqual<std::uint64_t>(MAX_U64, layout.fileBytes);
  }

  TEST_METHOD(AFunctionRecordIsSixteenBytes)
  {
    const std::array<std::uint8_t, 16> bytes{0x04, 0x03, 0x02, 0x01, 0x08, 0x07, 0x06, 0x05,
                                             0x00, 0x00, 0x01, 0x00, 0x0A, 0x09, 0x01, 0x00};
    const PCode::FunctionRecord record = PCode::LoadFunctionRecord(bytes.data());
    Assert::AreEqual<std::uint32_t>(0x01020304u, record.firstInstruction);
    Assert::AreEqual<std::uint32_t>(0x05060708u, record.instructionCount);
    Assert::AreEqual<std::uint32_t>(65536u, record.slotCount);
    Assert::IsTrue(record.parameterCount == 0x090A);
    Assert::IsTrue(record.returnsValue == 1);

    std::array<std::uint8_t, 16> stored{};
    PCode::StoreFunctionRecord(stored.data(), record);
    Assert::IsTrue(stored == bytes);
  }
};

} // namespace Neuron::PCodeTests
