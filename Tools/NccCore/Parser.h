// Tools/NccCore/Parser.h
//
// The parser (Design/Compiler.md, "The parser"): one translation unit's tokens, read as C23 and checked as they are
// read, into a Program. It is written by hand, one function for each rule of the grammar, and keeps the tables of
// names as it goes, since C can't be parsed without knowing which names are types.
#pragma once

#include "Tools/NccCore/CompileFault.h"
#include "Tools/NccCore/Preprocessor.h"
#include "Tools/NccCore/Program.h"

#include <cstdint>
#include <expected>

namespace Neuron::NccCore
{

/// Parses the tokens of the translation unit whose file is `_file` into `_program`, as a new entry of its units.
/// Stops at the first fault.
[[nodiscard]] std::expected<void, CompileError> Parse(const TokenList& _tokens, std::uint32_t _file, Program& _program) noexcept;

enum class ConstantStatus : std::uint8_t
{
  Constant,
  NotConstant,  // the expression is not an integer constant expression
  DividesByZero // a division or a remainder by zero
};

/// Works out an integer constant expression by P-code's rules (Design/Compiler.md, "What C means here"): arithmetic
/// wraps, a shift's count is taken modulo the width, the most negative number divided by -1 wraps, and a narrowing
/// keeps the low bits. The value is as an Integer node holds it: sign-extended to 64 bits for a signed type,
/// zero-extended for an unsigned one.
[[nodiscard]] ConstantStatus EvaluateInteger(const Program& _program, ExprId _expr, std::uint64_t& _outValue) noexcept;

} // namespace Neuron::NccCore
