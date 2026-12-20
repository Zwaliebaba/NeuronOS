// Apps/CompilerTests/FloatingConversions.c
//
// Conversions between the floating types and the integer types as a compiler test (ADR-015). Every value converted is
// one C defines the conversion of: a floating value converted to an integer type fits in it once its fraction is gone.
// What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: -3 3 0 0
// expect output: 3900000000 -1000000000000000000 18000000000000000000
// expect output: -32768 255 -128 -2
// expect output: 2147483647 4294967295 -9223372036854775808 18446744073709549568
// expect output: 0 0 1 1
// expect output: -9223372036854775808 9223372036854775808
// expect output: 0x43e0000000000000
// expect output: 0xc3e0000000000000
// expect output: 0xc008000000000000
// expect output: 0x43e0000000000000
// expect output: 0x43e0000000000001
// expect output: 0x43e0000000000002
// expect output: 0x43f0000000000000
// expect output: 0x41efffffffe00000
// expect output: 0xc1e0000000000000
// expect output: 0x5f800000
// expect output: 0x5f000000
// expect output: 0x5f000001
// expect output: 0x4b800000
// expect output: 0xcb800002
// expect output: 0x4f800000
// expect output: 0x4effffff
// expect output: 0x3dcccccd
// expect output: 0x3fb99999a0000000
// expect output: 0x116c2
// expect output: 0x3f800000
// expect output: 0x3f800002
// expect output: 0x80000000
// expect output: 2 18000000000000000000 1 -32768
// expect output: 0x4b800000
// expect output: 0x43e0000000000000
// expect output: 1 1
#include <limits.h>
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

// Values reached at run time, so that what is printed is the interpreter's conversion and not ncc's folding.
static double Same(double _value)
{
  return _value;
}

static unsigned long long SameUnsigned(unsigned long long _value)
{
  return _value;
}

static long long SameSigned(long long _value)
{
  return _value;
}

static int g_truncated = (int)2.75;
static unsigned long long g_large = (unsigned long long)1.8e19;
static float g_rounded = (float)16777217;
static double g_halfway = (double)0x8000000000000400ull;
static bool g_true = (bool)0.5;
static short g_short = (short)-32768.9;

int main(void)
{
  // Floating to integer: the fraction goes, toward zero.
  printf("%d %d %d %d\n", (int)Same(-3.7), (int)Same(3.7), (int)Same(-0.9), (unsigned)Same(-0.9));
  printf("%u %lld %llu\n", (unsigned)Same(3.9e9), (long long)Same(-1e18), (unsigned long long)Same(1.8e19));
  printf("%d %d %d %d\n", (short)Same(-32768.9), (unsigned char)Same(255.9), (signed char)Same(-128.5), (int)(float)Same(-2.5));
  printf("%d %u %lld %llu\n", (int)Same(2147483647.0), (unsigned)Same(4294967295.0), (long long)Same(-0x1p63),
         (unsigned long long)Same(0x1.fffffffffffffp63));
  printf("%d %d %d %d\n", (bool)Same(0.0), (bool)Same(-0.0), (bool)Same(0.5), (bool)(Same(1e308) * 10));
  printf("%lld %llu\n", (long long)(float)Same(-0x1p63), (unsigned long long)(float)Same(0x1p63));

  // Integer to floating: rounded to nearest, ties to even.
  PrintDouble((double)SameSigned(LLONG_MAX));
  PrintDouble((double)SameSigned(LLONG_MIN));
  PrintDouble((double)SameSigned(-3));
  PrintDouble((double)SameUnsigned(0x8000000000000400ull));
  PrintDouble((double)SameUnsigned(0x8000000000000401ull));
  PrintDouble((double)SameUnsigned(0x8000000000000c00ull));
  PrintDouble((double)SameUnsigned(ULLONG_MAX));
  PrintDouble((double)(unsigned int)SameUnsigned(UINT_MAX));
  PrintDouble((double)(int)SameSigned(INT_MIN));
  PrintFloat((float)SameUnsigned(ULLONG_MAX));
  PrintFloat((float)SameUnsigned(0x8000008000000000ull));
  PrintFloat((float)SameUnsigned(0x8000008000000001ull));
  PrintFloat((float)SameSigned(16777217));
  PrintFloat((float)SameSigned(-16777219));
  PrintFloat((float)(unsigned int)SameUnsigned(UINT_MAX));
  PrintFloat((float)(int)SameSigned(0x7fffffbf));

  // Between float and double.
  PrintFloat((float)Same(0.1));
  PrintDouble((double)(float)Same(0.1));
  PrintFloat((float)Same(1e-40));
  PrintFloat((float)Same(0x1.000001p0));
  PrintFloat((float)Same(0x1.000003p0));
  PrintFloat((float)Same(-0.0));

  // Folded where the compiler could, the same.
  printf("%d %llu %d %d\n", g_truncated, g_large, g_true, g_short);
  PrintFloat(g_rounded);
  PrintDouble(g_halfway);
  printf("%d %d\n", (int)2.75 == g_truncated, (float)16777217 == g_rounded);
  return 0;
}
