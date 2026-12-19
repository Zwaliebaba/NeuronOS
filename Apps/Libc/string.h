// string.h — the library's, stage 1 (Design/Compiler.md, "The stages"): the block routines, which ncc makes
// instructions of, and strlen.
#pragma once

#include <stddef.h>

#include "Nc/Nc.h"

NC_BUILTIN void* memcpy(void* restrict _target, const void* restrict _source, size_t _byteCount);
NC_BUILTIN void* memmove(void* _target, const void* _source, size_t _byteCount);
NC_BUILTIN void* memset(void* _target, int _value, size_t _byteCount);
NC_BUILTIN int memcmp(const void* _left, const void* _right, size_t _byteCount);

size_t strlen(const char* _text);
