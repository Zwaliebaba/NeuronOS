// stddef.h — the library's, for ncc's data model: LP64 (Design/Compiler.md, "What C means here").
#pragma once

typedef unsigned long size_t;
typedef long ptrdiff_t;
typedef long max_align_t;
typedef int wchar_t; // UTF-32, as clang has it on x86-64 Linux

#define NULL ((void*)0)

// Works as an expression; not yet where C needs an integer constant expression.
#define offsetof(type, member) ((size_t)&(((type*)0)->member))
