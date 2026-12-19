// Tools/NccCore/ProgramLayout.h
//
// Joining, reaching and laying out (Design/Compiler.md, "Joining and reaching" and "The memory"): the translation units
// joined into one program, what can be reached from the exported operations, a number for every function reached, an
// address for every piece of data, the memory image, and the component's list of interfaces.
#pragma once

#include "Tools/NccCore/CompileFault.h"
#include "Tools/NccCore/Compiler.h"
#include "Tools/NccCore/InterfaceShape.h"
#include "Tools/NccCore/Program.h"

#include "PCode/InterfaceEncoding.h"

#include <cstdint>
#include <expected>
#include <vector>

namespace Neuron::NccCore
{

/// One interface of the component's list.
struct ListedInterface
{
  InterfaceShape shape;
  PCode::InterfaceRole role = PCode::InterfaceRole::Imported;
  std::uint32_t handleNumber = 0; // an import's handle: 1, 2, 3 in the order of the imports
};

/// Where an operation declared in C is found: which listed interface, and which of its operations.
struct OperationPlace
{
  std::uint32_t interfaceIndex = NO_NODE;
  std::uint32_t operationIndex = 0;
};

struct ProgramLayout
{
  // For each declaration, by its index: the declaration that defines what it names, or itself if none does.
  std::vector<DeclId> definitions;

  // The functions reached, in the order of their numbers: function n is `functions[n - 1]`. The functions ncc makes
  // for the exported operations follow them, numbered from `functions.size() + 1`, one for each operation in the
  // order of `exports`.
  std::vector<DeclId> functions;
  std::vector<std::uint32_t> functionNumbers; // for each declaration: its function's number, or 0

  std::vector<std::uint64_t> objectAddresses; // for each declaration of an object with static storage: its address
  std::vector<std::uint64_t> stringAddresses; // for each string literal reached: its address, else 0

  std::vector<ListedInterface> interfaces;     // in the order of the component's list: imports, then exports
  std::vector<OperationPlace> operationPlaces; // for each declaration of an imported operation; NO_NODE otherwise
  std::vector<OperationPlace> exports;         // each exported operation, in the order of the exports section

  std::uint64_t readOnlyBytes = 0;
  std::uint64_t stackTop = 0;  // the address the stack starts at and grows down from
  std::uint64_t heapBegin = 0; // the heap is [heapBegin, heapEnd), empty when nothing reaches its bounds
  std::uint64_t heapEnd = 0;
  bool reachesHeap = false; // `__nc_heap_begin` or `__nc_heap_end` is called by code that is reached
  std::uint64_t memoryBytes = 0;
  std::uint64_t callAreaBytes = 0;
  std::uint64_t frameSlotCount = 0; // zero until the functions are generated, when it can be worked out
  bool frameSlotsAreBounded = true; // no function reached calls itself, directly or not, and none is called through a pointer
  std::vector<std::uint8_t> memoryImage;
};

/// Joins the program's translation units, reaches from what it exports, and lays out what was reached.
[[nodiscard]] std::expected<ProgramLayout, CompileError> LayOutProgram(const Program& _program, const CompileOptions& _options) noexcept;

} // namespace Neuron::NccCore
