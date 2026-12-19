// NcLibc.h — what the library's own files share, and no app includes.
#pragma once

#include <stdint.h>

#include "Nc/Nc.h"

/// What `stop` reports when a program aborts.
constexpr uint32_t NC_LIBC_ABORT_CODE = 6;

/// What `stop` reports when free or realloc is handed a pointer the allocator did not give out, or one it has already
/// taken back (ADR-017).
constexpr uint32_t NC_LIBC_HEAP_MISUSE_CODE = 7;

/// Writes what the program has written to standard output and not yet handed to the console.
void NcLibcFlushOutput(void);

// The last step of exit and of abort, which ncc makes `end` and `stop` of (Design/Compiler.md, "What the compiler
// knows beyond a header"). The names are the implementation's to give, which ncc's library is.
NC_BUILTIN [[noreturn]] void __nc_end(int _status);
NC_BUILTIN [[noreturn]] void __nc_stop(int _code);

// Where the heap begins and ends: two addresses ncc knows, and asking for either is what gives a component a heap
// (ADR-017).
NC_BUILTIN void* __nc_heap_begin(void);
NC_BUILTIN void* __nc_heap_end(void);
