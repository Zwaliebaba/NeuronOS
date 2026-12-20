// wchar.h — the library's, stage 3b (Design/Compiler.md, "The stages"): wide characters and strings, and the
// conversions between them and multibyte characters. The multibyte encoding is UTF-8, always, and wchar_t is UTF-32.
// What is left out: the wide forms of printf and scanf, wcstod and its kind, wcscoll, wcsxfrm, wcsftime, and wide
// streams, which a program has none of.
#pragma once

#include <stddef.h>

#include "NcLibcMultibyteState.h"

typedef NcLibcMultibyteState mbstate_t;
typedef unsigned int wint_t;

#define WEOF 0xFFFFFFFFu
#define WCHAR_MIN (-2147483647 - 1)
#define WCHAR_MAX 2147483647

/// The wide strings, which are the narrow ones of string.h over wide characters.
size_t wcslen(const wchar_t* _text);

wchar_t* wcscpy(wchar_t* restrict _target, const wchar_t* restrict _source);
wchar_t* wcsncpy(wchar_t* restrict _target, const wchar_t* restrict _source, size_t _count);
wchar_t* wcscat(wchar_t* restrict _target, const wchar_t* restrict _source);
wchar_t* wcsncat(wchar_t* restrict _target, const wchar_t* restrict _source, size_t _count);

int wcscmp(const wchar_t* _left, const wchar_t* _right);
int wcsncmp(const wchar_t* _left, const wchar_t* _right, size_t _count);

wchar_t* wcschr(const wchar_t* _text, wchar_t _value);
wchar_t* wcsrchr(const wchar_t* _text, wchar_t _value);
wchar_t* wcsstr(const wchar_t* _text, const wchar_t* _part);
size_t wcsspn(const wchar_t* _text, const wchar_t* _accepted);
size_t wcscspn(const wchar_t* _text, const wchar_t* _rejected);
wchar_t* wcspbrk(const wchar_t* _text, const wchar_t* _accepted);
wchar_t* wcstok(wchar_t* restrict _text, const wchar_t* restrict _separators, wchar_t** restrict _rest);

wchar_t* wmemcpy(wchar_t* restrict _target, const wchar_t* restrict _source, size_t _count);
wchar_t* wmemmove(wchar_t* _target, const wchar_t* _source, size_t _count);
wchar_t* wmemset(wchar_t* _target, wchar_t _value, size_t _count);
int wmemcmp(const wchar_t* _left, const wchar_t* _right, size_t _count);
wchar_t* wmemchr(const wchar_t* _block, wchar_t _value, size_t _count);

/// The conversions of text to integers: stdlib.h's strtol and its kind over wide characters. They clamp and set errno
/// to ERANGE as those do, and read only the ASCII white space and digits.
long wcstol(const wchar_t* restrict _text, wchar_t** restrict _end, int _base);
unsigned long wcstoul(const wchar_t* restrict _text, wchar_t** restrict _end, int _base);
long long wcstoll(const wchar_t* restrict _text, wchar_t** restrict _end, int _base);
unsigned long long wcstoull(const wchar_t* restrict _text, wchar_t** restrict _end, int _base);

/// The conversions between multibyte and wide characters. Each that takes a state and is given a null one uses a state
/// of its own. An invalid sequence, a surrogate, an overlong form or a value above U+10FFFF is an encoding error:
/// (size_t)-1 and errno set to EILSEQ. A character cut short by the end of the input is (size_t)-2, and the state
/// remembers what was read.
int mbsinit(const mbstate_t* _state);
size_t mbrlen(const char* restrict _bytes, size_t _count, mbstate_t* restrict _state);
size_t mbrtowc(wchar_t* restrict _wide, const char* restrict _bytes, size_t _count, mbstate_t* restrict _state);
size_t wcrtomb(char* restrict _bytes, wchar_t _wide, mbstate_t* restrict _state);
size_t mbsrtowcs(wchar_t* restrict _target, const char** restrict _source, size_t _count, mbstate_t* restrict _state);
size_t wcsrtombs(char* restrict _target, const wchar_t** restrict _source, size_t _count, mbstate_t* restrict _state);
wint_t btowc(int _byte);
int wctob(wint_t _wide);
