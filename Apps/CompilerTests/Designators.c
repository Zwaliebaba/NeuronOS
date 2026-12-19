// Apps/CompilerTests/Designators.c
//
// A compiler test (ADR-015). What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: 6 0 3 0 1 2
// expect output: 7 5 6
// expect output: 0 0 0 0 8 9 10
// expect output: 4 0 0
// expect output: x0
// expect output: 1 2 4
// expect output: 33
// expect output: 6 0 3 0 1 2
// expect output: 4 0 0 | 7 5 6 | 1 2 4 | x0
#include "Print.h"

struct Point
{
  int x, y, z;
};

struct Pair
{
  struct Point inner[2];
  int tail;
};

struct Holder
{
  int x[3];
};

struct Named
{
  char name[4];
};

struct Mixed
{
  int a;
  struct
  {
    int b, c;
  };
  int d;
};

union Word
{
  char c;
  int i;
};

static int g_array[] = {[4] = 1, 2, [0] = 6, [2] = 3};
static struct Point g_point = {.y = 5, 6, .x = 7};
static struct Pair g_pair = {.inner[1].y = 8, 9, 10};
static struct Holder g_holder = {.x = {4}};
static struct Named g_named = {.name = "x"};
static struct Mixed g_mixed = {.c = 2, 4, .a = 1};
static union Word g_word = {.i = 33};

static void PrintDigits(int _value)
{
  char digits[12];
  int count = 0;
  do
  {
    digits[count] = (char)('0' + _value % 10);
    ++count;
    _value /= 10;
  } while (_value != 0);
  while (count > 0)
  {
    --count;
    putchar(digits[count]);
  }
}

static void PrintInts(const int* _values, int _count, const char* _end)
{
  for (int index = 0; index < _count; ++index)
  {
    if (index != 0)
    {
      putchar(' ');
    }
    PrintDigits(_values[index]);
  }
  fputs(_end, stdout);
}

int main(void)
{
  PrintInts(g_array, (int)(sizeof g_array / sizeof g_array[0]), "\n");
  PrintInts(&g_point.x, 3, "\n");
  PrintInts(&g_pair.inner[0].x, 6, " ");
  PrintNumber(g_pair.tail);
  PrintInts(g_holder.x, 3, "\n");
  fputs(g_named.name, stdout);
  PrintNumber(g_named.name[1] + g_named.name[2] + g_named.name[3]);
  const int mixed[3] = {g_mixed.a, g_mixed.c, g_mixed.d};
  PrintInts(mixed, 3, "\n");
  PrintNumber(g_word.i);

  int array[] = {[4] = 1, 2, [0] = 6, [2] = 3};
  struct Holder holder = {.x = {4}};
  struct Point point = {.y = 5, 6, .x = 7};
  struct Mixed local = {.c = 2, 4, .a = 1};
  struct Named named = {.name = "x"};
  PrintInts(array, (int)(sizeof array / sizeof array[0]), "\n");
  PrintInts(holder.x, 3, " | ");
  PrintInts(&point.x, 3, " | ");
  const int localMixed[3] = {local.a, local.c, local.d};
  PrintInts(localMixed, 3, " | ");
  fputs(named.name, stdout);
  PrintNumber(named.name[1] + named.name[2] + named.name[3]);
  return 0;
}
