// Apps/CompilerTests/Varargs.c
//
// Functions that take a varying number of arguments (C23 7.16) as a compiler test (ADR-015). What it prints and the
// status it ends with are below.
//
// expect status: 0
// expect output: 0
// expect output: 15
// expect output: -6
// expect output: 9000000000
// expect output: hello, world
// expect output: 22
// expect output: 1212
// expect output: 44
// expect output: 7
#include <stdarg.h>
#include "Print.h"

struct Pair
{
  int first;
  long second;
};

static int SumInts(int _count, ...)
{
  va_list list;
  va_start(list, _count);
  int total = 0;
  for (int index = 0; index < _count; ++index)
  {
    total += va_arg(list, int);
  }
  va_end(list);
  return total;
}

static long Mixed(const char* _shape, ...)
{
  va_list list;
  va_start(list, _shape);
  long total = 0;
  for (const char* letter = _shape; *letter != 0; ++letter)
  {
    switch (*letter)
    {
    case 'i':
      total += va_arg(list, int);
      break;
    case 'l':
      total += va_arg(list, long);
      break;
    case 'u':
      total += (long)va_arg(list, unsigned);
      break;
    case 'p':
      total += *va_arg(list, const int*);
      break;
    case 's':
    {
      const struct Pair pair = va_arg(list, struct Pair);
      total += pair.first * pair.second;
      break;
    }
    default:
      break;
    }
  }
  va_end(list);
  return total;
}

static void PutAll(int _count, ...)
{
  va_list list;
  va_start(list, _count);
  for (int index = 0; index < _count; ++index)
  {
    fputs(va_arg(list, const char*), stdout);
  }
  va_end(list);
  putchar('\n');
}

static int SumList(int _count, va_list _list)
{
  int total = 0;
  for (int index = 0; index < _count; ++index)
  {
    total += va_arg(_list, int);
  }
  return total;
}

static void TwiceOver(int _count, ...)
{
  va_list list;
  va_list again;
  va_start(list, _count);
  va_copy(again, list);
  const int first = SumList(_count, list);
  const int second = SumList(_count, again);
  va_end(again);
  va_end(list);
  PrintNumber(first * 100 + second); // the copy reads the same arguments again
}

static int (*g_pointer)(int, ...) = SumInts;

int main(void)
{
  PrintNumber(SumInts(0));
  PrintNumber(SumInts(5, 1, 2, 3, 4, 5));
  char small = -1;
  short medium = -2;
  PrintNumber(SumInts(3, small, medium, (bool)true - 4));
  PrintNumber(Mixed("ll", 4000000000L, 5000000000L));
  PutAll(3, "hello", ", ", "world");
  const int seven = 7;
  const struct Pair pair = {3, 4};
  PrintNumber(Mixed("iupsl", 1, 2u, &seven, pair, -0L));
  TwiceOver(3, 2, 4, 6);
  PrintNumber(g_pointer(2, 40, 4));
  PrintNumber(Mixed("x") + 7);
  return 0;
}
