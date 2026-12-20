// Apps/CompilerTests/IntegerConversions.c
//
// A compiler test (ADR-015). What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: -31
// expect output: 7
// expect output: 5
// expect output: 5
// expect output: 3
// expect output: 4
// expect output: 31
// expect output: 4
// expect output: 31
// expect output: 4
// expect output: 15
// expect output: 3
// expect output: 17
// expect output: 3
// expect output: 0
// expect output: 1
// expect output: 42
// expect output: 2
// expect output: 7
// expect output: 4
// expect output: 0
// expect output: 0
// expect output: 0
// expect output: 0
// expect output: 0
// expect output: 0
// expect output: 0
// expect output: 0
// expect output: 0
// expect output: 1
// expect output: 0
// expect output: 1
// expect output: 0
// expect output: 1
// expect output: 0
// expect output: 1
// expect output: 0
// expect output: 1
// expect output: 0
// expect output: 1
// expect output: 1295
// expect output: 2
// expect output: 1295
// expect output: 2
// expect output: -1295
// expect output: 3
// expect output: 1
// expect output: 1
// expect output: 5
// expect output: 2
// expect output: 5
// expect output: 7
// expect output: 0
// expect output: 0
// expect output: 0
// expect output: 0
// expect output: 0
// expect output: 0
// expect output: 1
// expect output: 1
// expect output: 9223372036854775807
// expect output: 19
// expect output: 9223372036854775807
// expect output: 19
// expect output: -9223372036854775808
// expect output: 20
// expect output: -9223372036854775808
// expect output: 20
// expect output: 9223372036854775807
// expect output: 26
// expect output: -9223372036854775808
// expect output: 27
// expect output: 9223372036854775807
// expect output: 18
// expect output: 9223372036854775807
// expect output: 18
// expect output: -9223372036854775808
// expect output: 19
// expect output: 9223372036854775807
// expect output: 20
// expect output: 4294967295
// expect output: 4294967295
// expect output: 20
// expect output: 4294967295
// expect output: 4294967295
// expect output: 20
// expect output: 4294967295
// expect output: 4294967295
// expect output: 18
// expect output: 4294967295
// expect output: 4294967295
// expect output: 19
// expect output: 4294967295
// expect output: 4294967295
// expect output: 2
// expect output: 0
// expect output: 0
// expect output: 2
// expect output: 1
// expect output: 0
// expect output: 10
// expect output: 0
// expect output: 0
// expect output: 0
// expect output: 0
// expect output: 15
// expect output: 6
// expect output: 1
// expect output: 1
// expect output: 1
// expect output: 1
// expect output: 1
// expect output: 123456789012
// expect output: 1
// expect output: 123
// expect output: -45
// expect output: 0
// expect output: 0
// expect output: 10
// expect output: -9000000000
// expect output: 9000000000
// expect output: 0
// expect output: 5
// expect output: 5
// expect output: 0
// expect output: 2147483647
// expect output: 2147483647
// expect output: 9000000000
// expect output: 9000000000
// expect output: 9223372036854775807
// expect output: 9000000000
// expect output: 0
// expect output: 9223372036854775807
#include "Print.h"

#include <limits.h>
#include <stdlib.h>

// Prints the value, then how many characters the conversion used: 0 if it found no number.
static void Show(const char* _text, int _base)
{
  char* end = NULL;
  const long value = strtol(_text, &end, _base);
  PrintNumber(value);
  PrintNumber(end - _text);
}

static void ShowUnsigned(const char* _text, int _base)
{
  char* end = NULL;
  const unsigned long value = strtoul(_text, &end, _base);
  // Printed in two halves, so that no value is read as signed.
  PrintNumber((long)(value >> 32));
  PrintNumber((long)(value & 0xFFFFFFFFul));
  PrintNumber(end - _text);
}

int main(void)
{
  Show("  -0x1F", 0);
  Show("0b101", 0);
  Show("0B11", 2);
  Show("0x1f", 16);
  Show("0X1F", 0);
  Show("017", 0);
  Show("017", 10);
  Show("0", 0);
  Show("42abc", 10);
  Show("  +7", 10);
  Show("-", 10);
  Show("", 10);
  Show("   ", 10);
  Show("abc", 10);
  Show("0x", 0);
  Show("0xg", 0);
  Show("0b", 0);
  Show("0b2", 0);
  Show("0b2", 2);
  Show("08", 0);
  Show("zz", 36);
  Show("Zz", 36);
  Show("-zz", 36);
  Show("12", 2);
  Show("12", 3);
  Show("\t\n\v\f\r 5", 10);
  Show("- 5", 10);
  Show("--5", 10);
  Show("+-5", 10);
  Show("1 2", 10);

  // Overflow clamps.
  Show("9223372036854775807", 10);
  Show("9223372036854775808", 10);
  Show("-9223372036854775808", 10);
  Show("-9223372036854775809", 10);
  Show("99999999999999999999999999", 10);
  Show("-99999999999999999999999999", 10);
  Show("0x7fffffffffffffff", 0);
  Show("0x8000000000000000", 0);
  Show("-0x8000000000000000", 0);
  Show("0xffffffffffffffffff", 16);

  // The unsigned ones.
  ShowUnsigned("18446744073709551615", 10);
  ShowUnsigned("18446744073709551616", 10);
  ShowUnsigned("0xFFFFFFFFFFFFFFFF", 0);
  ShowUnsigned("0x10000000000000000", 0);
  ShowUnsigned("-1", 10);
  ShowUnsigned("-0", 10);
  ShowUnsigned("4294967296", 10);
  ShowUnsigned("junk", 10);
  ShowUnsigned("0b1111", 0);

  // The long long ones.
  char* end = NULL;
  PrintNumber(strtoll("-9223372036854775808", &end, 10) == LLONG_MIN);
  PrintNumber(strtoll("9223372036854775808", &end, 10) == LLONG_MAX);
  PrintNumber(strtoll("-9223372036854775809", &end, 10) == LLONG_MIN);
  PrintNumber(strtoull("18446744073709551615", &end, 10) == ULLONG_MAX);
  PrintNumber(strtoull("18446744073709551616", &end, 10) == ULLONG_MAX);
  PrintNumber(strtoll("123456789012", NULL, 10));
  PrintNumber((long)(strtoull("-1", NULL, 10) == ULLONG_MAX));

  // atoi, atol, atoll.
  PrintNumber(atoi("123"));
  PrintNumber(atoi("  -45xyz"));
  PrintNumber(atoi("xyz"));
  PrintNumber(atoi("0x10"));
  PrintNumber(atoi("010"));
  PrintNumber(atol("-9000000000"));
  PrintNumber(atoll("9000000000"));
  PrintNumber(atoll(""));

  // abs, labs, llabs.
  PrintNumber(abs(5));
  PrintNumber(abs(-5));
  PrintNumber(abs(0));
  PrintNumber(abs(INT_MIN + 1));
  PrintNumber(abs(INT_MAX));
  PrintNumber(labs(-9000000000L));
  PrintNumber(labs(9000000000L));
  PrintNumber(labs(LONG_MIN + 1));
  PrintNumber(llabs(-9000000000LL));
  PrintNumber(llabs(0));
  PrintNumber(llabs(LLONG_MIN + 1));
  return 0;
}
