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

/// Parses the tokens of the translation unit whose file is `_file` into `_program`, as a new entry of its units, and
/// adds each error it finds to `_errors` and each warning to `_warnings`. It reads on past an error (ADR-028): what is left of the statement, the
/// member or the declaration the error stands in is skipped, and a name that such a declaration failed to declare is
/// remembered, so that a later use of it is not an error of its own. It stops when `_errors` is full. A unit with an
/// error leaves `_program` fit for nothing but more errors.
void Parse(const TokenList& _tokens, std::uint32_t _file, Program& _program, ErrorList& _errors, WarningList& _warnings) noexcept;

enum class ConstantStatus : std::uint8_t
{
  Constant,
  NotConstant,  // the expression is not a constant expression of the kind asked for
  DividesByZero // an integer division or remainder by zero
};

/// Works out an integer constant expression by P-code's rules (Design/Compiler.md, "What C means here"): arithmetic
/// wraps, a shift's count is taken modulo the width, the most negative number divided by -1 wraps, and a narrowing
/// keeps the low bits. A floating constant may be in one only as what a conversion to an integer type converts (C23
/// 6.6). The value is as an Integer node holds it: sign-extended to 64 bits for a signed type, zero-extended for an
/// unsigned one.
[[nodiscard]] ConstantStatus EvaluateInteger(const Program& _program, ExprId _expr, std::uint64_t& _outValue) noexcept;

/// Works out an arithmetic constant expression, of an integer or a floating type, by the same rules: floating
/// arithmetic rounds to nearest with ties to even, as P-code's does, and a result that is not a number has its one bit
/// pattern. The value is as a slot holds it: an integer as EvaluateInteger gives it, a floating number its bits.
[[nodiscard]] ConstantStatus EvaluateArithmetic(const Program& _program, ExprId _expr, std::uint64_t& _outValue) noexcept;

} // namespace Neuron::NccCore
