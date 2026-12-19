// Tools/NccCore/Token.h
//
// A token as the preprocessor hands it to the parser: translation phases 1 to 4 are done, so every macro is expanded
// and every directive has been carried out. Phase 5 and 6 are the parser's: a character or a string literal is still
// its spelling, prefix and quotes included, and adjacent string literals are still separate tokens.
#pragma once

#include "Tools/NccCore/Source.h"

#include <cstdint>
#include <string_view>

namespace Neuron::NccCore
{

enum class TokenKind : std::uint8_t
{
  End,        // the end of a translation unit; the last token of every list, and of no other place
  Identifier, // a keyword is an identifier here: the parser tells them apart
  Number,     // a preprocessing number, as it is spelled
  Character,  // a character constant, with its prefix and its quotes
  String,     // a string literal, with its prefix and its quotes
  Punctuator
};

/// The punctuators of C23. A digraph is the punctuator it stands for: `<:` is LeftBracket.
enum class Punctuator : std::uint8_t
{
  None, // the token is not a punctuator
  LeftBracket,
  RightBracket,
  LeftParenthesis,
  RightParenthesis,
  LeftBrace,
  RightBrace,
  Dot,
  Arrow,
  PlusPlus,
  MinusMinus,
  Ampersand,
  Star,
  Plus,
  Minus,
  Tilde,
  Exclamation,
  Slash,
  Percent,
  LessLess,
  GreaterGreater,
  Less,
  Greater,
  LessEqual,
  GreaterEqual,
  EqualEqual,
  ExclamationEqual,
  Caret,
  Bar,
  AmpersandAmpersand,
  BarBar,
  Question,
  Colon,
  ColonColon,
  Semicolon,
  Ellipsis,
  Equal,
  StarEqual,
  SlashEqual,
  PercentEqual,
  PlusEqual,
  MinusEqual,
  LessLessEqual,
  GreaterGreaterEqual,
  AmpersandEqual,
  CaretEqual,
  BarEqual,
  Comma,
  Hash,    // only inside the preprocessor; never reaches the parser
  HashHash // the same
};

struct Token
{
  TokenKind kind = TokenKind::End;
  Punctuator punctuator = Punctuator::None;
  bool hasSpaceBefore = false; // white space or a comment stood between this token and the one before it
  Place place;                 // where it was written, or for a token a macro produced, where the macro was used
  std::string_view text;       // its spelling; for End, empty
};

} // namespace Neuron::NccCore
