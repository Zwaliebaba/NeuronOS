// Tests/AssemblerTests/AssembleInterfaceTests.cpp
//
// What the assembler writes for an interface: its description, the hashes of the interfaces it names, its exports,
// and a call of one of its operations (Design/Components.md, "The text form", "The interface's encoding").
#include "pch.h"
#include "Tools/Assembler/Assembler.h"
#include "Crypto/HashKind.h"
#include "PCode/Instruction.h"
#include "PCode/InterfaceDescription.h"
#include "PCode/InterfaceEncoding.h"
#include "PCode/Opcode.h"
#include "Tests/AssemblerTests/AssembleHelpers.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::AssemblerTests
{

namespace
{

bool IsHashOf(std::span<const std::uint8_t> _hash, std::span<const std::uint8_t> _description)
{
  const Crypto::Hash256 expected = Crypto::HashOf(Crypto::HashKind::Interface, _description);
  return std::ranges::equal(_hash, expected);
}

std::span<const std::uint8_t> NamedHash(const PCode::InterfaceDescription& _description, std::size_t _index)
{
  return _description.namedInterfaceHashes.subspan(_index * PCode::INTERFACE_HASH_BYTES, PCode::INTERFACE_HASH_BYTES);
}

} // namespace

TEST_CLASS(AssembleInterfaceTests)
{
public:
  TEST_METHOD(ADescriptionIsTheDesignsBytes)
  {
    // Written out from the design's tables of the encoding, and from nothing in this tree.
    const Bytes file = AssembleText(".version 1\n"
                                    ".interface T fused import\n"
                                    "  .operation F write\n"
                                    "    .param value u32\n"
                                    "    .result array 4 { u16*2 @0 }\n"
                                    ".end\n");
    const Bytes expected{
      1, 0,   0, 0, // encoding version 1
      1,            // a fused link
      1,            // 1 state
      1, 0,         // 1 operation
      0,            // names no other interface
      1, 'T',       // its name
      1, 'F',       // the operation's name
      2,            // a write
      1,            // 1 parameter
      1,            // 1 result
      1, 0,   0,    // in state 0: allowed, and the handle stays in state 0
      1,            // the parameter: one number
      0, 0,   0, 0, //   no element size
      1, 0,         //   1 run
      3, 0,         //   u32, not a handle
      0, 0,         //   of no interface
      1, 0,   0, 0, //   one of them
      0, 0,   0, 0, //   at place 0
      3,            // the result: a counted array
      4, 0,   0, 0, //   whose element is 4 bytes
      1, 0,         //   1 run
      2, 0,         //   u16, not a handle
      0, 0,         //   of no interface
      2, 0,   0, 0, //   two of them
      0, 0,   0, 0, //   at place 0
    };
    const std::vector<PCode::InterfaceSectionEntry> entries = InterfacesOf(file);
    Assert::AreEqual(std::size_t{1}, entries.size());
    Assert::IsTrue(entries[0].role == PCode::InterfaceRole::Imported);
    Assert::IsTrue(std::ranges::equal(entries[0].description, expected));
  }

  TEST_METHOD(TheRolesAndTheKindsOfLink)
  {
    const Bytes file = AssembleText(".version 1\n"
                                    ".interface A fused import\n.end\n"
                                    ".interface B splittable export\n.end\n"
                                    ".interface C fused named\n.end\n");
    const std::vector<PCode::InterfaceSectionEntry> entries = InterfacesOf(file);
    Assert::AreEqual(std::size_t{3}, entries.size());
    Assert::IsTrue(entries[0].role == PCode::InterfaceRole::Imported);
    Assert::IsTrue(entries[1].role == PCode::InterfaceRole::Exported);
    Assert::IsTrue(entries[2].role == PCode::InterfaceRole::Named);
    Assert::IsTrue(DescriptionOf(entries[0]).linkKind == PCode::LinkKind::Fused);
    Assert::IsTrue(DescriptionOf(entries[1]).linkKind == PCode::LinkKind::Splittable);
    Assert::IsTrue(TextOf(DescriptionOf(entries[2]).name) == "C");
  }

  TEST_METHOD(OperationsAreReadsOrWritesInTheOrderWritten)
  {
    const Bytes file = AssembleText(".version 1\n"
                                    ".interface Journal fused import\n"
                                    "  .operation Count read\n"
                                    "  .operation Append write\n"
                                    ".end\n");
    const PCode::InterfaceDescription description = DescriptionOf(InterfacesOf(file)[0]);
    Assert::AreEqual(std::size_t{2}, description.operations.size());
    Assert::IsTrue(TextOf(description.operations[0].name) == "Count");
    Assert::IsTrue(description.operations[0].kind == PCode::OperationKind::Read);
    Assert::IsTrue(TextOf(description.operations[1].name) == "Append");
    Assert::IsTrue(description.operations[1].kind == PCode::OperationKind::Write);
  }

  TEST_METHOD(AProtocolLeftOutAllowsTheCallEverywhereAndChangesNothing)
  {
    const Bytes file = AssembleText(".version 1\n"
                                    ".interface Journal fused import\n"
                                    "  .states 3\n"
                                    "  .operation Count read\n"
                                    ".end\n");
    const PCode::InterfaceDescription description = DescriptionOf(InterfacesOf(file)[0]);
    Assert::AreEqual(std::uint32_t{3}, std::uint32_t{description.stateCount});
    const std::span<const PCode::ProtocolStep> protocol = description.ProtocolOf(description.operations[0]);
    Assert::AreEqual(std::size_t{3}, protocol.size());
    for (std::size_t state = 0; state < protocol.size(); ++state)
    {
      Assert::IsTrue(protocol[state].allowed);
      Assert::AreEqual(std::uint32_t{static_cast<std::uint32_t>(state)}, std::uint32_t{protocol[state].stateWhenDone});
      Assert::AreEqual(std::uint32_t{static_cast<std::uint32_t>(state)}, std::uint32_t{protocol[state].stateWhenNone});
    }
  }

  TEST_METHOD(AProtocolLineAllowsTheCallInOneState)
  {
    const Bytes file = AssembleText(".version 1\n"
                                    ".interface Journal fused import\n"
                                    "  .states 3\n"
                                    "  .operation Close write\n"
                                    "    .protocol 2 closed 2\n"
                                    "    .protocol 0 1 0\n"
                                    "  .operation Never read\n"
                                    "    .protocol never\n"
                                    ".end\n");
    const PCode::InterfaceDescription description = DescriptionOf(InterfacesOf(file)[0]);
    const std::span<const PCode::ProtocolStep> close = description.ProtocolOf(description.operations[0]);
    Assert::IsTrue(close[0].allowed);
    Assert::AreEqual(std::uint32_t{1}, std::uint32_t{close[0].stateWhenDone});
    Assert::AreEqual(std::uint32_t{0}, std::uint32_t{close[0].stateWhenNone});
    Assert::IsFalse(close[1].allowed);
    Assert::AreEqual(std::uint32_t{0}, std::uint32_t{close[1].stateWhenDone});
    Assert::AreEqual(std::uint32_t{0}, std::uint32_t{close[1].stateWhenNone});
    Assert::IsTrue(close[2].allowed);
    Assert::AreEqual(std::uint32_t{255}, std::uint32_t{close[2].stateWhenDone});
    Assert::AreEqual(std::uint32_t{2}, std::uint32_t{close[2].stateWhenNone});
    for (const PCode::ProtocolStep& step : description.ProtocolOf(description.operations[1]))
    {
      Assert::IsFalse(step.allowed);
    }
  }

  TEST_METHOD(EveryKindOfNumber)
  {
    const Bytes file = AssembleText(".version 1\n"
                                    ".interface Kinds fused import\n"
                                    "  .operation All read\n"
                                    "    .param value u8\n    .param value u16\n    .param value u32\n    .param value u64\n"
                                    "    .param value i8\n    .param value i16\n    .param value i32\n    .param value i64\n"
                                    "    .param value bool\n    .param value f32\n    .param value f64\n"
                                    ".end\n");
    const PCode::InterfaceDescription description = DescriptionOf(InterfacesOf(file)[0]);
    const std::span<const PCode::ValueDescription> parameters = description.ParametersOf(description.operations[0]);
    Assert::AreEqual(std::size_t{11}, parameters.size());
    for (std::size_t index = 0; index < parameters.size(); ++index)
    {
      Assert::IsTrue(parameters[index].shape == PCode::ValueShape::One);
      Assert::AreEqual(static_cast<std::uint32_t>(index + 1), static_cast<std::uint32_t>(description.RunsOf(parameters[index])[0].kind));
    }
  }

  TEST_METHOD(ABlockAndAnArrayAreTheirRuns)
  {
    const Bytes file = AssembleText(".version 1\n"
                                    ".interface Shapes fused import\n"
                                    "  .operation Put write\n"
                                    "    .param block 24 { u32*2 @0, f64*1 @8, handle give self*1 @16 }\n"
                                    "    .result array 3 { u8 * 3 @ 0 }\n"
                                    ".end\n");
    const PCode::InterfaceDescription description = DescriptionOf(InterfacesOf(file)[0]);
    const PCode::ValueDescription& block = description.ParametersOf(description.operations[0])[0];
    Assert::IsTrue(block.shape == PCode::ValueShape::Block);
    Assert::AreEqual(std::uint32_t{24}, block.elementBytes);
    const std::span<const PCode::ValueRun> runs = description.RunsOf(block);
    Assert::AreEqual(std::size_t{3}, runs.size());
    Assert::IsTrue(runs[0].kind == PCode::ValueKind::U32);
    Assert::AreEqual(std::uint32_t{2}, runs[0].count);
    Assert::AreEqual(std::uint32_t{0}, runs[0].placeBytes);
    Assert::IsTrue(runs[1].kind == PCode::ValueKind::F64);
    Assert::AreEqual(std::uint32_t{8}, runs[1].placeBytes);
    Assert::IsTrue(runs[2].kind == PCode::ValueKind::Handle);
    Assert::IsTrue(runs[2].handleMode == PCode::HandleMode::Given);
    Assert::AreEqual(std::uint32_t{0}, std::uint32_t{runs[2].handleInterface});
    Assert::AreEqual(std::uint32_t{16}, runs[2].placeBytes);
    const PCode::ValueDescription& array = description.ResultsOf(description.operations[0])[0];
    Assert::IsTrue(array.shape == PCode::ValueShape::CountedArray);
    Assert::AreEqual(std::uint32_t{3}, array.elementBytes);
    Assert::AreEqual(std::uint32_t{3}, description.RunsOf(array)[0].count);
  }

  TEST_METHOD(AHandleOfAnotherInterfaceHoldsThatInterfacesHash)
  {
    // Store names Journal and Reader, in the order its values first name them; Journal names Reader in its turn.
    // Reader is written last, so every hash is of an interface the text has not reached yet.
    const Bytes file = AssembleText(".version 1\n"
                                    ".interface Store fused import\n"
                                    "  .operation Open write\n"
                                    "    .param value handle lend Journal\n"
                                    "    .param value handle give Reader\n"
                                    "    .result value handle give Journal\n"
                                    "    .result value handle lend self\n"
                                    ".end\n"
                                    ".interface Journal fused named\n"
                                    "  .operation Read read\n"
                                    "    .result value handle give Reader\n"
                                    ".end\n"
                                    ".interface Reader splittable named\n"
                                    "  .operation Next read\n"
                                    "    .result value u8\n"
                                    ".end\n");
    const std::vector<PCode::InterfaceSectionEntry> entries = InterfacesOf(file);
    const PCode::InterfaceDescription store = DescriptionOf(entries[0]);
    const PCode::InterfaceDescription journal = DescriptionOf(entries[1]);
    const PCode::InterfaceDescription reader = DescriptionOf(entries[2]);
    Assert::AreEqual(std::uint32_t{2}, std::uint32_t{store.namedInterfaceCount});
    Assert::IsTrue(IsHashOf(NamedHash(store, 0), entries[1].description));
    Assert::IsTrue(IsHashOf(NamedHash(store, 1), entries[2].description));
    Assert::AreEqual(std::uint32_t{1}, std::uint32_t{journal.namedInterfaceCount});
    Assert::IsTrue(IsHashOf(NamedHash(journal, 0), entries[2].description));
    Assert::AreEqual(std::uint32_t{0}, std::uint32_t{reader.namedInterfaceCount});

    const std::span<const PCode::ValueDescription> parameters = store.ParametersOf(store.operations[0]);
    const std::span<const PCode::ValueDescription> results = store.ResultsOf(store.operations[0]);
    Assert::AreEqual(std::uint32_t{1}, std::uint32_t{store.RunsOf(parameters[0])[0].handleInterface});
    Assert::IsTrue(store.RunsOf(parameters[0])[0].handleMode == PCode::HandleMode::Lent);
    Assert::AreEqual(std::uint32_t{2}, std::uint32_t{store.RunsOf(parameters[1])[0].handleInterface});
    Assert::IsTrue(store.RunsOf(parameters[1])[0].handleMode == PCode::HandleMode::Given);
    Assert::AreEqual(std::uint32_t{1}, std::uint32_t{store.RunsOf(results[0])[0].handleInterface});
    Assert::AreEqual(std::uint32_t{0}, std::uint32_t{store.RunsOf(results[1])[0].handleInterface});
  }

  TEST_METHOD(AHandlesInterfaceMayBeSaidByItsPlace)
  {
    // Two interfaces with one name: a place, counted from 0, says which.
    const Bytes file = AssembleText(".version 1\n"
                                    ".interface User fused import\n"
                                    "  .operation Take write\n"
                                    "    .param value handle lend 2\n"
                                    ".end\n"
                                    ".interface Log fused named\n"
                                    "  .operation Write write\n"
                                    ".end\n"
                                    ".interface Log splittable named\n"
                                    "  .operation Write write\n"
                                    ".end\n");
    const std::vector<PCode::InterfaceSectionEntry> entries = InterfacesOf(file);
    const PCode::InterfaceDescription user = DescriptionOf(entries[0]);
    Assert::AreEqual(std::uint32_t{1}, std::uint32_t{user.namedInterfaceCount});
    Assert::IsTrue(IsHashOf(NamedHash(user, 0), entries[2].description));
    Assert::IsFalse(IsHashOf(NamedHash(user, 0), entries[1].description));
  }

  TEST_METHOD(TheExportsAreTheFunctionsInTheOrderOfTheirLines)
  {
    const Bytes file = AssembleText(".version 1\n"
                                    ".interface Adder fused export\n"
                                    "  .operation Add write\n"
                                    "    .export Second\n"
                                    "  .operation Sub write\n"
                                    "    .export First\n"
                                    ".end\n"
                                    ".interface Other fused export\n"
                                    "  .operation Do write\n"
                                    "    .export 7\n" // a number lets a test export a function that is not there
                                    ".end\n"
                                    ".function First returns params 1 slots 1\n ret s0\n.end\n"
                                    ".function Second returns params 1 slots 1\n ret s0\n.end\n");
    Assert::AreEqual(std::uint32_t{3}, HeaderOf(file).exportCount);
    Assert::AreEqual(std::uint32_t{2}, ExportAt(file, 0));
    Assert::AreEqual(std::uint32_t{1}, ExportAt(file, 1));
    Assert::AreEqual(std::uint32_t{7}, ExportAt(file, 2));
  }

  TEST_METHOD(ACallNamesAnInterfacesPlaceAndAnOperationsNumber)
  {
    const Bytes file = AssembleText(".version 1\n"
                                    ".function F params 0 slots 2\n"
                                    "    calli s1, Console.Flush\n" // named before the interface is written
                                    "    calli s1, Journal.Append\n"
                                    "    retryi s1, Console.Write\n"
                                    "    calli s1, 196613\n" // as a number: interface 3, operation 5
                                    "    retv\n"
                                    ".end\n"
                                    ".interface Journal fused import\n"
                                    "  .operation Append write\n"
                                    ".end\n"
                                    ".interface Console fused import\n"
                                    "  .operation Write write\n"
                                    "  .operation Flush write\n"
                                    ".end\n");
    Assert::AreEqual(PCode::MakeConstantWord(PCode::Opcode::CallI, 1, 65537), CodeWord(file, 0));
    Assert::AreEqual(PCode::MakeConstantWord(PCode::Opcode::CallI, 1, 0), CodeWord(file, 1));
    Assert::AreEqual(PCode::MakeConstantWord(PCode::Opcode::RetryI, 1, 65536), CodeWord(file, 2));
    Assert::AreEqual(PCode::MakeConstantWord(PCode::Opcode::CallI, 1, 196613), CodeWord(file, 3));
  }

  TEST_METHOD(TheSameInterfaceWrittenTwiceHasTheSameBytes)
  {
    // An interface may be imported more than once, and each is the same description with the same hash.
    const Bytes file = AssembleText(".version 1\n"
                                    ".interface Log fused import\n  .operation Write write\n    .param value u64\n.end\n"
                                    ".interface Log fused import\n  .operation Write write\n    .param value u64\n.end\n");
    const std::vector<PCode::InterfaceSectionEntry> entries = InterfacesOf(file);
    Assert::IsTrue(std::ranges::equal(entries[0].description, entries[1].description));
  }
};

} // namespace Neuron::AssemblerTests
