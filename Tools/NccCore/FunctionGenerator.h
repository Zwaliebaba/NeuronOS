// Tools/NccCore/FunctionGenerator.h
//
// Generating (Design/Compiler.md, "Slots", "Instructions" and "Calls"): one function's tree to its words, straight from
// the tree with no second form between. Every word is noted with the place in the source it was written for.
#pragma once

#include "Tools/NccCore/CompileFault.h"
#include "Tools/NccCore/Program.h"
#include "Tools/NccCore/ProgramLayout.h"

#include "Tools/ComponentWriter/ConstantPool.h"

#include <cstdint>
#include <expected>
#include <vector>

namespace Neuron::NccCore
{

/// The most slots a function may have (Design/Compiler.md, "Slots"): a field of P-code names 65,536.
inline constexpr std::uint32_t FUNCTION_SLOTS_MAX = 65536;

struct GeneratedFunction
{
  std::vector<std::uint64_t> code;
  std::vector<Place> places; // one for each word of `code`
  std::uint32_t slotCount = 1;
  std::uint32_t parameterCount = 0;
  bool returnsValue = false;
  std::vector<std::uint32_t> callees; // the numbers of the functions it calls by name, for the frame slots
};

/// Generates the function `_decl`, which the layout reached.
[[nodiscard]] std::expected<GeneratedFunction, CompileError>
GenerateFunction(const Program& _program, const ProgramLayout& _layout, ComponentWriter::ConstantPool& _constants, DeclId _decl) noexcept;

/// Generates the function ncc makes for an exported operation (Design/Compiler.md, "Interfaces"): it puts the top of
/// the stack in a slot, calls the C function with its parameters in their C order, and returns the NcResult it wrote.
[[nodiscard]] std::expected<GeneratedFunction, CompileError> GenerateExport(const Program& _program, const ProgramLayout& _layout,
                                                                            ComponentWriter::ConstantPool& _constants,
                                                                            OperationPlace _operation) noexcept;

} // namespace Neuron::NccCore
