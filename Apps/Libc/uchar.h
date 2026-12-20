// uchar.h — the library's: the types of UTF-8, UTF-16 and UTF-32 code units (Design/Compiler.md, "What C means here"),
// and from stage 3b the conversions between them and multibyte characters, which are UTF-8, always (C23 7.30.1).
#pragma once

#include <stddef.h>

#include "NcLibcMultibyteState.h"

// __STDC_UTF_16__ and __STDC_UTF_32__ are the compiler's own, as clang has them.
typedef unsigned char char8_t;
typedef unsigned short char16_t;
typedef unsigned int char32_t;
typedef NcLibcMultibyteState mbstate_t;

/// Each takes a state, and a null one means a state of the function's own. A null `_bytes` is the same as the empty
/// string with a count of 1, so it returns 0 in the initial state and is an error in the middle of a character. A null
/// `_bytes` of a writing one is the null code unit, which ends a character or a pair that was begun. The reading ones
/// return the bytes used from `_bytes` (0 for a null character), (size_t)-2 for a character cut short, which the state
/// remembers, (size_t)-1 with errno set to EILSEQ for an invalid one, and (size_t)-3 when they give a code unit left over
/// from an earlier character and use no input: a character that needs two UTF-16 units, or more than one UTF-8 byte.
/// The writing ones return the bytes stored, 0 when they are waiting for the rest of a character, or (size_t)-1.
size_t mbrtoc8(char8_t* restrict _unit, const char* restrict _bytes, size_t _count, mbstate_t* restrict _state);
size_t c8rtomb(char* restrict _bytes, char8_t _unit, mbstate_t* restrict _state);
size_t mbrtoc16(char16_t* restrict _unit, const char* restrict _bytes, size_t _count, mbstate_t* restrict _state);
size_t c16rtomb(char* restrict _bytes, char16_t _unit, mbstate_t* restrict _state);
size_t mbrtoc32(char32_t* restrict _unit, const char* restrict _bytes, size_t _count, mbstate_t* restrict _state);
size_t c32rtomb(char* restrict _bytes, char32_t _unit, mbstate_t* restrict _state);
