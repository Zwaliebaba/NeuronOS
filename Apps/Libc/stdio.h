// stdio.h — the library's, stage 1 (Design/Compiler.md, "The stages"): writing text to the console. A program has no
// files (AGENTS.md R26), so a stream is one of the console's two.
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
