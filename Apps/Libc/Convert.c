// Convert.c — the conversions of text to integers, and the absolute values, of stdlib.h (stage 2a), and the same
// conversions of wide text, of wchar.h (stage 3b). The strto* and wcsto* routines clamp on overflow as C says and set
// errno to ERANGE when they do. One reader of digits serves both: a text is read through a unit at a time, which is a
// byte or a wide character.
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <wchar.h>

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

/// The unit at `_index` of a text: a byte as 0 to 255, or a wide character. Neither is ever a digit or white space
/// unless it is ASCII, and a wide character that is not a valid code point is no digit either.
static int UnitAt(const void* _text, bool _isWide, size_t _index)
{
  return _isWide ? ((const wchar_t*)_text)[_index] : ((const unsigned char*)_text)[_index];
}

static unsigned int DigitOf(const void* _text, bool _isWide, size_t _index)
{
  const int unit = UnitAt(_text, _isWide, _index);
  return unit < 0 ? 36u : DigitValue(unit);
}

/// Reads the white space, the sign and the digits of a number, and gives its magnitude: ULLONG_MAX if it does not fit,
/// with `*_overflow` set. `*_consumed` is how many units were read, which is 0 if there are no digits, and the magnitude
/// is 0 then.
static unsigned long long ReadMagnitude(const void* _text, bool _isWide, size_t* _consumed, int _base, bool* _negative, bool* _overflow)
{
  *_negative = false;
  *_overflow = false;
  *_consumed = 0;
  if (_base == 1 || _base < 0 || _base > 36)
  {
    return 0;
  }

  size_t at = 0;
  while (isspace(UnitAt(_text, _isWide, at)))
  {
    ++at;
  }
  const int sign = UnitAt(_text, _isWide, at);
  if (sign == '-' || sign == '+')
  {
    *_negative = sign == '-';
    ++at;
  }

  unsigned int base = (unsigned int)_base;
  const int first = UnitAt(_text, _isWide, at);
  const int second = UnitAt(_text, _isWide, at + (first == 0 ? 0 : 1));
  // A prefix counts only when a digit of its base follows, so "0x" alone is the number 0 and the x is left over. The
  // look-ahead stops at the end of the text, which is never a digit.
  if (first == '0' && (second == 'x' || second == 'X') && (base == 0 || base == 16) && DigitOf(_text, _isWide, at + 2) < 16u)
  {
    base = 16;
    at += 2;
  }
  else if (first == '0' && (second == 'b' || second == 'B') && (base == 0 || base == 2) && DigitOf(_text, _isWide, at + 2) < 2u)
  {
    base = 2;
    at += 2;
  }
  else if (base == 0)
  {
    base = first == '0' ? 8u : 10u;
  }

  unsigned long long magnitude = 0;
  bool anyDigit = false;
  for (;; ++at)
  {
    const unsigned int digit = DigitOf(_text, _isWide, at);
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
  *_consumed = at;
  return *_overflow ? ULLONG_MAX : magnitude;
}

/// strtoull and wcstoull: the value, and how many units were read.
static unsigned long long ToUnsigned(const void* _text, bool _isWide, size_t* _consumed, int _base)
{
  bool negative;
  bool overflow;
  const unsigned long long magnitude = ReadMagnitude(_text, _isWide, _consumed, _base, &negative, &overflow);
  if (overflow)
  {
    errno = ERANGE;
    return ULLONG_MAX;
  }
  return negative ? 0ULL - magnitude : magnitude;
}

/// strtoll and wcstoll.
static long long ToSigned(const void* _text, bool _isWide, size_t* _consumed, int _base)
{
  bool negative;
  bool overflow;
  const unsigned long long magnitude = ReadMagnitude(_text, _isWide, _consumed, _base, &negative, &overflow);
  if (negative)
  {
    if (overflow || magnitude > NC_LIBC_NEGATIVE_LIMIT)
    {
      errno = ERANGE;
      return LLONG_MIN;
    }
    return magnitude == NC_LIBC_NEGATIVE_LIMIT ? LLONG_MIN : -(long long)magnitude;
  }
  if (overflow || magnitude > (unsigned long long)LLONG_MAX)
  {
    errno = ERANGE;
    return LLONG_MAX;
  }
  return (long long)magnitude;
}

unsigned long long strtoull(const char* restrict _text, char** restrict _end, int _base)
{
  size_t consumed;
  const unsigned long long value = ToUnsigned(_text, false, &consumed, _base);
  if (_end != NULL)
  {
    *_end = (char*)_text + consumed;
  }
  return value;
}

unsigned long strtoul(const char* restrict _text, char** restrict _end, int _base)
{
  return (unsigned long)strtoull(_text, _end, _base);
}

long long strtoll(const char* restrict _text, char** restrict _end, int _base)
{
  size_t consumed;
  const long long value = ToSigned(_text, false, &consumed, _base);
  if (_end != NULL)
  {
    *_end = (char*)_text + consumed;
  }
  return value;
}

long strtol(const char* restrict _text, char** restrict _end, int _base)
{
  return (long)strtoll(_text, _end, _base);
}

unsigned long long wcstoull(const wchar_t* restrict _text, wchar_t** restrict _end, int _base)
{
  size_t consumed;
  const unsigned long long value = ToUnsigned(_text, true, &consumed, _base);
  if (_end != NULL)
  {
    *_end = (wchar_t*)_text + consumed;
  }
  return value;
}

unsigned long wcstoul(const wchar_t* restrict _text, wchar_t** restrict _end, int _base)
{
  return (unsigned long)wcstoull(_text, _end, _base);
}

long long wcstoll(const wchar_t* restrict _text, wchar_t** restrict _end, int _base)
{
  size_t consumed;
  const long long value = ToSigned(_text, true, &consumed, _base);
  if (_end != NULL)
  {
    *_end = (wchar_t*)_text + consumed;
  }
  return value;
}

long wcstol(const wchar_t* restrict _text, wchar_t** restrict _end, int _base)
{
  return (long)wcstoll(_text, _end, _base);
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
