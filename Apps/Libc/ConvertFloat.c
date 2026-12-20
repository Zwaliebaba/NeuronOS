// ConvertFloat.c — the conversions of text to floating point of stdlib.h (stage 2b): strtod, strtof, strtold and atof
// (C23 7.24.1.5). The text is read once, into digits or into a mantissa, and Decimal.c rounds it once to the format
// asked for, so a float is never made by way of a double. They set errno to ERANGE where glibc's do, which is when the
// result is infinity from a finite number, and when it is zero or a subnormal number that is not the value read.
#include <ctype.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "NcLibc.h"

/// What a prefix of the text turned out to be.
typedef enum FloatKind : uint32_t
{
  FloatKindNone,    // no conversion
  FloatKindDecimal, // digits, an exponent of ten
  FloatKindHex,     // a mantissa, an exponent of two
  FloatKindInfinity,
  FloatKindNan
} FloatKind;

typedef struct ParsedFloat ParsedFloat;

struct ParsedFloat
{
  FloatKind kind;
  bool isNegative;
  const char* end; // the first character after what was converted
  // FloatKindDecimal: the value is 0.digits x 10^exponent. The digits are as many as Decimal.c takes, and the last of a
  // number that had more is the '1' that stands for the rest.
  char digits[NC_LIBC_DECIMAL_DIGITS_MAX];
  int digitCount;
  int exponent;
  // FloatKindHex: the value is mantissa x 2^binaryExponent, and a little more if isSticky.
  uint64_t mantissa;
  bool isSticky;
  int binaryExponent;
};

constexpr uint64_t NC_LIBC_DOUBLE_INFINITY_BITS = 0x7FF0000000000000ULL;
constexpr uint64_t NC_LIBC_DOUBLE_NAN_BITS = 0x7FF8000000000000ULL;
constexpr uint64_t NC_LIBC_DOUBLE_SIGN_BIT = 0x8000000000000000ULL;
constexpr uint32_t NC_LIBC_FLOAT_INFINITY_BITS = 0x7F800000u;
constexpr uint32_t NC_LIBC_FLOAT_NAN_BITS = 0x7FC00000u;
constexpr uint32_t NC_LIBC_FLOAT_SIGN_BIT = 0x80000000u;

/// The most digits kept of a number, one less than the most Decimal.c takes, so that the '1' for what was left out has
/// room.
constexpr int NC_LIBC_DIGITS_KEPT = NC_LIBC_DECIMAL_DIGITS_MAX - 1;

/// An exponent written in the text counts up to this and no further, which is far beyond any that matters, and it
/// keeps the arithmetic on it from overflowing.
constexpr long long NC_LIBC_EXPONENT_WRITTEN_MAX = 100000000;

/// The exponent handed on is cut to this: the digits that came with it are fewer than the text is long, and a number
/// is infinite or zero long before.
constexpr long long NC_LIBC_EXPONENT_MAX = 100000;

/// Whether the text at `*_at` is `_word`, in any case, and then `*_at` is after it.
static bool MatchWord(const char** _at, const char* _word)
{
  const char* at = *_at;
  for (; *_word != 0; ++_word, ++at)
  {
    if (tolower((unsigned char)*at) != *_word)
    {
      return false;
    }
  }
  *_at = at;
  return true;
}

static unsigned int HexValue(int _character)
{
  if (_character >= '0' && _character <= '9')
  {
    return (unsigned int)(_character - '0');
  }
  return (unsigned int)(tolower(_character) - 'a') + 10u;
}

/// Reads an optional sign and the decimal digits after it, for an exponent. Where there are none, `*_at` stays.
static long long ReadExponent(const char** _at)
{
  const char* at = *_at;
  bool isNegative = false;
  if (*at == '-' || *at == '+')
  {
    isNegative = *at == '-';
    ++at;
  }
  if (!isdigit((unsigned char)*at))
  {
    return 0;
  }
  long long value = 0;
  for (; isdigit((unsigned char)*at); ++at)
  {
    if (value < NC_LIBC_EXPONENT_WRITTEN_MAX)
    {
      value = value * 10 + (*at - '0');
    }
  }
  *_at = at;
  return isNegative ? -value : value;
}

