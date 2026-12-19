// ctype.h — the library's, stage 2a (Design/Compiler.md, "The stages"): the character classes of the "C" locale, which
// are ASCII's. Each is a function. An argument is an unsigned char's value or EOF; EOF is in no class and is its own
// lower and upper case.
#pragma once

int isalnum(int _character);
int isalpha(int _character);
int isblank(int _character);
int iscntrl(int _character);
int isdigit(int _character);
int isgraph(int _character);
int islower(int _character);
int isprint(int _character);
int ispunct(int _character);
int isspace(int _character);
int isupper(int _character);
int isxdigit(int _character);

int tolower(int _character);
int toupper(int _character);
