// Tools/NccCore/PreprocessingLexer.h
//
// Translation phases 1 to 3 (Design/Compiler.md, "The preprocessor"): UTF-8 is checked, a backslash and a newline are
// removed, and the bytes become preprocessing tokens, one at a time. A character that begins no token, and a
// character constant or string literal that does not end, are tokens that carry the fault they would be: whether the
// fault is raised is the preprocessor's to say, since a skipped group, or an argument that is only stringized, may
// hold them without harm.
#pragma once

#include "Tools/NccCore/CompileFault.h"
#include "Tools/NccCore/Source.h"
#include "Tools/NccCore/Token.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Neuron::NccCore
{

/// A token as the preprocessor handles it: what the parser will see, and what only the preprocessor needs.
struct PpToken
{
  Token token;
  bool startsLine = false;   // the first token on its logical line (set by the lexer)
  bool isHeaderName = false; // `<name>`, read where a header name may stand; its kind is String
  bool noExpand = false;     // an identifier that is not to be expanded again: it was found in its own expansion
  bool isPlacemarker = false;
  bool sequenceEnd = false;              // not a token: the end of the tokens a macro expansion was asked to work on
  CompileFault bad = CompileFault::None; // a stray character, or a quote that does not end: the fault it is if it is used
  std::uint32_t endLine = 0;             // the line its last character stands on
};

class PreprocessingLexer
{
public:
  PreprocessingLexer(std::span<const std::uint8_t> _bytes, std::uint32_t _fileIndex, std::deque<std::string>& _spellings) noexcept;

  /// The place of the first byte that is not UTF-8, or nothing when all of it is.
  [[nodiscard]] std::expected<void, CompileError> CheckEncoding() const noexcept;

  /// The next token. At the end of the file it is End, again and again.
  [[nodiscard]] std::expected<PpToken, CompileError> Next() noexcept;

  /// The token Next would return, without taking it.
  [[nodiscard]] std::expected<PpToken, CompileError> Peek() noexcept;

  /// The place just after the last byte.
  [[nodiscard]] Place EndPlace() const noexcept;

private:
  enum class HeaderState : std::uint8_t
  {
    None,
    AfterHash,
    AfterInclude,
    AfterHasInclude,
    AfterHasIncludeParenthesis
  };

  [[nodiscard]] std::expected<PpToken, CompileError> Lex() noexcept;
  [[nodiscard]] std::size_t Skip(std::size_t _position) const noexcept;
  void Advance(std::size_t& _position) noexcept;
  [[nodiscard]] Place PlaceAt(std::size_t _offset) const noexcept;
  [[nodiscard]] std::string_view MakeText(std::size_t _begin, std::size_t _end) noexcept;
  [[nodiscard]] PpToken Finish(PpToken _token, std::size_t _begin, std::size_t _position) noexcept;
  [[nodiscard]] PpToken LexNumber(PpToken _token, std::size_t _begin) noexcept;
  [[nodiscard]] PpToken LexIdentifier(PpToken _token, std::size_t _begin) noexcept;
  [[nodiscard]] PpToken LexQuoted(PpToken _token, std::size_t _begin, std::size_t _quote) noexcept;
  [[nodiscard]] bool LexHeaderName(PpToken& _token, std::size_t _begin) noexcept;
  [[nodiscard]] PpToken LexPunctuator(PpToken _token, std::size_t _begin) noexcept;

  std::span<const std::uint8_t> m_bytes;
  std::uint32_t m_fileIndex;
  std::deque<std::string>* m_spellings;
  std::vector<std::uint32_t> m_lineStarts;
  std::size_t m_position = 0;  // the offset of the next character, after any splice
  std::size_t m_endOfLast = 0; // the offset just after the last character taken
  bool m_atLineStart = true;
  bool m_inDirective = false;
  HeaderState m_headerState = HeaderState::None;
  std::optional<PpToken> m_peeked;
};

/// Reads `_text` as exactly one preprocessing token: no white space, no comment, and nothing left over. This is what
/// decides whether pasting two tokens made one. `_text` must outlive the token.
[[nodiscard]] bool LexOneToken(std::string_view _text, std::uint32_t _fileIndex, std::deque<std::string>& _spellings,
                               PpToken& _out) noexcept;

} // namespace Neuron::NccCore
