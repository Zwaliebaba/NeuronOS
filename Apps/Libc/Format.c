// Format.c — printf and its kind (stdio.h, stage 2a): the conversions of integers, characters, strings and pointers
// (C23 7.23.6.1). The floating conversions come with floating point in stage 2b; until then one of them makes the call
// fail with a negative result, as an encoding error does.
#include <limits.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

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
  NcLibcLengthDifference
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
        *va_arg(*_list, int*) = written;
        break;
      }
      break;
    }
    case '%':
      Put(_sink, '%');
      break;
    default:
      return -1; // a floating conversion (stage 2b), or none C has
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
