// Fuzz/ComponentFuzz/ComponentFuzz.cpp
//
// The fuzz target of the component reader (AGENTS.md §3, R27; ADR-022): libFuzzer hands Runtime::Component::Verify
// bytes it has made up, and this checks what the verifier answers. A refusal must name its rule. A component it
// accepts must hold what the interpreter trusts without checking again: every function's instructions inside the code
// section, its slots and parameters within their limits, every export naming a function, and every interface it names
// in the list. Every byte of each section is read, so that AddressSanitizer sees a section that lies outside the copy.
// And the copy the component keeps must verify again, as itself. Anything else stops the process, and libFuzzer keeps
// the input that did it.
#include "pch.h"
#include "Runtime/Component.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>

namespace Neuron::ComponentFuzz
{
namespace
{

/// Stops the process when a promise does not hold: libFuzzer reports it and keeps the input.
void Require(bool _holds) noexcept
{
  if (!_holds)
  {
    std::abort();
  }
}

/// Reads every byte, so that a span that reaches outside its storage is an access AddressSanitizer sees.
[[nodiscard]] std::uint64_t ReadAll(std::span<const std::uint8_t> _bytes) noexcept
{
  std::uint64_t sum = 0;
  for (const std::uint8_t byte : _bytes)
  {
    sum += byte;
  }
  return sum;
}

void CheckFunctions(const Runtime::Component& _component) noexcept
{
  const std::uint64_t instructionCount = _component.Code().size() / PCode::INSTRUCTION_BYTES;
  Require(_component.Code().size() % PCode::INSTRUCTION_BYTES == 0);
  Require(_component.Functions().size() <= PCode::FUNCTION_COUNT_MAX);
  for (const PCode::FunctionRecord& function : _component.Functions())
  {
    Require(function.instructionCount != 0);
    Require(std::uint64_t{function.firstInstruction} + function.instructionCount <= instructionCount);
    Require(function.slotCount != 0 && function.slotCount <= PCode::FUNCTION_SLOT_COUNT_MAX);
    Require(function.parameterCount <= function.slotCount);
  }
}

void CheckInterfaces(const Runtime::Component& _component) noexcept
{
  const std::span<const Runtime::ComponentInterface> interfaces = _component.Interfaces();
  for (const Runtime::ComponentInterface& entry : interfaces)
  {
    for (const std::uint32_t named : entry.namedInterfaces)
    {
      Require(named < interfaces.size());
    }
    Require(entry.operationSlotCounts.size() == entry.description.operations.size());
  }
}

void CheckExports(const Runtime::Component& _component) noexcept
{
  for (std::uint32_t index = 0; index < _component.Header().exportCount; ++index)
  {
    const std::uint32_t function = _component.ExportedFunction(index);
    Require(function != 0 && function <= _component.Functions().size());
  }
}

} // namespace
} // namespace Neuron::ComponentFuzz

// libFuzzer's entry, with the name and the signature it calls (R4). It returns 0, as libFuzzer asks.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* _data, std::size_t _size)
{
  namespace Fuzz = Neuron::ComponentFuzz;
  namespace Runtime = Neuron::Runtime;
  const auto verified = Runtime::Component::Verify(std::span<const std::uint8_t>(_data, _size));
  if (!verified.has_value())
  {
    Fuzz::Require(verified.error().fault != Runtime::VerifyFault::None);
    return 0;
  }
  const Runtime::Component& component = *verified;
  Fuzz::CheckFunctions(component);
  Fuzz::CheckInterfaces(component);
  Fuzz::CheckExports(component);
  // The sections are parts of the file that do not overlap, so together they hold no more bytes than it does.
  const std::uint64_t sum = Fuzz::ReadAll(component.File()) + Fuzz::ReadAll(component.Code()) + Fuzz::ReadAll(component.Constants()) +
                            Fuzz::ReadAll(component.MemoryImage());
  constexpr std::uint64_t BYTE_VALUE_MAX = 255;
  Fuzz::Require(sum <= std::uint64_t{2} * BYTE_VALUE_MAX * component.File().size());
  Fuzz::Require(Runtime::Component::Verify(component.File()).has_value());
  return 0;
}
