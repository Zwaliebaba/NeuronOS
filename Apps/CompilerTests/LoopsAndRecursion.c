// Apps/CompilerTests/LoopsAndRecursion.c
//
// A compiler test (ADR-015). What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: 6765
// expect output: 2432902008176640000
// expect output: 25
// expect output: 0
#include "Print.h"

static int Fibonacci(int _n)
{
  return _n < 2 ? _n : Fibonacci(_n - 1) + Fibonacci(_n - 2);
}

static long Factorial(int _n)
{
  long result = 1;
  for (int index = 2; index <= _n; ++index)
  {
    result *= index;
  }
  return result;
}

int main(void)
{
  PrintNumber(Fibonacci(20));
  PrintNumber(Factorial(20));
  int total = 0;
  int k = 0;
  while (k < 10)
  {
    k++;
    if (k % 2 == 0)
    {
      continue;
    }
    total += k;
    if (k > 7)
    {
      break;
    }
  }
  PrintNumber(total);
  do
  {
    total -= 5;
  } while (total > 0);
  PrintNumber(total);
  return 0;
}
