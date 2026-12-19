// Apps/CompilerTests/UnsignedAndWideArithmetic.c
//
// A compiler test (ADR-015). What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: 4294967295
// expect output: 1333333333
// expect output: 1099511627776
// expect output: -15000000000
// expect output: 15
// expect output: 4294967295
// expect output: 4294967295
// expect output: 0
// expect output: 9223372036854775807
#include "Print.h"

int main(void)
{
  unsigned int u = 0u;
  u = u - 1u;
  PrintNumber(u);
  unsigned int big = 4000000000u;
  PrintNumber(big / 3u);
  long l = 1L << 40;
  PrintNumber(l);
  long m = -5;
  PrintNumber(m * 3000000000L);
  unsigned long all = 18446744073709551615UL;
  PrintNumber((long)(all >> 60));
  int minusOne = -1;
  unsigned long wide = (unsigned long)minusOne;
  PrintNumber((long)(wide >> 32));
  PrintNumber((long)(unsigned int)minusOne);
  PrintNumber(-1 < 0u);
  PrintNumber(INT64_MAX);
  return 0;
}
