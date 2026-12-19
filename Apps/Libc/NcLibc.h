// NcLibc.h — what the library's own files share, and no app includes.
#pragma once

#include <stdint.h>

#include "Nc/Nc.h"

/// What `stop` reports when a program aborts.
constexpr uint32_t NC_LIBC_ABORT_CODE = 6;

/// Writes what the program has written to standard output and not yet handed to the console.
void NcLibcFlushOutput(void);

// The last step of exit and of abort, which ncc makes `end` and `stop` of (Design/Compiler.md, "What the compiler
// knows beyond a header"). The names are the implementation's to give, which ncc's library is.
NC_BUILTIN [[noreturn]] void __nc_end(int _status);
NC_BUILTIN [[noreturn]] void __nc_stop(int _code);
