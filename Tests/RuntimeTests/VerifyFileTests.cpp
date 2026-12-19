// Tests/RuntimeTests/VerifyFileTests.cpp
//
// The verifier's rules about the file, the memory, the interfaces, the exports and the function records: for each
// rule a component, written out as bytes, that breaks it and nothing else, and beside it the nearest one that keeps
// it. The rules about instructions are in VerifyCodeTests.cpp.
#include "pch.h"
#include "Crypto/HashKind.h"
#include "PCode/ComponentFile.h"
#include "PCode/Instruction.h"
#include "PCode/InterfaceDescription.h"
#include "PCode/InterfaceSection.h"
#include "Runtime/Component.h"
#include "Tests/RuntimeTests/ComponentBytes.h"
#include "Tests/RuntimeTests/VerifyHelpers.h"

#include <cstddef>
#include <cstdint>
#include <limits>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeTests
{

namespace
{

using Runtime::VerifyFault;

constexpr std::uint64_t END_0 = PCode::MakeFieldsWord(PCode::Opcode::End, 0, 0, 0);
constexpr std::uint64_t RET_S0 = PCode::MakeFieldsWord(PCode::Opcode::Ret, 0, 0, 0);
constexpr std::uint64_t RETV = PCode::MakeFieldsWord(PCode::Opcode::RetV, 0, 0, 0);

constexpr std::size_t FUNCTION_FIRST_INSTRUCTION = 0;
constexpr std::size_t FUNCTION_INSTRUCTION_COUNT = 4;
constexpr std::size_t FUNCTION_RETURNS_VALUE = 14;
constexpr std::size_t FUNCTION_RECORD = 16;

std::size_t At(std::uint64_t _headerOffset)
{
  return static_cast<std::size_t>(_headerOffset);
}

// One function of one instruction, which ends the instance.
ComponentBytes Smallest()
{
  ComponentBytes parts;
  parts.functions.push_back({1, 0, 0, {END_0}});
  return parts;
}

Bytes HashOf(const Bytes& _description)
{
  const Crypto::Hash256 hash = Crypto::HashOf(Crypto::HashKind::Interface, _description);
  return Bytes(hash.begin(), hash.end());
}

// An interface with no operations: something to be named.
Bytes Child()
{
  return Start(1, 1, 0, 0, "Child");
}

// An interface whose one operation takes a handle of Child.
Bytes Parent()
{
  return Join({Start(1, 1, 1, 1, "Parent"), HashOf(Child()), Operation("Give", 1, 0), Allowed(), OneHandle(1)});
}

// An interface with two operations: A takes and returns nothing, and B takes an array and returns one.
Bytes Service()
{
  return Join({Start(1, 1, 2, 0, "Service"), Operation("A", 0, 0), Allowed(), Operation("B", 1, 1), Allowed(), ArrayOfU8(), ArrayOfU8()});
}

// A component that exports Service, with a function for each operation.
ComponentBytes Exporter()
{
  ComponentBytes parts;
  parts.interfaces.push_back({2, Service()});
  parts.exports = {1, 2};
  parts.functions.push_back({1, 1, 1, {RET_S0}});
  parts.functions.push_back({6, 6, 1, {RET_S0}});
  return parts;
}

} // namespace

TEST_CLASS(VerifyFileTests)
{
public:
  // ── The file ──────────────────────────────────────────────────────────────────────────────────────────────────

  TEST_METHOD(TheSmallestComponentsAreAccepted)
  {
    ExpectAccepted(ComponentBytes{}.Build());
    ExpectAccepted(Smallest().Build());
  }

  TEST_METHOD(AFileShorterThanAHeaderIsRefused)
  {
    ExpectFault(VerifyFault::TooShort, Bytes{});
    Bytes file = ComponentBytes{}.Build();
    file.resize(87);
    ExpectFault(VerifyFault::TooShort, file);
  }

  TEST_METHOD(EveryByteOfTheMarkIsChecked)
  {
    for (std::size_t index = 0; index < 8; ++index)
    {
      Bytes file = Smallest().Build();
      file[index] = static_cast<std::uint8_t>(file[index] ^ 0x20u);
      ExpectFault(VerifyFault::BadMark, file);
    }
  }

  TEST_METHOD(OnlyVersionOneIsRun)
  {
    for (const std::uint32_t version : {0u, 2u, 0x01000000u})
    {
      Bytes file = Smallest().Build();
      Patch32(file, At(PCode::HEADER_VERSION_OFFSET), version);
      ExpectFault(VerifyFault::UnsupportedVersion, file);
    }
  }

  TEST_METHOD(TheHeadersZeroIsZero)
  {
    Bytes file = Smallest().Build();
    Patch32(file, At(PCode::HEADER_ZERO_OFFSET), 1);
    ExpectFault(VerifyFault::HeaderZeroNotZero, file);
  }

  TEST_METHOD(AComponentHasAtMost65535Functions)
  {
    ComponentBytes parts;
    for (std::uint32_t index = 0; index < 65535; ++index)
    {
      parts.functions.push_back({1, 0, 0, {END_0}});
    }
    ExpectAccepted(parts.Build());
    parts.functions.push_back({1, 0, 0, {END_0}});
    ExpectFault(VerifyFault::TooManyFunctions, parts.Build());
  }

  TEST_METHOD(SizesThatDescribeNoFileAreRefused)
  {
    Bytes file = Smallest().Build();
    Patch64(file, At(PCode::HEADER_MEMORY_IMAGE_BYTES_OFFSET), std::numeric_limits<std::uint64_t>::max());
    ExpectFault(VerifyFault::SizesOverflow, file);

    file = Smallest().Build();
    Patch64(file, At(PCode::HEADER_CONSTANT_COUNT_OFFSET), 0x2000000000000000u);
    ExpectFault(VerifyFault::SizesOverflow, file);

    file = Smallest().Build();
    Patch64(file, At(PCode::HEADER_INTERFACE_BYTES_OFFSET), 0xFFFFFFFFFFFFFFF9u);
    ExpectFault(VerifyFault::SizesOverflow, file);
  }

  TEST_METHOD(TheFileEndsWhereItsLastSectionDoes)
  {
    Bytes file = Smallest().Build();
    file.push_back(0);
    ExpectFault(VerifyFault::WrongFileSize, file);

    file = Smallest().Build();
    file.pop_back();
    ExpectFault(VerifyFault::WrongFileSize, file);

    // A header that asks for more than the file holds: nothing is read by a size before this is known.
    file = Smallest().Build();
    Patch64(file, At(PCode::HEADER_CONSTANT_COUNT_OFFSET), 1);
    ExpectFault(VerifyFault::WrongFileSize, file);
    file = Smallest().Build();
    Patch64(file, At(PCode::HEADER_INSTRUCTION_COUNT_OFFSET), 0x1000000000000000u);
    ExpectFault(VerifyFault::WrongFileSize, file);
    file = Smallest().Build();
    Patch32(file, At(PCode::HEADER_FUNCTION_COUNT_OFFSET), 65535);
    ExpectFault(VerifyFault::WrongFileSize, file);
  }

  TEST_METHOD(TheBytesBetweenSectionsAreZero)
  {
    // Three exports are 12 bytes, so 4 bytes fill up to the functions.
    ComponentBytes parts;
    parts.interfaces.push_back({2, Join({Start(1, 1, 3, 0, "Three"), Operation("A", 0, 0), Allowed(), Operation("B", 0, 0), Allowed(),
                                         Operation("C", 0, 0), Allowed()})});
    parts.exports = {1, 1, 1};
    parts.functions.push_back({1, 1, 1, {RET_S0}});
    ComponentOffsets offsets;
    const Bytes good = parts.Build(&offsets);
    ExpectAccepted(good);
    for (std::size_t index = 12; index < 16; ++index)
    {
      Bytes file = good;
      file[offsets.exports + index] = 0x80;
      ExpectFault(VerifyFault::PaddingNotZero, file);
    }
  }

  // ── The memory ────────────────────────────────────────────────────────────────────────────────────────────────

  TEST_METHOD(EveryByteOfTheMemoryHasAnAddress)
  {
    ComponentBytes parts = Smallest();
    parts.memoryBytes = std::numeric_limits<std::uint64_t>::max() - 65536;
    ExpectAccepted(parts.Build());
    parts.memoryBytes = std::numeric_limits<std::uint64_t>::max() - 65535;
    ExpectFault(VerifyFault::MemoryTooLarge, parts.Build());
    parts.memoryBytes = std::numeric_limits<std::uint64_t>::max();
    ExpectFault(VerifyFault::MemoryTooLarge, parts.Build());
  }

  TEST_METHOD(AComponentMayHaveNoMemoryAtAll)
  {
    ComponentBytes parts = Smallest();
    parts.memoryBytes = 0;
    ExpectAccepted(parts.Build());
  }

  TEST_METHOD(TheCallAreaIsPartOfTheMemory)
  {
    ComponentBytes parts = Smallest();
    parts.memoryBytes = 100;
    parts.callAreaBytes = 100;
    ExpectAccepted(parts.Build());
    parts.callAreaBytes = 101;
    ExpectFault(VerifyFault::CallAreaExceedsMemory, parts.Build());
  }

  TEST_METHOD(TheImageFitsBeforeTheCallArea)
  {
    ComponentBytes parts = Smallest();
    parts.memoryBytes = 100;
    parts.callAreaBytes = 60;
    parts.memoryImage = Bytes(40, 0xEE);
    ExpectAccepted(parts.Build());
    parts.memoryImage = Bytes(41, 0xEE);
    ExpectFault(VerifyFault::ImageExceedsMemory, parts.Build());
  }

  TEST_METHOD(TheReadOnlyPartIsInsideTheImage)
  {
    ComponentBytes parts = Smallest();
    parts.memoryImage = Bytes(10, 0xEE);
    parts.readOnlyBytes = 10;
    ExpectAccepted(parts.Build());
    parts.readOnlyBytes = 11;
    ExpectFault(VerifyFault::ReadOnlyExceedsImage, parts.Build());
  }

  TEST_METHOD(TheImageDoesNotEndInAZeroPastItsReadOnlyPart)
  {
    // Memory past the image is zero already, so a zero at the image's end is a second spelling of the same
    // component. The read-only part is kept whole: its size says where writing faults.
    ComponentBytes parts = Smallest();
    parts.memoryImage = {0xEE, 0};
    ExpectFault(VerifyFault::ImageEndsInZero, parts.Build());
    parts.memoryImage = {0};
    ExpectFault(VerifyFault::ImageEndsInZero, parts.Build());
    parts.memoryImage = {0, 0xEE};
    ExpectAccepted(parts.Build());
    parts.memoryImage = {0xEE, 0};
    parts.readOnlyBytes = 2;
    ExpectAccepted(parts.Build());
    parts.memoryImage = {0, 0, 0};
    parts.readOnlyBytes = 3;
    ExpectAccepted(parts.Build());
    parts.readOnlyBytes = 2;
    ExpectFault(VerifyFault::ImageEndsInZero, parts.Build());
  }

  // ── The interfaces ────────────────────────────────────────────────────────────────────────────────────────────

  TEST_METHOD(AnInterfaceSectionThatDoesNotSplitIsRefused)
  {
    ComponentBytes parts = Smallest();
    parts.interfaces.push_back({1, Child()});
    ComponentOffsets offsets;
    Bytes file = parts.Build(&offsets);
    ExpectAccepted(file);
    Patch32(file, offsets.interfaceSection + 4, 1);
    const Runtime::VerifyError error = VerifyBytes(file);
    Assert::AreEqual(static_cast<std::uint32_t>(VerifyFault::InterfaceSectionBad), static_cast<std::uint32_t>(error.fault));
    Assert::AreEqual(static_cast<std::uint32_t>(PCode::InterfaceSectionFault::ZeroNotZero), error.detail);

    // A header that says the section is empty: it has not even its count.
    file = ComponentBytes{}.Build();
    Patch64(file, At(PCode::HEADER_INTERFACE_BYTES_OFFSET), 0);
    file.resize(88);
    ExpectFault(VerifyFault::InterfaceSectionBad, file);
  }

  TEST_METHOD(AComponentListsAtMost65536Interfaces)
  {
    // An entry with no description is 8 bytes. With 65,536 of them the first is read, and is no description; with
    // one more, the count alone is the refusal.
    ComponentBytes parts = Smallest();
    parts.interfaces.assign(65536, InterfaceBytes{1, Bytes{}});
    Runtime::VerifyError error = VerifyBytes(parts.Build());
    Assert::AreEqual(static_cast<std::uint32_t>(VerifyFault::InterfaceDescriptionBad), static_cast<std::uint32_t>(error.fault));
    Assert::AreEqual<std::uint32_t>(0, error.interfaceIndex);
    parts.interfaces.push_back({1, Bytes{}});
    ExpectFault(VerifyFault::TooManyInterfaces, parts.Build());
  }

  TEST_METHOD(ADescriptionTheEncodingDoesNotAllowIsRefused)
  {
    ComponentBytes parts = Smallest();
    parts.interfaces.push_back({1, Child()});
    Bytes wrongVersion = Child();
    wrongVersion[0] = 2;
    parts.interfaces.push_back({1, wrongVersion});
    const Runtime::VerifyError error = VerifyBytes(parts.Build());
    Assert::AreEqual(static_cast<std::uint32_t>(VerifyFault::InterfaceDescriptionBad), static_cast<std::uint32_t>(error.fault));
    Assert::AreEqual<std::uint32_t>(1, error.interfaceIndex);
    Assert::AreEqual(static_cast<std::uint32_t>(PCode::DescriptionFault::UnsupportedVersion), error.detail);
  }

  TEST_METHOD(AnInterfaceWithTwoOperationsOfOneNameIsRefused)
  {
    // A name is how an app's C says which operation it means, so within an interface it says one.
    ComponentBytes parts = Smallest();
    parts.interfaces.push_back({1, Join({Start(1, 1, 2, 0, "Service"), Operation("A", 0, 0), Allowed(), Operation("B", 0, 0), Allowed()})});
    ExpectAccepted(parts.Build());
    parts.interfaces.push_back({1, Join({Start(1, 1, 2, 0, "Service"), Operation("A", 0, 0), Allowed(), Operation("A", 0, 0), Allowed()})});
    const Runtime::VerifyError error = VerifyBytes(parts.Build());
    Assert::AreEqual(static_cast<std::uint32_t>(VerifyFault::InterfaceDescriptionBad), static_cast<std::uint32_t>(error.fault));
    Assert::AreEqual<std::uint32_t>(1, error.interfaceIndex);
    Assert::AreEqual(static_cast<std::uint32_t>(PCode::DescriptionFault::OperationNameRepeated), error.detail);
  }

  TEST_METHOD(ImportsAreHandedHandlesInTheirOrder)
  {
    ComponentBytes parts = Smallest();
    parts.interfaces.push_back({1, Child()});
    parts.interfaces.push_back({2, Start(1, 1, 0, 0, "Nothing")});
    parts.interfaces.push_back({1, Child()});
    const auto verified = Runtime::Component::Verify(parts.Build());
    Assert::IsTrue(verified.has_value());
    Assert::AreEqual<std::uint32_t>(1, verified->Interfaces()[0].handleNumber);
    Assert::AreEqual<std::uint32_t>(0, verified->Interfaces()[1].handleNumber);
    Assert::AreEqual<std::uint32_t>(2, verified->Interfaces()[2].handleNumber);
  }

  TEST_METHOD(ANamedInterfaceIsFoundInTheList)
  {
    ComponentBytes parts = Smallest();
    parts.interfaces.push_back({1, Parent()});
    parts.interfaces.push_back({3, Child()});
    auto verified = Runtime::Component::Verify(parts.Build());
    Assert::IsTrue(verified.has_value());
    Assert::AreEqual<std::size_t>(1, verified->Interfaces()[0].namedInterfaces.size());
    Assert::AreEqual<std::uint32_t>(1, verified->Interfaces()[0].namedInterfaces[0]);

    // The order of the list does not matter, and an interface the component imports can be the one named.
    parts.interfaces.clear();
    parts.interfaces.push_back({1, Child()});
    parts.interfaces.push_back({2, Start(1, 1, 0, 0, "Nothing")});
    parts.interfaces.push_back({1, Parent()});
    verified = Runtime::Component::Verify(parts.Build());
    Assert::IsTrue(verified.has_value());
    Assert::AreEqual<std::uint32_t>(0, verified->Interfaces()[2].namedInterfaces[0]);
  }

  TEST_METHOD(AnInterfaceNamedButNotListedIsRefused)
  {
    ComponentBytes parts = Smallest();
    parts.interfaces.push_back({1, Start(1, 1, 0, 0, "Other")});
    parts.interfaces.push_back({1, Parent()});
    const Runtime::VerifyError error = VerifyBytes(parts.Build());
    Assert::AreEqual(static_cast<std::uint32_t>(VerifyFault::NamedInterfaceMissing), static_cast<std::uint32_t>(error.fault));
    Assert::AreEqual<std::uint32_t>(1, error.interfaceIndex);
  }

  TEST_METHOD(AnInterfaceNamesAnotherOnce)
  {
    const Bytes twice =
      Join({Start(1, 1, 1, 2, "Parent"), HashOf(Child()), HashOf(Child()), Operation("Give", 2, 0), Allowed(), OneHandle(1), OneHandle(2)});
    ComponentBytes parts = Smallest();
    parts.interfaces.push_back({3, Child()});
    parts.interfaces.push_back({1, twice});
    const Runtime::VerifyError error = VerifyBytes(parts.Build());
    Assert::AreEqual(static_cast<std::uint32_t>(VerifyFault::NamedHashRepeated), static_cast<std::uint32_t>(error.fault));
    Assert::AreEqual<std::uint32_t>(1, error.interfaceIndex);
  }

  TEST_METHOD(AnEntryThatIsOnlyNamedIsNamedBySomething)
  {
    ComponentBytes parts = Smallest();
    parts.interfaces.push_back({1, Start(1, 1, 0, 0, "Other")});
    parts.interfaces.push_back({3, Child()});
    const Runtime::VerifyError error = VerifyBytes(parts.Build());
    Assert::AreEqual(static_cast<std::uint32_t>(VerifyFault::NamedInterfaceUnnamed), static_cast<std::uint32_t>(error.fault));
    Assert::AreEqual<std::uint32_t>(1, error.interfaceIndex);
  }

  TEST_METHOD(AnEntryThatIsOnlyNamedIsNoOtherEntrysInterface)
  {
    ComponentBytes parts = Smallest();
    parts.interfaces.push_back({1, Parent()});
    parts.interfaces.push_back({1, Child()});
    parts.interfaces.push_back({3, Child()});
    Runtime::VerifyError error = VerifyBytes(parts.Build());
    Assert::AreEqual(static_cast<std::uint32_t>(VerifyFault::NamedInterfaceListedTwice), static_cast<std::uint32_t>(error.fault));
    Assert::AreEqual<std::uint32_t>(2, error.interfaceIndex);

    parts.interfaces.clear();
    parts.interfaces.push_back({3, Child()});
    parts.interfaces.push_back({1, Parent()});
    parts.interfaces.push_back({3, Child()});
    error = VerifyBytes(parts.Build());
    Assert::AreEqual(static_cast<std::uint32_t>(VerifyFault::NamedInterfaceListedTwice), static_cast<std::uint32_t>(error.fault));

    // The same interface imported twice is two imports, and that is allowed.
    parts.interfaces.clear();
    parts.interfaces.push_back({1, Child()});
    parts.interfaces.push_back({1, Child()});
    ExpectAccepted(parts.Build());
  }

  // ── The exports ───────────────────────────────────────────────────────────────────────────────────────────────

  TEST_METHOD(EachExportedOperationHasItsFunction)
  {
    const auto verified = Runtime::Component::Verify(Exporter().Build());
    Assert::IsTrue(verified.has_value());
    Assert::AreEqual<std::uint32_t>(1, verified->Interfaces()[0].operationSlotCounts[0]);
    Assert::AreEqual<std::uint32_t>(6, verified->Interfaces()[0].operationSlotCounts[1]);
    Assert::AreEqual<std::uint32_t>(1, verified->ExportedFunction(0));
    Assert::AreEqual<std::uint32_t>(2, verified->ExportedFunction(1));
    Assert::AreEqual<std::uint32_t>(0, verified->ExportedFunction(2));
  }

  TEST_METHOD(ExportsOfASecondInterfaceFollowTheFirsts)
  {
    ComponentBytes parts = Exporter();
    parts.interfaces.push_back({1, Child()});
    parts.interfaces.push_back({2, Join({Start(1, 1, 1, 0, "Second"), Operation("C", 0, 0), Allowed()})});
    parts.exports = {1, 2, 1};
    const auto verified = Runtime::Component::Verify(parts.Build());
    Assert::IsTrue(verified.has_value());
    Assert::AreEqual<std::uint32_t>(0, verified->Interfaces()[0].firstExport);
    Assert::AreEqual<std::uint32_t>(2, verified->Interfaces()[2].firstExport);
  }

  TEST_METHOD(ThereIsOneExportForEachExportedOperation)
  {
    ComponentBytes parts = Exporter();
    parts.exports = {1};
    ExpectFault(VerifyFault::WrongExportCount, parts.Build());
    parts.exports = {1, 2, 1};
    ExpectFault(VerifyFault::WrongExportCount, parts.Build());

    // An interface that is imported exports nothing.
    parts = Exporter();
    parts.interfaces[0].role = 1;
    ExpectFault(VerifyFault::WrongExportCount, parts.Build());
  }

  TEST_METHOD(AnExportNamesAFunction)
  {
    ComponentBytes parts = Exporter();
    parts.exports = {1, 0};
    Runtime::VerifyError error = VerifyBytes(parts.Build());
    Assert::AreEqual(static_cast<std::uint32_t>(VerifyFault::ExportNoSuchFunction), static_cast<std::uint32_t>(error.fault));
    Assert::AreEqual<std::uint32_t>(1, error.exportIndex);
    Assert::AreEqual<std::uint32_t>(0, error.interfaceIndex);

    parts.exports = {3, 2};
    error = VerifyBytes(parts.Build());
    Assert::AreEqual(static_cast<std::uint32_t>(VerifyFault::ExportNoSuchFunction), static_cast<std::uint32_t>(error.fault));
    Assert::AreEqual<std::uint32_t>(0, error.exportIndex);
  }

  TEST_METHOD(AnExportedFunctionTakesTheSlotsItsOperationPasses)
  {
    ComponentBytes parts = Exporter();
    parts.exports = {2, 2};
    Runtime::VerifyError error = VerifyBytes(parts.Build());
    Assert::AreEqual(static_cast<std::uint32_t>(VerifyFault::ExportWrongSignature), static_cast<std::uint32_t>(error.fault));
    Assert::AreEqual<std::uint32_t>(0, error.exportIndex);
    Assert::AreEqual<std::uint32_t>(2, error.functionNumber);

    parts.exports = {1, 1};
    error = VerifyBytes(parts.Build());
    Assert::AreEqual(static_cast<std::uint32_t>(VerifyFault::ExportWrongSignature), static_cast<std::uint32_t>(error.fault));
    Assert::AreEqual<std::uint32_t>(1, error.exportIndex);

    for (const std::uint32_t parameterCount : {5u, 7u})
    {
      parts = Exporter();
      parts.functions[1].slotCount = 8;
      parts.functions[1].parameterCount = parameterCount;
      ExpectFault(VerifyFault::ExportWrongSignature, parts.Build());
    }
  }

  TEST_METHOD(AnExportedFunctionReturnsAValue)
  {
    ComponentBytes parts = Exporter();
    parts.functions[0].returnsValue = 0;
    parts.functions[0].code = {RETV};
    ExpectFault(VerifyFault::ExportWrongSignature, parts.Build());
  }

  // ── The functions ─────────────────────────────────────────────────────────────────────────────────────────────

  TEST_METHOD(AFunctionBeginsWhereTheOneBeforeItEnds)
  {
    ComponentBytes parts;
    parts.functions.push_back({1, 0, 0, {END_0, END_0}});
    parts.functions.push_back({1, 0, 0, {END_0}});
    ComponentOffsets offsets;
    const Bytes good = parts.Build(&offsets);
    ExpectAccepted(good);

    for (const std::uint32_t first : {0u, 1u, 3u})
    {
      Bytes file = good;
      Patch32(file, offsets.functions + FUNCTION_RECORD + FUNCTION_FIRST_INSTRUCTION, first);
      ExpectFaultAt(VerifyFault::FunctionNotInOrder, 2, 0, file);
    }
    Bytes file = good;
    Patch32(file, offsets.functions + FUNCTION_FIRST_INSTRUCTION, 1);
    ExpectFaultAt(VerifyFault::FunctionNotInOrder, 1, 0, file);
  }

  TEST_METHOD(AFunctionHasAnInstruction)
  {
    ComponentBytes parts;
    parts.functions.push_back({1, 0, 0, {END_0}});
    parts.functions.push_back({1, 0, 0, {}});
    parts.functions.push_back({1, 0, 0, {END_0}});
    ExpectFaultAt(VerifyFault::FunctionEmpty, 2, 0, parts.Build());
  }

  TEST_METHOD(TheFunctionsAreTheWholeCodeSection)
  {
    ComponentBytes parts;
    parts.functions.push_back({1, 0, 0, {END_0, END_0}});
    ComponentOffsets offsets;
    const Bytes good = parts.Build(&offsets);
    for (const std::uint32_t count : {1u, 3u, 0xFFFFFFFFu})
    {
      Bytes file = good;
      Patch32(file, offsets.functions + FUNCTION_INSTRUCTION_COUNT, count);
      ExpectFault(VerifyFault::CodeNotCovered, file);
    }
    // No functions, and yet code.
    Bytes file = ComponentBytes{}.Build();
    Patch64(file, At(PCode::HEADER_INSTRUCTION_COUNT_OFFSET), 1);
    file.resize(file.size() + 8);
    ExpectFault(VerifyFault::CodeNotCovered, file);
  }

  TEST_METHOD(AFrameHasFrom1To65536Slots)
  {
    ComponentBytes parts = Smallest();
    parts.functions[0].slotCount = 65536;
    ExpectAccepted(parts.Build());
    parts.functions[0].slotCount = 65537;
    ExpectFaultAt(VerifyFault::BadSlotCount, 1, 0, parts.Build());
    parts.functions[0].slotCount = 0;
    ExpectFaultAt(VerifyFault::BadSlotCount, 1, 0, parts.Build());
  }

  TEST_METHOD(ParametersAreSlotsOfTheFrame)
  {
    ComponentBytes parts = Smallest();
    parts.functions[0].slotCount = 3;
    parts.functions[0].parameterCount = 3;
    ExpectAccepted(parts.Build());
    parts.functions[0].parameterCount = 4;
    ExpectFaultAt(VerifyFault::ParametersExceedSlots, 1, 0, parts.Build());
  }

  TEST_METHOD(AFunctionReturnsAValueOrDoesNot)
  {
    ComponentBytes parts = Smallest();
    ComponentOffsets offsets;
    Bytes file = parts.Build(&offsets);
    Patch16(file, offsets.functions + FUNCTION_RETURNS_VALUE, 2);
    ExpectFaultAt(VerifyFault::BadReturnsValue, 1, 0, file);
    Patch16(file, offsets.functions + FUNCTION_RETURNS_VALUE, 0x0100);
    ExpectFaultAt(VerifyFault::BadReturnsValue, 1, 0, file);
  }
};

} // namespace Neuron::RuntimeTests
