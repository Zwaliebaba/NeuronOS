// Apps/CompilerTests/PrintfFloating.c
//
// printf's floating conversions (C23 7.23.6.1) as a compiler test (ADR-015). The reference compiler prints through
// glibc, which prints the exact value rounded once, so every digit below is the one C's rule gives. What it prints and
// the status it ends with are below.
//
// expect status: 0
// expect output: [0.000000] [-0.000000] [1.000000] [0.100000]
// expect output: [0.10000000000000000555] [0] [2] [2] [4]
// expect output: [1.000] [0.12] [0.2] [0]
// expect output: [99999999999999991611392] [123456789.000000]
// expect output: [179769313486231570814527423731704356798070567525844996598917476803157260780028538760589558632766878171540458953514382464234321326889464182768467546703537516986049910576551282076245490090389328944075868508455133942304583236903222948165808559332123348274797826204144723168738177180919299881250404026184124858368]
// expect output: [0.000000000000000000000000000001] [1000.00] [9.99]
// expect output: [2.500000] [3.] [0] [0.1]
// expect output: [0.000000e+00] [1.000000e+00] [1.000000e-300] [1.234568E+05]
// expect output: [2e+10] [4e+10] [7.e+00] [1.000e+01] [3.3333333333e-01]
// expect output: [1.797693e+308] [4.940656e-324] [2.22507385850720138309e-308]
// expect output: [9.999999e+00] [1e+01]
// expect output: [0] [100000] [1e+06] [0.0001] [1e-05]
// expect output: [1.23457e+08] [0.0001234] [1.5] [1E-10] [0.1]
// expect output: [1.00000] [0.00000] [100.] [0.5] [2e+01] [1e+02]
// expect output: [0.10000000000000001] [0.33333333333333331] [1.7976931348623157e+308] [4.94066e-324]
// expect output: [1e+06] [1e+07] [0.001] [0.000999]
// expect output: [0x1p+0] [0x1.999999999999ap-4] [-0x0p+0] [0x0p+0] [0X1.FFP+7]
// expect output: [0x0.0000000000001p-1022] [0x1p-1022] [0x1.fffffffffffffp+1023]
// expect output: [0x2p+0] [0x1p+1] [0x1p+0] [0x2.0p+0] [0x1.0p+0] [0x1.99ap-4] [0x1.999999999999a0000000p-4]
// expect output: [0x1.p+0] [0x1.p+0] [0x1.0000000000001p+0]
// expect output: [     3.142] [-2.50e+00 ] [+1.000000] [ 1.000000] [+0.000000e+00]
// expect output: [-000001.50] [2.500e+00] [1.5     ] [+0x0001p+0] [00000001e-05]
// expect output: [      0.6667] [1.23e+04]
// expect output: [  inf] [-INF  ] [  inf] [+inf]
// expect output: [0.100000] [0.1000000015] [0x1.99999ap-4]
// expect output: 7 3.14159 7
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
  // %f: the exact value, rounded to the precision, ties to even.
  printf("[%f] [%f] [%f] [%f]\n", 0.0, -0.0, 1.0, 0.1);
  printf("[%.20f] [%.0f] [%.0f] [%.0f] [%.0f]\n", 0.1, 0.5, 1.5, 2.5, 3.5);
  printf("[%.3f] [%.2f] [%.1f] [%.0f]\n", 1.0005, 0.125, 0.25, 0.49999999999999994);
  printf("[%.0f] [%f]\n", 1e23, 123456789.0);
  printf("[%.0f]\n", DBL_MAX);
  printf("[%.30f] [%.2f] [%.2f]\n", 1e-30, 999.995, 9.995);
  printf("[%F] [%#.0f] [%.0f] [%.1f]\n", 2.5, 3.0, 0.0, 0.05);

  // %e: one digit, the point, the precision's digits, and an exponent of at least two digits.
  printf("[%e] [%e] [%e] [%E]\n", 0.0, 1.0, 1e-300, 123456.789);
  printf("[%.0e] [%.0e] [%#.0e] [%.3e] [%.10e]\n", 2.5e10, 3.5e10, 7.0, 9.9996, 1.0 / 3.0);
  printf("[%e] [%e] [%.20e]\n", DBL_MAX, DBL_TRUE_MIN, DBL_MIN);
  printf("[%e] [%.0e]\n", 9.9999995, 9.5);

  // %g: as %f or %e by the exponent, trailing zeros gone without #.
  printf("[%g] [%g] [%g] [%g] [%g]\n", 0.0, 100000.0, 1000000.0, 1e-4, 1e-5);
  printf("[%g] [%g] [%g] [%G] [%g]\n", 123456789.0, 0.0001234, 1.5, 1e-10, 0.1);
  printf("[%#g] [%#g] [%#.3g] [%.0g] [%.1g] [%.2g]\n", 1.0, 0.0, 100.0, 0.5, 15.0, 99.5);
  printf("[%.17g] [%.17g] [%.17g] [%g]\n", 0.1, 1.0 / 3.0, DBL_MAX, DBL_TRUE_MIN);
  printf("[%g] [%g] [%.3g] [%.3g]\n", 999999.5, 9999995.0, 0.00099995, 0.0009995);

  // %a: hexadecimal, exact unless a precision rounds it.
  printf("[%a] [%a] [%a] [%a] [%A]\n", 1.0, 0.1, -0.0, 0.0, 255.5);
  printf("[%a] [%a] [%a]\n", DBL_TRUE_MIN, DBL_MIN, DBL_MAX);
  printf("[%.0a] [%.0a] [%.0a] [%.1a] [%.1a] [%.3a] [%.20a]\n", 1.5, 2.5, 1.0, 0x1.f8p0, 0x1.08p0, 0.1, 0.1);
  printf("[%#a] [%#.0a] [%a]\n", 1.0, 1.0, 0x1.0000000000001p0);

  // Flags and widths.
  printf("[%10.3f] [%-10.2e] [%+f] [% f] [%+e]\n", 3.14159, -2.5, 1.0, 1.0, 0.0);
  printf("[%010.2f] [%08.3e] [%-8.1f] [%+010a] [%012g]\n", -1.5, 2.5, 1.5, 1.0, 1e-5);
  printf("[%*.*f] [%.*e]\n", 12, 4, 2.0 / 3.0, 2, 12345.0);
  printf("[%5f] [%-6F] [%05f] [%+e]\n", INFINITY, -INFINITY, INFINITY, INFINITY);

  // A float arrives as a double. (%Lf is not here: glibc reads an 80-bit long double whatever the compiler passes.)
  float single = 0.1f;
  printf("[%f] [%.10g] [%a]\n", single, single, single);

  // A buffer that is too small keeps what fits; the count is the whole text's.
  char buffer[8];
  const int count = snprintf(buffer, sizeof buffer, "%.5f", 3.14159265);
  printf("%d %s %zu\n", count, buffer, strlen(buffer));
  return 0;
}
