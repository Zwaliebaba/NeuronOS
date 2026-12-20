// Apps/CompilerTests/MathRoutines.c
//
// The routines of math.h whose result is exact or one rounding, as a compiler test (ADR-015): rounding to whole numbers, the
// remainders, taking numbers apart and scaling them, the neighbors, the square root and the classes. A number is printed as
// the bits of it in hexadecimal and a number that is not a number as `nan`, since its sign differs from one machine to
// the next. What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: 0000000000000000 0000000000000000 0000000000000000 0000000000000000 0000000000000000 0000000000000000 0000000000000000
// expect output: 00000000 00000000 00000000 00000000 00000000
// expect output: 8000000000000000 8000000000000000 8000000000000000 8000000000000000 8000000000000000 8000000000000000 8000000000000000
// expect output: 80000000 80000000 80000000 80000000 80000000
// expect output: 0000000000000000 3ff0000000000000 0000000000000000 0000000000000000 0000000000000000 0000000000000000 0000000000000000
// expect output: 00000000 3f800000 00000000 00000000 00000000
// expect output: bff0000000000000 8000000000000000 8000000000000000 8000000000000000 8000000000000000 8000000000000000 8000000000000000
// expect output: bf800000 80000000 80000000 80000000 80000000
// expect output: 0000000000000000 3ff0000000000000 0000000000000000 3ff0000000000000 0000000000000000 0000000000000000 0000000000000000
// expect output: 00000000 3f800000 00000000 3f800000 00000000
// expect output: bff0000000000000 8000000000000000 8000000000000000 bff0000000000000 8000000000000000 8000000000000000 8000000000000000
// expect output: bf800000 80000000 80000000 bf800000 80000000
// expect output: 0000000000000000 3ff0000000000000 0000000000000000 3ff0000000000000 3ff0000000000000 3ff0000000000000 3ff0000000000000
// expect output: 00000000 3f800000 00000000 3f800000 3f800000
// expect output: 3ff0000000000000 4000000000000000 3ff0000000000000 4000000000000000 4000000000000000 4000000000000000 4000000000000000
// expect output: 3f800000 40000000 3f800000 40000000 40000000
// expect output: c000000000000000 bff0000000000000 bff0000000000000 c000000000000000 c000000000000000 c000000000000000 c000000000000000
// expect output: c0000000 bf800000 bf800000 c0000000 c0000000
// expect output: 4000000000000000 4008000000000000 4000000000000000 4008000000000000 4000000000000000 4000000000000000 4000000000000000
// expect output: 40000000 40400000 40000000 40400000 40000000
// expect output: c008000000000000 c000000000000000 c000000000000000 c008000000000000 c000000000000000 c000000000000000 c000000000000000
// expect output: c0400000 c0000000 c0000000 c0400000 c0000000
// expect output: 4008000000000000 4010000000000000 4008000000000000 4010000000000000 4010000000000000 4010000000000000 4010000000000000
// expect output: 40400000 40800000 40400000 40800000 40800000
// expect output: 0000000000000000 3ff0000000000000 0000000000000000 0000000000000000 0000000000000000 0000000000000000 0000000000000000
// expect output: 00000000 3f800000 00000000 3f800000 00000000
// expect output: bff0000000000000 8000000000000000 8000000000000000 8000000000000000 8000000000000000 8000000000000000 8000000000000000
// expect output: bf800000 80000000 80000000 bf800000 80000000
// expect output: 432ffffffffffffe 4330000000000000 432ffffffffffffe 4330000000000000 4330000000000000 4330000000000000 4330000000000000
// expect output: 59800000 59800000 59800000 59800000 59800000
// expect output: c330000000000000 c32ffffffffffffe c32ffffffffffffe c330000000000000 c330000000000000 c330000000000000 c330000000000000
// expect output: d9800000 d9800000 d9800000 d9800000 d9800000
// expect output: 4330000000000001 4330000000000001 4330000000000001 4330000000000001 4330000000000001 4330000000000001 4330000000000001
// expect output: 59800000 59800000 59800000 59800000 59800000
// expect output: 4340000000000000 4340000000000000 4340000000000000 4340000000000000 4340000000000000 4340000000000000 4340000000000000
// expect output: 5a000000 5a000000 5a000000 5a000000 5a000000
// expect output: 7e37e43c8800759c 7e37e43c8800759c 7e37e43c8800759c 7e37e43c8800759c 7e37e43c8800759c 7e37e43c8800759c 7e37e43c8800759c
// expect output: 7f800000 7f800000 7f800000 7f800000 7f800000
// expect output: fe37e43c8800759c fe37e43c8800759c fe37e43c8800759c fe37e43c8800759c fe37e43c8800759c fe37e43c8800759c fe37e43c8800759c
// expect output: ff800000 ff800000 ff800000 ff800000 ff800000
// expect output: 0000000000000000 3ff0000000000000 0000000000000000 0000000000000000 0000000000000000 0000000000000000 0000000000000000
// expect output: 00000000 00000000 00000000 00000000 00000000
// expect output: bff0000000000000 8000000000000000 8000000000000000 8000000000000000 8000000000000000 8000000000000000 8000000000000000
// expect output: 80000000 80000000 80000000 80000000 80000000
// expect output: 7ff0000000000000 7ff0000000000000 7ff0000000000000 7ff0000000000000 7ff0000000000000 7ff0000000000000 7ff0000000000000
// expect output: 7f800000 7f800000 7f800000 7f800000 7f800000
// expect output: fff0000000000000 fff0000000000000 fff0000000000000 fff0000000000000 fff0000000000000 fff0000000000000 fff0000000000000
// expect output: ff800000 ff800000 ff800000 ff800000 ff800000
// expect output: nan nan nan nan nan nan nan
// expect output: nan nan nan nan nan
// expect output: 0 0 0 0
// expect output: 0 0
// expect output: 0 1 0 1
// expect output: 0 1
// expect output: 0 -1 0 -1
// expect output: 0 -1
// expect output: 2 2 2 2
// expect output: 2 2
// expect output: -2 -2 -2 -2
// expect output: -2 -2
// expect output: 2 3 2 3
// expect output: 2 3
// expect output: -2 -3 -2 -3
// expect output: -2 -3
// expect output: 2 2 2 2
// expect output: 2 3
// expect output: 123456 123457 123456 123457
// expect output: 123456 123457
// expect output: -123456 -123457 -123456 -123457
// expect output: -123456 -123457
// expect output: 4294967296 4294967297 4294967296 4294967297
// expect output: 4294967296 4294967296
// expect output: 9007199254740992 9007199254740992 9007199254740992 9007199254740992
// expect output: 9007199254740992 9007199254740992
// expect output: 9200000000000000000 9200000000000000000 9200000000000000000 9200000000000000000
// expect output: 9200000267938955264 9200000267938955264
// expect output: -9200000000000000000 -9200000000000000000 -9200000000000000000 -9200000000000000000
// expect output: -9200000267938955264 -9200000267938955264
// expect output: 3ff4cccccccccccc bfe6666666666668 bfe6666666666668 0 3 3fa66668 bf333330
// expect output: bff4cccccccccccc 3fe6666666666668 3fe6666666666668 1 3 bfa66668 3f333330
// expect output: 3ff4cccccccccccc bfe6666666666668 bfe6666666666668 1 3 3fa66668 bf333330
// expect output: 3ff0000000000000 bff0000000000000 bff0000000000000 0 4 3f800000 bf800000
// expect output: 3ff0000000000000 3ff0000000000000 3ff0000000000000 0 2 3f800000 3f800000
// expect output: 3ff0000000000000 bff0000000000000 bff0000000000000 0 2 3f800000 bf800000
// expect output: 3ff0000000000000 3ff0000000000000 3ff0000000000000 0 0 3f800000 3f800000
// expect output: 3ff8000000000000 bfe0000000000000 bfe0000000000000 0 1 3fc00000 bf000000
// expect output: 3fe0000000000000 3fe0000000000000 3fe0000000000000 0 0 3f000000 3f000000
// expect output: bfe0000000000000 bfe0000000000000 bfe0000000000000 0 0 bf000000 bf000000
// expect output: 0000000000000000 0000000000000000 0000000000000000 0 4 00000000 00000000
// expect output: 8000000000000000 8000000000000000 8000000000000000 1 2 80000000 80000000
// expect output: 0000000000000000 0000000000000000 0000000000000000 0 0 00000000 00000000
// expect output: 8000000000000000 8000000000000000 8000000000000000 0 0 80000000 80000000
// expect output: 0000000000000000 0000000000000000 0000000000000000 0 0 nan nan
// expect output: 3f6d205f8ea0ce7e bf6c37b0d3ad0474 bf6c37b0d3ad0474 0 2 nan nan
// expect output: 0000000000000000 0000000000000000 0000000000000000 0 0 nan nan
// expect output: 7ca0000000000000 7ca0000000000000 7ca0000000000000 0 1 nan nan
// expect output: 7fdc6618f4286ebe ffbccf385ebc8a08 ffbccf385ebc8a08 0 2 nan nan
// expect output: 0000000000000001 0000000000000001 0000000000000001 0 0 00000000 00000000
// expect output: 0000000000000000 0000000000000000 0000000000000000 0 0 nan nan
// expect output: 0000000000000000 0000000000000000 0000000000000000 0 2 nan nan
// expect output: 4000000000000000 bff0000000000000 bff0000000000000 0 3 40000000 bf800000
// expect output: 3fb672aed0bb7b38 bf89375646f0f310 bf89375646f0f310 0 5 3d890991 bd078678
// expect output: nan nan nan 0 0 nan nan
// expect output: nan nan nan 0 0 nan nan
// expect output: 4008000000000000 4008000000000000 4008000000000000 0 0 40400000 40400000
// expect output: nan nan nan 0 0 nan nan
// expect output: 0000000000000000 0000000000000000 00000000 00000000 0000000000000000 00000000
// expect output: 0 0 1 1 fff0000000000000
// expect output: 8000000000000000 8000000000000000 80000000 80000000 8000000000000000 80000000
// expect output: 0 0 1 1 fff0000000000000
// expect output: 0000000000000000 3ff0000000000000 00000000 3f800000 3fe0000000000000 3f000000
// expect output: 1 1 0 0 0 0 0000000000000000
// expect output: bfe0000000000000 c000000000000000 bf000000 c0000000 bfe4000000000000 bf200000
// expect output: 2 2 0 0 1 1 3ff0000000000000
// expect output: 3fb999999999999a 0000000000000000 3dcccccd 00000000 3fe999999999999a 3f4ccccd
// expect output: -3 -3 0 0 -4 -4 c010000000000000
// expect output: 3fe93f7ced920000 40fe240000000000 3f4a0000 47f12000 3fee240c9fbe76c9 3f712065
// expect output: 17 17 0 0 16 16 4030000000000000
// expect output: 800012688b70e62b 8000000000000000 80000000 80000000 bfe2688b70e62b00 80000000
// expect output: -1029 0 0 0 -1030 -2147483648 c090180000000000
// expect output: 0000000000000001 0000000000000000 00000000 00000000 3fe0000000000000 00000000
// expect output: -1073 0 0 0 -1074 -2147483648 c090c80000000000
// expect output: 0000000000000000 7fefffffffffffff 00000000 7f800000 3fefffffffffffff 7f800000
// expect output: 1024 0 0 0 1023 2147483647 408ff80000000000
// expect output: 0000000000000000 7ff0000000000000 00000000 7f800000 7ff0000000000000 7f800000
// expect output: 0 0 0 0 7ff0000000000000
// expect output: 8000000000000000 fff0000000000000 80000000 ff800000 fff0000000000000 ff800000
// expect output: 0 0 0 0 7ff0000000000000
// expect output: nan nan nan nan nan nan
// expect output: 0 0 1 1 nan
// expect output: 1 -1030
// expect output: 3ff0000000000000 3ff0000000000000 3ff0000000000000 3f800000
// expect output: 7fe0000000000000 7fe0000000000000 7fe0000000000000 7f800000
// expect output: 7ff0000000000000 7ff0000000000000 7ff0000000000000 7f800000
// expect output: 7fe8000000000000 7fe8000000000000 7fe8000000000000 7f800000
// expect output: fff0000000000000 fff0000000000000 fff0000000000000 ff800000
// expect output: 0010000000000000 0010000000000000 0010000000000000 00000000
// expect output: 0000000000000001 0000000000000001 0000000000000001 00000000
// expect output: 0000000000000000 0000000000000000 0000000000000000 00000000
// expect output: 0000000000000001 0000000000000001 0000000000000001 00000000
// expect output: 0000000000000001 0000000000000001 0000000000000001 00000000
// expect output: 0000000000000002 0000000000000002 0000000000000002 00000000
// expect output: 0000000000000001 0000000000000001 0000000000000001 00000000
// expect output: 0000000000000002 0000000000000002 0000000000000002 00000000
// expect output: 0000000000000002 0000000000000002 0000000000000002 00000000
// expect output: 0000000000000002 0000000000000002 0000000000000002 00000000
// expect output: 0000000000000001 0000000000000001 0000000000000001 00000000
// expect output: 001fffffffffffff 001fffffffffffff 001fffffffffffff 00000000
// expect output: 3ff0000000000000 3ff0000000000000 3ff0000000000000 00000000
// expect output: 79d0000000000000 79d0000000000000 79d0000000000000 00000000
// expect output: 0000000000002f70 0000000000002f70 0000000000002f70 00000000
// expect output: 00000000000002f7 00000000000002f7 00000000000002f7 00000000
// expect output: 36a0000000000000 36a0000000000000 36a0000000000000 00000001
// expect output: 3690000000000000 3690000000000000 3690000000000000 00000000
// expect output: 3698000000000000 3698000000000000 3698000000000000 00000001
// expect output: 47e0000000000000 47e0000000000000 47e0000000000000 7f000000
// expect output: 47f0000000000000 47f0000000000000 47f0000000000000 7f800000
// expect output: 47efffffffffffff 47efffffffffffff 47efffffffffffff 7f800000
// expect output: 7ff0000000000000 7ff0000000000000 7ff0000000000000 7f800000
// expect output: 0000000000000000 0000000000000000 0000000000000000 00000000
// expect output: 7ff0000000000000 7ff0000000000000 7ff0000000000000 7f800000
// expect output: 0000000000000000 0000000000000000 0000000000000000 00000000
// expect output: 0000000000000000 0000000000000000 0000000000000000 00000000
// expect output: 8000000000000000 8000000000000000 8000000000000000 80000000
// expect output: 7ff0000000000000 7ff0000000000000 7ff0000000000000 7f800000
// expect output: nan nan nan nan
// expect output: 3ff0000000000001 3f800001 3ff0000000000000 4000000000000000 0000000000000000
// expect output: 3fefffffffffffff 3f7fffff 0000000000000000 3ff0000000000000 3ff0000000000000
// expect output: 3ff0000000000000 3f800000 3ff0000000000000 3ff0000000000000 0000000000000000
// expect output: bfefffffffffffff bf7fffff bff0000000000000 0000000000000000 0000000000000000
// expect output: bff0000000000001 bf800001 c000000000000000 bff0000000000000 3ff0000000000000
// expect output: 0000000000000001 00000001 0000000000000000 3ff0000000000000 0000000000000000
// expect output: 8000000000000001 80000001 bff0000000000000 0000000000000000 3ff0000000000000
// expect output: 0000000000000001 00000001 8000000000000000 3ff0000000000000 0000000000000000
// expect output: 0000000000000000 00000000 0000000000000000 0000000000000001 0000000000000001
// expect output: 8000000000000000 00000000 8000000000000001 0000000000000000 0000000000000000
// expect output: 0010000000000000 00000001 000fffffffffffff 3ff0000000000000 0000000000000000
// expect output: 000fffffffffffff 00000000 0000000000000000 0010000000000000 0010000000000000
// expect output: 7ff0000000000000 7f800000 7fefffffffffffff 7ff0000000000000 0000000000000000
// expect output: 7fefffffffffffff 7f7fffff 0000000000000000 7ff0000000000000 7ff0000000000000
// expect output: ffefffffffffffff ff7fffff fff0000000000000 0000000000000000 0000000000000000
// expect output: nan nan 3ff0000000000000 3ff0000000000000 nan
// expect output: nan nan 3ff0000000000000 3ff0000000000000 nan
// expect output: 4007ffffffffffff 403fffff 4000000000000000 4008000000000000 3ff0000000000000
// expect output: c008000000000001 c0400001 c010000000000000 c008000000000000 3ff0000000000000
// expect output: c007ffffffffffff c03fffff c008000000000000 4010000000000000 0000000000000000
// expect output: 3696d601ad376ab8 00000000 0000000000000000 3696d601ad376ab9 3696d601ad376ab9
// expect output: 47efffffe0000001 7f800000 47efffffe0000000 7ff0000000000000 0000000000000000
// expect output: 3fb999999999999b 3dccccce 3fb999999999999a 3fb9999b4718c345 0000000000000000
// expect output: 3fffffffffffffff 3fffffff c000000000000000 4000000000000000 4010000000000000
// expect output: 7ff0000000000000 7f800000 7ff0000000000000 7ff0000000000000 0000000000000000
// expect output: ffefffffffffffff ff7fffff fff0000000000000 7ff0000000000000 0000000000000000
// expect output: 3ff6a09e667f3bcd 0000000000000000 8000000000000000 1e60000000000000 5fefffffffffffff nan 7ff0000000000000
// expect output: 3fb504f3 1a3504f3
// expect output: 2 1 0 0 0 0 2
// expect output: 2 1 0 0 0 1 2
// expect output: 4 1 0 0 1 0 4
// expect output: 4 1 0 0 1 1 4
// expect output: 3 1 0 0 0 0 2
// expect output: 3 1 0 0 0 1 2
// expect output: 4 1 0 0 1 0 1
// expect output: 1 0 1 0 0 0 1
// expect output: 1 0 1 0 0 1 1
// expect output: 0 0 0 1 0 0 0
// expect output: 1 1 1 0 1 0 1
// expect output: 0 0 0
// expect output: 1 1 1 1 1
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/// How many numbers the line being printed has: all but the first are set off from the one before by a space.
static int g_fieldCount;

