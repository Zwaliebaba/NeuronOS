// Apps/CompilerTests/IntegerArithmetic.c
//
// A compiler test (ADR-015). What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: 22
// expect output: 12
// expect output: 85
// expect output: 3
// expect output: 2
// expect output: -3
// expect output: -2
// expect output: 136
// expect output: -9
// expect output: 1
// expect output: 21
// expect output: 20
// expect output: -18
// expect output: 0
// expect output: 1
// expect output: 0
// expect output: 1
// expect output: 5
#include "Print.h"

int main(void)
{
  int a = 17;
  int b = 5;
  PrintNumber(a + b);
  PrintNumber(a - b);
  PrintNumber(a * b);
  PrintNumber(a / b);
  PrintNumber(a % b);
  PrintNumber(-a / b);
  PrintNumber(-a % b);
  PrintNumber(a << 3);
  PrintNumber(-a >> 1);
  PrintNumber(a & b);
  PrintNumber(a | b);
  PrintNumber(a ^ b);
  PrintNumber(~a);
  PrintNumber(a < b);
  PrintNumber(a >= b);
  PrintNumber(a == 17 && b != 5);
  PrintNumber(a == 17 || b++);
  PrintNumber(b);
  return 0;
}
