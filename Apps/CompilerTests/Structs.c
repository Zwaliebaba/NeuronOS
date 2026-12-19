// Apps/CompilerTests/Structs.c
//
// A compiler test (ADR-015). What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: 11
// expect output: 22
// expect output: 30
// expect output: 32
// expect output: 113
// expect output: 114
// expect output: 24
// expect output: 10
#include "Print.h"

typedef struct Point
{
  int x;
  int y;
} Point;

typedef struct Box
{
  Point min;
  Point max;
  char tag;
  long area;
} Box;

static Point Add(Point _a, Point _b)
{
  Point result = {_a.x + _b.x, _a.y + _b.y};
  return result;
}

static void Grow(Box* _box, int _by)
{
  _box->max.x += _by;
  _box->max.y += _by;
}

int main(void)
{
  Point a = {1, 2};
  Point b = {10, 20};
  Point c = Add(a, b);
  PrintNumber(c.x);
  PrintNumber(c.y);
  Box box = {{0, 0}, {3, 4}, 'q', 0};
  Grow(&box, 2);
  box.area = (long)(box.max.x - box.min.x) * (box.max.y - box.min.y);
  PrintNumber(box.area);
  PrintNumber((long)sizeof(Box));
  Box other = box;
  other.tag = 'r';
  PrintNumber(box.tag);
  PrintNumber(other.tag);
  PrintNumber(Add(a, Add(a, b)).y);
  a = b;
  PrintNumber(a.x);
  return 0;
}
