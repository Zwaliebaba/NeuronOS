// Format.c — printf and its kind (stdio.h, stages 2a and 2b): the conversions of integers, characters, strings,
// pointers and floating numbers (C23 7.23.6.1). A floating number is printed from its exact value, rounded once to
// nearest with ties to even, so its digits are the ones glibc prints.
#include <limits.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "NcLibc.h"

/// Where formatted text goes: a stream, or a buffer of `capacity` bytes that keeps what fits and a null after it.
typedef struct NcLibcSink NcLibcSink;

struct NcLibcSink
{
  FILE* stream;
  char* buffer;
  size_t capacity;
  size_t count; // every byte the format produced, whether or not it fit
  bool failed;  // a stream refused a byte
};

typedef enum NcLibcLength : uint32_t
{
  NcLibcLengthNone,
  NcLibcLengthChar,
  NcLibcLengthShort,
  NcLibcLengthLong,
  NcLibcLengthLongLong,
  NcLibcLengthMax,
  NcLibcLengthSize,
  NcLibcLengthDifference,
  NcLibcLengthLongDouble
} NcLibcLength;

/// One conversion specification, as it was written.
typedef struct NcLibcSpec NcLibcSpec;

struct NcLibcSpec
{
  bool isLeft;      // `-`
  bool isPlus;      // `+`
  bool isSpace;     // ` `
  bool isAlternate; // `#`
  bool isZero;      // `0`
  int width;        // zero when none
  int precision;    // -1 when none
  NcLibcLength length;
};

static void Put(NcLibcSink* _sink, char _character)
{
  if (_sink->stream != NULL)
  {
    if (!_sink->failed && fputc((unsigned char)_character, _sink->stream) == EOF)
    {
      _sink->failed = true;
    }
  }
  else if (_sink->capacity != 0 && _sink->count < _sink->capacity - 1)
  {
    _sink->buffer[_sink->count] = _character;
  }
  ++_sink->count;
}

static void PutRepeated(NcLibcSink* _sink, char _character, int _count)
{
  for (int index = 0; index < _count; ++index)
  {
    Put(_sink, _character);
  }
}

/// Reads a run of digits as a width or a precision, which stops growing at INT_MAX.
static int ReadCount(const char** _format)
{
  int value = 0;
  while (**_format >= '0' && **_format <= '9')
  {
    const int digit = **_format - '0';
    value = value > (INT_MAX - digit) / 10 ? INT_MAX : value * 10 + digit;
    ++*_format;
  }
  return value;
}

static unsigned long long ReadUnsigned(va_list* _list, NcLibcLength _length)
{
  switch (_length)
  {
  case NcLibcLengthChar:
    return (unsigned char)va_arg(*_list, unsigned int);
  case NcLibcLengthShort:
    return (unsigned short)va_arg(*_list, unsigned int);
  case NcLibcLengthLong:
    return va_arg(*_list, unsigned long);
  case NcLibcLengthLongLong:
    return va_arg(*_list, unsigned long long);
  case NcLibcLengthMax:
    return va_arg(*_list, uintmax_t);
  case NcLibcLengthSize:
    return va_arg(*_list, size_t);
  case NcLibcLengthDifference:
    return (unsigned long long)va_arg(*_list, ptrdiff_t);
  case NcLibcLengthNone:
  case NcLibcLengthLongDouble: // `L` is for the floating conversions; with this one C defines nothing
    break;
  }
  return va_arg(*_list, unsigned int);
}

static long long ReadSigned(va_list* _list, NcLibcLength _length)
{
  switch (_length)
  {
  case NcLibcLengthChar:
    return (signed char)va_arg(*_list, int);
  case NcLibcLengthShort:
    return (short)va_arg(*_list, int);
  case NcLibcLengthLong:
    return va_arg(*_list, long);
  case NcLibcLengthLongLong:
    return va_arg(*_list, long long);
  case NcLibcLengthMax:
    return va_arg(*_list, intmax_t);
  case NcLibcLengthSize:
    return (long long)va_arg(*_list, size_t);
  case NcLibcLengthDifference:
    return va_arg(*_list, ptrdiff_t);
  case NcLibcLengthNone:
  case NcLibcLengthLongDouble: // `L` is for the floating conversions; with this one C defines nothing
    break;
  }
  return va_arg(*_list, int);
}

