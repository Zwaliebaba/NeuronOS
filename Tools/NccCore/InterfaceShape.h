// Tools/NccCore/InterfaceShape.h
//
// What ncc makes of an interface declared in C (Design/Compiler.md, "Interfaces"; Design/Components.md, "Writing an
// interface"): the parts ComponentWriter encodes, and for each operation which C parameter goes in which slot of a
// `calli`, and of a call that enters an exported function.
#pragma once

#include "Tools/NccCore/CompileFault.h"
#include "Tools/NccCore/Program.h"

#include "Tools/ComponentWriter/InterfaceParts.h"

#include <cstdint>
#include <expected>
#include <span>
#include <string_view>
#include <vector>

namespace Neuron::NccCore
{

struct OperationShape
{
  DeclId decl = NO_NODE; // the declaration the shape was taken from
  ComponentWriter::OperationParts parts;
  // For each slot that `calli` reads after `a`, in order: the C parameter, by its place from 0, that goes there. The
  // handle is parameter 0; on a splittable interface the time to wait is parameter 1.
  std::vector<std::uint32_t> slotParameters;
  std::uint32_t parameterCount = 0; // of the C function
};

struct InterfaceShape
{
  std::string_view name;
  TypeId record = NO_TYPE;
  bool isSplittable = false;
  ComponentWriter::InterfaceParts parts; // with the operations' parts, in order
  std::vector<OperationShape> operations;
};

/// Describes the interface whose struct type is `_record`, with its operations declared by `_operations` in order.
[[nodiscard]] std::expected<InterfaceShape, CompileError> DescribeInterface(const Program& _program, TypeId _record,
                                                                            std::span<const DeclId> _operations) noexcept;

} // namespace Neuron::NccCore
