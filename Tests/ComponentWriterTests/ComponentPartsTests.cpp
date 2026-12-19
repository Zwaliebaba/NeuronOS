// Tests/ComponentWriterTests/ComponentPartsTests.cpp
//
// The component file as the writer writes it (Design/Components.md, "The component file"): the smallest one byte for
// byte, one with every section against where the header says each lies, and what the writer refuses.
#include "pch.h"
#include "Tools/ComponentWriter/ComponentParts.h"
#include "Tools/ComponentWriter/WriteFault.h"
#include "CoreLibrary/LittleEndian.h"
#include "PCode/ComponentFile.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ComponentWriterTests
{

namespace
{

using ComponentWriter::ComponentParts;
using ComponentWriter::FunctionParts;
using ComponentWriter::InterfaceEntry;
using ComponentWriter::WriteComponent;
using ComponentWriter::WriteFault;

using Bytes = std::vector<std::uint8_t>;

constexpr std::size_t NO_CEILING = 1u << 20u;

void ExpectFault(WriteFault _fault, const ComponentParts& _parts, std::size_t _fileBytesMax = NO_CEILING)
{
  const auto file = WriteComponent(_parts, _fileBytesMax);
  Assert::IsFalse(file.has_value(), L"the parts must be refused");
  Assert::AreEqual(static_cast<std::uint32_t>(_fault), static_cast<std::uint32_t>(file.error().fault));
}

[[nodiscard]] Bytes Part(const Bytes& _file, std::uint64_t _offset, std::uint64_t _byteCount)
{
  const auto first = _file.begin() + static_cast<std::ptrdiff_t>(_offset);
  return Bytes(first, first + static_cast<std::ptrdiff_t>(_byteCount));
}

} // namespace

TEST_CLASS(ComponentPartsTests)
{
public:
  TEST_METHOD(AComponentOfNothingIsAHeaderAndAnEmptyInterfaceSection)
  {
    const auto file = WriteComponent(ComponentParts{}, NO_CEILING);
    Assert::IsTrue(file.has_value());
    const Bytes expected = {
      'N', 'C', 'P', 'C', 'O', 'D', 'E', 0, // the mark
      1,   0,   0,   0,   0,   0,   0,   0, // the version, and a zero
      0,   0,   0,   0,   0,   0,   0,   0, // memory
      0,   0,   0,   0,   0,   0,   0,   0, // of which read-only
      0,   0,   0,   0,   0,   0,   0,   0, // call area
      0,   0,   0,   0,   0,   0,   0,   0, // frame slots
      8,   0,   0,   0,   0,   0,   0,   0, // the interface section's bytes
      0,   0,   0,   0,   0,   0,   0,   0, // exports, and functions
      0,   0,   0,   0,   0,   0,   0,   0, // instructions
      0,   0,   0,   0,   0,   0,   0,   0, // constants
      0,   0,   0,   0,   0,   0,   0,   0, // the memory image's bytes
      0,   0,   0,   0,   0,   0,   0,   0, // the interface section: no interfaces, and a zero
    };
    Assert::IsTrue(expected == *file);
  }

  TEST_METHOD(EverySectionLiesWhereTheHeaderSaysAndHoldsWhatWasGiven)
  {
    const Bytes description = {1, 2, 3, 4, 5};
    const std::array<InterfaceEntry, 2> interfaces{InterfaceEntry{.role = 1, .description = description},
                                                   InterfaceEntry{.role = 2, .description = {}}};
    const std::array<std::uint32_t, 3> exports{2, 1, 2};
    const std::array<std::uint64_t, 2> firstCode{0x1111111111111111u, 0x2222222222222222u};
    const std::array<std::uint64_t, 1> secondCode{0x3333333333333333u};
    const std::array<FunctionParts, 3> functions{FunctionParts{.slotCount = 3, .parameterCount = 1, .returnsValue = 1, .code = firstCode},
                                                 FunctionParts{.slotCount = 65536, .parameterCount = 65535, .returnsValue = 0, .code = {}},
                                                 FunctionParts{.slotCount = 1, .parameterCount = 0, .returnsValue = 0, .code = secondCode}};
    const std::array<std::uint64_t, 2> constants{7, 0xFFFFFFFFFFFFFFFEu};
    const Bytes image = {9, 8, 7};
    const ComponentParts parts{.version = 1,
                               .memoryBytes = 4096,
                               .readOnlyBytes = 16,
                               .callAreaBytes = 256,
                               .frameSlotCount = 64,
                               .interfaces = interfaces,
                               .exports = exports,
                               .functions = functions,
                               .constants = constants,
                               .memoryImage = image};
    const auto written = WriteComponent(parts, NO_CEILING);
    Assert::IsTrue(written.has_value());
    const Bytes& file = *written;

    Assert::IsTrue(PCode::HasComponentMark(file));
    PCode::ComponentHeader header{};
    Assert::IsTrue(PCode::ReadComponentHeader(file, header));
    Assert::AreEqual(std::uint32_t{1}, header.version);
    Assert::AreEqual(std::uint32_t{0}, header.zero);
    Assert::AreEqual(std::uint64_t{4096}, header.memoryBytes);
    Assert::AreEqual(std::uint64_t{16}, header.readOnlyBytes);
    Assert::AreEqual(std::uint64_t{256}, header.callAreaBytes);
    Assert::AreEqual(std::uint64_t{64}, header.frameSlotCount);
    // A count and a zero; a role, a length and 5 bytes made up to 8; a role and a length.
    Assert::AreEqual(std::uint64_t{8 + 16 + 8}, header.interfaceBytes);
    Assert::AreEqual(std::uint32_t{3}, header.exportCount);
    Assert::AreEqual(std::uint32_t{3}, header.functionCount);
    Assert::AreEqual(std::uint64_t{3}, header.instructionCount);
    Assert::AreEqual(std::uint64_t{2}, header.constantCount);
    Assert::AreEqual(std::uint64_t{3}, header.memoryImageBytes);

    PCode::ComponentLayout layout{};
    Assert::IsTrue(PCode::ComputeComponentLayout(header, layout));
    Assert::AreEqual(layout.fileBytes, std::uint64_t{file.size()}, L"the file ends where its last section does");

    Assert::IsTrue(Part(file, layout.interfaceOffset, header.interfaceBytes) ==
                   Bytes{2, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 5, 0, 0, 0, 1, 2, 3, 4, 5, 0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0});
    // Three exports are 12 bytes, and the section is made up to 16 with zeros.
    Assert::IsTrue(Part(file, layout.exportsOffset, 16) == Bytes{2, 0, 0, 0, 1, 0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0});
    Assert::AreEqual(layout.exportsOffset + 16, layout.functionsOffset);

    // Every function begins where the one before it ends, one of no instructions included.
    const auto record = [&file, &layout](std::uint64_t _index)
    { return PCode::LoadFunctionRecord(file.data() + layout.functionsOffset + (_index * PCode::FUNCTION_RECORD_BYTES)); };
    Assert::AreEqual(std::uint32_t{0}, record(0).firstInstruction);
    Assert::AreEqual(std::uint32_t{2}, record(0).instructionCount);
    Assert::AreEqual(std::uint32_t{3}, record(0).slotCount);
    Assert::AreEqual(std::uint32_t{1}, std::uint32_t{record(0).parameterCount});
    Assert::AreEqual(std::uint32_t{1}, std::uint32_t{record(0).returnsValue});
    Assert::AreEqual(std::uint32_t{2}, record(1).firstInstruction);
    Assert::AreEqual(std::uint32_t{0}, record(1).instructionCount);
    Assert::AreEqual(std::uint32_t{65536}, record(1).slotCount);
    Assert::AreEqual(std::uint32_t{65535}, std::uint32_t{record(1).parameterCount});
    Assert::AreEqual(std::uint32_t{2}, record(2).firstInstruction);
    Assert::AreEqual(std::uint32_t{1}, record(2).instructionCount);
    Assert::AreEqual(std::uint32_t{1}, record(2).slotCount);

    const auto word = [&file](std::uint64_t _offset) { return CoreLibrary::LoadLe64(file.data() + _offset); };
    Assert::AreEqual(std::uint64_t{0x1111111111111111u}, word(layout.codeOffset));
    Assert::AreEqual(std::uint64_t{0x2222222222222222u}, word(layout.codeOffset + 8));
    Assert::AreEqual(std::uint64_t{0x3333333333333333u}, word(layout.codeOffset + 16));
    Assert::AreEqual(std::uint64_t{7}, word(layout.constantsOffset));
    Assert::AreEqual(std::uint64_t{0xFFFFFFFFFFFFFFFEu}, word(layout.constantsOffset + 8));
    Assert::IsTrue(Part(file, layout.memoryImageOffset, 3) == image);
  }

  TEST_METHOD(WhatThePartsSayIsWrittenAsGiven)
  {
    // The verifier is the judge of a component, so the writer writes a version, a role and a size nobody would
    // accept: that is how a file the verifier refuses gets made.
    const std::array<InterfaceEntry, 1> interfaces{InterfaceEntry{.role = 9, .description = {}}};
    const std::array<std::uint32_t, 1> exports{0xFFFFFFFFu};
    const ComponentParts parts{.version = 7,
                               .memoryBytes = 0xFFFFFFFFFFFFFFFFu,
                               .readOnlyBytes = 0xFFFFFFFFFFFFFFFEu,
                               .callAreaBytes = 0xFFFFFFFFFFFFFFFDu,
                               .frameSlotCount = 0xFFFFFFFFFFFFFFFCu,
                               .interfaces = interfaces,
                               .exports = exports,
                               .functions = {},
                               .constants = {},
                               .memoryImage = {}};
    const auto file = WriteComponent(parts, NO_CEILING);
    Assert::IsTrue(file.has_value());
    PCode::ComponentHeader header{};
    Assert::IsTrue(PCode::ReadComponentHeader(*file, header));
    Assert::AreEqual(std::uint32_t{7}, header.version);
    Assert::AreEqual(std::uint64_t{0xFFFFFFFFFFFFFFFFu}, header.memoryBytes);
    Assert::AreEqual(std::uint64_t{0xFFFFFFFFFFFFFFFEu}, header.readOnlyBytes);
    Assert::AreEqual(std::uint64_t{0xFFFFFFFFFFFFFFFDu}, header.callAreaBytes);
    Assert::AreEqual(std::uint64_t{0xFFFFFFFFFFFFFFFCu}, header.frameSlotCount);
    Assert::AreEqual(std::uint32_t{9}, CoreLibrary::LoadLe32(file->data() + PCode::COMPONENT_HEADER_BYTES + 8));
    Assert::AreEqual(std::uint32_t{0xFFFFFFFFu}, CoreLibrary::LoadLe32(file->data() + PCode::COMPONENT_HEADER_BYTES + 16));
  }

  TEST_METHOD(ZerosAtTheImagesEndAreNotWrittenButTheReadOnlyPartKeepsItsOwn)
  {
    // The memory is zero past the image, so a component has one spelling only if the image does not end in zero.
    // The read-only part's size says which bytes can't be written, so its zeros stay.
    const auto imageOf = [](const Bytes& _image, std::uint64_t _readOnlyBytes)
    {
      ComponentParts parts{};
      parts.readOnlyBytes = _readOnlyBytes;
      parts.memoryImage = _image;
      const auto file = WriteComponent(parts, NO_CEILING);
      Assert::IsTrue(file.has_value());
      PCode::ComponentHeader header{};
      Assert::IsTrue(PCode::ReadComponentHeader(*file, header));
      Assert::AreEqual(_readOnlyBytes, header.readOnlyBytes, L"the read-only size is written as given");
      Assert::AreEqual(file->size() - static_cast<std::size_t>(header.memoryImageBytes), std::size_t{PCode::COMPONENT_HEADER_BYTES + 8},
                       L"the image is the file's last part");
      return Part(*file, file->size() - header.memoryImageBytes, header.memoryImageBytes);
    };
    Assert::IsTrue(imageOf({7, 0, 0}, 0) == Bytes{7});
    Assert::IsTrue(imageOf({0, 0, 0}, 0).empty());
    Assert::IsTrue(imageOf({0, 7}, 0) == Bytes{0, 7});
    Assert::IsTrue(imageOf({7, 0, 0, 0}, 2) == Bytes{7, 0});
    Assert::IsTrue(imageOf({0, 0, 0}, 3) == Bytes{0, 0, 0});
    // An image shorter than its read-only part is written as it is, for the verifier to refuse.
    Assert::IsTrue(imageOf({7, 0}, 5) == Bytes{7, 0});
  }

  TEST_METHOD(ACountThatDoesNotFitAFunctionsRecordIsRefused)
  {
    std::array<FunctionParts, 1> functions{FunctionParts{.slotCount = 1, .parameterCount = 65536, .returnsValue = 0, .code = {}}};
    ComponentParts parts{};
    parts.functions = functions;
    ExpectFault(WriteFault::CountOutOfRange, parts);
    functions[0].parameterCount = 65535;
    Assert::IsTrue(WriteComponent(parts, NO_CEILING).has_value());
    functions[0].returnsValue = 65536;
    ExpectFault(WriteFault::CountOutOfRange, parts);
    functions[0].returnsValue = 65535;
    Assert::IsTrue(WriteComponent(parts, NO_CEILING).has_value());
  }

  TEST_METHOD(AFileLargerThanItsCeilingIsRefused)
  {
    const std::array<std::uint64_t, 2> code{1, 2};
    const std::array<FunctionParts, 1> functions{FunctionParts{.slotCount = 1, .parameterCount = 0, .returnsValue = 0, .code = code}};
    const Bytes image = {1};
    ComponentParts parts{};
    parts.functions = functions;
    parts.memoryImage = image;
    const auto file = WriteComponent(parts, NO_CEILING);
    Assert::IsTrue(file.has_value());
    // The header, an empty interface section, one record, two instructions and one byte.
    Assert::AreEqual(std::size_t{88 + 8 + 16 + 16 + 1}, file->size());
    Assert::IsTrue(WriteComponent(parts, file->size()).has_value());
    ExpectFault(WriteFault::TooLarge, parts, file->size() - 1);
    ExpectFault(WriteFault::TooLarge, parts, 0);
  }
};

} // namespace Neuron::ComponentWriterTests