/// Writes text padded to the width: `_prefix`, then zeros up to `_zeroCount`, then `_text` of `_length` bytes.
static void PutField(NcLibcSink* _sink, const NcLibcSpec* _spec, const char* _prefix, int _zeroCount, const char* _text, int _length)
{
  int prefixLength = 0;
  while (_prefix[prefixLength] != 0)
  {
    ++prefixLength;
  }
  const int used = prefixLength + _zeroCount + _length;
  const int padding = _spec->width > used ? _spec->width - used : 0;
  if (!_spec->isLeft)
  {
    PutRepeated(_sink, ' ', padding);
  }
  for (int index = 0; index < prefixLength; ++index)
  {
    Put(_sink, _prefix[index]);
  }
  PutRepeated(_sink, '0', _zeroCount);
  for (int index = 0; index < _length; ++index)
  {
    Put(_sink, _text[index]);
  }
  if (_spec->isLeft)
  {
    PutRepeated(_sink, ' ', padding);
  }
}

/// An integer conversion: `_magnitude` in `_base`, with the sign or prefix already chosen.
static void PutInteger(NcLibcSink* _sink, const NcLibcSpec* _spec, unsigned long long _magnitude, unsigned int _base, bool _isUpper,
                       const char* _prefix)
{
  const char* digitsOf = _isUpper ? "0123456789ABCDEF" : "0123456789abcdef";
  char digits[64];
  int length = 0;
  unsigned long long left = _magnitude;
  while (left != 0)
  {
    digits[sizeof digits - 1 - (size_t)length] = digitsOf[left % _base];
    left /= _base;
    ++length;
  }
  // A precision is the least number of digits; with none, it is 1, and a precision of 0 prints no digits for 0.
  const int precision = _spec->precision < 0 ? 1 : _spec->precision;
  int zeroCount = precision > length ? precision - length : 0;
  if (_base == 8 && _spec->isAlternate && zeroCount == 0 && (length == 0 || digits[sizeof digits - (size_t)length] != '0'))
  {
    zeroCount = 1; // `#o` makes the first digit a zero
  }
  if (_spec->isZero && !_spec->isLeft && _spec->precision < 0)
  {
    int prefixLength = 0;
    while (_prefix[prefixLength] != 0)
    {
      ++prefixLength;
    }
    const int used = prefixLength + zeroCount + length;
    if (_spec->width > used)
    {
      zeroCount += _spec->width - used;
    }
  }
  PutField(_sink, _spec, _prefix, zeroCount, digits + sizeof digits - (size_t)length, length);
}

constexpr uint64_t NC_LIBC_FORMAT_SIGN_BIT = 0x8000000000000000ULL;
constexpr uint64_t NC_LIBC_FORMAT_INFINITY_BITS = 0x7FF0000000000000ULL;
constexpr uint64_t NC_LIBC_FORMAT_FRACTION_MASK = 0x000FFFFFFFFFFFFFULL;
constexpr int NC_LIBC_FORMAT_HEX_DIGITS = 13; // of a double's fraction

/// A floating number laid out as text: the prefix, then the integer part's digits, a point, the fraction's digits, and
/// the exponent. The digits are `digits`' from index `integerFirst` on, counted from the first, and an index below 0 or
/// past `digitCount` is a '0'. Counts are long long, since a precision may be as large as INT_MAX.
typedef struct NcLibcFloatText NcLibcFloatText;

struct NcLibcFloatText
{
  char prefix[4]; // the sign, and 0x for %a
  const char* digits;
  long long digitCount;
  long long integerFirst;
  long long integerCount;
  bool hasPoint;
  long long fractionCount; // following the integer part's
  char exponent[8];        // "e+05", "p-1022", or nothing
};

static char DigitOfText(const NcLibcFloatText* _text, long long _index)
{
  return _index >= 0 && _index < _text->digitCount ? _text->digits[_index] : '0';
}

