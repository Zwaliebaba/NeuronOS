// Tools/Assembler/Lexer.h
//
// Splits one line of the text form into tokens (Design/Components.md, "The text form"). A token is a view of the
// line, or a number already read; nothing here knows what a line means.
#pragma once

#include "Tools/Assembler/AssembleFault.h"

#include <cstdint>
#include <string_view>
#include <vector>

namespace Neuron::Assembler
{

enum class TokenKind : std::uint8_t
{
  Name,      // letters, digits and underscores, not beginning with a digit
  Qualified, // Name.Name: an interface and one of its operations
  Directive, // .name
  Integer,   // 42, -7, 0x2A, 'A'
  Float32,   // 1.5f: the bits of the binary32 number
  Float64,   // 1.5: the bits of the binary64 number
  Text,      // "…", with its escapes still in it
  Comma,
  Colon,
  Equals,
  OpenBrace,
  CloseBrace,
  Star,
  At
};

struct Token
{
  TokenKind kind = TokenKind::Name;
  std::string_view text;   // the token as written; for a directive, without its dot; for a text, without its quotes
  std::string_view second; // Qualified: the name after the dot
  std::uint64_t bits = 0;  // Integer: the number, a negative one as its two's complement. Float: its bits
  bool isNegative = false; // Integer: written with a minus sign and not zero
};

/// Splits a line into tokens, up to its end or a `;` outside a text. The tokens are views of `_line`. A line of
/// more than ASSEMBLER_LINE_TOKEN_COUNT_MAX tokens is too large.
[[nodiscard]] AssembleFault LexLine(std::string_view _line, std::vector<Token>& _outTokens) noexcept;

/// Turns the inside of a text token into its bytes, appending them. False for an escape the text form does not have.
[[nodiscard]] bool UnescapeText(std::string_view _text, std::vector<std::uint8_t>& _outBytes) noexcept;

/// Reads a number token's text as a binary32 or a binary64 number, whether or not it was written with a fraction
/// or an `f`. False for a number written in hexadecimal.
[[nodiscard]] bool ParseFloat32(std::string_view _text, std::uint32_t& _outBits) noexcept;
[[nodiscard]] bool ParseFloat64(std::string_view _text, std::uint64_t& _outBits) noexcept;

/// True for a name written like a slot: `s` and digits only.
[[nodiscard]] bool LooksLikeSlot(std::string_view _name) noexcept;

/// The number of the slot a name written like one stands for. False when it is more than 65,535.
[[nodiscard]] bool SlotNumberOf(std::string_view _name, std::uint32_t& _outSlot) noexcept;

} // namespace Neuron::Assembler
