// stdlib.h — the library's, stage 1 (Design/Compiler.md, "The stages"): ending a program.
#pragma once

#include <stddef.h>

#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1

/// Ends the program in good order: what was written is flushed, and `end` reports the status modulo 256.
[[noreturn]] void exit(int _status);

/// Stops the program as a fault, with `stop` reporting NC_LIBC_ABORT_CODE.
[[noreturn]] void abort(void);