/// Writes a laid-out number padded to the width. The `0` flag pads with zeros after the prefix.
static void PutFloatText(NcLibcSink* _sink, const NcLibcSpec* _spec, const NcLibcFloatText* _text)
{
  const long long prefixLength = (long long)strlen(_text->prefix);
  const long long exponentLength = (long long)strlen(_text->exponent);
  const long long used = prefixLength + _text->integerCount + (_text->hasPoint ? 1 : 0) + _text->fractionCount + exponentLength;
  const int padding = _spec->width > used ? (int)(_spec->width - used) : 0;
  const bool isZeroPadded = _spec->isZero && !_spec->isLeft;
  if (!_spec->isLeft && !isZeroPadded)
  {
    PutRepeated(_sink, ' ', padding);
  }
  for (long long index = 0; index < prefixLength; ++index)
  {
    Put(_sink, _text->prefix[index]);
  }
  if (isZeroPadded)
  {
    PutRepeated(_sink, '0', padding);
  }
  for (long long index = 0; index < _text->integerCount; ++index)
  {
    Put(_sink, DigitOfText(_text, _text->integerFirst + index));
  }
  if (_text->hasPoint)
  {
    Put(_sink, '.');
  }
  for (long long index = 0; index < _text->fractionCount; ++index)
  {
    Put(_sink, DigitOfText(_text, _text->integerFirst + _text->integerCount + index));
  }
  for (long long index = 0; index < exponentLength; ++index)
  {
    Put(_sink, _text->exponent[index]);
  }
  if (_spec->isLeft)
  {
    PutRepeated(_sink, ' ', padding);
  }
}

/// `_letter`, the exponent's sign, and its digits, at least `_digitsMin` of them.
static void WriteExponent(char* _out, char _letter, int _exponent, int _digitsMin)
{
  int at = 0;
  _out[at] = _letter;
  ++at;
  _out[at] = _exponent < 0 ? '-' : '+';
  ++at;
  const int magnitude = _exponent < 0 ? -_exponent : _exponent;
  char reversed[6];
  int length = 0;
  for (int left = magnitude; left != 0 || length < _digitsMin; left /= 10)
  {
    reversed[length] = (char)('0' + left % 10);
    ++length;
  }
  while (length > 0)
  {
    --length;
    _out[at] = reversed[length];
    ++at;
  }
  _out[at] = 0;
}

/// Lays out `_decimal` with `_fractionCount` digits after the point, as %f does: the integer part is at least one
/// digit.
static void LayOutFixed(NcLibcFloatText* _text, const NcLibcDecimal* _decimal, long long _fractionCount, bool _isAlternate)
{
  const long long integerCount = _decimal->exponent > 1 ? _decimal->exponent : 1;
  _text->digits = _decimal->digits;
  _text->digitCount = _decimal->count;
  _text->integerFirst = _decimal->exponent - integerCount;
  _text->integerCount = integerCount;
  _text->fractionCount = _fractionCount;
  _text->hasPoint = _fractionCount > 0 || _isAlternate;
}

/// Lays out `_decimal` as one digit, a point and `_fractionCount` digits, and the exponent, as %e does.
static void LayOutScientific(NcLibcFloatText* _text, const NcLibcDecimal* _decimal, long long _fractionCount, bool _isAlternate,
                             bool _isUpper)
{
  _text->digits = _decimal->digits;
  _text->digitCount = _decimal->count;
  _text->integerFirst = 0;
  _text->integerCount = 1;
  _text->fractionCount = _fractionCount;
  _text->hasPoint = _fractionCount > 0 || _isAlternate;
  WriteExponent(_text->exponent, _isUpper ? 'E' : 'e', _decimal->count == 0 ? 0 : _decimal->exponent - 1, 2);
}

