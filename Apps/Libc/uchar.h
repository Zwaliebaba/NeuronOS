// uchar.h — the library's: the types of UTF-8, UTF-16 and UTF-32 code units (Design/Compiler.md, "What C means here").
// The conversions to and from multibyte characters come with stage 3b.
#pragma once

// __STDC_UTF_16__ and __STDC_UTF_32__ are the compiler's own, as clang has them.
typedef unsigned char char8_t;
typedef unsigned short char16_t;
typedef unsigned int char32_t;
