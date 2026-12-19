// Tools/NccCore/ParserLiterals.h
//
// The parser's phase 5 and 6: what an integer constant, a character constant and a string literal mean, as the
// preprocessor hands them over, spelled (Design/Compiler.md, "What C means here"). None of them reads anything but its
// text, and each answers with the fault and not with a place, which the caller knows.
#pragma once

#include "Tools/NccCore/CompileFault.h"
#include "Tools/NccCore/TypeTable.h"

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

namespace Neuron::NccCore
{

struct IntegerLiteral
{
  std::uint64_t value = 0;
  TypeKind kind = TypeKind::Int; // the type C23 6.4.4.1 gives it: Int to UnsignedLongLong
};

/// An integer constant: decimal, octal, hexadecimal or binary, with digit separators and the suffixes `u`, `l` and `ll`.
/// BadNumber if it is not one or fits no type it may have, NotSupportedYet for a floating constant or a `wb` suffix.
[[nodiscard]] std::expected<IntegerLiteral, CompileFault> ReadIntegerLiteral(std::string_view _text) noexcept;

/// A plain character constant: its value as a signed `char`, which is an int. BadCharacter for more than one character
/// or a character that is not ASCII, BadEscape for a bad escape, NotSupportedYet for a prefix.
[[nodiscard]] std::expected<std::int32_t, CompileFault> ReadCharacterLiteral(std::string_view _text) noexcept;

/// Appends the bytes of a plain string literal, escapes resolved and without the zero that ends it, to `_bytes`.
[[nodiscard]] std::expected<void, CompileFault> AppendStringLiteral(std::string_view _text, std::string& _bytes) noexcept;

} // namespace Neuron::NccCore