/// %a: the leading digit, 1 or 0 for a subnormal number, and the fraction in hexadecimal, rounded to the precision
/// to nearest with ties to even. A rounding that carries makes the leading digit 2, as glibc prints it.
static void LayOutHexadecimal(NcLibcFloatText* _text, char* _digits, uint64_t _bits, int _precision, bool _isAlternate, bool _isUpper)
{
  const char* digitsOf = _isUpper ? "0123456789ABCDEF" : "0123456789abcdef";
  const uint64_t field = (_bits >> 52) & 0x7FFu;
  uint64_t fraction = _bits & NC_LIBC_FORMAT_FRACTION_MASK;
  unsigned int leading = field == 0 ? 0u : 1u;
  const int exponent = field == 0 ? (fraction == 0 ? 0 : -1022) : (int)field - 1023;
  int shown = NC_LIBC_FORMAT_HEX_DIGITS;
  if (_precision < 0)
  {
    while (shown > 0 && ((fraction >> (unsigned int)(4 * (NC_LIBC_FORMAT_HEX_DIGITS - shown))) & 0xFu) == 0)
    {
      --shown;
    }
  }
  else if (_precision < NC_LIBC_FORMAT_HEX_DIGITS)
  {
    shown = _precision;
    const unsigned int dropped = (unsigned int)(4 * (NC_LIBC_FORMAT_HEX_DIGITS - _precision));
    const uint64_t rest = fraction & ((1ULL << dropped) - 1u);
    const uint64_t half = 1ULL << (dropped - 1u);
    fraction >>= dropped;
    const bool isOdd = (_precision == 0 ? leading : (unsigned int)fraction) % 2u != 0;
    if (rest > half || (rest == half && isOdd))
    {
      ++fraction;
      if (_precision == 0 || (fraction >> (unsigned int)(4 * _precision)) != 0)
      {
        ++leading;
        fraction = 0;
      }
    }
  }
  _digits[0] = digitsOf[leading];
  const int kept = shown < NC_LIBC_FORMAT_HEX_DIGITS ? shown : NC_LIBC_FORMAT_HEX_DIGITS;
  const int fractionDigits = _precision >= 0 && _precision < NC_LIBC_FORMAT_HEX_DIGITS ? _precision : NC_LIBC_FORMAT_HEX_DIGITS;
  for (int index = 0; index < kept; ++index)
  {
    _digits[1 + index] = digitsOf[(fraction >> (unsigned int)(4 * (fractionDigits - 1 - index))) & 0xFu];
  }
  _text->digits = _digits;
  _text->digitCount = 1 + kept;
  _text->integerFirst = 0;
  _text->integerCount = 1;
  _text->fractionCount = _precision < 0 ? shown : _precision;
  _text->hasPoint = _text->fractionCount > 0 || _isAlternate;
  WriteExponent(_text->exponent, _isUpper ? 'P' : 'p', exponent, 1);
}

/// One of the floating conversions, f F e E g G a A.
static void PutFloating(NcLibcSink* _sink, const NcLibcSpec* _spec, double _value, char _conversion)
{
  uint64_t bits = 0;
  memcpy(&bits, &_value, sizeof bits);
  const bool isUpper = _conversion == 'F' || _conversion == 'E' || _conversion == 'G' || _conversion == 'A';
  const char* sign = (bits & NC_LIBC_FORMAT_SIGN_BIT) != 0 ? "-" : _spec->isPlus ? "+" : _spec->isSpace ? " " : "";
  const uint64_t magnitudeBits = bits & ~NC_LIBC_FORMAT_SIGN_BIT;
  if (magnitudeBits >= NC_LIBC_FORMAT_INFINITY_BITS)
  {
    const char* word = magnitudeBits == NC_LIBC_FORMAT_INFINITY_BITS ? (isUpper ? "INF" : "inf") : (isUpper ? "NAN" : "nan");
    PutField(_sink, _spec, sign, 0, word, 3);
    return;
  }
  double magnitude = 0;
  memcpy(&magnitude, &magnitudeBits, sizeof magnitude);

  NcLibcFloatText text = {};
  strcpy(text.prefix, sign);
  // The precision, with C's default of 6; one past INT_MAX significant digits is as many as INT_MAX.
  const long long precision = _spec->precision < 0 ? 6 : _spec->precision;
  const int significant = precision >= INT_MAX ? INT_MAX : (int)precision + 1;
  NcLibcDecimal decimal;
  switch (_conversion)
  {
  case 'f':
  case 'F':
    NcLibcDecimalRound(magnitude, true, (int)precision, &decimal);
    LayOutFixed(&text, &decimal, precision, _spec->isAlternate);
    break;
  case 'e':
  case 'E':
    NcLibcDecimalRound(magnitude, false, significant, &decimal);
    LayOutScientific(&text, &decimal, precision, _spec->isAlternate, isUpper);
    break;
  case 'g':
  case 'G':
  {
    // P significant digits, as %f if the exponent X they give is in [-4, P), else as %e; without `#`, the fraction's
    // trailing zeros go, and the point if nothing follows it.
    const long long digits = precision == 0 ? 1 : precision;
    NcLibcDecimalRound(magnitude, false, (int)digits, &decimal);
    const long long exponent = decimal.count == 0 ? 0 : (long long)decimal.exponent - 1;
    if (exponent < digits && exponent >= -4)
    {
      const long long trimmed = decimal.count - decimal.exponent;
      LayOutFixed(&text, &decimal, _spec->isAlternate ? digits - 1 - exponent : (trimmed > 0 ? trimmed : 0), _spec->isAlternate);
    }
    else
    {
      LayOutScientific(&text, &decimal, _spec->isAlternate ? digits - 1 : (decimal.count > 1 ? decimal.count - 1 : 0), _spec->isAlternate,
                       isUpper);
    }
    break;
  }
  default:
  {
    // a, A
    char hexDigits[1 + NC_LIBC_FORMAT_HEX_DIGITS];
    text.prefix[strlen(sign)] = '0';
    text.prefix[strlen(sign) + 1] = isUpper ? 'X' : 'x';
    LayOutHexadecimal(&text, hexDigits, bits, _spec->precision, _spec->isAlternate, isUpper);
    PutFloatText(_sink, _spec, &text);
    return;
  }
  }
  PutFloatText(_sink, _spec, &text);
}

