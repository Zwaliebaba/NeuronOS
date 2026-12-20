// stdarg.h — the library's, stage 2a (Design/Compiler.md, "Calls"): reading the further arguments of a function that
// takes a varying number. They are in a block on the caller's stack, 8 bytes each, and a list points into it.
#pragma once

#include "Nc/Nc.h"

typedef void* va_list;

/// The address of the block of further arguments: only a function that takes them may ask.
NC_BUILTIN void* __nc_va_start(void);

#define va_start(list, ...) ((void)((list) = __nc_va_start()))
#define va_arg(list, type) __nc_va_arg(list, type)
#define va_copy(target, source) ((void)((target) = (source)))
#define va_end(list) ((void)(list))
