// Apps/CompilerTests/CompoundLiterals.c
//
// A compound literal (C23 6.5.3.6) as a compiler test (ADR-015). What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: 36
// expect output: 3
// expect output: 15
// expect output: 456
// expect output: 12
// expect output: 78
// expect output: 9
// expect output: hi
// expect output: 30
#include "Print.h"

struct Point
{
  int x, y;
};

static int* g_values = (int[]){4, 5, 6};
static const struct Point* g_origin = &(const struct Point){7, 8};

static struct Point MakePoint(int _x, int _y)
{
  return (struct Point){_x, _y};
}

static int Sum(struct Point _point)
{
  return _point.x + _point.y;
}

int main(void)
{
  // Initialized again each time it is evaluated, so each pass starts from the same values.
  int total = 0;
  for (int pass = 0; pass < 3; ++pass)
  {
    int* pair = (int[]){pass, 10};
    pair[0] += 1;
    total += pair[0] + pair[1];
  }
  PrintNumber(total);
  PrintNumber(Sum(MakePoint(1, 2)));
  PrintNumber(Sum((struct Point){.y = 5, .x = 10}));
  PrintNumber(g_values[0] * 100 + g_values[1] * 10 + g_values[2]);
  PrintNumber((long)sizeof (int[]){1, 2, 3});
  PrintNumber(g_origin->x * 10 + g_origin->y);
  struct Point* point = &(struct Point){4, 5};
  PrintNumber(point->x + point->y);
  fputs((const char[]){"hi\n"}, stdout);
  (int[2]){1, 2}[0] = 3;
  PrintNumber((int[]){10, 20, 30}[2]);
  return 0;
}
