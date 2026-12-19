// Apps/CompilerTests/StringsAndBlockRoutines.c
//
// A compiler test (ADR-015). What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: 5
// expect output: 4
// expect output: 98
// expect output: xYz
// expect output: 12345
// expect output: aaa45
// expect output: 1
// expect output: 0
#include "Print.h"

static const char GREETING[] = "abc";

int main(void)
{
  const char* text = "hello";
  PrintNumber((long)strlen(text));
  PrintNumber((long)sizeof GREETING);
  PrintNumber(GREETING[1]);
  char buffer[16] = "xyz";
  buffer[1] = 'Y';
  puts(buffer);
  char copy[8];
  memcpy(copy, "12345", 6);
  puts(copy);
  memset(copy, 'a', 3);
  puts(copy);
  PrintNumber(memcmp("abc", "abd", 3) < 0);
  PrintNumber(memcmp("abc", "abc", 3));
  return 0;
}
