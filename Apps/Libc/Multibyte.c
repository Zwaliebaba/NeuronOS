// Multibyte.c — the conversions between multibyte characters, wide characters and the code units of UTF-8, UTF-16 and
// UTF-32, of uchar.h, wchar.h and stdlib.h (stage 3b). The multibyte encoding is UTF-8 and always is. One reader takes a
// byte at a time and says at once when what it has cannot become a valid character, so that an overlong form, a
// surrogate or a value above U+10FFFF is an encoding error at the byte that shows it, and never merely incomplete.
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <uchar.h>
#include <wchar.h>

/// What the conversions return in place of a count (C23 7.30.1, 7.31.6).
constexpr size_t NC_LIBC_ENCODING_ERROR = (size_t)-1;
constexpr size_t NC_LIBC_INCOMPLETE = (size_t)-2;
constexpr size_t NC_LIBC_UNITS_PENDING = (size_t)-3;

constexpr uint32_t NC_LIBC_CODE_POINT_MAX = 0x10FFFF;
constexpr uint32_t NC_LIBC_HIGH_SURROGATE_FIRST = 0xD800;
constexpr uint32_t NC_LIBC_LOW_SURROGATE_FIRST = 0xDC00;
constexpr uint32_t NC_LIBC_SURROGATE_LAST = 0xDFFF;

// The state each conversion uses when it is given none. A program is one thread, so none of them is shared.
static mbstate_t g_mbrlenState;
static mbstate_t g_mbrtowcState;
static mbstate_t g_wcrtombState;
static mbstate_t g_mbsrtowcsState;
static mbstate_t g_mbrtoc8State;
static mbstate_t g_c8rtombState;
static mbstate_t g_mbrtoc16State;
static mbstate_t g_c16rtombState;
static mbstate_t g_mbrtoc32State;

typedef enum ReadStep : uint32_t
{
  ReadStepMore, // the byte is valid so far, and the character is not complete
  ReadStepComplete,
  ReadStepInvalid
} ReadStep;

static void ResetState(mbstate_t* _state)
{
  _state->value = 0;
  _state->surrogate = 0;
  _state->remaining = 0;
  _state->length = 0;
  _state->pending = 0;
}

static bool IsScalarValue(uint32_t _codePoint)
{
  return _codePoint <= NC_LIBC_CODE_POINT_MAX && (_codePoint < NC_LIBC_HIGH_SURROGATE_FIRST || _codePoint > NC_LIBC_SURROGATE_LAST);
}

/// Gives the state one byte of a character. Where the byte ends the character, `*_codePoint` is its value and the state
/// is initial again. An invalid byte also leaves the state initial.
static ReadStep ReadByte(mbstate_t* _state, unsigned char _byte, uint32_t* _codePoint)
{
  if (_state->remaining == 0)
  {
    if (_byte < 0x80)
    {
      *_codePoint = _byte;
      return ReadStepComplete;
    }
    if (_byte >= 0xC2 && _byte <= 0xDF)
    {
      _state->value = _byte & 0x1Fu;
      _state->remaining = 1;
      _state->length = 2;
      return ReadStepMore;
    }
    if (_byte >= 0xE0 && _byte <= 0xEF)
    {
      _state->value = _byte & 0x0Fu;
      _state->remaining = 2;
      _state->length = 3;
      return ReadStepMore;
    }
    if (_byte >= 0xF0 && _byte <= 0xF4)
    {
      _state->value = _byte & 0x07u;
      _state->remaining = 3;
      _state->length = 4;
      return ReadStepMore;
    }
    ResetState(_state);
    return ReadStepInvalid;
  }
  if ((_byte & 0xC0) != 0x80)
  {
    ResetState(_state);
    return ReadStepInvalid;
  }
  _state->value = (_state->value << 6) | (_byte & 0x3Fu);
  --_state->remaining;
  if (_state->remaining == 0)
  {
    *_codePoint = _state->value;
    ResetState(_state);
    return ReadStepComplete;
  }
  if (_state->remaining == _state->length - 2)
  {
    // The second byte of a three or four byte character, which is where a form that is too long for its value, a
    // surrogate and a value past U+10FFFF show themselves: the state holds the character's top bits.
    const bool isInvalid = _state->length == 3 ? (_state->value < 0x20 || (_state->value >= 0x360 && _state->value <= 0x37F))
                                               : (_state->value < 0x10 || _state->value > 0x10F);
    if (isInvalid)
    {
      ResetState(_state);
      return ReadStepInvalid;
    }
  }
  return ReadStepMore;
}