static void Separate(void)
{
  if (g_fieldCount > 0)
  {
    putchar(' ');
  }
  ++g_fieldCount;
}

static void Put(double _value)
{
  uint64_t bits;
  memcpy(&bits, &_value, sizeof bits);
  if (isnan(_value))
  {
    Separate();
    printf("nan");
    return;
  }
  Separate();
  printf("%016llx", (unsigned long long)bits);
}

static void PutFloat(float _value)
{
  uint32_t bits;
  memcpy(&bits, &_value, sizeof bits);
  if (isnan(_value))
  {
    Separate();
    printf("nan");
    return;
  }
  Separate();
  printf("%08x", (unsigned int)bits);
}

static void End(void)
{
  putchar('\n');
  g_fieldCount = 0;
}

static void ToIntegers(double _value)
{
  Put(floor(_value));
  Put(ceil(_value));
  Put(trunc(_value));
  Put(round(_value));
  Put(roundeven(_value));
  Put(rint(_value));
  Put(nearbyint(_value));
  End();
  PutFloat(floorf((float)_value));
  PutFloat(ceilf((float)_value));
  PutFloat(truncf((float)_value));
  PutFloat(roundf((float)_value));
  PutFloat(roundevenf((float)_value));
  End();
}

static void Remainders(double _left, double _right)
{
  int quotient = 0;
  Put(fmod(_left, _right));
  Put(remainder(_left, _right));
  Put(remquo(_left, _right, &quotient));
  Separate();
  printf("%d %d", quotient < 0, (quotient < 0 ? -quotient : quotient) & 7);
  PutFloat(fmodf((float)_left, (float)_right));
  PutFloat(remainderf((float)_left, (float)_right));
  End();
}

