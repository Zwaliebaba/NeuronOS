// Apps/CompilerTests/Errno.c
//
// errno (C23 7.5): what it is, the three numbers C names, and where the library sets it: the conversions of text to
// integers and to floating numbers, which set ERANGE and leave it alone otherwise. A line says what a call returned and
// whether it set ERANGE; nothing but the program clears errno. What it prints and the status it ends with are below.
//
// expect status: 0
// expect output: 33 34 84
// expect output: 0
// expect output: 33
// expect output: 84 1
// expect output: 85 4
// expect output: 9223372036854775807       9223372036854775807 0  9223372036854775807 0 1 1
// expect output: 9223372036854775808       9223372036854775807 1  9223372036854775808 0 1 1
// expect output: -9223372036854775808     -9223372036854775808 0  9223372036854775808 0 1 1
// expect output: -9223372036854775809     -9223372036854775808 1  9223372036854775807 0 1 1
// expect output: 18446744073709551615      9223372036854775807 1 18446744073709551615 0 1 1
// expect output: 18446744073709551616      9223372036854775807 1 18446744073709551615 1 1 1
// expect output: -1                                         -1 0 18446744073709551615 0 1 1
// expect output: -18446744073709551615    -9223372036854775808 1                    1 0 1 1
// expect output: -18446744073709551616    -9223372036854775808 1 18446744073709551615 1 1 1
// expect output: 0xffffffffffffffff        9223372036854775807 1 18446744073709551615 0 1 1
// expect output: 0x10000000000000000       9223372036854775807 1 18446744073709551615 1 1 1
// expect output: zzzzzzzzzzzzzz            9223372036854775807 1 18446744073709551615 1 1 1
// expect output:    +42                                     42 0                   42 0 1 1
// expect output: 12abc                                      12 0                   12 0 1 1
// expect output: none                                        0 0                    0 0 1 1
// expect output:                                             0 0                    0 0 1 1
// expect output: 99999999999999999999999999999999999999999999  9223372036854775807 1 18446744073709551615 1 1 1
// expect output: 123 33
// expect output: 0 33
// expect output: 1.5 33
// expect output: inf 33
// expect output: 1 33
// expect output: 1 5 34
// expect output: D 1e309                              7ff0000000000000 1
// expect output: D -1e309                             fff0000000000000 1
// expect output: D 1.7976931348623157e308             7fefffffffffffff 0
// expect output: D 1.7976931348623158e308             7fefffffffffffff 0
// expect output: D 1.7976931348623159e308             7ff0000000000000 1
// expect output: D 1e99999                            7ff0000000000000 1
// expect output: D 0x1p99999                          7ff0000000000000 1
// expect output: D 0x1.fffffffffffffp1023             7fefffffffffffff 0
// expect output: D 0x1p1024                           7ff0000000000000 1
// expect output: D inf                                7ff0000000000000 0
// expect output: D -infinity                          fff0000000000000 0
// expect output: D nan                                7ff8000000000000 0
// expect output: D 1e-324                             0000000000000000 1
// expect output: D 2e-324                             0000000000000000 1
// expect output: D 3e-324                             0000000000000001 1
// expect output: D 5e-324                             0000000000000001 1
// expect output: D 4.9406564584124654e-324            0000000000000001 1
// expect output: D 1e-400                             0000000000000000 1
// expect output: D 1e-99999                           0000000000000000 1
// expect output: D -1e-400                            8000000000000000 1
// expect output: D 0x1p-1074                          0000000000000001 0
// expect output: D 0x1p-1075                          0000000000000000 1
// expect output: D 0x1.8p-1075                        0000000000000001 1
// expect output: D 0x1p-1076                          0000000000000000 1
// expect output: D 0x1.8p-1074                        0000000000000002 1
// expect output: D 0x1.4p-1074                        0000000000000001 1
// expect output: D 1.0e-310                           000012688b70e62b 1
// expect output: D 0x1p-1030                          0000100000000000 0
// expect output: D 2.2250738585072009e-308            000fffffffffffff 1
// expect output: D 2.2250738585072011e-308            000fffffffffffff 1
// expect output: D 2.2250738585072012e-308            0010000000000000 1
// expect output: D 2.2250738585072014e-308            0010000000000000 0
// expect output: D 0x1p-1022                          0010000000000000 0
// expect output: D 0x0.fffffffffffffp-1022            000fffffffffffff 0
// expect output: D 0x0.fffffffffffff8p-1022           0010000000000000 1
// expect output: D 0x0.fffffffffffff7p-1022           000fffffffffffff 1
// expect output: D 0                                  0000000000000000 0
// expect output: D 0e-400                             0000000000000000 0
// expect output: D 0e999999                           0000000000000000 0
// expect output: D 0x0p-9999                          0000000000000000 0
// expect output: D -0.0                               8000000000000000 0
// expect output: F 1e39                               7f800000 1
// expect output: F 3.4028235e38                       7f7fffff 0
// expect output: F 3.4028236e38                       7f800000 1
// expect output: F 3.4028235677973366e38              7f7fffff 0
// expect output: F 0x1.fffffep127                     7f7fffff 0
// expect output: F 0x1p128                            7f800000 1
// expect output: F 1e-46                              00000000 1
// expect output: F 1e-45                              00000001 1
// expect output: F 1.4e-45                            00000001 1
// expect output: F 7e-46                              00000000 1
// expect output: F 7.0064923216240861e-46             00000001 1
// expect output: F 0x1p-149                           00000001 0
// expect output: F 0x1p-150                           00000000 1
// expect output: F 0x1.8p-150                         00000001 1
// expect output: F 1.1754942e-38                      007fffff 1
// expect output: F 1.1754943e-38                      00800000 1
// expect output: F 1.17549435e-38                     00800000 0
// expect output: F 0x0.fffffep-126                    007fffff 0
// expect output: F 0x0.ffffffp-126                    00800000 1
// expect output: F 0x1p-126                           00800000 0
// expect output: F 0                                  00000000 0
// expect output: F 0e-99                              00000000 0

