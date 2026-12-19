// stdio.h — the library's, stages 1, 2a and 2b (Design/Compiler.md, "The stages"): writing text to the console, and
// printf and its kind for integers, strings and floating numbers. A program has no files (AGENTS.md R26), so a stream is one of the
// console's two.
#pragma once

#include <stddef.h>

typedef struct FILE FILE;

#define stdout ((FILE*)1)
#define stderr ((FILE*)2)
#define EOF (-1)

int fputc(int _character, FILE* _stream);
int putc(int _character, FILE* _stream);
int putchar(int _character);
int fputs(const char* restrict _text, FILE* restrict _stream);
int puts(const char* _text);
int fflush(FILE* _stream);

// What stdarg.h calls va_list, under a name of the implementation's so that this header does not declare that one.
typedef void* __nc_va_list;

int printf(const char* restrict _format, ...);
int fprintf(FILE* restrict _stream, const char* restrict _format, ...);
int sprintf(char* restrict _buffer, const char* restrict _format, ...);
int snprintf(char* restrict _buffer, size_t _capacity, const char* restrict _format, ...);
int vprintf(const char* restrict _format, __nc_va_list _list);
int vfprintf(FILE* restrict _stream, const char* restrict _format, __nc_va_list _list);
int vsprintf(char* restrict _buffer, const char* restrict _format, __nc_va_list _list);
int vsnprintf(char* restrict _buffer, size_t _capacity, const char* restrict _format, __nc_va_list _list);
