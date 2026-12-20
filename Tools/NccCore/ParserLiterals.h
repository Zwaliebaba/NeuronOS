// Tools/NccCore/ParserLiterals.h
//
// The parser's phase 5 and 6: what an integer constant, a floating constant, a character constant and a string literal
// mean, as the preprocessor hands them over, spelled (Design/Compiler.md, "What C means here"). None of them reads
// anything but its text, and each answers with the fault and not with a place, which the caller knows.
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
  TypeKind kind = TypeKind::Int; // the type C23 6.4.4.1 gives it: Int to UnsignedLongLong, or BitInt or UnsignedBitInt
  std::uint32_t bitWidth = 0;    // BitInt and UnsignedBitInt: the width the suffix `wb` or `uwb` gives it; zero otherwise
};

/// An integer constant: decimal, octal, hexadecimal or binary, with digit separators and the suffixes `u`, `l` and `ll`.
/// and `wb` and `uwb`, which make the least `_BitInt` that holds the value (C23 6.4.4.1). BadNumber if it is not one or
/// fits no type it may have, NotSupportedYet for a floating constant.
[[nodiscard]] std::expected<IntegerLiteral, CompileFault> ReadIntegerLiteral(std::string_view _text) noexcept;

struct FloatingLiteral
{
  std::uint64_t bits = 0;           // binary64 for Double and LongDouble; binary32 in the low half for Float
  TypeKind kind = TypeKind::Double; // the type C23 6.4.4.2 gives it: Float, Double or LongDouble
};

/// Whether a preprocessing number is a floating constant rather than an integer one: it has a point, or an exponent,
/// which is `e` in a decimal one and `p` in a hexadecimal one.
[[nodiscard]] bool IsFloatingLiteral(std::string_view _text) noexcept;

/// A floating constant, decimal or hexadecimal, with digit separators and the suffixes `f` and `l`, rounded to nearest
/// with ties to even. BadNumber if it is not one, OutOfRange if its value is too large for its type or so small that it
/// rounds to zero while the digits are not, NotSupportedYet for a decimal floating type's suffix.
[[nodiscard]] std::expected<FloatingLiteral, CompileFault> ReadFloatingLiteral(std::string_view _text) noexcept;

/// What a character constant's or a string literal's prefix says its code units are (C23 6.4.4.5, 6.4.5).
enum class TextEncoding : std::uint8_t
{
  Plain, // no prefix: UTF-8 in `char`
  Utf8,  // `u8`: UTF-8 in char8_t, which is unsigned char
  Utf16, // `u`: UTF-16 in char16_t, which is unsigned short
  Utf32, // `U`: UTF-32 in char32_t, which is unsigned int
  Wide   // `L`: UTF-32 in wchar_t, which is int
};

/// The encoding a literal's prefix gives it.
[[nodiscard]] TextEncoding EncodingOf(std::string_view _text) noexcept;

/// How many bytes one code unit of the encoding takes: 1, 2 or 4.
[[nodiscard]] std::uint32_t UnitBytesOf(TextEncoding _encoding) noexcept;

/// The type of one code unit of the encoding.
[[nodiscard]] TypeKind UnitKindOf(TextEncoding _encoding) noexcept;

struct CharacterLiteral
{
  std::uint64_t value = 0;       // sign-extended for a signed type
  TypeKind kind = TypeKind::Int; // int for a plain one or wchar_t, else the prefix's unit type
};

/// A character constant, with or without a prefix. BadCharacter for more than one character, or for one that is not a
/// single code unit of its encoding: a plain or `u8` one must be ASCII, and a `u` one in the first plane. BadEscape for
/// a bad escape, a numeric one too large for a code unit, or a universal character name that names no character.
[[nodiscard]] std::expected<CharacterLiteral, CompileFault> ReadCharacterLiteral(std::string_view _text) noexcept;

/// Appends the code units of one string literal in `_encoding`, which may be wider than its own prefix says when it is
/// joined to a prefixed one, little-endian, escapes resolved and without the zero that ends it, to `_bytes`.
[[nodiscard]] std::expected<void, CompileFault> AppendStringLiteral(std::string_view _text, TextEncoding _encoding,
                                                                    std::string& _bytes) noexcept;

} // namespace Neuron::NccCore
