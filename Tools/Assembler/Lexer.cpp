// Tools/Assembler/Lexer.cpp
#include "pch.h"
#include "Tools/Assembler/Lexer.h"
#include "Tools/Assembler/Assembler.h"

#include <bit>
#include <charconv>
#include <cstddef>
#include <system_error>

namespace Neuron::Assembler
{

namespace
{

[[nodiscard]] constexpr bool IsLetter(char _character) noexcept
{
  return (_character >= 'A' && _character <= 'Z') || (_character >= 'a' && _character <= 'z') || _character == '_';
}

[[nodiscard]] constexpr bool IsDigit(char _character) noexcept
{
  return _character >= '0' && _character <= '9';
}

[[nodiscard]] constexpr bool IsHexDigit(char _character) noexcept
{
  return IsDigit(_character) || (_character >= 'A' && _character <= 'F') || (_character >= 'a' && _character <= 'f');
}

[[nodiscard]] constexpr std::uint8_t HexValue(char _character) noexcept
{
  if (IsDigit(_character))
  {
    return static_cast<std::uint8_t>(_character - '0');
  }
  if (_character >= 'a')
  {
    return static_cast<std::uint8_t>(_character - 'a' + 10);
  }
  return static_cast<std::uint8_t>(_character - 'A' + 10);
}

// Where the name that begins at `_start` ends.
[[nodiscard]] std::size_t NameEnd(std::string_view _line, std::size_t _start) noexcept
{
  std::size_t end = _start;
  while (end < _line.size() && (IsLetter(_line[end]) || IsDigit(_line[end])))
  {
    ++end;
  }
  return end;
}

// One escape, after its backslash: \n \0 \\ \" \' or \xNN. Moves `_position` past it.
[[nodiscard]] bool ReadEscape(std::string_view _text, std::size_t& _position, std::uint8_t& _outByte) noexcept
{
  if (_position >= _text.size())
  {
    return false;
  }
  const char escape = _text[_position];
  ++_position;
  switch (escape)
  {
  case 'n':
    _outByte = '\n';
    return true;
  case '0':
    _outByte = 0;
    return true;
  case '\\':
    _outByte = '\\';
    return true;
  case '"':
    _outByte = '"';
    return true;
  case '\'':
    _outByte = '\'';
    return true;
  case 'x':
    if (_position + 2 > _text.size() || !IsHexDigit(_text[_position]) || !IsHexDigit(_text[_position + 1]))
    {
      return false;
    }
    _outByte = static_cast<std::uint8_t>(HexValue(_text[_position]) * 16u + HexValue(_text[_position + 1]));
    _position += 2;
    return true;
  default:
    return false;
  }
}

// A number: 42, -7, 0x2A, 1.5, 1.5f, 2.0e10. `_position` is at its first character and is moved past it.
[[nodiscard]] AssembleFault ReadNumber(std::string_view _line, std::size_t& _position, Token& _outToken) noexcept
{
  const std::size_t start = _position;
  std::size_t end = _position;
  const bool isNegative = _line[end] == '-';
  if (isNegative)
  {
    ++end;
  }
  const std::size_t digitsStart = end;
  const bool isHex = end + 1 < _line.size() && _line[end] == '0' && (_line[end + 1] == 'x' || _line[end + 1] == 'X');
  bool isFloat = false;
  if (isHex)
  {
    end += 2;
    while (end < _line.size() && IsHexDigit(_line[end]))
    {
      ++end;
    }
  }
  else
  {
    while (end < _line.size() && IsDigit(_line[end]))
    {
      ++end;
    }
    // A fraction makes it a floating-point number, and only a number with a fraction may have an exponent.
    if (end + 1 < _line.size() && _line[end] == '.' && IsDigit(_line[end + 1]))
    {
      isFloat = true;
      ++end;
      while (end < _line.size() && IsDigit(_line[end]))
      {
        ++end;
      }
      if (end < _line.size() && (_line[end] == 'e' || _line[end] == 'E'))
      {
        std::size_t exponent = end + 1;
        if (exponent < _line.size() && (_line[exponent] == '+' || _line[exponent] == '-'))
        {
          ++exponent;
        }
        if (exponent >= _line.size() || !IsDigit(_line[exponent]))
        {
          return AssembleFault::BadNumber;
        }
        while (exponent < _line.size() && IsDigit(_line[exponent]))
        {
          ++exponent;
        }
        end = exponent;
      }
    }
  }
  const std::string_view body = _line.substr(start, end - start);
  const bool isFloat32 = isFloat && end < _line.size() && _line[end] == 'f';
  if (isFloat32)
  {
    ++end;
  }
  // A number ends where it ends: `12abc` and `1.5x` are not a number and a name.
  if (end < _line.size() && (IsLetter(_line[end]) || IsDigit(_line[end]) || _line[end] == '.'))
  {
    return AssembleFault::BadNumber;
  }
  _outToken.text = _line.substr(start, end - start);
  _position = end;

  if (isFloat)
  {
    // std::from_chars gives the nearest number, ties to even, on every implementation, so the bits are the same
    // wherever the assembler runs.
    if (isFloat32)
    {
      float value = 0.0F;
      const std::from_chars_result result = std::from_chars(body.data(), body.data() + body.size(), value);
      if (result.ec != std::errc{} || result.ptr != body.data() + body.size())
      {
        return AssembleFault::BadNumber;
      }
      _outToken.kind = TokenKind::Float32;
      _outToken.bits = std::bit_cast<std::uint32_t>(value);
    }
    else
    {
      double value = 0.0;
      const std::from_chars_result result = std::from_chars(body.data(), body.data() + body.size(), value);
      if (result.ec != std::errc{} || result.ptr != body.data() + body.size())
      {
        return AssembleFault::BadNumber;
      }
      _outToken.kind = TokenKind::Float64;
      _outToken.bits = std::bit_cast<std::uint64_t>(value);
    }
    return AssembleFault::None;
  }

  const std::string_view digits =
    isHex ? _line.substr(digitsStart + 2, end - digitsStart - 2) : _line.substr(digitsStart, end - digitsStart);
  std::uint64_t magnitude = 0;
  const std::from_chars_result result = std::from_chars(digits.data(), digits.data() + digits.size(), magnitude, isHex ? 16 : 10);
  if (digits.empty() || result.ec != std::errc{} || result.ptr != digits.data() + digits.size())
  {
    return AssembleFault::BadNumber;
  }
  // The most negative 64-bit number is the least there is.
  if (isNegative && magnitude > 0x8000000000000000u)
  {
    return AssembleFault::BadNumber;
  }
  _outToken.kind = TokenKind::Integer;
  _outToken.isNegative = isNegative && magnitude != 0;
  _outToken.bits = isNegative ? 0u - magnitude : magnitude;
  return AssembleFault::None;
}

} // namespace

bool ParseFloat32(std::string_view _text, std::uint32_t& _outBits) noexcept
{
  if (!_text.empty() && _text.back() == 'f')
  {
    _text.remove_suffix(1);
  }
  float value = 0.0F;
  const std::from_chars_result result = std::from_chars(_text.data(), _text.data() + _text.size(), value);
  if (_text.empty() || result.ec != std::errc{} || result.ptr != _text.data() + _text.size())
  {
    return false;
  }
  _outBits = std::bit_cast<std::uint32_t>(value);
  return true;
}

bool ParseFloat64(std::string_view _text, std::uint64_t& _outBits) noexcept
{
  if (!_text.empty() && _text.back() == 'f')
  {
    _text.remove_suffix(1);
  }
  double value = 0.0;
  const std::from_chars_result result = std::from_chars(_text.data(), _text.data() + _text.size(), value);
  if (_text.empty() || result.ec != std::errc{} || result.ptr != _text.data() + _text.size())
  {
    return false;
  }
  _outBits = std::bit_cast<std::uint64_t>(value);
  return true;
}

bool LooksLikeSlot(std::string_view _name) noexcept
{
  if (_name.size() < 2 || _name[0] != 's')
  {
    return false;
  }
  for (std::size_t index = 1; index < _name.size(); ++index)
  {
    if (!IsDigit(_name[index]))
    {
      return false;
    }
  }
  return true;
}

bool SlotNumberOf(std::string_view _name, std::uint32_t& _outSlot) noexcept
{
  if (!LooksLikeSlot(_name))
  {
    return false;
  }
  const std::string_view digits = _name.substr(1);
  std::uint32_t slot = 0;
  const std::from_chars_result result = std::from_chars(digits.data(), digits.data() + digits.size(), slot);
  if (result.ec != std::errc{} || result.ptr != digits.data() + digits.size() || slot > 65535)
  {
    return false;
  }
  _outSlot = slot;
  return true;
}

bool UnescapeText(std::string_view _text, std::vector<std::uint8_t>& _outBytes) noexcept
{
  std::size_t position = 0;
  while (position < _text.size())
  {
    const char character = _text[position];
    ++position;
    if (character != '\\')
    {
      _outBytes.push_back(static_cast<std::uint8_t>(character));
      continue;
    }
    std::uint8_t byte = 0;
    if (!ReadEscape(_text, position, byte))
    {
      return false;
    }
    _outBytes.push_back(byte);
  }
  return true;
}

AssembleFault LexLine(std::string_view _line, std::vector<Token>& _outTokens) noexcept
{
  _outTokens.clear();
  std::size_t position = 0;
  while (position < _line.size())
  {
    const char character = _line[position];
    if (character == ' ' || character == '\t' || character == '\r')
    {
      ++position;
      continue;
    }
    if (character == ';')
    {
      break;
    }

    Token token{};
    if (IsLetter(character))
    {
      const std::size_t end = NameEnd(_line, position);
      token.kind = TokenKind::Name;
      token.text = _line.substr(position, end - position);
      position = end;
      if (position + 1 < _line.size() && _line[position] == '.' && IsLetter(_line[position + 1]))
      {
        const std::size_t secondEnd = NameEnd(_line, position + 1);
        token.kind = TokenKind::Qualified;
        token.second = _line.substr(position + 1, secondEnd - position - 1);
        position = secondEnd;
      }
    }
    else if (character == '.')
    {
      if (position + 1 >= _line.size() || !IsLetter(_line[position + 1]))
      {
        return AssembleFault::BadCharacter;
      }
      const std::size_t end = NameEnd(_line, position + 1);
      token.kind = TokenKind::Directive;
      token.text = _line.substr(position + 1, end - position - 1);
      position = end;
    }
    else if (IsDigit(character) || (character == '-' && position + 1 < _line.size() && IsDigit(_line[position + 1])))
    {
      const AssembleFault fault = ReadNumber(_line, position, token);
      if (fault != AssembleFault::None)
      {
        return fault;
      }
    }
    else if (character == '\'')
    {
      // One character, or one escape, between two quotes. '' is no character, and a quote itself is written '\''.
      std::size_t inside = position + 1;
      std::uint8_t byte = 0;
      if (inside >= _line.size() || _line[inside] == '\'')
      {
        return AssembleFault::BadString;
      }
      if (_line[inside] == '\\')
      {
        ++inside;
        if (!ReadEscape(_line, inside, byte))
        {
          return AssembleFault::BadString;
        }
      }
      else
      {
        byte = static_cast<std::uint8_t>(_line[inside]);
        ++inside;
      }
      if (inside >= _line.size() || _line[inside] != '\'')
      {
        return AssembleFault::BadString;
      }
      token.kind = TokenKind::Integer;
      token.text = _line.substr(position, inside + 1 - position);
      token.bits = byte;
      position = inside + 1;
    }
    else if (character == '"')
    {
      std::size_t end = position + 1;
      while (end < _line.size() && _line[end] != '"')
      {
        // An escaped character is skipped whole, so that \" does not end the text.
        end += _line[end] == '\\' ? 2u : 1u;
      }
      if (end >= _line.size())
      {
        return AssembleFault::BadString;
      }
      token.kind = TokenKind::Text;
      token.text = _line.substr(position + 1, end - position - 1);
      position = end + 1;
    }
    else
    {
      switch (character)
      {
      case ',':
        token.kind = TokenKind::Comma;
        break;
      case ':':
        token.kind = TokenKind::Colon;
        break;
      case '=':
        token.kind = TokenKind::Equals;
        break;
      case '{':
        token.kind = TokenKind::OpenBrace;
        break;
      case '}':
        token.kind = TokenKind::CloseBrace;
        break;
      case '*':
        token.kind = TokenKind::Star;
        break;
      case '@':
        token.kind = TokenKind::At;
        break;
      default:
        return AssembleFault::BadCharacter;
      }
      token.text = _line.substr(position, 1);
      ++position;
    }
    // A line is as long as the text may be, and a token in the list is far larger than one in the text.
    if (_outTokens.size() == ASSEMBLER_LINE_TOKEN_COUNT_MAX)
    {
      return AssembleFault::TooLarge;
    }
    _outTokens.push_back(token);
  }
  return AssembleFault::None;
}

} // namespace Neuron::Assembler
