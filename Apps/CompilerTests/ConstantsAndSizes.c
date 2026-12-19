// Apps/CompilerTests/ConstantsAndSizes.c
//
// A compiler test (ADR-015). What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: 8
// expect output: 8
// expect output: 8
// expect output: 2
// expect output: 100
#include "Print.h"

constexpr int SIZE = 4;
static_assert(sizeof(long) == 8);
static_assert(SIZE * 2 == 8, "constexpr");

int main(void)
{
  int values[SIZE * 2];
  values[0] = 0;
  PrintNumber((long)(sizeof values / sizeof values[0]));
  PrintNumber((long)sizeof(int*));
  PrintNumber((long)alignof(long));
  int i = 0;
  int j = (i++, i++, i);
  PrintNumber(j);
  PrintNumber(i > 1 ? 100 : 200);
  return values[0];
}