static long long ClampExponent(long long _exponent)
{
  if (_exponent > NC_LIBC_EXPONENT_MAX)
  {
    return NC_LIBC_EXPONENT_MAX;
  }
  if (_exponent < -NC_LIBC_EXPONENT_MAX)
  {
    return -NC_LIBC_EXPONENT_MAX;
  }
  return _exponent;
}

/// Decimal digits with an optional point, and an optional exponent, from `_at`. False if there is not a digit.
static bool ParseDecimal(const char* _at, ParsedFloat* _out)
{
  bool isPointSeen = false;
  bool isDigitSeen = false;
  bool isStarted = false;
  bool isLeftOut = false;
  long long integerDigits = 0;
  long long fractionZeros = 0;
  int count = 0;
  for (;; ++_at)
  {
    const char character = *_at;
    if (character == '.')
    {
      if (isPointSeen)
      {
        break;
      }
      isPointSeen = true;
      continue;
    }
    if (character < '0' || character > '9')
    {
      break;
    }
    isDigitSeen = true;
    if (!isStarted)
    {
      if (character == '0')
      {
        if (isPointSeen)
        {
          ++fractionZeros;
        }
        continue;
      }
      isStarted = true;
    }
    if (!isPointSeen)
    {
      ++integerDigits;
    }
    if (count < NC_LIBC_DIGITS_KEPT)
    {
      _out->digits[count] = character;
      ++count;
    }
    else if (character != '0')
    {
      isLeftOut = true;
    }
  }
  if (!isDigitSeen)
  {
    return false;
  }
  long long exponent = integerDigits - fractionZeros;
  if (*_at == 'e' || *_at == 'E')
  {
    const char* after = _at + 1;
    const long long written = ReadExponent(&after);
    if (after != _at + 1)
    {
      exponent += written;
      _at = after;
    }
  }
  if (isLeftOut)
  {
    _out->digits[count] = '1';
    ++count;
  }
  else
  {
    while (count > 0 && _out->digits[count - 1] == '0')
    {
      --count;
    }
  }
  _out->kind = FloatKindDecimal;
  _out->digitCount = count;
  _out->exponent = (int)ClampExponent(exponent);
  _out->end = _at;
  return true;
}

/// Hexadecimal digits with an optional point, and an optional exponent of two, from `_at`, which is after the "0x" and
/// has a hexadecimal digit, or a point and one, at its start. The first 64 bits are the mantissa, the rest only tell
/// whether it is exact.
static void ParseHex(const char* _at, ParsedFloat* _out)
{
  uint64_t mantissa = 0;
  bool isSticky = false;
  bool isPointSeen = false;
  long long exponent = 0;
  for (;; ++_at)
  {
    const char character = *_at;
    if (character == '.')
    {
      if (isPointSeen)
      {
        break;
      }
      isPointSeen = true;
      continue;
    }
    if (!isxdigit((unsigned char)character))
    {
      break;
    }
    const unsigned int digit = HexValue((unsigned char)character);
    if ((mantissa >> 60) == 0)
    {
      mantissa = (mantissa << 4) | digit;
      if (isPointSeen)
      {
        exponent -= 4;
      }
    }
    else
    {
      if (!isPointSeen)
      {
        exponent += 4;
      }
      if (digit != 0)
      {
        isSticky = true;
      }
    }
  }
  if (*_at == 'p' || *_at == 'P')
  {
    const char* after = _at + 1;
    const long long written = ReadExponent(&after);
    if (after != _at + 1)
    {
      exponent += written;
      _at = after;
    }
  }
  _out->kind = FloatKindHex;
  _out->mantissa = mantissa;
  _out->isSticky = isSticky;
  _out->binaryExponent = (int)ClampExponent(exponent);
  _out->end = _at;
}