/// Reads one character from at most `_count` bytes, continuing what the state holds. The bytes used, or 0 for the null
/// character, with `*_codePoint` its value; or the incomplete or error value. An error sets errno.
static size_t ReadCharacter(mbstate_t* _state, const char* _bytes, size_t _count, uint32_t* _codePoint)
{
  for (size_t used = 0; used < _count; ++used)
  {
    const ReadStep step = ReadByte(_state, (unsigned char)_bytes[used], _codePoint);
    if (step == ReadStepComplete)
    {
      return *_codePoint == 0 ? 0 : used + 1;
    }
    if (step == ReadStepInvalid)
    {
      errno = EILSEQ;
      return NC_LIBC_ENCODING_ERROR;
    }
  }
  return NC_LIBC_INCOMPLETE;
}

/// Whether a result of ReadCharacter is a count of bytes.
static bool IsCount(size_t _result)
{
  return _result < NC_LIBC_INCOMPLETE;
}

/// Writes the UTF-8 of a code point that is a scalar value. The number of bytes, which is 1 to 4.
static size_t WriteCharacter(char* _bytes, uint32_t _codePoint)
{
  if (_codePoint < 0x80)
  {
    _bytes[0] = (char)_codePoint;
    return 1;
  }
  if (_codePoint < 0x800)
  {
    _bytes[0] = (char)(0xC0 | (_codePoint >> 6));
    _bytes[1] = (char)(0x80 | (_codePoint & 0x3F));
    return 2;
  }
  if (_codePoint < 0x10000)
  {
    _bytes[0] = (char)(0xE0 | (_codePoint >> 12));
    _bytes[1] = (char)(0x80 | ((_codePoint >> 6) & 0x3F));
    _bytes[2] = (char)(0x80 | (_codePoint & 0x3F));
    return 3;
  }
  _bytes[0] = (char)(0xF0 | (_codePoint >> 18));
  _bytes[1] = (char)(0x80 | ((_codePoint >> 12) & 0x3F));
  _bytes[2] = (char)(0x80 | ((_codePoint >> 6) & 0x3F));
  _bytes[3] = (char)(0x80 | (_codePoint & 0x3F));
  return 4;
}

/// Writes a code point if it is a scalar value, and otherwise is an encoding error.
static size_t WriteChecked(char* _bytes, uint32_t _codePoint)
{
  if (!IsScalarValue(_codePoint))
  {
    errno = EILSEQ;
    return NC_LIBC_ENCODING_ERROR;
  }
  return WriteCharacter(_bytes, _codePoint);
}

int mbsinit(const mbstate_t* _state)
{
  return _state == NULL ||
         (_state->value == 0 && _state->surrogate == 0 && _state->remaining == 0 && _state->length == 0 && _state->pending == 0);
}

size_t mbrtoc32(char32_t* restrict _unit, const char* restrict _bytes, size_t _count, mbstate_t* restrict _state)
{
  mbstate_t* state = _state != NULL ? _state : &g_mbrtoc32State;
  if (_bytes == NULL)
  {
    // As C says: the same as reading the empty string, which ends a character in the initial state and is an error in
    // the middle of one.
    return mbrtoc32(NULL, "", 1, state);
  }
  uint32_t codePoint = 0;
  const size_t result = ReadCharacter(state, _bytes, _count, &codePoint);
  if (IsCount(result) && _unit != NULL)
  {
    *_unit = codePoint;
  }
  return result;
}

size_t mbrtowc(wchar_t* restrict _wide, const char* restrict _bytes, size_t _count, mbstate_t* restrict _state)
{
  mbstate_t* state = _state != NULL ? _state : &g_mbrtowcState;
  if (_bytes == NULL)
  {
    return mbrtowc(NULL, "", 1, state);
  }
  uint32_t codePoint = 0;
  const size_t result = ReadCharacter(state, _bytes, _count, &codePoint);
  if (IsCount(result) && _wide != NULL)
  {
    *_wide = (wchar_t)codePoint;
  }
  return result;
}

size_t mbrlen(const char* restrict _bytes, size_t _count, mbstate_t* restrict _state)
{
  return mbrtowc(NULL, _bytes, _count, _state != NULL ? _state : &g_mbrlenState);
}