/// Formats into the sink, and gives the number of bytes produced, or -1 on a stream's refusal, a conversion this
/// library does not have, or a count past INT_MAX.
static int Format(NcLibcSink* _sink, const char* _format, va_list* _list)
{
  const char* at = _format;
  while (*at != 0)
  {
    if (*at != '%')
    {
      Put(_sink, *at);
      ++at;
      continue;
    }
    ++at;
    NcLibcSpec spec = {.precision = -1};
    for (;; ++at)
    {
      if (*at == '-')
      {
        spec.isLeft = true;
      }
      else if (*at == '+')
      {
        spec.isPlus = true;
      }
      else if (*at == ' ')
      {
        spec.isSpace = true;
      }
      else if (*at == '#')
      {
        spec.isAlternate = true;
      }
      else if (*at == '0')
      {
        spec.isZero = true;
      }
      else
      {
        break;
      }
    }
    if (*at == '*')
    {
      const int width = va_arg(*_list, int);
      if (width < 0)
      {
        spec.isLeft = true;
        spec.width = width == INT_MIN ? INT_MAX : -width;
      }
      else
      {
        spec.width = width;
      }
      ++at;
    }
    else
    {
      spec.width = ReadCount(&at);
    }
    if (*at == '.')
    {
      ++at;
      if (*at == '*')
      {
        const int precision = va_arg(*_list, int);
        spec.precision = precision < 0 ? -1 : precision; // a negative one is as if there were none
        ++at;
      }
      else
      {
        spec.precision = ReadCount(&at);
      }
    }
    switch (*at)
    {
    case 'h':
      ++at;
      spec.length = *at == 'h' ? NcLibcLengthChar : NcLibcLengthShort;
      at += *at == 'h' ? 1 : 0;
      break;
    case 'l':
      ++at;
      spec.length = *at == 'l' ? NcLibcLengthLongLong : NcLibcLengthLong;
      at += *at == 'l' ? 1 : 0;
      break;
    case 'j':
      spec.length = NcLibcLengthMax;
      ++at;
      break;
    case 'z':
      spec.length = NcLibcLengthSize;
      ++at;
      break;
    case 't':
      spec.length = NcLibcLengthDifference;
      ++at;
      break;
    case 'L':
      spec.length = NcLibcLengthLongDouble;
      ++at;
      break;
    default:
      break;
    }
    const char conversion = *at;
    if (conversion == 0)
    {
      return -1;
    }
    ++at;
    switch (conversion)
    {
    case 'd':
    case 'i':
    {
      const long long value = ReadSigned(_list, spec.length);
      const unsigned long long magnitude = value < 0 ? 0ULL - (unsigned long long)value : (unsigned long long)value;
      const char* sign = value < 0 ? "-" : spec.isPlus ? "+" : spec.isSpace ? " " : "";
      PutInteger(_sink, &spec, magnitude, 10, false, sign);
      break;
    }
    case 'u':
      PutInteger(_sink, &spec, ReadUnsigned(_list, spec.length), 10, false, "");
      break;
    case 'o':
      PutInteger(_sink, &spec, ReadUnsigned(_list, spec.length), 8, false, "");
      break;
    case 'x':
    case 'X':
    case 'b':
    case 'B':
    {
      const unsigned long long value = ReadUnsigned(_list, spec.length);
      const bool isHex = conversion == 'x' || conversion == 'X';
      const char* prefix = "";
      if (spec.isAlternate && value != 0)
      {
        prefix = conversion == 'x' ? "0x" : conversion == 'X' ? "0X" : conversion == 'b' ? "0b" : "0B";
      }
      PutInteger(_sink, &spec, value, isHex ? 16u : 2u, conversion == 'X', prefix);
      break;
    }
    case 'c':
    {
      if (spec.length != NcLibcLengthNone)
      {
        return -1; // a wide character: not in this library
      }
      const char character = (char)(unsigned char)va_arg(*_list, int);
      PutField(_sink, &spec, "", 0, &character, 1);
      break;
    }
    case 's':
    {
      if (spec.length != NcLibcLengthNone)
      {
        return -1; // a wide string: not in this library
      }
      const char* text = va_arg(*_list, const char*);
      int length = 0;
      while ((spec.precision < 0 || length < spec.precision) && text[length] != 0)
      {
        ++length;
      }
      PutField(_sink, &spec, "", 0, text, length);
      break;
    }
    case 'p':
    {
      // The address in hexadecimal after 0x, and a null pointer as (nil), as glibc writes them.
      const void* pointer = va_arg(*_list, const void*);
      if (pointer == NULL)
      {
        PutField(_sink, &spec, "", 0, "(nil)", 5);
        break;
      }
      NcLibcSpec hex = spec;
      hex.isZero = false;
      PutInteger(_sink, &hex, (uintptr_t)pointer, 16, false, "0x");
      break;
    }
    case 'n':
    {
      const int written = _sink->count > INT_MAX ? INT_MAX : (int)_sink->count;
      switch (spec.length)
      {
      case NcLibcLengthChar:
        *va_arg(*_list, signed char*) = (signed char)written;
        break;
      case NcLibcLengthShort:
        *va_arg(*_list, short*) = (short)written;
        break;
      case NcLibcLengthLong:
        *va_arg(*_list, long*) = written;
        break;
      case NcLibcLengthLongLong:
        *va_arg(*_list, long long*) = written;
        break;
      case NcLibcLengthMax:
        *va_arg(*_list, intmax_t*) = written;
        break;
      case NcLibcLengthSize:
        *va_arg(*_list, size_t*) = (size_t)written;
        break;
      case NcLibcLengthDifference:
        *va_arg(*_list, ptrdiff_t*) = written;
        break;
      case NcLibcLengthNone:
      case NcLibcLengthLongDouble:
        *va_arg(*_list, int*) = written;
        break;
      }
      break;
    }
    case 'f':
    case 'F':
    case 'e':
    case 'E':
    case 'g':
    case 'G':
    case 'a':
    case 'A':
      // A float arrives as a double, and a long double is one.
      PutFloating(_sink, &spec, va_arg(*_list, double), conversion);
      break;
    case '%':
      Put(_sink, '%');
      break;
    default:
      return -1; // a conversion C does not have, or one this library does not
    }
  }
  if (_sink->failed || _sink->count > INT_MAX)
  {
    return -1;
  }
  return (int)_sink->count;
}

