// string.h — the library's, stages 1 and 2a (Design/Compiler.md, "The stages"): the block routines, which ncc makes
// instructions of, and the routines on strings. The locale is "C" only, so strcoll and strxfrm are strcmp and a copy.
#pragma once

#include <stddef.h>

#include "Nc/Nc.h"

NC_BUILTIN void* memcpy(void* restrict _target, const void* restrict _source, size_t _byteCount);
NC_BUILTIN void* memmove(void* _target, const void* _source, size_t _byteCount);
NC_BUILTIN void* memset(void* _target, int _value, size_t _byteCount);
NC_BUILTIN int memcmp(const void* _left, const void* _right, size_t _byteCount);

void* memchr(const void* _block, int _value, size_t _byteCount);
void* memccpy(void* restrict _target, const void* restrict _source, int _value, size_t _byteCount);

size_t strlen(const char* _text);

char* strcpy(char* restrict _target, const char* restrict _source);
char* strncpy(char* restrict _target, const char* restrict _source, size_t _byteCount);
char* strcat(char* restrict _target, const char* restrict _source);
char* strncat(char* restrict _target, const char* restrict _source, size_t _byteCount);

int strcmp(const char* _left, const char* _right);
int strncmp(const char* _left, const char* _right, size_t _byteCount);
int strcoll(const char* _left, const char* _right);

char* strchr(const char* _text, int _value);
char* strrchr(const char* _text, int _value);
char* strstr(const char* _text, const char* _part);
size_t strspn(const char* _text, const char* _accepted);
size_t strcspn(const char* _text, const char* _rejected);
char* strpbrk(const char* _text, const char* _accepted);
char* strtok(char* restrict _text, const char* restrict _separators);
size_t strxfrm(char* restrict _target, const char* restrict _source, size_t _byteCount);

char* strdup(const char* _text);
char* strndup(const char* _text, size_t _byteCount);
