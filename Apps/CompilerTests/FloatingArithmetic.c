// Apps/CompilerTests/FloatingArithmetic.c
//
// Arithmetic on float and double as a compiler test (ADR-015). Each result is printed as its bits, which the reference
// compiler's printf and this one agree on without printing a floating number. No result printed is not a number, whose
// bits C does not fix. What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: 0x3fd3333333333334
// expect output: 0xbfb999999999999a
// expect output: 0x3f947ae147ae147c
// expect output: 0x3fe0000000000000
// expect output: 0x3fd3333333333334
// expect output: 0x3e99999a
// expect output: 0x3ca3d70b
// expect output: 0x3d088889
// expect output: 0xbf666666
// expect output: 0x7ff0000000000000
// expect output: 0xfff0000000000000
// expect output: 0x8000000000000000
// expect output: 0
// expect output: 0x8000000000000000
// expect output: 0x3
// expect output: 0
// expect output: 0x2
// expect output: 0x3ff0000000000000
// expect output: 0x3ff0000000000002
// expect output: 0x3ff0000000000004
// expect output: 0 1 0 0 0 0
// expect output: 1 0 1 0
// expect output: 1 1 0
// expect output: 4 1 0 1 0
// expect output: 0x4004000000000000
// expect output: 0x40000000
// expect output: 10
// expect output: 0x3ff0000000000000
// expect output: 0x40400000
// expect output: 0x4014000000000000
// expect output: 0x7e37e43c8800759c
// expect output: 0x401c000000000000
// expect output: 0x3dcccccd
// expect output: 0x3dcccccd
// expect output: 0x3fb99999a0000000
// expect output: 0x4008000000000000
// expect output: 4 8 8 8
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static void PrintDouble(double _value)
{
  uint64_t bits = 0;
  memcpy(&bits, &_value, sizeof bits);
  printf("%#llx\n", (unsigned long long)bits);
}

static void PrintFloat(float _value)
{
  uint32_t bits = 0;
  memcpy(&bits, &_value, sizeof bits);
  printf("%#x\n", (unsigned int)bits);
}

// A value reached at run time, so that what is printed is the interpreter's arithmetic and not ncc's folding.
static double Twice(double _value)
{
  return _value * 2;
}

static float Half(float _value)
{
  return _value / 2;
}

struct Point
{
  float x;
  double y;
};

static struct Point Scaled(struct Point _point, float _by)
{
  struct Point result = {_point.x * _by, _point.y * _by};
  return result;
}

static double Sum(int _count, ...)
{
  va_list arguments;
  va_start(arguments, _count);
  double sum = 0;
  for (int index = 0; index < _count; ++index)
  {
    sum += va_arg(arguments, double);
  }
  va_end(arguments);
  return sum;
}

static double g_table[] = {1.5, -0.0, 0.1, 1e300, 0x1p-1074};
static float g_single = 0.1f;
static float g_narrowed = 0.1;
static double g_widened = 0.1f;
static double g_fromInteger = 3;
static const double g_folded = 0.1 + 0.2;

int main(void)
{
  double a = Twice(0.05);
  double b = Twice(0.1);
  PrintDouble(a + b);
  PrintDouble(a - b);
  PrintDouble(a * b);
  PrintDouble(a / b);
  PrintDouble(g_folded);

  float x = Half(0.2f);
  float y = Half(0.4f);
  PrintFloat(x + y);
  PrintFloat(x * y);
  PrintFloat(x / 3);
  PrintFloat(x - 1);

  // Infinities, signed zeros and subnormal numbers.
  double huge = Twice(1e308);
  double negativeZero = -Twice(0.0);
  PrintDouble(huge);
  PrintDouble(-huge);
  PrintDouble(negativeZero);
  PrintDouble(negativeZero + 0.0);
  PrintDouble(negativeZero + negativeZero);
  PrintDouble(g_table[4] * 3);
  PrintDouble(g_table[4] / 2);
  PrintDouble(g_table[4] * 3 / 2);

  // Rounding is to nearest, ties to even.
  double one = Twice(0.5);
  PrintDouble(one + 0x1p-53);
  PrintDouble(one + 0x1p-52 + 0x1p-53);
  PrintDouble(one + 0x1p-51 + 0x1p-52 + 0x1p-53);

  // Comparisons: one that is not a number is unordered, and two zeros are equal.
  double nan = huge - huge;
  printf("%d %d %d %d %d %d\n", nan == nan, nan != nan, nan<1, nan >= 1, 1> nan, !nan);
  printf("%d %d %d %d\n", negativeZero == 0.0, negativeZero < 0.0, a < b, b <= a);
  printf("%d %d %d\n", x < y, x == Half(0.2f), y > 0.2f);

  // Conditions: a value is true unless it is a zero, and one that is not a number is true.
  int count = 0;
  for (double step = 0; step < 1; step += 0.25)
  {
    ++count;
  }
  printf("%d %d %d %d %d\n", count, nan ? 1 : 0, negativeZero ? 1 : 0, nan && a, b * 0 || negativeZero);
  if (negativeZero)
  {
    puts("not reached");
  }
  while (huge)
  {
    huge = 0;
  }

  // Increments and compound assignments.
  double counter = 1.5;
  counter++;
  ++counter;
  counter--;
  PrintDouble(counter);
  float single = 1;
  single += 2;
  single *= 1.5;
  single /= 2;
  single -= 0.25f;
  PrintFloat(single);
  int integer = 7;
  integer += 0.5;
  integer *= 1.5;
  printf("%d\n", integer);
  PrintDouble(integer > 0 ? 1 : 2.5);

  // Members, arrays, arguments, results, and the further arguments of a variadic function.
  struct Point point = Scaled((struct Point){1.5f, 2.5}, 2);
  PrintFloat(point.x);
  PrintDouble(point.y);
  double total = 0;
  for (int index = 0; index < 4; ++index)
  {
    total += g_table[index];
  }
  PrintDouble(total);
  PrintDouble(Sum(3, 1.5, 2.5f, 3.0));
  PrintFloat(g_single);
  PrintFloat(g_narrowed);
  PrintDouble(g_widened);
  PrintDouble(g_fromInteger);
  printf("%zu %zu %zu %zu\n", sizeof(float), sizeof(double), sizeof(long double), alignof(double));
  return 0;
}
