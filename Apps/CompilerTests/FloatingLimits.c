// Apps/CompilerTests/FloatingLimits.c
//
// float.h's macros (C23 5.2.5.3.3) as a compiler test (ADR-015): the reference compiler's float.h and ncc's library's
// must agree. What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: 1 24 53 53 17
// expect output: 6 15 15 9 17 17
// expect output: -125 -1021 -37 -307
// expect output: 128 1024 38 308
// expect output: 0x7f7fffff
// expect output: 0x800000
// expect output: 0x34000000
// expect output: 0x1
// expect output: 0x7fefffffffffffff
// expect output: 0x10000000000000
// expect output: 0x3cb0000000000000
// expect output: 0x1
// expect output: 0x7fefffffffffffff
// expect output: 0x3cb0000000000000
// expect output: 0x7f800000
// expect output: 0xfff0000000000000
// expect output: 1 1
#include <float.h>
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

static_assert(FLT_EVAL_METHOD == 0);
static_assert(FLT_RADIX == 2);

static const double g_limits[] = {DBL_MAX, DBL_MIN, DBL_EPSILON, DBL_TRUE_MIN, LDBL_MAX, LDBL_EPSILON};

int main(void)
{
  printf("%d %d %d %d %d\n", FLT_ROUNDS, FLT_MANT_DIG, DBL_MANT_DIG, LDBL_MANT_DIG, DECIMAL_DIG);
  printf("%d %d %d %d %d %d\n", FLT_DIG, DBL_DIG, LDBL_DIG, FLT_DECIMAL_DIG, DBL_DECIMAL_DIG, LDBL_DECIMAL_DIG);
  printf("%d %d %d %d\n", FLT_MIN_EXP, DBL_MIN_EXP, FLT_MIN_10_EXP, DBL_MIN_10_EXP);
  printf("%d %d %d %d\n", FLT_MAX_EXP, DBL_MAX_EXP, FLT_MAX_10_EXP, DBL_MAX_10_EXP);
  PrintFloat(FLT_MAX);
  PrintFloat(FLT_MIN);
  PrintFloat(FLT_EPSILON);
  PrintFloat(FLT_TRUE_MIN);
  for (int index = 0; index < 6; ++index)
  {
    PrintDouble(g_limits[index]);
  }
  PrintFloat(INFINITY);
  PrintDouble(-(double)INFINITY);
  printf("%d %d\n", FLT_MAX < INFINITY, DBL_MIN / 2 > 0);
  return 0;
}