size_t mbrtoc16(char16_t* restrict _unit, const char* restrict _bytes, size_t _count, mbstate_t* restrict _state)
{
  mbstate_t* state = _state != NULL ? _state : &g_mbrtoc16State;
  if (_bytes == NULL)
  {
    return mbrtoc16(NULL, "", 1, state);
  }
  if (state->surrogate != 0)
  {
    if (_unit != NULL)
    {
      *_unit = state->surrogate;
    }
    state->surrogate = 0;
    return NC_LIBC_UNITS_PENDING;
  }
  uint32_t codePoint = 0;
  const size_t result = ReadCharacter(state, _bytes, _count, &codePoint);
  if (!IsCount(result))
  {
    return result;
  }
  uint32_t unit = codePoint;
  if (codePoint > 0xFFFF)
  {
    const uint32_t offset = codePoint - 0x10000;
    unit = NC_LIBC_HIGH_SURROGATE_FIRST + (offset >> 10);
    state->surrogate = (uint16_t)(NC_LIBC_LOW_SURROGATE_FIRST + (offset & 0x3FF));
  }
  if (_unit != NULL)
  {
    *_unit = (char16_t)unit;
  }
  return result;
}

size_t mbrtoc8(char8_t* restrict _unit, const char* restrict _bytes, size_t _count, mbstate_t* restrict _state)
{
  mbstate_t* state = _state != NULL ? _state : &g_mbrtoc8State;
  if (_bytes == NULL)
  {
    return mbrtoc8(NULL, "", 1, state);
  }
  if (state->pending != 0)
  {
    if (_unit != NULL)
    {
      *_unit = (char8_t)(state->value & 0xFF);
    }
    state->value >>= 8;
    --state->pending;
    return NC_LIBC_UNITS_PENDING;
  }
  uint32_t codePoint = 0;
  const size_t result = ReadCharacter(state, _bytes, _count, &codePoint);
  if (!IsCount(result))
  {
    return result;
  }
  // The character is in UTF-8 already, and its code units are its bytes: the first is given now, and the rest wait.
  char bytes[4];
  const size_t length = WriteCharacter(bytes, codePoint);
  if (_unit != NULL)
  {
    *_unit = (char8_t)bytes[0];
  }
  for (size_t index = length - 1; index >= 1; --index)
  {
    state->value = (state->value << 8) | (unsigned char)bytes[index];
  }
  state->pending = (uint8_t)(length - 1);
  return result;
}

size_t c32rtomb(char* restrict _bytes, char32_t _unit, mbstate_t* restrict _state)
{
  (void)_state;
  if (_bytes == NULL)
  {
    return 1;
  }
  return WriteChecked(_bytes, _unit);
}

size_t wcrtomb(char* restrict _bytes, wchar_t _wide, mbstate_t* restrict _state)
{
  (void)_state;
  if (_bytes == NULL)
  {
    return 1;
  }
  return WriteChecked(_bytes, (uint32_t)_wide);
}

size_t c16rtomb(char* restrict _bytes, char16_t _unit, mbstate_t* restrict _state)
{
  mbstate_t* state = _state != NULL ? _state : &g_c16rtombState;
  if (_bytes == NULL || _unit == 0)
  {
    // A null unit, and a null pointer which is one, ends a pair that was begun, and is the null character.
    ResetState(state);
    if (_bytes != NULL)
    {
      _bytes[0] = 0;
    }
    return 1;
  }
  const bool isLow = _unit >= NC_LIBC_LOW_SURROGATE_FIRST && _unit <= NC_LIBC_SURROGATE_LAST;
  if (state->surrogate != 0)
  {
    const uint32_t high = state->surrogate;
    ResetState(state);
    if (!isLow)
    {
      errno = EILSEQ;
      return NC_LIBC_ENCODING_ERROR;
    }
    return WriteCharacter(_bytes, 0x10000 + ((high - NC_LIBC_HIGH_SURROGATE_FIRST) << 10) + (_unit - NC_LIBC_LOW_SURROGATE_FIRST));
  }
  if (_unit >= NC_LIBC_HIGH_SURROGATE_FIRST && _unit < NC_LIBC_LOW_SURROGATE_FIRST)
  {
    state->surrogate = _unit;
    return 0;
  }
  return WriteChecked(_bytes, _unit);
}