#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void Integer(const char* _text, int _base)
{
  errno = 0;
  const long long signedValue = strtoll(_text, NULL, _base);
  const int signedRange = errno == ERANGE;
  errno = 0;
  const unsigned long long unsignedValue = strtoull(_text, NULL, _base);
  const int unsignedRange = errno == ERANGE;
  errno = 0;
  const long longValue = strtol(_text, NULL, _base);
  const int longRange = errno == ERANGE;
  errno = 0;
  const unsigned long unsignedLongValue = strtoul(_text, NULL, _base);
  const int unsignedLongRange = errno == ERANGE;
  printf("%-24s %20lld %d %20llu %d %d %d\n", _text, signedValue, signedRange, unsignedValue, unsignedRange,
         longValue == signedValue && longRange == signedRange, unsignedLongValue == unsignedValue && unsignedLongRange == unsignedRange);
}

static void Double(const char* _text)
{
  errno = 0;
  const double value = strtod(_text, NULL);
  uint64_t bits;
  memcpy(&bits, &value, sizeof bits);
  printf("D %-34s %016llx %d\n", _text, (unsigned long long)bits, errno == ERANGE);
}

static void Single(const char* _text)
{
  errno = 0;
  const float value = strtof(_text, NULL);
  uint32_t bits;
  memcpy(&bits, &value, sizeof bits);
  printf("F %-34s %08x %d\n", _text, (unsigned)bits, errno == ERANGE);
}

