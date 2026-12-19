// stdlib.h — the library's, stage 2a (Design/Compiler.md, "The stages"): the allocator, conversions of text to integers, absolute values, and ending a program.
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

/// The conversions below clamp to the type's largest or smallest value on overflow, as C says, and do not set errno,
/// which this library does not have yet. A null `_end` is allowed. `_base` is 0 or 2 to 36; any other base converts
/// nothing and leaves `*_end` at `_text`.
long strtol(const char* restrict _text, char** restrict _end, int _base);
unsigned long strtoul(const char* restrict _text, char** restrict _end, int _base);
long long strtoll(const char* restrict _text, char** restrict _end, int _base);
unsigned long long strtoull(const char* restrict _text, char** restrict _end, int _base);

int atoi(const char* _text);
long atol(const char* _text);
long long atoll(const char* _text);

int abs(int _value);
long labs(long _value);
long long llabs(long long _value);

/// Stops the program as a fault, with `stop` reporting NC_LIBC_ABORT_CODE.
[[noreturn]] void abort(void);
