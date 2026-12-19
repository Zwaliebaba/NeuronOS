// Apps/CompilerTests/StringToFloating.c
//
// strtod and strtof (C23 7.24.1.5) on the hard cases of rounding, hexadecimal numbers and what is taken of the text, as a
// compiler test (ADR-015). A line is the bits of the result in hexadecimal and the number of characters taken, or `nan`
// with its sign for a result that is not a number. What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: 0000000000000000 1
// expect output: 8000000000000000 4
// expect output: 3fb999999999999a 3
// expect output: c05f400000000000 10
// expect output: 3fe0000000000000 2
// expect output: 4014000000000000 2
// expect output: 44b52d02c7e14af6 4
// expect output: 45f8ee90ff6c373e 30
// expect output: 4340000000000000 16
// expect output: 4340000000000000 18
// expect output: 3ff0000000000000 50
// expect output: 0000000000000001 23
// expect output: 0000000000000000 23
// expect output: 0000000000000001 23
// expect output: 000fffffffffffff 23
// expect output: 0010000000000000 23
// expect output: 7fefffffffffffff 22
// expect output: 7fefffffffffffff 22
// expect output: 7ff0000000000000 22
// expect output: 7ff0000000000000 5
// expect output: 8000000000000000 7
// expect output: 7ff0000000000000 22
// expect output: 0000000000000000 22
// expect output: 3ff0000000000000 55
// expect output: 3ff0000000000001 956
// expect output: 3ff0000000000000 955
// expect output: 3ff0000000000000 58
// expect output: 3ff0000000000000 5
// expect output: 4008000000000000 7
// expect output: bfb0000000000000 8
// expect output: 0000000000000001 9
// expect output: 0000000000000000 9
// expect output: 0000000000000001 23
// expect output: 7fefffffffffffff 22
// expect output: 7ff0000000000000 23
// expect output: 7fefffffffffffff 27
// expect output: 4410000000000000 34
// expect output: 3ff8000000000000 5
// expect output: 0000000000000000 0
// expect output: 0000000000000000 0
// expect output: 0000000000000000 0
// expect output: 0000000000000000 0
// expect output: 3ff0000000000000 1
// expect output: 3ff0000000000000 1
// expect output: 3ff8000000000000 3
// expect output: 0000000000000000 1
// expect output: 0000000000000000 1
// expect output: 3ff0000000000000 3
// expect output: 0000000000000000 1
// expect output: 7ff0000000000000 3
// expect output: fff0000000000000 9
// expect output: 7ff0000000000000 3
// expect output: 7ff0000000000000 8
// expect output: nan 0 3
// expect output: nan 1 4
// expect output: nan 0 10
// expect output: nan 0 3
// expect output: nan 0 3
// expect output: 3dcccccd 3
// expect output: 4b800000 8
// expect output: 4b800000 10
// expect output: 4b800001 19
// expect output: 3f800001 34
// expect output: 3f800000 26
// expect output: 3f800001 27
// expect output: 7f7fffff 21
// expect output: 7f7fffff 21
// expect output: 7f800000 21
// expect output: 7f800000 4
// expect output: 00000001 22
// expect output: 00000000 22
// expect output: 00000001 22
// expect output: 00800000 22
// expect output: 007fffff 22
// expect output: 80000000 6
// expect output: 7f7fffff 14
// expect output: 7f800000 14
// expect output: 00000001 8
// expect output: 00000000 8
// expect output: 00000001 10
// expect output: 3f800001 932
// expect output: nan 0 6
// expect output: ff800000 4
// expect output: 400a000000000000
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/// Prints what strtod made of the text: its bits, or `nan` and its sign, and how many characters it took.
static void ShowDouble(const char* _text)
{
  char* end;
  const double value = strtod(_text, &end);
  uint64_t bits;
  memcpy(&bits, &value, sizeof bits);
  if (isnan(value))
  {
    printf("nan %d %d\n", signbit(value) != 0, (int)(end - _text));
    return;
  }
  printf("%016llx %d\n", (unsigned long long)bits, (int)(end - _text));
}

static void ShowFloat(const char* _text)
{
  char* end;
  const float value = strtof(_text, &end);
  uint32_t bits;
  memcpy(&bits, &value, sizeof bits);
  if (isnan(value))
  {
    printf("nan %d %d\n", signbit(value) != 0, (int)(end - _text));
    return;
  }
  printf("%08x %d\n", (unsigned int)bits, (int)(end - _text));
}