size_t c8rtomb(char* restrict _bytes, char8_t _unit, mbstate_t* restrict _state)
{
  mbstate_t* state = _state != NULL ? _state : &g_c8rtombState;
  if (_bytes == NULL || _unit == 0)
  {
    // A null unit, and a null pointer which is one, ends a character that was begun, and is the null character.
    ResetState(state);
    if (_bytes != NULL)
    {
      _bytes[0] = 0;
    }
    return 1;
  }
  uint32_t codePoint = 0;
  const ReadStep step = ReadByte(state, _unit, &codePoint);
  if (step == ReadStepInvalid)
  {
    errno = EILSEQ;
    return NC_LIBC_ENCODING_ERROR;
  }
  if (step == ReadStepMore)
  {
    return 0;
  }
  return WriteCharacter(_bytes, codePoint);
}

wint_t btowc(int _byte)
{
  // A byte of 0x80 or more is the start of a longer character, and is no character of its own.
  return _byte >= 0 && _byte < 0x80 ? (wint_t)_byte : WEOF;
}

int wctob(wint_t _wide)
{
  return _wide < 0x80 ? (int)_wide : -1;
}

size_t mbsrtowcs(wchar_t* restrict _target, const char** restrict _source, size_t _count, mbstate_t* restrict _state)
{
  mbstate_t* state = _state != NULL ? _state : &g_mbsrtowcsState;
  const char* source = *_source;
  size_t converted = 0;
  // The text ends with a null byte, which no character in progress can take, so the count of bytes is as large as can be.
  while (_target == NULL || converted < _count)
  {
    uint32_t codePoint = 0;
    const size_t used = ReadCharacter(state, source, (size_t)-1, &codePoint);
    if (!IsCount(used))
    {
      if (_target != NULL)
      {
        *_source = source;
      }
      return NC_LIBC_ENCODING_ERROR;
    }
    if (_target != NULL)
    {
      _target[converted] = (wchar_t)codePoint;
    }
    if (used == 0)
    {
      if (_target != NULL)
      {
        *_source = NULL;
      }
      return converted;
    }
    source += used;
    ++converted;
  }
  *_source = source;
  return converted;
}

size_t wcsrtombs(char* restrict _target, const wchar_t** restrict _source, size_t _count, mbstate_t* restrict _state)
{
  (void)_state;
  const wchar_t* source = *_source;
  size_t stored = 0;
  while (true)
  {
    char bytes[4];
    const wchar_t wide = *source;
    const size_t length = wide == 0 ? 1 : WriteChecked(bytes, (uint32_t)wide);
    if (length == NC_LIBC_ENCODING_ERROR)
    {
      if (_target != NULL)
      {
        *_source = source;
      }
      return NC_LIBC_ENCODING_ERROR;
    }
    if (_target != NULL)
    {
      // What does not fit whole is left for the next call.
      if (stored + length > _count)
      {
        *_source = source;
        return stored;
      }
      if (wide == 0)
      {
        bytes[0] = 0;
      }
      for (size_t index = 0; index < length; ++index)
      {
        _target[stored + index] = bytes[index];
      }
    }
    if (wide == 0)
    {
      if (_target != NULL)
      {
        *_source = NULL;
      }
      return stored;
    }
    stored += length;
    ++source;
  }
}

int mblen(const char* _bytes, size_t _count)
{
  return mbtowc(NULL, _bytes, _count);
}

int mbtowc(wchar_t* restrict _wide, const char* restrict _bytes, size_t _count)
{
  if (_bytes == NULL)
  {
    return 0;
  }
  mbstate_t state = {0};
  const size_t result = mbrtowc(_wide, _bytes, _count, &state);
  // The text is the whole of what is converted, so a character cut short is not one.
  return IsCount(result) ? (int)result : -1;
}

int wctomb(char* _bytes, wchar_t _wide)
{
  if (_bytes == NULL)
  {
    return 0;
  }
  const size_t result = wcrtomb(_bytes, _wide, &g_wcrtombState);
  return result == NC_LIBC_ENCODING_ERROR ? -1 : (int)result;
}

size_t mbstowcs(wchar_t* restrict _target, const char* restrict _source, size_t _count)
{
  mbstate_t state = {0};
  const char* source = _source;
  return mbsrtowcs(_target, &source, _count, &state);
}

size_t wcstombs(char* restrict _target, const wchar_t* restrict _source, size_t _count)
{
  mbstate_t state = {0};
  const wchar_t* source = _source;
  return wcsrtombs(_target, &source, _count, &state);
}
