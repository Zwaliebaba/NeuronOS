// Tools/NccCore/PreprocessingLexer.cpp
#include "pch.h"
#include "Tools/NccCore/PreprocessingLexer.h"

#include <algorithm>
#include <array>
#include <utility>

namespace Neuron::NccCore
{

namespace
{

constexpr std::uint8_t UTF8_CONTINUATION_MIN = 0x80;
constexpr std::uint8_t UTF8_CONTINUATION_MAX = 0xBF;

[[nodiscard]] constexpr bool IsDigit(std::uint8_t _c) noexcept
{
  return _c >= '0' && _c <= '9';
}

[[nodiscard]] constexpr bool IsLetter(std::uint8_t _c) noexcept
{
  return (_c >= 'a' && _c <= 'z') || (_c >= 'A' && _c <= 'Z');
}

/// A byte that can begin or continue an identifier: a letter, `_`, a digit (not to begin), or any byte of a character
/// outside ASCII, whose bytes were checked to be UTF-8 before.
[[nodiscard]] constexpr bool IsIdentifierStart(std::uint8_t _c) noexcept
{
  return IsLetter(_c) || _c == '_' || _c >= 0x80;
}

[[nodiscard]] constexpr bool IsIdentifierPart(std::uint8_t _c) noexcept
{
  return IsIdentifierStart(_c) || IsDigit(_c);
}

[[nodiscard]] constexpr bool IsContinuation(std::uint8_t _c) noexcept
{
  return _c >= UTF8_CONTINUATION_MIN && _c <= UTF8_CONTINUATION_MAX;
}

struct PunctuatorSpelling
{
  std::string_view spelling;
  Punctuator punctuator;
};

// Longest first, so that the first one that matches is the longest that does.
constexpr PunctuatorSpelling PUNCTUATORS[] = {
  {"%:%:", Punctuator::HashHash},
  {"...", Punctuator::Ellipsis},
  {"<<=", Punctuator::LessLessEqual},
  {">>=", Punctuator::GreaterGreaterEqual},
  {"->", Punctuator::Arrow},
  {"++", Punctuator::PlusPlus},
  {"--", Punctuator::MinusMinus},
  {"<<", Punctuator::LessLess},
  {">>", Punctuator::GreaterGreater},
  {"<=", Punctuator::LessEqual},
  {">=", Punctuator::GreaterEqual},
  {"==", Punctuator::EqualEqual},
  {"!=", Punctuator::ExclamationEqual},
  {"&&", Punctuator::AmpersandAmpersand},
  {"||", Punctuator::BarBar},
  {"::", Punctuator::ColonColon},
  {"*=", Punctuator::StarEqual},
  {"/=", Punctuator::SlashEqual},
  {"%=", Punctuator::PercentEqual},
  {"+=", Punctuator::PlusEqual},
  {"-=", Punctuator::MinusEqual},
  {"&=", Punctuator::AmpersandEqual},
  {"^=", Punctuator::CaretEqual},
  {"|=", Punctuator::BarEqual},
  {"##", Punctuator::HashHash},
  {"<:", Punctuator::LeftBracket},
  {":>", Punctuator::RightBracket},
  {"<%", Punctuator::LeftBrace},
  {"%>", Punctuator::RightBrace},
  {"%:", Punctuator::Hash},
  {"[", Punctuator::LeftBracket},
  {"]", Punctuator::RightBracket},
  {"(", Punctuator::LeftParenthesis},
  {")", Punctuator::RightParenthesis},
  {"{", Punctuator::LeftBrace},
  {"}", Punctuator::RightBrace},
  {".", Punctuator::Dot},
  {"&", Punctuator::Ampersand},
  {"*", Punctuator::Star},
  {"+", Punctuator::Plus},
  {"-", Punctuator::Minus},
  {"~", Punctuator::Tilde},
  {"!", Punctuator::Exclamation},
  {"/", Punctuator::Slash},
  {"%", Punctuator::Percent},
  {"<", Punctuator::Less},
  {">", Punctuator::Greater},
  {"^", Punctuator::Caret},
  {"|", Punctuator::Bar},
  {"?", Punctuator::Question},
  {":", Punctuator::Colon},
  {";", Punctuator::Semicolon},
  {"=", Punctuator::Equal},
  {",", Punctuator::Comma},
  {"#", Punctuator::Hash},
};

} // namespace

PreprocessingLexer::PreprocessingLexer(std::span<const std::uint8_t> _bytes, std::uint32_t _fileIndex,
                                       std::deque<std::string>& _spellings) noexcept
  : m_bytes(_bytes),
    m_fileIndex(_fileIndex),
    m_spellings(&_spellings)
{
  m_lineStarts.push_back(0);
  for (std::size_t i = 0; i < m_bytes.size(); ++i)
  {
    if (m_bytes[i] == '\n')
    {
      m_lineStarts.push_back(static_cast<std::uint32_t>(i + 1));
    }
  }
  // A byte order mark is not part of the text.
  if (m_bytes.size() >= 3 && m_bytes[0] == 0xEF && m_bytes[1] == 0xBB && m_bytes[2] == 0xBF)
  {
    m_position = 3;
  }
  m_position = Skip(m_position);
}

std::expected<void, CompileError> PreprocessingLexer::CheckEncoding() const noexcept
{
  const std::size_t size = m_bytes.size();
  std::size_t i = 0;
  while (i < size)
  {
    const std::uint8_t lead = m_bytes[i];
    std::size_t length = 1;
    std::uint8_t secondMin = UTF8_CONTINUATION_MIN;
    std::uint8_t secondMax = UTF8_CONTINUATION_MAX;
    if (lead < 0x80)
    {
      ++i;
      continue;
    }
    if (lead >= 0xC2 && lead <= 0xDF)
    {
      length = 2;
    }
    else if (lead >= 0xE0 && lead <= 0xEF)
    {
      length = 3;
      if (lead == 0xE0)
      {
        secondMin = 0xA0;
      }
      else if (lead == 0xED)
      {
        secondMax = 0x9F;
      }
    }
    else if (lead >= 0xF0 && lead <= 0xF4)
    {
      length = 4;
      if (lead == 0xF0)
      {
        secondMin = 0x90;
      }
      else if (lead == 0xF4)
      {
        secondMax = 0x8F;
      }
    }
    else
    {
      return std::unexpected(CompileError{CompileFault::BadEncoding, PlaceAt(i)});
    }
    if (i + length > size)
    {
      return std::unexpected(CompileError{CompileFault::BadEncoding, PlaceAt(i)});
    }
    if (m_bytes[i + 1] < secondMin || m_bytes[i + 1] > secondMax)
    {
      return std::unexpected(CompileError{CompileFault::BadEncoding, PlaceAt(i)});
    }
    for (std::size_t k = 2; k < length; ++k)
    {
      if (!IsContinuation(m_bytes[i + k]))
      {
        return std::unexpected(CompileError{CompileFault::BadEncoding, PlaceAt(i)});
      }
    }
    i += length;
  }
  return {};
}

std::expected<PpToken, CompileError> PreprocessingLexer::Next() noexcept
{
  if (m_peeked.has_value())
  {
    PpToken token = *m_peeked;
    m_peeked.reset();
    return token;
  }
  return Lex();
}

std::expected<PpToken, CompileError> PreprocessingLexer::Peek() noexcept
{
  if (!m_peeked.has_value())
  {
    std::expected<PpToken, CompileError> lexed = Lex();
    if (!lexed)
    {
      return lexed;
    }
    m_peeked = *lexed;
  }
  return *m_peeked;
}

Place PreprocessingLexer::EndPlace() const noexcept
{
  return PlaceAt(m_bytes.size());
}

std::size_t PreprocessingLexer::Skip(std::size_t _position) const noexcept
{
  const std::size_t size = m_bytes.size();
  while (_position < size && m_bytes[_position] == '\\')
  {
    if (_position + 1 < size && m_bytes[_position + 1] == '\n')
    {
      _position += 2;
    }
    else if (_position + 2 < size && m_bytes[_position + 1] == '\r' && m_bytes[_position + 2] == '\n')
    {
      _position += 3;
    }
    else
    {
      break;
    }
  }
  return _position;
}

void PreprocessingLexer::Advance(std::size_t& _position) noexcept
{
  m_endOfLast = _position + 1;
  _position = Skip(_position + 1);
}

Place PreprocessingLexer::PlaceAt(std::size_t _offset) const noexcept
{
  const auto it = std::upper_bound(m_lineStarts.begin(), m_lineStarts.end(), static_cast<std::uint32_t>(_offset));
  const std::size_t lineIndex = static_cast<std::size_t>(it - m_lineStarts.begin());
  Place place;
  place.file = m_fileIndex;
  place.line = static_cast<std::uint32_t>(lineIndex);
  place.column = static_cast<std::uint32_t>(_offset - m_lineStarts[lineIndex - 1] + 1);
  return place;
}

std::string_view PreprocessingLexer::MakeText(std::size_t _begin, std::size_t _end) noexcept
{
  const char* data = reinterpret_cast<const char*>(m_bytes.data());
  const std::string_view raw(data + _begin, _end - _begin);
  if (raw.find('\\') == std::string_view::npos)
  {
    return raw;
  }
  std::string text;
  text.reserve(raw.size());
  bool spliced = false;
  std::size_t i = _begin;
  while (i < _end)
  {
    const std::size_t next = Skip(i);
    if (next != i)
    {
      spliced = true;
      i = next;
      continue;
    }
    text.push_back(static_cast<char>(m_bytes[i]));
    ++i;
  }
  if (!spliced)
  {
    return raw;
  }
  m_spellings->push_back(std::move(text));
  return m_spellings->back();
}

PpToken PreprocessingLexer::Finish(PpToken _token, std::size_t _begin, std::size_t _position) noexcept
{
  m_position = _position;
  _token.token.text = MakeText(_begin, m_endOfLast);
  _token.endLine = PlaceAt(m_endOfLast - 1).line;

  const bool isHash = _token.token.kind == TokenKind::Punctuator && _token.token.punctuator == Punctuator::Hash && _token.startsLine &&
                      _token.bad == CompileFault::None;
  if (_token.startsLine)
  {
    m_inDirective = isHash;
  }
  const bool isIdentifier = _token.token.kind == TokenKind::Identifier;
  HeaderState next = HeaderState::None;
  if (isHash)
  {
    next = HeaderState::AfterHash;
  }
  else if (m_headerState == HeaderState::AfterHash && isIdentifier && (_token.token.text == "include" || _token.token.text == "embed"))
  {
    next = HeaderState::AfterInclude;
  }
  else if (m_inDirective && isIdentifier && (_token.token.text == "__has_include" || _token.token.text == "__has_embed"))
  {
    next = HeaderState::AfterHasInclude;
  }
  else if (m_headerState == HeaderState::AfterHasInclude && _token.token.kind == TokenKind::Punctuator &&
           _token.token.punctuator == Punctuator::LeftParenthesis)
  {
    next = HeaderState::AfterHasIncludeParenthesis;
  }
  m_headerState = next;
  return _token;
}

PpToken PreprocessingLexer::LexNumber(PpToken _token, std::size_t _begin) noexcept
{
  const std::size_t size = m_bytes.size();
  std::size_t p = _begin;
  _token.token.kind = TokenKind::Number;
  Advance(p);
  while (p < size)
  {
    const std::uint8_t c = m_bytes[p];
    if (c == 'e' || c == 'E' || c == 'p' || c == 'P')
    {
      Advance(p);
      if (p < size && (m_bytes[p] == '+' || m_bytes[p] == '-'))
      {
        Advance(p);
      }
      continue;
    }
    if (IsIdentifierPart(c) || c == '.')
    {
      Advance(p);
      continue;
    }
    if (c == '\'')
    {
      const std::size_t q = Skip(p + 1);
      if (q < size && IsIdentifierPart(m_bytes[q]))
      {
        Advance(p);
        continue;
      }
    }
    break;
  }
  return Finish(_token, _begin, p);
}

PpToken PreprocessingLexer::LexIdentifier(PpToken _token, std::size_t _begin) noexcept
{
  const std::size_t size = m_bytes.size();
  std::size_t p = _begin;
  while (p < size && IsIdentifierPart(m_bytes[p]))
  {
    Advance(p);
  }
  if (p < size && (m_bytes[p] == '"' || m_bytes[p] == '\''))
  {
    const std::string_view prefix = MakeText(_begin, m_endOfLast);
    if (prefix == "u8" || prefix == "u" || prefix == "U" || prefix == "L")
    {
      return LexQuoted(_token, _begin, p);
    }
  }
  _token.token.kind = TokenKind::Identifier;
  return Finish(_token, _begin, p);
}

PpToken PreprocessingLexer::LexQuoted(PpToken _token, std::size_t _begin, std::size_t _quote) noexcept
{
  const std::size_t size = m_bytes.size();
  const std::uint8_t quote = m_bytes[_quote];
  const bool isString = quote == '"';
  std::size_t p = _quote;
  Advance(p);
  const std::size_t afterOpen = p;
  const std::size_t afterOpenEnd = m_endOfLast;
  if (!isString && p < size && m_bytes[p] == '\'')
  {
    Advance(p);
    _token.token.kind = TokenKind::Punctuator;
    _token.bad = CompileFault::EmptyCharacter;
    return Finish(_token, _begin, p);
  }
  bool closed = false;
  while (p < size && m_bytes[p] != '\n')
  {
    const std::uint8_t c = m_bytes[p];
    if (c == quote)
    {
      Advance(p);
      closed = true;
      break;
    }
    if (c == '\\')
    {
      Advance(p);
      if (p >= size || m_bytes[p] == '\n')
      {
        break;
      }
    }
    Advance(p);
  }
  if (!closed)
  {
    // Only the opening quote is taken, so that what follows is read as what it is.
    m_endOfLast = afterOpenEnd;
    _token.token.kind = TokenKind::Punctuator;
    _token.bad = isString ? CompileFault::UnterminatedString : CompileFault::UnterminatedCharacter;
    return Finish(_token, _begin, afterOpen);
  }
  _token.token.kind = isString ? TokenKind::String : TokenKind::Character;
  return Finish(_token, _begin, p);
}

bool PreprocessingLexer::LexHeaderName(PpToken& _token, std::size_t _begin) noexcept
{
  const std::size_t size = m_bytes.size();
  std::size_t p = _begin;
  Advance(p);
  while (p < size && m_bytes[p] != '\n')
  {
    if (m_bytes[p] == '>')
    {
      Advance(p);
      _token.token.kind = TokenKind::String;
      _token.isHeaderName = true;
      _token = Finish(_token, _begin, p);
      return true;
    }
    Advance(p);
  }
  return false;
}

PpToken PreprocessingLexer::LexPunctuator(PpToken _token, std::size_t _begin) noexcept
{
  const std::size_t size = m_bytes.size();
  // The next four characters as the program sees them, after any splice.
  std::array<char, 4> ahead = {0, 0, 0, 0};
  std::size_t p = _begin;
  for (std::size_t k = 0; k < ahead.size() && p < size; ++k)
  {
    ahead[k] = static_cast<char>(m_bytes[p]);
    p = Skip(p + 1);
  }
  _token.token.kind = TokenKind::Punctuator;
  for (const PunctuatorSpelling& entry : PUNCTUATORS)
  {
    const std::size_t length = entry.spelling.size();
    if (std::string_view(ahead.data(), length) == entry.spelling)
    {
      std::size_t q = _begin;
      for (std::size_t k = 0; k < length; ++k)
      {
        Advance(q);
      }
      _token.token.punctuator = entry.punctuator;
      return Finish(_token, _begin, q);
    }
  }
  // A character that begins no token.
  std::size_t q = _begin;
  Advance(q);
  _token.bad = CompileFault::StrayCharacter;
  return Finish(_token, _begin, q);
}

std::expected<PpToken, CompileError> PreprocessingLexer::Lex() noexcept
{
  const std::size_t size = m_bytes.size();
  bool space = false;
  std::size_t p = m_position;
  while (p < size)
  {
    const std::uint8_t c = m_bytes[p];
    if (c == '\n')
    {
      m_atLineStart = true;
      space = true;
      p = Skip(p + 1);
      continue;
    }
    if (c == ' ' || c == '\t' || c == '\v' || c == '\f' || c == '\r')
    {
      space = true;
      p = Skip(p + 1);
      continue;
    }
    if (c == '/')
    {
      const std::size_t q = Skip(p + 1);
      if (q < size && m_bytes[q] == '*')
      {
        std::size_t r = Skip(q + 1);
        bool closed = false;
        while (r < size)
        {
          if (m_bytes[r] == '*')
          {
            const std::size_t t = Skip(r + 1);
            if (t < size && m_bytes[t] == '/')
            {
              p = Skip(t + 1);
              closed = true;
              break;
            }
            r = t;
            continue;
          }
          r = Skip(r + 1);
        }
        if (!closed)
        {
          m_position = size;
          return std::unexpected(CompileError{CompileFault::UnterminatedComment, PlaceAt(p)});
        }
        space = true;
        continue;
      }
      if (q < size && m_bytes[q] == '/')
      {
        std::size_t r = Skip(q + 1);
        while (r < size && m_bytes[r] != '\n')
        {
          r = Skip(r + 1);
        }
        p = r;
        space = true;
        continue;
      }
    }
    break;
  }

  PpToken token;
  token.token.hasSpaceBefore = space;
  token.startsLine = m_atLineStart;
  if (p >= size)
  {
    m_position = size;
    token.token.kind = TokenKind::End;
    token.token.place = EndPlace();
    token.startsLine = true;
    token.endLine = token.token.place.line;
    m_inDirective = false;
    m_headerState = HeaderState::None;
    return token;
  }
  m_atLineStart = false;
  const std::size_t begin = p;
  token.token.place = PlaceAt(begin);
  const std::uint8_t c = m_bytes[begin];
  if (IsDigit(c))
  {
    return LexNumber(token, begin);
  }
  if (c == '.')
  {
    const std::size_t q = Skip(begin + 1);
    if (q < size && IsDigit(m_bytes[q]))
    {
      return LexNumber(token, begin);
    }
  }
  if (IsIdentifierStart(c))
  {
    return LexIdentifier(token, begin);
  }
  if (c == '"' || c == '\'')
  {
    return LexQuoted(token, begin, begin);
  }
  if (c == '<' && (m_headerState == HeaderState::AfterInclude || m_headerState == HeaderState::AfterHasIncludeParenthesis))
  {
    if (LexHeaderName(token, begin))
    {
      return token;
    }
  }
  return LexPunctuator(token, begin);
}

bool LexOneToken(std::string_view _text, std::uint32_t _fileIndex, std::deque<std::string>& _spellings, PpToken& _out) noexcept
{
  if (_text.empty())
  {
    return false;
  }
  const std::span<const std::uint8_t> bytes(reinterpret_cast<const std::uint8_t*>(_text.data()), _text.size());
  PreprocessingLexer lexer(bytes, _fileIndex, _spellings);
  const std::expected<PpToken, CompileError> lexed = lexer.Next();
  if (!lexed)
  {
    return false;
  }
  const PpToken& token = *lexed;
  if (token.token.kind == TokenKind::End || token.bad != CompileFault::None || token.token.hasSpaceBefore ||
      token.token.text.data() != _text.data() || token.token.text.size() != _text.size())
  {
    return false;
  }
  _out = token;
  return true;
}

} // namespace Neuron::NccCore
