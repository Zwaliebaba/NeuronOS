// Tests/RuntimeTests/WrittenComponentTests.cpp
//
// The writer and the runtime are written apart and meet here (ADR-010): a component made from parts, as the compiler
// will make one, is a file the verifier accepts, with the interface the writer encoded under the hash the writer
// gave it, and it runs.
#include "pch.h"
#include "Tools/ComponentWriter/ComponentParts.h"
#include "Tools/ComponentWriter/InterfaceParts.h"
#include "PCode/ComponentFile.h"
#include "PCode/Instruction.h"
#include "PCode/InterfaceEncoding.h"
#include "PCode/Opcode.h"
#include "PCode/Outcome.h"
#include "Runtime/Component.h"
#include "Runtime/Instance.h"
#include "Tests/RuntimeTests/RunHelpers.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeTests
{

namespace
{

using ComponentWriter::InterfaceParts;
using PCode::Opcode;

constexpr std::size_t FILE_BYTES_MAX = 4096;
constexpr std::uint64_t MEMORY_BYTES = 64;

// The interface `Io`, as a front hands it to the writer: one operation, `Put`, that takes a 32-bit number.
[[nodiscard]] InterfaceParts Io()
{
  InterfaceParts io;
  io.name = "Io";
  io.linkKind = static_cast<std::uint8_t>(PCode::LinkKind::Fused);
  ComponentWriter::OperationParts& put = io.operations.emplace_back();
  put.name = "Put";
  put.kind = static_cast<std::uint8_t>(PCode::OperationKind::Write);
  put.protocol = {{.isAllowed = true, .stateWhenDone = 0, .stateWhenNone = 0}};
  put.parameters = {
    ComponentWriter::ValueParts{.shape = static_cast<std::uint8_t>(PCode::ValueShape::One),
                                .elementBytes = 0,
                                .runs = {ComponentWriter::RunParts{.kind = static_cast<std::uint8_t>(PCode::ValueKind::U32), .count = 1}}}};
  return io;
}

} // namespace

TEST_CLASS(WrittenComponentTests)
{
public:
  TEST_METHOD(AComponentWrittenFromPartsIsVerifiedAndRuns)
  {
    const InterfaceParts io = Io();
    const auto encoded = ComponentWriter::EncodeInterfaces(std::span<const InterfaceParts>(&io, 1), FILE_BYTES_MAX);
    Assert::IsTrue(encoded.has_value());

    // Two functions. The first returns 7. The second puts 5 to the interface on its one handle: the outcome goes to
    // s0, the handle is s1 and the number s2.
    const std::array<std::uint64_t, 2> seven{PCode::MakeConstantWord(Opcode::Const32, 0, 7), PCode::MakeFieldsWord(Opcode::Ret, 0, 0, 0)};
    const std::array<std::uint64_t, 4> put{PCode::MakeConstantWord(Opcode::Const32, 1, 1), PCode::MakeConstantWord(Opcode::Const32, 2, 5),
                                           PCode::MakeConstantWord(Opcode::CallI, 0, 0), PCode::MakeFieldsWord(Opcode::Ret, 0, 0, 0)};
    const std::array<ComponentWriter::FunctionParts, 2> functions{
      ComponentWriter::FunctionParts{.slotCount = 1, .parameterCount = 0, .returnsValue = 1, .code = seven},
      ComponentWriter::FunctionParts{.slotCount = 3, .parameterCount = 0, .returnsValue = 1, .code = put}};
    const std::array<ComponentWriter::InterfaceEntry, 1> interfaces{ComponentWriter::InterfaceEntry{
      .role = static_cast<std::uint32_t>(PCode::InterfaceRole::Imported), .description = encoded->front().description}};
    const auto file = ComponentWriter::WriteComponent({.version = PCode::PCODE_VERSION,
                                                       .memoryBytes = MEMORY_BYTES,
                                                       .readOnlyBytes = 0,
                                                       .callAreaBytes = 0,
                                                       .frameSlotCount = 16,
                                                       .interfaces = interfaces,
                                                       .exports = {},
                                                       .functions = functions,
                                                       .constants = {},
                                                       .memoryImage = {}},
                                                      FILE_BYTES_MAX);
    Assert::IsTrue(file.has_value());

    const auto component = Runtime::Component::Verify(*file);
    Assert::IsTrue(component.has_value(), L"the verifier must accept what the writer wrote");
    Assert::AreEqual(std::size_t{1}, component->Interfaces().size());
    Assert::IsTrue(encoded->front().hash == component->Interfaces()[0].hash, L"both sides give the interface one name");
    Assert::AreEqual(std::uint32_t{2}, component->Interfaces()[0].operationSlotCounts[0], L"the handle and the number");

    std::vector<std::uint8_t> memory(MEMORY_BYTES);
    auto instance = StartAlone(*component, memory, 16);
    Assert::IsTrue(instance.has_value());
    Assert::AreEqual(static_cast<std::uint32_t>(Runtime::EnterStatus::Entered), static_cast<std::uint32_t>(instance->Enter(0, 1, {})));
    Runtime::RunResult result = instance->Run(NO_BUDGET);
    Assert::AreEqual(static_cast<std::uint32_t>(Runtime::RunStatus::Returned), static_cast<std::uint32_t>(result.status));
    Assert::AreEqual(std::uint64_t{7}, result.value);

    // The call reaches whoever provides the interface, as the four bytes of its number.
    Assert::AreEqual(static_cast<std::uint32_t>(Runtime::EnterStatus::Entered), static_cast<std::uint32_t>(instance->Enter(0, 2, {})));
    result = instance->Run(NO_BUDGET);
    Assert::AreEqual(static_cast<std::uint32_t>(Runtime::RunStatus::CallsOut), static_cast<std::uint32_t>(result.status));
    const Runtime::OutgoingCall call = instance->PendingCall();
    Assert::AreEqual(std::uint32_t{0}, call.operation);
    Assert::IsTrue(std::vector<std::uint8_t>(call.message.begin(), call.message.end()) == std::vector<std::uint8_t>{5, 0, 0, 0});
    Assert::IsTrue(instance->AnswerPending(PCode::Outcome::Done, 0, {}) == Runtime::AnswerStatus::Delivered);
    result = instance->Run(NO_BUDGET);
    Assert::AreEqual(static_cast<std::uint32_t>(Runtime::RunStatus::Returned), static_cast<std::uint32_t>(result.status));
    Assert::AreEqual(DONE, result.value);
  }
};

} // namespace Neuron::RuntimeTests