/// Reads the longest prefix of `_text` that is a floating number as C reads one: white space, a sign, and a decimal or
/// hexadecimal number, or INF, INFINITY, NAN or NAN(n-char-sequence) in any case.
static void ParseFloat(const char* _text, ParsedFloat* _out)
{
  _out->kind = FloatKindNone;
  _out->isNegative = false;
  _out->end = _text;
  _out->digitCount = 0;
  _out->exponent = 0;
  _out->mantissa = 0;
  _out->isSticky = false;
  _out->binaryExponent = 0;

  const char* at = _text;
  while (isspace((unsigned char)*at))
  {
    ++at;
  }
  bool isNegative = false;
  if (*at == '-' || *at == '+')
  {
    isNegative = *at == '-';
    ++at;
  }

  const char* word = at;
  if (MatchWord(&word, "inf"))
  {
    const char* rest = word;
    if (MatchWord(&rest, "inity"))
    {
      word = rest;
    }
    _out->kind = FloatKindInfinity;
    _out->isNegative = isNegative;
    _out->end = word;
    return;
  }
  word = at;
  if (MatchWord(&word, "nan"))
  {
    // An n-char-sequence in parentheses is part of it, and without the closing parenthesis it is not.
    const char* rest = word;
    if (*rest == '(')
    {
      ++rest;
      while (isalnum((unsigned char)*rest) || *rest == '_')
      {
        ++rest;
      }
      if (*rest == ')')
      {
        word = rest + 1;
      }
    }
    _out->kind = FloatKindNan;
    _out->isNegative = isNegative;
    _out->end = word;
    return;
  }

  _out->isNegative = isNegative;
  if (at[0] == '0' && (at[1] == 'x' || at[1] == 'X') &&
      (isxdigit((unsigned char)at[2]) || (at[2] == '.' && isxdigit((unsigned char)at[3]))))
  {
    ParseHex(at + 2, _out);
    return;
  }
  if (!ParseDecimal(at, _out))
  {
    _out->isNegative = false;
  }
}

double strtod(const char* restrict _text, char** restrict _end)
{
  ParsedFloat parsed;
  ParseFloat(_text, &parsed);
  if (_end != NULL)
  {
    *_end = (char*)parsed.end;
  }
  double value = 0.0;
  bool isOutOfRange = false;
  uint64_t bits;
  switch (parsed.kind)
  {
  case FloatKindDecimal:
    value = NcLibcDecimalToDoubleWithRange(parsed.digits, parsed.digitCount, parsed.exponent, parsed.isNegative, &isOutOfRange);
    break;
  case FloatKindHex:
    value = NcLibcBinaryToDoubleWithRange(parsed.mantissa, parsed.isSticky, parsed.binaryExponent, parsed.isNegative, &isOutOfRange);
    break;
  case FloatKindInfinity:
  case FloatKindNan:
    bits = parsed.kind == FloatKindInfinity ? NC_LIBC_DOUBLE_INFINITY_BITS : NC_LIBC_DOUBLE_NAN_BITS;
    if (parsed.isNegative)
    {
      bits |= NC_LIBC_DOUBLE_SIGN_BIT;
    }
    memcpy(&value, &bits, sizeof value);
    break;
  default:
    break;
  }
  if (isOutOfRange)
  {
    errno = ERANGE;
  }
  return value;
}

float strtof(const char* restrict _text, char** restrict _end)
{
  ParsedFloat parsed;
  ParseFloat(_text, &parsed);
  if (_end != NULL)
  {
    *_end = (char*)parsed.end;
  }
  float value = 0.0f;
  bool isOutOfRange = false;
  uint32_t bits;
  switch (parsed.kind)
  {
  case FloatKindDecimal:
    value = NcLibcDecimalToFloatWithRange(parsed.digits, parsed.digitCount, parsed.exponent, parsed.isNegative, &isOutOfRange);
    break;
  case FloatKindHex:
    value = NcLibcBinaryToFloatWithRange(parsed.mantissa, parsed.isSticky, parsed.binaryExponent, parsed.isNegative, &isOutOfRange);
    break;
  case FloatKindInfinity:
  case FloatKindNan:
    bits = parsed.kind == FloatKindInfinity ? NC_LIBC_FLOAT_INFINITY_BITS : NC_LIBC_FLOAT_NAN_BITS;
    if (parsed.isNegative)
    {
      bits |= NC_LIBC_FLOAT_SIGN_BIT;
    }
    memcpy(&value, &bits, sizeof value);
    break;
  default:
    break;
  }
  if (isOutOfRange)
  {
    errno = ERANGE;
  }
  return value;
}

long double strtold(const char* restrict _text, char** restrict _end)
{
  return strtod(_text, _end);
}

double atof(const char* _text)
{
  return strtod(_text, NULL);
}