static void Scaling(double _value, int _exponent)
{
  Put(ldexp(_value, _exponent));
  Put(scalbn(_value, _exponent));
  Put(scalbln(_value, _exponent));
  PutFloat(scalbnf((float)_value, _exponent));
  End();
}

static void Neighbors(double _from, double _toward)
{
  Put(nextafter(_from, _toward));
  PutFloat(nextafterf((float)_from, (float)_toward));
  Put(fmin(_from, _toward));
  Put(fmax(_from, _toward));
  Put(fdim(_from, _toward));
  End();
}

static void Classes(double _value)
{
  printf("%d %d %d %d %d %d %d\n", fpclassify(_value), isfinite(_value) != 0, isinf(_value) != 0, isnan(_value) != 0, isnormal(_value) != 0,
         signbit(_value) != 0, fpclassify((float)_value));
}

int main(void)
{
  // To an integer, in every direction: seven of double, then five of float.
  const double wholes[] = {0.0,
                           -0.0,
                           0.25,
                           -0.25,
                           0.5,
                           -0.5,
                           0.75,
                           1.5,
                           -1.5,
                           2.5,
                           -2.5,
                           3.5,
                           0.49999999999999994,
                           -0.49999999999999994,
                           4503599627370495.5,
                           -4503599627370495.5,
                           4503599627370497.0,
                           9007199254740993.0,
                           1e300,
                           -1e300,
                           5e-324,
                           -2.2250738585072014e-308,
                           INFINITY,
                           -INFINITY,
                           NAN};
  for (size_t index = 0; index < sizeof wholes / sizeof wholes[0]; ++index)
  {
    ToIntegers(wholes[index]);
  }

  // To an integer type.
  const double rounded[] = {
    0.0, 0.5, -0.5, 1.5, -1.5, 2.5, -2.5, 2.4999999999999996, 123456.5, -123456.5, 4294967296.5, 9007199254740993.0, 9.2e18, -9.2e18};
  for (size_t index = 0; index < sizeof rounded / sizeof rounded[0]; ++index)
  {
    const double value = rounded[index];
    printf("%ld %ld %lld %lld\n", lrint(value), lround(value), llrint(value), llround(value));
    printf("%ld %ld\n", lrintf((float)value), lroundf((float)value));
  }

  // Remainders.
  Remainders(5.3, 2.0);
  Remainders(-5.3, 2.0);
  Remainders(5.3, -2.0);
  Remainders(7.0, 2.0);
  Remainders(5.0, 2.0);
  Remainders(3.0, 2.0);
  Remainders(1.0, 2.0);
  Remainders(1.5, 2.0);
  Remainders(0.5, 1.0);
  Remainders(-0.5, 1.0);
  Remainders(1.0, 0.25);
  Remainders(-6.0, 3.0);
  Remainders(0.0, 3.0);
  Remainders(-0.0, 3.0);
  Remainders(1e300, 3.0);
  Remainders(1e300, 7.0e-3);
  Remainders(1.7976931348623157e308, 5e-324);
  Remainders(1.7976931348623157e308, 1.7976931348623155e308);
  Remainders(1.7976931348623157e308, 1e308);
  Remainders(5e-324, 1.7976931348623157e308);
  Remainders(3e-320, 7e-324);
  Remainders(2.2250738585072014e-308, 1.1125369292536007e-308);
  Remainders(9007199254740993.0, 3.0);
  Remainders(1e22, 0.1);
  Remainders(3.0, 0.0);
  Remainders(INFINITY, 3.0);
  Remainders(3.0, INFINITY);
  Remainders(NAN, 3.0);

  // Taking numbers apart and putting them together.
  const double parts[] = {0.0, -0.0, 1.0, -2.5, 0.1, 123456.789, -1e-310, 5e-324, 1.7976931348623157e308, INFINITY, -INFINITY, NAN};
  for (size_t index = 0; index < sizeof parts / sizeof parts[0]; ++index)
  {
    double whole;
    float wholeFloat;
    int exponent = -77;
    int exponentFloat = -77;
    Put(modf(parts[index], &whole));
    Put(whole);
    PutFloat(modff((float)parts[index], &wholeFloat));
    PutFloat(wholeFloat);
    Put(frexp(parts[index], &exponent));
    PutFloat(frexpf((float)parts[index], &exponentFloat));
    End();
    Separate();
    printf("%d %d %d %d", exponent, exponentFloat, ilogb(parts[index]) == FP_ILOGB0, ilogb(parts[index]) == FP_ILOGBNAN);
    if (isfinite(parts[index]) && parts[index] != 0.0)
    {
      Separate();
      printf("%d %d", ilogb(parts[index]), ilogbf((float)parts[index]));
    }
    Put(logb(parts[index]));
    End();
  }
  printf("%d %d\n", ilogb(INFINITY) == INT_MAX, ilogb(1e-310));

  // Scaling, correctly rounded wherever it lands.
  Scaling(1.0, 0);
  Scaling(1.0, 1023);
  Scaling(1.0, 1024);
  Scaling(1.5, 1023);
  Scaling(-1.0, 1100);
  Scaling(1.0, -1022);
  Scaling(1.0, -1074);
  Scaling(1.0, -1075);
  Scaling(1.5, -1075);
  Scaling(1.0000000000000002, -1075);
  Scaling(1.5, -1074);
  Scaling(1.25, -1074);
  Scaling(1.75, -1074);
  Scaling(2.5, -1074);
  Scaling(3.5, -1075);
  Scaling(1.9999999999999998, -1075);
  Scaling(1.9999999999999998, -1022);
  Scaling(5e-324, 1074);
  Scaling(5e-324, 2000);
  Scaling(3e-320, 1);
  Scaling(3e-320, -3);
  Scaling(1.0, -149);
  Scaling(1.0, -150);
  Scaling(1.5, -150);
  Scaling(1.0, 127);
  Scaling(1.0, 128);
  Scaling(1.9999999999999998, 127);
  Scaling(1.0, 100000);
  Scaling(1.0, -100000);
  Scaling(1.0, INT_MAX);
  Scaling(1.0, INT_MIN);
  Scaling(0.0, 5);
  Scaling(-0.0, -5);
  Scaling(INFINITY, -5);
  Scaling(NAN, 5);

  // The neighbors, and the lesser and the greater.
  Neighbors(1.0, 2.0);
  Neighbors(1.0, 0.0);
  Neighbors(1.0, 1.0);
  Neighbors(-1.0, 0.0);
  Neighbors(-1.0, -2.0);
  Neighbors(0.0, 1.0);
  Neighbors(0.0, -1.0);
  Neighbors(-0.0, 1.0);
  Neighbors(5e-324, 0.0);
  Neighbors(-5e-324, 0.0);
  Neighbors(2.2250738585072009e-308, 1.0);
  Neighbors(2.2250738585072014e-308, 0.0);
  Neighbors(1.7976931348623157e308, INFINITY);
  Neighbors(INFINITY, 0.0);
  Neighbors(-INFINITY, 0.0);
  Neighbors(NAN, 1.0);
  Neighbors(1.0, NAN);
  Neighbors(3.0, 2.0);
  Neighbors(-3.0, -4.0);
  Neighbors(-3.0, 4.0);
  Neighbors(1e-45, 0.0);
  Neighbors(3.4028234663852886e38, INFINITY);
  Neighbors(0.1, 0.1000001);
  Neighbors(2.0, -2.0);
  Neighbors(INFINITY, INFINITY);
  Neighbors(-INFINITY, INFINITY);

  // The square root, the one instruction.
  Put(sqrt(2.0));
  Put(sqrt(0.0));
  Put(sqrt(-0.0));
  Put(sqrt(5e-324));
  Put(sqrt(1.7976931348623157e308));
  Put(sqrt(-1.0));
  Put(sqrt(INFINITY));
  End();
  PutFloat(sqrtf(2.0f));
  PutFloat(sqrtf(1e-45f));
  End();

  // The classes of numbers, and the comparisons that tolerate what is not a number.
  const double kinds[] = {0.0, -0.0, 1.0, -1.0, 1e-310, -1e-310, 1e300, INFINITY, -INFINITY, NAN};
  for (size_t index = 0; index < sizeof kinds / sizeof kinds[0]; ++index)
  {
    Classes(kinds[index]);
  }
  printf("%d %d %d %d %d %d %d\n", isgreater(2.0, 1.0), isgreaterequal(2.0f, 2.0f), isless(1, 2.5), islessequal(NAN, 1.0),
         islessgreater(1.0, 2.0), islessgreater(NAN, 2.0), isunordered(NAN, 2.0f));
  printf("%d %d %d\n", isunordered(1.0, 2.0), isgreater(NAN, NAN), islessgreater(1.0f, 1.0f));
  printf("%d %d %d %d %d\n", FP_NAN != FP_INFINITE, HUGE_VAL == INFINITY, HUGE_VALF == INFINITY, sizeof(float_t) == sizeof(float),
         sizeof(double_t) == sizeof(double));
  return 0;
}
