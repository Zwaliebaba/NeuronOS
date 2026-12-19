// stdlib.h — the library's, stage 2a (Design/Compiler.md, "The stages"): the allocator, and ending a program.
#pragma once

#include <stddef.h>

#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1

/// Ends the program in good order: what was written is flushed, and `end` reports the status modulo 256.
void* malloc(size_t _byteCount);
void* calloc(size_t _count, size_t _byteCount);
void* realloc(void* _block, size_t _byteCount);
void free(void* _block);

[[noreturn]] void exit(int _status);

/// Stops the program as a fault, with `stop` reporting NC_LIBC_ABORT_CODE.
[[noreturn]] void abort(void);