/// A text of `_prefix`, then `_zeros` zeros, then `_suffix`, where the zeros are more than any digit limit.
static const char* Spread(const char* _prefix, int _zeros, const char* _suffix)
{
  static char text[2048];
  size_t length = strlen(_prefix);
  memcpy(text, _prefix, length);
  memset(text + length, '0', (size_t)_zeros);
  length += (size_t)_zeros;
  strcpy(text + length, _suffix);
  return text;
}

int main(void)
{
  // Easy and not so easy decimals, with what follows them left alone.
  ShowDouble("0");
  ShowDouble("-0.0");
  ShowDouble("0.1");
  ShowDouble("  \t-12.5e1xyz");
  ShowDouble(".5");
  ShowDouble("5.");
  ShowDouble("1e23");
  ShowDouble("123456789012345678901234567890");
  ShowDouble("9007199254740993");
  ShowDouble("9007199254740992.5");
  ShowDouble("0.000000000000000000000000000000000000000000001e45");
  // The limits of double: the edge of the subnormals, the least normal and the greatest.
  ShowDouble("4.9406564584124654e-324");
  ShowDouble("2.4703282292062327e-324");
  ShowDouble("2.4703282292062328e-324");
  ShowDouble("2.2250738585072011e-308");
  ShowDouble("2.2250738585072014e-308");
  ShowDouble("1.7976931348623157e308");
  ShowDouble("1.7976931348623158e308");
  ShowDouble("1.7976931348623159e308");
  ShowDouble("1e400");
  ShowDouble("-1e-400");
  ShowDouble("1e99999999999999999999");
  ShowDouble("0e99999999999999999999");
  // The halfway point between 1 and the next double, exactly, then a hair under and over it, however far the hair is.
  ShowDouble("1.00000000000000011102230246251565404236316680908203125");
  ShowDouble(Spread("1.00000000000000011102230246251565404236316680908203125", 900, "1"));
  ShowDouble(Spread("1.00000000000000011102230246251565404236316680908203125", 900, ""));
  ShowDouble("1.00000000000000011102230246251565404236316680908203124999");
  // Hexadecimal.
  ShowDouble("0x1p0");
  ShowDouble("0X1.8P1");
  ShowDouble("-0x.8p-3");
  ShowDouble("0x1p-1074");
  ShowDouble("0x1p-1075");
  ShowDouble("0x1.0000000000001p-1075");
  ShowDouble("0x1.fffffffffffffp1023");
  ShowDouble("0x1.fffffffffffff8p1023");
  ShowDouble("0x1.fffffffffffff7ffffp1023");
  ShowDouble("0xffffffffffffffffffffffff.fffp-30");
  ShowDouble("0x1.8");
  // How much of the text is taken.
  ShowDouble("");
  ShowDouble("-");
  ShowDouble(".");
  ShowDouble("e5");
  ShowDouble("1e");
  ShowDouble("1e+");
  ShowDouble("1.5.5");
  ShowDouble("0x");
  ShowDouble("0x.");
  ShowDouble("0x1p");
  ShowDouble("0xg");
  // Infinities and not a number.
  ShowDouble("inf");
  ShowDouble("-INFINITY");
  ShowDouble("infin");
  ShowDouble("InFiNiTy!");
  ShowDouble("nan");
  ShowDouble("-NaN");
  ShowDouble("nan(abc_1)x");
  ShowDouble("nan(abc");
  ShowDouble("nan(a-b)");
  // The same for float, which is rounded once and not by way of double.
  ShowFloat("0.1");
  ShowFloat("16777217");
  ShowFloat("16777216.5");
  ShowFloat("16777217.0000000001");
  ShowFloat("1.00000005960464477539062500000001");
  ShowFloat("1.000000059604644775390625");
  ShowFloat("1.0000000596046447753906251");
  ShowFloat("3.4028234663852886e38");
  ShowFloat("3.4028235677973366e38");
  ShowFloat("3.4028235677973367e38");
  ShowFloat("1e39");
  ShowFloat("1.4012984643248171e-45");
  ShowFloat("7.0064923216240850e-46");
  ShowFloat("7.0064923216240854e-46");
  ShowFloat("1.1754943508222875e-38");
  ShowFloat("1.1754942106924411e-38");
  ShowFloat("-1e-50");
  ShowFloat("0x1.fffffep127");
  ShowFloat("0x1.ffffffp127");
  ShowFloat("0x1p-149");
  ShowFloat("0x1p-150");
  ShowFloat("0x1.8p-150");
  ShowFloat(Spread("1.00000005960464477539062500000", 900, "1"));
  ShowFloat("nan(1)");
  ShowFloat("-inf");
  // atof is strtod with no end.
  const double parsed = atof("  3.25abc");
  uint64_t bits;
  memcpy(&bits, &parsed, sizeof bits);
  printf("%016llx\n", (unsigned long long)bits);
  return 0;
}
