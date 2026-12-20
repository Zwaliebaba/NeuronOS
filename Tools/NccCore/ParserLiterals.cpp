// Tools/NccCore/ParserLiterals.cpp
#include "pch.h"
#include "Tools/NccCore/ParserLiterals.h"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <limits>
#include <string>
#include <system_error>

namespace Neuron::NccCore
{

namespace
{

constexpr std::uint64_t INT_MAX_VALUE = 0x7FFFFFFFull;
constexpr std::uint64_t UINT_MAX_VALUE = 0xFFFFFFFFull;
constexpr std::uint64_t LONG_MAX_VALUE = 0x7FFFFFFFFFFFFFFFull;
constexpr std::uint32_t CODE_POINT_MAX = 0x10FFFF;
constexpr std::uint32_t SURROGATE_FIRST = 0xD800;
constexpr std::uint32_t SURROGATE_LAST = 0xDFFF;

/// The digit's value in base 16, or 99 for a character that is no digit.
std::uint32_t DigitValue(char _c) noexcept
{
  if (_c >= '0' && _c <= '9')
  {
    return static_cast<std::uint32_t>(_c - '0');
  }
  if (_c >= 'a' && _c <= 'f')
  {
    return static_cast<std::uint32_t>(_c - 'a') + 10;
  }
  if (_c >= 'A' && _c <= 'F')
  {
    return static_cast<std::uint32_t>(_c - 'A') + 10;
  }
  return 99;
}

bool Fits(TypeKind _kind, std::uint64_t _value) noexcept
{
  switch (_kind)
  {
  case TypeKind::Int:
    return _value <= INT_MAX_VALUE;
  case TypeKind::UnsignedInt:
    return _value <= UINT_MAX_VALUE;
  case TypeKind::Long:
  case TypeKind::LongLong:
    return _value <= LONG_MAX_VALUE;
  default:
    return true;
  }
}

char Lower(char _c) noexcept
{
  return (_c >= 'A' && _c <= 'Z') ? static_cast<char>(_c - 'A' + 'a') : _c;
}

/// Reads one escape sequence, `_text[_pos]` being the backslash. `_value` is its value and `_pos` moves past it. A
/// numeric escape is one code unit, at most `_unitMax`; a universal character name is a code point, which the caller
/// encodes, and `_isCodePoint` says which it was.
CompileFault ReadEscape(std::string_view _text, std::size_t& _pos, std::uint32_t _unitMax, std::uint32_t& _value,
                        bool& _isCodePoint) noexcept
{
  _isCodePoint = false;
  ++_pos;
  if (_pos >= _text.size())
  {
    return CompileFault::BadEscape;
  }
  const char c = _text[_pos];
  ++_pos;
  switch (c)
  {
  case 'n':
    _value = '\n';
    return CompileFault::None;
  case 't':
    _value = '\t';
    return CompileFault::None;
  case 'v':
    _value = '\v';
    return CompileFault::None;
  case 'b':
    _value = '\b';
    return CompileFault::None;
  case 'r':
    _value = '\r';
    return CompileFault::None;
  case 'f':
    _value = '\f';
    return CompileFault::None;
  case 'a':
    _value = '\a';
    return CompileFault::None;
  case '\\':
  case '\'':
  case '"':
  case '?':
    _value = static_cast<std::uint32_t>(static_cast<unsigned char>(c));
    return CompileFault::None;
  case 'x':
  {
    std::uint64_t value = 0;
    std::size_t digits = 0;
    while (_pos < _text.size() && DigitValue(_text[_pos]) < 16)
    {
      value = value * 16 + DigitValue(_text[_pos]);
      if (value > _unitMax)
      {
        return CompileFault::BadEscape;
      }
      ++_pos;
      ++digits;
    }
    if (digits == 0)
    {
      return CompileFault::BadEscape;
    }
    _value = static_cast<std::uint32_t>(value);
    return CompileFault::None;
  }
  case 'u':
  case 'U':
  {
    // A universal character name: exactly four or eight hexadecimal digits, naming a code point that is no surrogate
    // (C23 6.4.3).
    const std::size_t digits = c == 'u' ? 4 : 8;
    std::uint64_t value = 0;
    for (std::size_t index = 0; index < digits; ++index)
    {
      if (_pos >= _text.size() || DigitValue(_text[_pos]) >= 16)
      {
        return CompileFault::BadEscape;
      }
      value = value * 16 + DigitValue(_text[_pos]);
      ++_pos;
    }
    if (value > CODE_POINT_MAX || (value >= SURROGATE_FIRST && value <= SURROGATE_LAST))
    {
      return CompileFault::BadEscape;
    }
    _value = static_cast<std::uint32_t>(value);
    _isCodePoint = true;
    return CompileFault::None;
  }
  default:
    break;
  }
  if (c >= '0' && c <= '7')
  {
    std::uint32_t value = static_cast<std::uint32_t>(c - '0');
    std::size_t digits = 1;
    while (digits < 3 && _pos < _text.size() && _text[_pos] >= '0' && _text[_pos] <= '7')
    {
      value = value * 8 + static_cast<std::uint32_t>(_text[_pos] - '0');
      ++_pos;
      ++digits;
    }
    if (value > _unitMax)
    {
      return CompileFault::BadEscape;
    }
    _value = value;
    return CompileFault::None;
  }
  return CompileFault::BadEscape;
}

/// Decodes the UTF-8 character at `_text[_pos]`, which the lexer has checked is well formed, and moves past it.
std::uint32_t DecodeUtf8(std::string_view _text, std::size_t& _pos) noexcept
{
  const auto lead = static_cast<std::uint8_t>(_text[_pos]);
  std::size_t length = 1;
  std::uint32_t value = lead;
  if (lead >= 0xF0)
  {
    length = 4;
    value = lead & 0x07u;
  }
  else if (lead >= 0xE0)
  {
    length = 3;
    value = lead & 0x0Fu;
  }
  else if (lead >= 0xC0)
  {
    length = 2;
    value = lead & 0x1Fu;
  }
  ++_pos;
  for (std::size_t index = 1; index < length && _pos < _text.size(); ++index, ++_pos)
  {
    value = (value << 6u) | (static_cast<std::uint8_t>(_text[_pos]) & 0x3Fu);
  }
  return value;
}

/// Appends one code unit of `_unitBytes` bytes, little-endian.
void AppendUnit(std::string& _bytes, std::uint32_t _unit, std::uint32_t _unitBytes)
{
  for (std::uint32_t index = 0; index < _unitBytes; ++index)
  {
    _bytes.push_back(static_cast<char>(static_cast<std::uint8_t>(_unit >> (8u * index))));
  }
}

/// Appends a code point in the encoding: UTF-8 bytes, UTF-16 units with a surrogate pair above the first plane, or one
/// 32-bit unit.
void AppendCodePoint(std::string& _bytes, std::uint32_t _codePoint, TextEncoding _encoding)
{
  switch (_encoding)
  {
  case TextEncoding::Plain:
  case TextEncoding::Utf8:
    if (_codePoint < 0x80)
    {
      _bytes.push_back(static_cast<char>(_codePoint));
    }
    else if (_codePoint < 0x800)
    {
      _bytes.push_back(static_cast<char>(0xC0u | (_codePoint >> 6u)));
      _bytes.push_back(static_cast<char>(0x80u | (_codePoint & 0x3Fu)));
    }
    else if (_codePoint < 0x10000)
    {
      _bytes.push_back(static_cast<char>(0xE0u | (_codePoint >> 12u)));
      _bytes.push_back(static_cast<char>(0x80u | ((_codePoint >> 6u) & 0x3Fu)));
      _bytes.push_back(static_cast<char>(0x80u | (_codePoint & 0x3Fu)));
    }
    else
    {
      _bytes.push_back(static_cast<char>(0xF0u | (_codePoint >> 18u)));
      _bytes.push_back(static_cast<char>(0x80u | ((_codePoint >> 12u) & 0x3Fu)));
      _bytes.push_back(static_cast<char>(0x80u | ((_codePoint >> 6u) & 0x3Fu)));
      _bytes.push_back(static_cast<char>(0x80u | (_codePoint & 0x3Fu)));
    }
    return;
  case TextEncoding::Utf16:
    if (_codePoint >= 0x10000)
    {
      const std::uint32_t above = _codePoint - 0x10000;
      AppendUnit(_bytes, SURROGATE_FIRST + (above >> 10u), 2);
      AppendUnit(_bytes, 0xDC00u + (above & 0x3FFu), 2);
    }
    else
    {
      AppendUnit(_bytes, _codePoint, 2);
    }
    return;
  case TextEncoding::Utf32:
  case TextEncoding::Wide:
    AppendUnit(_bytes, _codePoint, 4);
    return;
  }
}

/// The literal's text after its prefix, and the prefix's encoding.
TextEncoding SplitPrefix(std::string_view& _text) noexcept
{
  if (_text.starts_with("u8"))
  {
    _text.remove_prefix(2);
    return TextEncoding::Utf8;
  }
  if (_text.starts_with('u'))
  {
    _text.remove_prefix(1);
    return TextEncoding::Utf16;
  }
  if (_text.starts_with('U'))
  {
    _text.remove_prefix(1);
    return TextEncoding::Utf32;
  }
  if (_text.starts_with('L'))
  {
    _text.remove_prefix(1);
    return TextEncoding::Wide;
  }
  return TextEncoding::Plain;
}

std::uint32_t UnitMax(TextEncoding _encoding) noexcept
{
  const std::uint32_t bytes = UnitBytesOf(_encoding);
  return bytes == 4 ? 0xFFFFFFFFu : (1u << (8u * bytes)) - 1u;
}

std::expected<IntegerLiteral, CompileFault> BitIntLiteral(std::uint64_t _value, bool _overflow, bool _isUnsigned) noexcept
{
  // The least width that holds the value: its bits, and for a signed one a bit more for the sign, but not less than the
  // least width the type has (C23 6.4.4.1).
  const auto bits = static_cast<std::uint32_t>(std::bit_width(_value));
  const std::uint32_t width = _isUnsigned ? std::max<std::uint32_t>(bits, 1) : std::max<std::uint32_t>(bits + 1, 2);
  if (_overflow || width > BITINT_WIDTH_MAX)
  {
    return std::unexpected(CompileFault::BadNumber);
  }
  IntegerLiteral literal;
  literal.value = _value;
  literal.kind = _isUnsigned ? TypeKind::UnsignedBitInt : TypeKind::BitInt;
  literal.bitWidth = width;
  return literal;
}

} // namespace

std::expected<IntegerLiteral, CompileFault> ReadIntegerLiteral(std::string_view _text) noexcept
{
  if (_text.empty())
  {
    return std::unexpected(CompileFault::BadNumber);
  }
  if (_text[0] == '.')
  {
    return std::unexpected(CompileFault::NotSupportedYet);
  }
  if (_text[0] < '0' || _text[0] > '9')
  {
    return std::unexpected(CompileFault::BadNumber);
  }
  std::size_t pos = 0;
  std::uint32_t base = 10;
  if (_text[0] == '0' && _text.size() > 1)
  {
    const char second = Lower(_text[1]);
    if (second == 'x')
    {
      base = 16;
      pos = 2;
    }
    else if (second == 'b')
    {
      base = 2;
      pos = 2;
    }
    else if ((second >= '0' && second <= '9') || second == '\'')
    {
      base = 8;
      pos = 1;
    }
  }
  if (base == 8 && _text.find_first_of(".eE") != std::string_view::npos)
  {
    return std::unexpected(CompileFault::NotSupportedYet); // `09.5` is a floating constant
  }
  const std::size_t digitsStart = pos;
  std::uint64_t value = 0;
  bool overflow = false;
  bool lastWasDigit = base == 8; // the leading zero is a digit
  while (pos < _text.size())
  {
    const char c = _text[pos];
    if (c == '\'')
    {
      // A separator stands between two digits and nowhere else.
      if (!lastWasDigit || pos + 1 >= _text.size() || DigitValue(_text[pos + 1]) >= base)
      {
        return std::unexpected(CompileFault::BadNumber);
      }
      lastWasDigit = false;
      ++pos;
      continue;
    }
    const std::uint32_t digit = DigitValue(c);
    if (digit >= 16)
    {
      break;
    }
    if (base == 10 || base == 8 || base == 2)
    {
      // A letter is no digit of these bases: it ends the digits, and may begin a suffix or a floating constant.
      if (digit >= 10)
      {
        break;
      }
      if (digit >= base)
      {
        return std::unexpected(CompileFault::BadNumber);
      }
    }
    if (value > (std::numeric_limits<std::uint64_t>::max() - digit) / base)
    {
      overflow = true;
    }
    else
    {
      value = value * base + digit;
    }
    lastWasDigit = true;
    ++pos;
  }
  const std::string_view rest = _text.substr(pos);
  // A floating constant is not built yet.
  if (!rest.empty() && (rest[0] == '.' || (base == 10 && (rest[0] == 'e' || rest[0] == 'E'))))
  {
    return std::unexpected(CompileFault::NotSupportedYet);
  }
  if (base == 16 && !rest.empty() && (rest[0] == 'p' || rest[0] == 'P' || rest[0] == '.'))
  {
    return std::unexpected(CompileFault::NotSupportedYet);
  }
  if (base == 8 && digitsStart == 1 && !rest.empty() && (rest[0] == 'e' || rest[0] == 'E'))
  {
    return std::unexpected(CompileFault::NotSupportedYet);
  }
  if (pos == digitsStart && !(base == 8 && digitsStart == 1) && !(base == 10))
  {
    return std::unexpected(CompileFault::BadNumber); // `0x` and `0b` with no digit
  }
  if (!lastWasDigit && pos > digitsStart)
  {
    return std::unexpected(CompileFault::BadNumber); // ended on a separator
  }
  // The suffix.
  bool isUnsigned = false;
  int longCount = 0;
  if (!rest.empty())
  {
    std::string lowered;
    for (const char c : rest)
    {
      lowered.push_back(Lower(c));
    }
    if (lowered == "wb" || lowered == "uwb" || lowered == "wbu")
    {
      // Both letters of `wb` in one case (C23 6.4.4.1); the `u` is free, as it is in `ul`.
      const std::string_view pair = rest.substr(lowered == "uwb" ? 1 : 0, 2);
      if ((pair[0] == 'w') != (pair[1] == 'b'))
      {
        return std::unexpected(CompileFault::BadNumber);
      }
      return BitIntLiteral(value, overflow, lowered != "wb");
    }
    std::size_t index = 0;
    bool unsignedFirst = false;
    if (lowered[0] == 'u')
    {
      isUnsigned = true;
      unsignedFirst = true;
      ++index;
    }
    if (index < lowered.size() && lowered[index] == 'l')
    {
      const char letter = rest[index];
      ++longCount;
      ++index;
      if (index < lowered.size() && lowered[index] == 'l')
      {
        if (rest[index] != letter)
        {
          return std::unexpected(CompileFault::BadNumber);
        }
        ++longCount;
        ++index;
      }
    }
    if (!unsignedFirst && index < lowered.size() && lowered[index] == 'u' && longCount > 0)
    {
      isUnsigned = true;
      ++index;
    }
    if (index != lowered.size())
    {
      return std::unexpected(CompileFault::BadNumber);
    }
  }
  if (overflow)
  {
    return std::unexpected(CompileFault::BadNumber);
  }
  const bool isDecimal = base == 10;
  std::array<TypeKind, 6> candidates{};
  std::size_t candidateCount = 0;
  auto add = [&](TypeKind _kind) { candidates[candidateCount++] = _kind; };
  if (isUnsigned)
  {
    if (longCount == 0)
    {
      add(TypeKind::UnsignedInt);
    }
    if (longCount <= 1)
    {
      add(TypeKind::UnsignedLong);
    }
    add(TypeKind::UnsignedLongLong);
  }
  else if (longCount == 0)
  {
    add(TypeKind::Int);
    if (!isDecimal)
    {
      add(TypeKind::UnsignedInt);
    }
    add(TypeKind::Long);
    if (!isDecimal)
    {
      add(TypeKind::UnsignedLong);
    }
    add(TypeKind::LongLong);
    if (!isDecimal)
    {
      add(TypeKind::UnsignedLongLong);
    }
  }
  else if (longCount == 1)
  {
    add(TypeKind::Long);
    if (!isDecimal)
    {
      add(TypeKind::UnsignedLong);
    }
    add(TypeKind::LongLong);
    if (!isDecimal)
    {
      add(TypeKind::UnsignedLongLong);
    }
  }
  else
  {
    add(TypeKind::LongLong);
    if (!isDecimal)
    {
      add(TypeKind::UnsignedLongLong);
    }
  }
  for (std::size_t index = 0; index < candidateCount; ++index)
  {
    if (Fits(candidates[index], value))
    {
      return IntegerLiteral{value, candidates[index]};
    }
  }
  return std::unexpected(CompileFault::BadNumber);
}

bool IsFloatingLiteral(std::string_view _text) noexcept
{
  const bool isHex = _text.size() > 1 && _text[0] == '0' && Lower(_text[1]) == 'x';
  for (const char c : _text)
  {
    const char lower = Lower(c);
    if (c == '.' || (isHex ? lower == 'p' : lower == 'e'))
    {
      return true;
    }
  }
  return false;
}

std::expected<FloatingLiteral, CompileFault> ReadFloatingLiteral(std::string_view _text) noexcept
{
  // C23 6.4.4.2: the digits of a significand, with a point among them, and an exponent; the exponent is needed when
  // there is no point, and always in a hexadecimal constant. A digit separator stands between two digits. What is read
  // is copied without the separators, prefix and suffix, for std::from_chars, which rounds once to nearest.
  const bool isHex = _text.size() > 1 && _text[0] == '0' && Lower(_text[1]) == 'x';
  const std::uint32_t base = isHex ? 16 : 10;
  std::size_t pos = isHex ? 2 : 0;
  std::string digits;
  std::size_t significandDigits = 0;
  bool hasPoint = false;
  bool anyNonzero = false;
  bool lastWasDigit = false;
  for (; pos < _text.size(); ++pos)
  {
    const char c = _text[pos];
    if (c == '\'')
    {
      if (!lastWasDigit || pos + 1 >= _text.size() || DigitValue(_text[pos + 1]) >= base)
      {
        return std::unexpected(CompileFault::BadNumber);
      }
      lastWasDigit = false;
      continue;
    }
    if (c == '.')
    {
      if (hasPoint)
      {
        return std::unexpected(CompileFault::BadNumber);
      }
      hasPoint = true;
      lastWasDigit = false;
      digits.push_back(c);
      continue;
    }
    const std::uint32_t digit = DigitValue(c);
    if (digit >= base)
    {
      break;
    }
    anyNonzero = anyNonzero || digit != 0;
    ++significandDigits;
    lastWasDigit = true;
    digits.push_back(c);
  }
  if (significandDigits == 0 || (pos > 0 && _text[pos - 1] == '\''))
  {
    return std::unexpected(CompileFault::BadNumber);
  }
  bool hasExponent = false;
  if (pos < _text.size() && Lower(_text[pos]) == (isHex ? 'p' : 'e'))
  {
    hasExponent = true;
    digits.push_back(isHex ? 'p' : 'e');
    ++pos;
    if (pos < _text.size() && (_text[pos] == '+' || _text[pos] == '-'))
    {
      digits.push_back(_text[pos]);
      ++pos;
    }
    std::size_t exponentDigits = 0;
    lastWasDigit = false;
    for (; pos < _text.size(); ++pos)
    {
      const char c = _text[pos];
      if (c == '\'')
      {
        if (!lastWasDigit || pos + 1 >= _text.size() || DigitValue(_text[pos + 1]) >= 10)
        {
          return std::unexpected(CompileFault::BadNumber);
        }
        lastWasDigit = false;
        continue;
      }
      if (c < '0' || c > '9')
      {
        break;
      }
      ++exponentDigits;
      lastWasDigit = true;
      digits.push_back(c);
    }
    if (exponentDigits == 0)
    {
      return std::unexpected(CompileFault::BadNumber);
    }
  }
  if ((isHex && !hasExponent) || (!isHex && !hasPoint && !hasExponent))
  {
    return std::unexpected(CompileFault::BadNumber);
  }
  // The suffix: none for double, `f` for float, `l` for long double. `df`, `dd` and `dl` are the decimal floating
  // types, which are not offered.
  std::string suffix;
  for (; pos < _text.size(); ++pos)
  {
    suffix.push_back(Lower(_text[pos]));
  }
  FloatingLiteral literal;
  if (suffix == "f")
  {
    literal.kind = TypeKind::Float;
  }
  else if (suffix == "l")
  {
    literal.kind = TypeKind::LongDouble;
  }
  else if (suffix == "df" || suffix == "dd" || suffix == "dl")
  {
    return std::unexpected(CompileFault::NotSupportedYet);
  }
  else if (!suffix.empty())
  {
    return std::unexpected(CompileFault::BadNumber);
  }
  const std::chars_format format = isHex ? std::chars_format::hex : std::chars_format::general;
  const char* const first = digits.data();
  const char* const last = digits.data() + digits.size();
  std::from_chars_result read;
  if (literal.kind == TypeKind::Float)
  {
    float value = 0;
    read = std::from_chars(first, last, value, format);
    literal.bits = std::bit_cast<std::uint32_t>(value);
  }
  else
  {
    double value = 0;
    read = std::from_chars(first, last, value, format);
    literal.bits = std::bit_cast<std::uint64_t>(value);
  }
  if (read.ec == std::errc::result_out_of_range && anyNonzero)
  {
    return std::unexpected(CompileFault::OutOfRange);
  }
  if (read.ec != std::errc{} || read.ptr != last)
  {
    return std::unexpected(CompileFault::BadNumber);
  }
  return literal;
}

TextEncoding EncodingOf(std::string_view _text) noexcept
{
  return SplitPrefix(_text);
}

std::uint32_t UnitBytesOf(TextEncoding _encoding) noexcept
{
  switch (_encoding)
  {
  case TextEncoding::Utf16:
    return 2;
  case TextEncoding::Utf32:
  case TextEncoding::Wide:
    return 4;
  default:
    return 1;
  }
}

TypeKind UnitKindOf(TextEncoding _encoding) noexcept
{
  switch (_encoding)
  {
  case TextEncoding::Utf8:
    return TypeKind::UnsignedChar; // char8_t
  case TextEncoding::Utf16:
    return TypeKind::UnsignedShort; // char16_t
  case TextEncoding::Utf32:
    return TypeKind::UnsignedInt; // char32_t
  case TextEncoding::Wide:
    return TypeKind::Int; // wchar_t
  default:
    return TypeKind::Char;
  }
}

std::expected<CharacterLiteral, CompileFault> ReadCharacterLiteral(std::string_view _text) noexcept
{
  std::string_view text = _text;
  const TextEncoding encoding = SplitPrefix(text);
  if (text.empty() || text[0] != '\'')
  {
    return std::unexpected(CompileFault::BadCharacter);
  }
  if (text.size() < 3 || text.back() != '\'')
  {
    return std::unexpected(CompileFault::BadCharacter);
  }
  const std::string_view body = text.substr(1, text.size() - 2);
  std::size_t pos = 0;
  std::uint32_t value = 0;
  bool isCodePoint = true;
  if (body[0] == '\\')
  {
    const CompileFault fault = ReadEscape(body, pos, UnitMax(encoding), value, isCodePoint);
    if (fault != CompileFault::None)
    {
      return std::unexpected(fault);
    }
  }
  else
  {
    value = DecodeUtf8(body, pos);
  }
  if (pos != body.size())
  {
    return std::unexpected(CompileFault::BadCharacter); // more than one character
  }
  // A character must be one code unit of its encoding: in a plain or UTF-8 one, ASCII (C23 6.4.4.5).
  if (isCodePoint && ((UnitBytesOf(encoding) == 1 && value > 0x7F) || (encoding == TextEncoding::Utf16 && value > 0xFFFF)))
  {
    return std::unexpected(CompileFault::BadCharacter);
  }
  CharacterLiteral literal;
  literal.kind = encoding == TextEncoding::Plain ? TypeKind::Int : UnitKindOf(encoding);
  if (encoding == TextEncoding::Plain)
  {
    // A plain one is an int with the value of a `char`, which is signed.
    literal.value = static_cast<std::uint64_t>(static_cast<std::int64_t>(static_cast<std::int8_t>(static_cast<std::uint8_t>(value))));
  }
  else if (encoding == TextEncoding::Wide)
  {
    literal.value = static_cast<std::uint64_t>(static_cast<std::int64_t>(static_cast<std::int32_t>(value)));
  }
  else
  {
    literal.value = value;
  }
  return literal;
}

std::expected<void, CompileFault> AppendStringLiteral(std::string_view _text, TextEncoding _encoding, std::string& _bytes) noexcept
{
  std::string_view text = _text;
  SplitPrefix(text);
  if (text.size() < 2 || text[0] != '"' || text.back() != '"')
  {
    return std::unexpected(CompileFault::BadCharacter);
  }
  const std::string_view body = text.substr(1, text.size() - 2);
  const std::uint32_t unitBytes = UnitBytesOf(_encoding);
  std::size_t pos = 0;
  while (pos < body.size())
  {
    if (body[pos] == '\\')
    {
      std::uint32_t value = 0;
      bool isCodePoint = false;
      const CompileFault fault = ReadEscape(body, pos, UnitMax(_encoding), value, isCodePoint);
      if (fault != CompileFault::None)
      {
        return std::unexpected(fault);
      }
      if (isCodePoint)
      {
        AppendCodePoint(_bytes, value, _encoding);
      }
      else
      {
        AppendUnit(_bytes, value, unitBytes);
      }
    }
    else if (unitBytes == 1)
    {
      _bytes.push_back(body[pos]); // UTF-8 already
      ++pos;
    }
    else
    {
      AppendCodePoint(_bytes, DecodeUtf8(body, pos), _encoding);
    }
  }
  return {};
}

} // namespace Neuron::NccCore
