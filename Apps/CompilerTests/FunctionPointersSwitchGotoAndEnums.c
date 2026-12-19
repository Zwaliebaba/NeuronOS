// Apps/CompilerTests/FunctionPointersSwitchGotoAndEnums.c
//
// A compiler test (ADR-015). What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: 7
// expect output: 12
// expect output: 42
// expect output: 6
// expect output: green
// expect output: other
// expect output: 6
// expect output: 5
// expect output: 5
#include "Print.h"

typedef int (*Operation)(int, int);

static int Plus(int _a, int _b)
{
  return _a + _b;
}

static int Times(int _a, int _b)
{
  return _a * _b;
}

static Operation g_operations[2] = {Plus, Times};

enum Color
{
  ColorRed,
  ColorGreen = 5,
  ColorBlue
};

static const char* NameOf(enum Color _color)
{
  switch (_color)
  {
  case ColorRed:
    return "red";
  case ColorGreen:
    return "green";
  default:
    return "other";
  }
}

int main(void)
{
  PrintNumber(g_operations[0](3, 4));
  PrintNumber(g_operations[1](3, 4));
  Operation operation = Times;
  PrintNumber(operation(6, 7));
  PrintNumber((*operation)(2, 3));
  puts(NameOf(ColorGreen));
  puts(NameOf(ColorBlue));
  PrintNumber(ColorBlue);
  int n = 0;
again:
  n++;
  if (n < 5)
  {
    goto again;
  }
  PrintNumber(n);
  int fall = 0;
  switch (2)
  {
  case 1:
    fall += 1;
  case 2:
    fall += 2;
  case 3:
    fall += 3;
    break;
  case 4:
    fall += 4;
  }
  PrintNumber(fall);
  return 0;
}