static int FormatToBuffer(char* _buffer, size_t _capacity, const char* _format, va_list* _list)
{
  NcLibcSink sink = {.buffer = _buffer, .capacity = _capacity};
  const int count = Format(&sink, _format, _list);
  if (_capacity != 0)
  {
    _buffer[sink.count < _capacity ? sink.count : _capacity - 1] = 0;
  }
  return count;
}

int vfprintf(FILE* restrict _stream, const char* restrict _format, va_list _list)
{
  NcLibcSink sink = {.stream = _stream};
  return Format(&sink, _format, &_list);
}

int vprintf(const char* restrict _format, va_list _list)
{
  return vfprintf(stdout, _format, _list);
}

int vsnprintf(char* restrict _buffer, size_t _capacity, const char* restrict _format, va_list _list)
{
  return FormatToBuffer(_buffer, _capacity, _format, &_list);
}

int vsprintf(char* restrict _buffer, const char* restrict _format, va_list _list)
{
  // C gives sprintf no capacity: the caller promises the room.
  return FormatToBuffer(_buffer, SIZE_MAX, _format, &_list);
}

int fprintf(FILE* restrict _stream, const char* restrict _format, ...)
{
  va_list list;
  va_start(list, _format);
  const int count = vfprintf(_stream, _format, list);
  va_end(list);
  return count;
}

int printf(const char* restrict _format, ...)
{
  va_list list;
  va_start(list, _format);
  const int count = vfprintf(stdout, _format, list);
  va_end(list);
  return count;
}

int snprintf(char* restrict _buffer, size_t _capacity, const char* restrict _format, ...)
{
  va_list list;
  va_start(list, _format);
  const int count = vsnprintf(_buffer, _capacity, _format, list);
  va_end(list);
  return count;
}

int sprintf(char* restrict _buffer, const char* restrict _format, ...)
{
  va_list list;
  va_start(list, _format);
  const int count = vsprintf(_buffer, _format, list);
  va_end(list);
  return count;
}
