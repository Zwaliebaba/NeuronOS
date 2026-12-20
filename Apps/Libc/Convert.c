// Convert.c — the conversions of text to integers, and the absolute values, of stdlib.h (stage 2a). The strto* routines
// clamp on overflow as C says. They do not set errno, which this library does not have yet.
#include <ctype.h>
#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>

// The magnitude of LONG_MIN and of LLONG_MIN, which is one more than their largest values.
constexpr unsigned long long NC_LIBC_NEGATIVE_LIMIT = 9223372036854775808ULL;

/// The value of a digit in any base up to 36, or 36 if the character is not a digit at all.
static unsigned int DigitValue(int _character)
{
  if (_character >= '0' && _character <= '9')
  {
    return (unsigned int)(_character - '0');
  }
  if (_character >= 'a' && _character <= 'z')
  {
    return (unsigned int)(_character - 'a') + 10u;
  }
  if (_character >= 'A' && _character <= 'Z')
  {
    return (unsigned int)(_character - 'A') + 10u;
  }
  return 36u;
}

/// Reads the white space, the sign and the digits of a number, and gives its magnitude: ULLONG_MAX if it does not fit,
/// with `*_overflow` set. With no digits, `*_end` is `_text` and the magnitude is 0.
static unsigned long long ReadMagnitude(const char* _text, char** _end, int _base, bool* _negative, bool* _overflow)
{
  *_negative = false;
  *_overflow = false;
  if (_end != NULL)
  {
    *_end = (char*)_text;
  }
  if (_base == 1 || _base < 0 || _base > 36)
  {
    return 0;
  }

  const char* at = _text;
  while (isspace((unsigned char)*at))
  {
    ++at;
  }
  if (*at == '-' || *at == '+')
  {
    *_negative = *at == '-';
    ++at;
  }

  unsigned int base = (unsigned int)_base;
  // A prefix counts only when a digit of its base follows, so "0x" alone is the number 0 and the x is left over.
  if (at[0] == '0' && (at[1] == 'x' || at[1] == 'X') && (base == 0 || base == 16) && DigitValue((unsigned char)at[2]) < 16u)
  {
    base = 16;
    at += 2;
  }
  else if (at[0] == '0' && (at[1] == 'b' || at[1] == 'B') && (base == 0 || base == 2) && DigitValue((unsigned char)at[2]) < 2u)
  {
    base = 2;
    at += 2;
  }
  else if (base == 0)
  {
    base = at[0] == '0' ? 8u : 10u;
  }

  unsigned long long magnitude = 0;
  bool anyDigit = false;
  for (;; ++at)
  {
    const unsigned int digit = DigitValue((unsigned char)*at);
    if (digit >= base)
    {
      break;
    }
    anyDigit = true;
    if (magnitude > (ULLONG_MAX - digit) / base)
    {
      *_overflow = true;
    }
    else
    {
      magnitude = magnitude * base + digit;
    }
  }
  if (!anyDigit)
  {
    *_negative = false;
    return 0;
  }
  if (_end != NULL)
  {
    *_end = (char*)at;
  }
  return *_overflow ? ULLONG_MAX : magnitude;
}

unsigned long long strtoull(const char* restrict _text, char** restrict _end, int _base)
{
  bool negative;
  bool overflow;
  const unsigned long long magnitude = ReadMagnitude(_text, _end, _base, &negative, &overflow);
  if (overflow)
  {
    return ULLONG_MAX;
  }
  return negative ? 0ULL - magnitude : magnitude;
}

unsigned long strtoul(const char* restrict _text, char** restrict _end, int _base)
{
  return (unsigned long)strtoull(_text, _end, _base);
}

long long strtoll(const char* restrict _text, char** restrict _end, int _base)
{
  bool negative;
  bool overflow;
  const unsigned long long magnitude = ReadMagnitude(_text, _end, _base, &negative, &overflow);
  if (negative)
  {
    if (overflow || magnitude > NC_LIBC_NEGATIVE_LIMIT)
    {
      return LLONG_MIN;
    }
    return magnitude == NC_LIBC_NEGATIVE_LIMIT ? LLONG_MIN : -(long long)magnitude;
  }
  if (overflow || magnitude > (unsigned long long)LLONG_MAX)
  {
    return LLONG_MAX;
  }
  return (long long)magnitude;
}

long strtol(const char* restrict _text, char** restrict _end, int _base)
{
  return (long)strtoll(_text, _end, _base);
}

int atoi(const char* _text)
{
  return (int)strtol(_text, NULL, 10);
}

long atol(const char* _text)
{
  return strtol(_text, NULL, 10);
}

long long atoll(const char* _text)
{
  return strtoll(_text, NULL, 10);
}

// The absolute value of the most negative number does not fit, and C leaves it undefined: these give it back unchanged.
int abs(int _value)
{
  if (_value >= 0 || _value == INT_MIN)
  {
    return _value;
  }
  return -_value;
}

long labs(long _value)
{
  if (_value >= 0 || _value == LONG_MIN)
  {
    return _value;
  }
  return -_value;
}

long long llabs(long long _value)
{
  if (_value >= 0 || _value == LLONG_MIN)
  {
    return _value;
  }
  return -_value;
}