int main(void)
{
  printf("%d %d %d\n", EDOM, ERANGE, EILSEQ);

  // errno is an int lvalue that starts at zero, and has an address.
  printf("%d\n", errno);
  errno = EDOM;
  printf("%d\n", errno);
  int* where = &errno;
  *where = EILSEQ;
  printf("%d %d\n", errno, where == &errno);
  errno += 1;
  printf("%d %zu\n", errno, sizeof errno);
  errno = 0;

  // Integers: the largest and smallest values that fit are no error, and one more is.
  Integer("9223372036854775807", 10);
  Integer("9223372036854775808", 10);
  Integer("-9223372036854775808", 10);
  Integer("-9223372036854775809", 10);
  Integer("18446744073709551615", 10);
  Integer("18446744073709551616", 10);
  Integer("-1", 10);
  Integer("-18446744073709551615", 10);
  Integer("-18446744073709551616", 10);
  Integer("0xffffffffffffffff", 16);
  Integer("0x10000000000000000", 0);
  Integer("zzzzzzzzzzzzzz", 36);
  Integer("   +42", 10);
  Integer("12abc", 10);
  Integer("none", 10);
  Integer("", 10);
  Integer("99999999999999999999999999999999999999999999", 10);

  // Nothing clears errno: a conversion that is fine leaves what was there.
  errno = EDOM;
  long fine = strtol("123", NULL, 10);
  printf("%ld %d\n", fine, errno);
  fine = strtol("", NULL, 10);
  printf("%ld %d\n", fine, errno);
  double fineDouble = strtod("1.5", NULL);
  printf("%g %d\n", fineDouble, errno);
  fineDouble = strtod("inf", NULL);
  printf("%g %d\n", fineDouble, errno);
  fineDouble = strtod("nan", NULL);
  printf("%d %d\n", fineDouble != fineDouble, errno);
  errno = 0;

  // And one that is not leaves ERANGE, and a later good one does not undo it.
  long clamped = strtol("99999999999999999999", NULL, 10);
  long later = strtol("5", NULL, 10);
  printf("%d %ld %d\n", clamped == LONG_MAX, later, errno);
  errno = 0;

  // Floating numbers: too large, exactly the largest, the first number that rounds to infinity.
  Double("1e309");
  Double("-1e309");
  Double("1.7976931348623157e308");
  Double("1.7976931348623158e308");
  Double("1.7976931348623159e308");
  Double("1e99999");
  Double("0x1p99999");
  Double("0x1.fffffffffffffp1023");
  Double("0x1p1024");
  Double("inf");
  Double("-infinity");
  Double("nan");
  // Too small: zero from a number that is not zero, and a subnormal number that is not the exact value.
  Double("1e-324");
  Double("2e-324");
  Double("3e-324");
  Double("5e-324");
  Double("4.9406564584124654e-324");
  Double("1e-400");
  Double("1e-99999");
  Double("-1e-400");
  Double("0x1p-1074");
  Double("0x1p-1075");
  Double("0x1.8p-1075");
  Double("0x1p-1076");
  Double("0x1.8p-1074");
  Double("0x1.4p-1074");
  Double("1.0e-310");
  Double("0x1p-1030");
  Double("2.2250738585072009e-308");
  Double("2.2250738585072011e-308");
  Double("2.2250738585072012e-308");
  Double("2.2250738585072014e-308");
  Double("0x1p-1022");
  Double("0x0.fffffffffffffp-1022");
  Double("0x0.fffffffffffff8p-1022");
  Double("0x0.fffffffffffff7p-1022");
  // Zero is not too small, whatever its exponent.
  Double("0");
  Double("0e-400");
  Double("0e999999");
  Double("0x0p-9999");
  Double("-0.0");

  Single("1e39");
  Single("3.4028235e38");
  Single("3.4028236e38");
  Single("3.4028235677973366e38");
  Single("0x1.fffffep127");
  Single("0x1p128");
  Single("1e-46");
  Single("1e-45");
  Single("1.4e-45");
  Single("7e-46");
  Single("7.0064923216240861e-46");
  Single("0x1p-149");
  Single("0x1p-150");
  Single("0x1.8p-150");
  Single("1.1754942e-38");
  Single("1.1754943e-38");
  Single("1.17549435e-38");
  Single("0x0.fffffep-126");
  Single("0x0.ffffffp-126");
  Single("0x1p-126");
  Single("0");
  Single("0e-99");
  return 0;
}
