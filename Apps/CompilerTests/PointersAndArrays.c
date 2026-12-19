// Apps/CompilerTests/PointersAndArrays.c
//
// A compiler test (ADR-015). What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: 14
// expect output: 4
// expect output: 1
// expect output: 3
// expect output: 9
// expect output: 23
// expect output: 48
// expect output: 16
// expect output: 10
// expect output: 11
// expect output: 15
// expect output: 16
// expect output: -5
#include "Print.h"

static int Sum(const int* _values, int _count)
{
  int total = 0;
  for (int index = 0; index < _count; ++index)
  {
    total += _values[index];
  }
  return total;
}

int main(void)
{
  int values[5] = {3, 1, 4, 1, 5};
  PrintNumber(Sum(values, 5));
  int* p = values + 2;
  PrintNumber(*p);
  p++;
  PrintNumber(*p);
  PrintNumber(p - values);
  *p = 9;
  PrintNumber(values[3]);
  int grid[3][4];
  for (int i = 0; i < 3; ++i)
  {
    for (int j = 0; j < 4; ++j)
    {
      grid[i][j] = i * 10 + j;
    }
  }
  PrintNumber(grid[2][3]);
  PrintNumber((long)sizeof grid);
  PrintNumber((long)sizeof grid[0]);
  int x = 7;
  int* px = &x;
  *px += 3;
  PrintNumber(x);
  int** ppx = &px;
  **ppx = 11;
  PrintNumber(x);
  int arr[3] = {1, 2, 3};
  int* q = arr;
  q += 2;
  *q *= 5;
  arr[0] <<= 4;
  arr[1] -= 7;
  long acc = 0;
  acc += arr[1];
  PrintNumber(arr[2]);
  PrintNumber(arr[0]);
  PrintNumber(acc);
  return 0;
}
