// stdlib.h — the library's, stages 2a, 2b and 3b (Design/Compiler.md, "The stages"): the allocator, conversions of text to
// numbers, absolute values, ending a program, and the multibyte conversions.
#pragma once

#include <stddef.h>

#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1

/// The allocator (ADR-017).
void* malloc(size_t _byteCount);
void* calloc(size_t _count, size_t _byteCount);
void* realloc(void* _block, size_t _byteCount);
void free(void* _block);

/// Ends the program in good order: what was written is flushed, and `end` reports the status modulo 256.
[[noreturn]] void exit(int _status);

/// The conversions below clamp to the type's largest or smallest value on overflow, as C says, and set errno to ERANGE
/// when they do. A null `_end` is allowed. `_base` is 0 or 2 to 36; any other base converts
/// nothing and leaves `*_end` at `_text`.
long strtol(const char* restrict _text, char** restrict _end, int _base);
unsigned long strtoul(const char* restrict _text, char** restrict _end, int _base);
long long strtoll(const char* restrict _text, char** restrict _end, int _base);
unsigned long long strtoull(const char* restrict _text, char** restrict _end, int _base);

/// The conversions of text to floating point (C23 7.24.1.5): white space, a sign, then a decimal or hexadecimal number, INF
/// or INFINITY, or NAN with an optional (n-char-sequence), in any case. The result is rounded once, to the nearest, ties
/// to even, from the exact value, and a float is never made by way of a double. A number too large is infinity and one
/// too small is a subnormal or zero, with the sign. errno is set to ERANGE as glibc does: when a finite number gives
/// infinity, and when the result is zero or a subnormal number that is not the value read (a subnormal number that is
/// exact, like 0x1p-1074, is not an error). With nothing to convert the result is 0 and
/// `*_end` is `_text`. A NAN that follows a '-' has its sign bit set.
double strtod(const char* restrict _text, char** restrict _end);
float strtof(const char* restrict _text, char** restrict _end);
long double strtold(const char* restrict _text, char** restrict _end);
double atof(const char* _text);

int atoi(const char* _text);
long atol(const char* _text);
long long atoll(const char* _text);

int abs(int _value);
long labs(long _value);
long long llabs(long long _value);

/// Stops the program as a fault, with `stop` reporting NC_LIBC_ABORT_CODE.
[[noreturn]] void abort(void);

/// The multibyte characters of the program's one encoding, which is UTF-8 (stage 3b), and the conversions between them
/// and wide characters: wchar.h's mbrtowc and its kind, without the state, since UTF-8 has none that outlasts a
/// call. A null `_bytes` is 0, as for an encoding without shift states. A character that is invalid or cut short is -1,
/// and errno is EILSEQ for the first.
#define MB_CUR_MAX ((size_t)4)

int mblen(const char* _bytes, size_t _count);
int mbtowc(wchar_t* restrict _wide, const char* restrict _bytes, size_t _count);
int wctomb(char* _bytes, wchar_t _wide);
size_t mbstowcs(wchar_t* restrict _target, const char* restrict _source, size_t _count);
size_t wcstombs(char* restrict _target, const wchar_t* restrict _source, size_t _count);
