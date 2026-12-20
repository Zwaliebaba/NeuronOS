// MathErrorDouble.c — the error function and its complement of math.h for double (stage 3b): erf and erfc, and erfl and
// erfcl, which are them as a long double is a double here. Each is within one unit in the last place (ulp) of the exact
// value, and the bound below is about 0.7. Build/CheckMath.py holds them to MPFR. Their tables are those of the float
// functions (MathErrorTables.c), which hold each value as two doubles.
//
// Three pieces, each in double-double only where the accuracy needs it. Throughout, a number is `high` + `low` and the
// sums and products of two doubles are exact (NcLibcDdSum, NcLibcDdProduct).
//
//   Small |x|, below 1/2. With c the nearest of 0, 1/8, ..., 1/2 and h = x - c (exact, |h| at most 1/16),
//   erf(c + h) = erf(c) + F h (1 + v), with F = 2/sqrt(pi) exp(-c^2) and v = sum b_n h^n / (n+1) for n = 1 to 14,
//   where b_n are the coefficients of exp(-2ct - t^2): b_0 = 1, b_1 = -2c, (n+1) b_(n+1) = -2c b_n - 2 b_(n-1). The
//   tables hold erf(c) and F as two doubles each, and F h is formed exactly as two doubles, so that the only errors
//   are those of v (which is below 2^-4 and carries 2^-52 relative: 2^-56 of the result at the most, an eighth of
//   a unit of the last place at c = 1/2) and of the rounding of the small terms, 2^-53 of 2^-50: nothing. The terms of v
//   after n = 14 are below 2^-60 of F h. The result is the sum of the exact parts rounded once, so its error is 0.5 ulp
//   and the 0.14 ulp.
//
//   erfcx(x) = exp(x^2) erfc(x), for x from 1/2 to 27.3. Between 1/2 and 7.5 it is the series about the nearest of
//   the centers k/8 of the float tables: with h = x - c, y' = 2 x y - 2/sqrt(pi) gives a_1 = 2 c a_0 - 2/sqrt(pi), formed
//   in double-double since it cancels, and (n+1) a_(n+1) = 2c a_n + 2 a_(n-1). The recurrence is unstable in the
//   relative error of a_n for large c, but a_n h^n stays small, and the absolute error 2^-53 of a_2 reaches the sum as
//   2^-61 (h^2 is at most 2^-8). From 7.5 up, it is the asymptotic series 1/(x sqrt(pi)) sum (-1)^n (2n-1)!! t^n with
//   t = 1/(2x^2): its least term, at n = x^2 or more, is below e^-56 relative, and it is summed until the terms
//   are below 2^-60. 1/x is formed in double-double. The error of erfcx is about 2^-56 relative in the first range and
//   2^-57 in the second.
//
//   exp(-x^2) = 2^-k exp(r), x^2 exact as two doubles, k the nearest integer to x^2 / ln 2 and r = k ln 2 - x^2 formed
//   from ln 2 as its first 32 bits (k times it is exact) and the rest, then exp(r) = 1 + r + r^2 T(r), T the series of
//   1/n! (n at least 2) to r^14, |r| at most 0.35, a remainder of 2^-59 at most. The 1 + r is kept as two doubles, so
//   the error of exp(r) is that of r^2 T (at most 0.07): 2^-57 relative.
//
//   erfc(x) for x of 1/2 or more is 2^-k exp(r) erfcx(x), the product of two numbers of two doubles, rounded once, and
//   its error is those of the two factors, 2^-56 and 2^-57 relative: with the rounding, 0.5 + 0.3 ulp at the worst. It is
//   scaled by 2^-k in two steps where k is above 1000, which rounds only once. Where the result is subnormal it was
//   rounded to 53 bits first and then to the grid: the two roundings together are below 0.75 of a unit of 2^-1074.
//
// erf(x) for 1/2 or more is 1 - erfc(x) with erfc as two doubles (it is below 0.48 and at most 2^-53 of the result
// matters), erf is 1 from |x| = 6 on (erfc(6) is 2e-17, below 2^-54) and odd. erfc of a negative x is 1 + erf(-x) for
// -x below 1/2, 2 - erfc(-x) from there to -6, with the subtraction in two doubles, and 2 below that.
//
// errno: ERANGE where the result is zero or subnormal and not exact: erf of a number whose magnitude is below 2^-1021
// or so, and erfc from 26.55 up. Nothing else sets it.
#include <errno.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "NcLibc.h"
#include "NcLibcMath.h"
#include "NcLibcMathError.h"

/// The terms of the series: of v (b_1 to b_N), of erfcx's (a_0 to a_N) and of the exponential's polynomial.
constexpr int NC_LIBC_ERRORD_ERF_LAST = 14;
constexpr int NC_LIBC_ERRORD_ERFCX_LAST = 24;

/// The least argument of the exponential path, the greatest argument of the table of erfcx, and the least of the
/// asymptotic series.
constexpr double NC_LIBC_ERRORD_SMALL_LIMIT = 0.5;
constexpr double NC_LIBC_ERRORD_ASYMPTOTIC_FROM = 7.5;

/// From here erf is 1, and from here on erfc is zero when rounded.
constexpr double NC_LIBC_ERRORD_ERF_ONE = 6.0;
constexpr double NC_LIBC_ERRORD_ERFC_ZERO = 27.3;

/// A magnitude below which erf scales its argument up so that the products have a low half.
constexpr double NC_LIBC_ERRORD_TINY = 0x1p-900;

static double DoubleFromBits(uint64_t _bits)
{
  double value;
  memcpy(&value, &_bits, sizeof value);
  return value;
}

/// The sum of two doubles, the first the larger in magnitude, as two.
static NcLibcDd FastTwoSum(double _large, double _small)
{
  const double sum = _large + _small;
  return (NcLibcDd){sum, _small - (sum - _large)};
}

/// The value times 2^_exponent, from -1100 to 0: the one rounding is the last, and the first step is exact since the
/// value is far above 2^-100.
static double ScaleDown(double _value, int _exponent)
{
  int exponent = _exponent;
  double value = _value;
  if (exponent < -1000)
  {
    value *= 0x1p-1000;
    exponent += 1000;
  }
  return value * DoubleFromBits((uint64_t)(exponent + 1023) << 52);
}

/// erf(x) for a magnitude below 1/2, as two doubles whose first is the double nearest to it, to a relative 2^-56.
static NcLibcDd ErfSmall(double _x)
{
  const int step = (int)(_x * 8.0 + 0.5);
  const double center = (double)step * 0.125;
  const double offset = _x - center;
  const double erfHigh = NcLibcErrorErfTable[4 * step];
  const double erfLow = NcLibcErrorErfTable[4 * step + 1];
  const double factorHigh = NcLibcErrorErfTable[4 * step + 2];
  const double factorLow = NcLibcErrorErfTable[4 * step + 3];
  // b_n of exp(-2 c t - t^2).
  double coefficient[NC_LIBC_ERRORD_ERF_LAST + 1];
  coefficient[0] = 1.0;
  coefficient[1] = -2.0 * center;
  for (int index = 1; index < NC_LIBC_ERRORD_ERF_LAST; ++index)
  {
    coefficient[index + 1] = (-2.0 * center * coefficient[index] - 2.0 * coefficient[index - 1]) / (double)(index + 1);
  }
  double series = coefficient[NC_LIBC_ERRORD_ERF_LAST] / (double)(NC_LIBC_ERRORD_ERF_LAST + 1);
  for (int index = NC_LIBC_ERRORD_ERF_LAST - 1; index >= 1; --index)
  {
    series = coefficient[index] / (double)(index + 1) + offset * series;
  }
  series *= offset;
  const NcLibcDd product = NcLibcDdProduct(factorHigh, offset);
  const NcLibcDd sum = NcLibcDdSum(erfHigh, product.high);
  const double tail = sum.low + erfLow + product.low + factorLow * offset + product.high * series;
  return FastTwoSum(sum.high, tail);
}

/// exp(x^2) erfc(x) for x of 1/2 to 7.5 or more, as two doubles, to a relative 2^-56.
static NcLibcDd ErfcxTable(double _x)
{
  int step = (int)(_x * 8.0 + 0.5);
  if (step > NC_LIBC_ERROR_ERFCX_LAST)
  {
    step = NC_LIBC_ERROR_ERFCX_LAST;
  }
  const double center = (double)step * 0.125;
  const double offset = _x - center;
  const int row = 2 * (step - NC_LIBC_ERROR_ERFCX_FIRST);
  const double a0High = NcLibcErrorErfcxTable[row];
  const double a0Low = NcLibcErrorErfcxTable[row + 1];
  // a_1 = 2 c a_0 - 2 / sqrt(pi), which cancels, so in two doubles.
  const NcLibcDd scaled = NcLibcDdProduct(2.0 * center, a0High);
  const NcLibcDd difference = NcLibcDdSum(scaled.high, -NcLibcErrorTwoOverRootPi[0]);
  const NcLibcDd a1 = FastTwoSum(difference.high, difference.low + scaled.low + 2.0 * center * a0Low - NcLibcErrorTwoOverRootPi[1]);
  double previous = a0High;
  double current = a1.high;
  double coefficient[NC_LIBC_ERRORD_ERFCX_LAST + 1];
  coefficient[0] = a0High;
  coefficient[1] = a1.high;
  for (int index = 1; index < NC_LIBC_ERRORD_ERFCX_LAST; ++index)
  {
    const double next = (2.0 * center * current + 2.0 * previous) / (double)(index + 1);
    coefficient[index + 1] = next;
    previous = current;
    current = next;
  }
  double series = coefficient[NC_LIBC_ERRORD_ERFCX_LAST];
  for (int index = NC_LIBC_ERRORD_ERFCX_LAST - 1; index >= 2; --index)
  {
    series = coefficient[index] + offset * series;
  }
  series *= offset * offset;
  const NcLibcDd linear = NcLibcDdProduct(a1.high, offset);
  const NcLibcDd sum = NcLibcDdSum(a0High, linear.high);
  const double tail = sum.low + a0Low + linear.low + a1.low * offset + series;
  return FastTwoSum(sum.high, tail);
}

/// exp(x^2) erfc(x) for x of 7.5 up to 27.3, as two doubles, to a relative 2^-57.
static NcLibcDd ErfcxAsymptotic(double _x)
{
  const NcLibcDd square = NcLibcDdProduct(_x, _x);
  const double t = 0.5 / square.high;
  // sum over n of (-1)^n (2n-1)!! t^n, less its first term.
  double term = 1.0;
  double sigma = 0.0;
  for (int index = 1; index < 80; ++index)
  {
    term = -term * (double)(2 * index - 1) * t;
    sigma += term;
    if (term < 0x1p-62 && term > -0x1p-62)
    {
      break;
    }
  }
  // 1/x in two doubles.
  const double reciprocalHigh = 1.0 / _x;
  const NcLibcDd check = NcLibcDdProduct(reciprocalHigh, _x);
  const double reciprocalLow = ((1.0 - check.high) - check.low) / _x;
  const NcLibcDd reciprocal = {reciprocalHigh, reciprocalLow};
  const NcLibcDd rootPi = {0.5 * NcLibcErrorTwoOverRootPi[0], 0.5 * NcLibcErrorTwoOverRootPi[1]};
  const NcLibcDd base = NcLibcDdMultiply(reciprocal, rootPi);
  return FastTwoSum(base.high, base.low + base.high * sigma);
}

/// erfc(x) 2^k for x from 1/2 to 27.3: the value as two doubles to a relative 2^-55.5, and k.
static NcLibcDd ErfcScaled(double _x, int* _k)
{
  const NcLibcDd erfcx = _x < NC_LIBC_ERRORD_ASYMPTOTIC_FROM ? ErfcxTable(_x) : ErfcxAsymptotic(_x);
  // exp(-x^2) = 2^-k exp(r), r = k ln 2 - x^2.
  const NcLibcDd square = NcLibcDdProduct(_x, _x);
  const int k = (int)(square.high * NcLibcErrorInverseLn2 + 0.5);
  const double kd = (double)k;
  const double first = kd * NcLibcErrorLn2Short[0] - square.high;
  const double second = kd * NcLibcErrorLn2Short[1] - square.low;
  const NcLibcDd r = NcLibcDdSum(first, second);
  const double rHigh = r.high;
  const double rLow = r.low;
  double polynomial = NcLibcErrorExpCoefficients[NC_LIBC_ERROR_EXP_TERMS - 1];
  for (int index = NC_LIBC_ERROR_EXP_TERMS - 2; index >= 0; --index)
  {
    polynomial = NcLibcErrorExpCoefficients[index] + rHigh * polynomial;
  }
  const NcLibcDd one = FastTwoSum(1.0, rHigh);
  const double correction = one.low + rHigh * rHigh * polynomial + rLow * (1.0 + rHigh);
  // exp(r) = one.high + correction, and the product with erfcx in two doubles.
  const NcLibcDd product = NcLibcDdProduct(one.high, erfcx.high);
  const double tail = product.low + one.high * erfcx.low + correction * erfcx.high;
  *_k = k;
  return FastTwoSum(product.high, tail);
}

double erf(double _x)
{
  if (_x != _x)
  {
    return _x;
  }
  const double magnitude = _x < 0.0 ? -_x : _x;
  if (magnitude == 0.0)
  {
    return _x;
  }
  double result;
  if (magnitude >= NC_LIBC_ERRORD_ERF_ONE)
  {
    result = 1.0;
  }
  else if (magnitude < NC_LIBC_ERRORD_SMALL_LIMIT)
  {
    if (magnitude < NC_LIBC_ERRORD_TINY)
    {
      result = ErfSmall(magnitude * 0x1p100).high * 0x1p-100;
    }
    else
    {
      result = ErfSmall(magnitude).high;
    }
    if (result < 0x1p-1022)
    {
      errno = ERANGE;
    }
  }
  else
  {
    int k;
    const NcLibcDd scaled = ErfcScaled(magnitude, &k);
    const double scale = NcLibcPowerOfTwo(-k);
    const NcLibcDd difference = NcLibcDdSum(1.0, -scaled.high * scale);
    result = difference.high + (difference.low - scaled.low * scale);
  }
  return _x < 0.0 ? -result : result;
}

double erfc(double _x)
{
  if (_x != _x)
  {
    return _x;
  }
  if (_x < 0.0)
  {
    const double magnitude = -_x;
    if (magnitude < NC_LIBC_ERRORD_SMALL_LIMIT)
    {
      const NcLibcDd erfValue = magnitude < NC_LIBC_ERRORD_TINY ? (NcLibcDd){0.0, 0.0} : ErfSmall(magnitude);
      const NcLibcDd sum = NcLibcDdSum(1.0, erfValue.high);
      return sum.high + (sum.low + erfValue.low);
    }
    if (magnitude >= NC_LIBC_ERRORD_ERF_ONE)
    {
      return 2.0;
    }
    int k;
    const NcLibcDd scaled = ErfcScaled(magnitude, &k);
    const double scale = NcLibcPowerOfTwo(-k);
    const NcLibcDd difference = NcLibcDdSum(2.0, -scaled.high * scale);
    return difference.high + (difference.low - scaled.low * scale);
  }
  if (_x < NC_LIBC_ERRORD_SMALL_LIMIT)
  {
    const NcLibcDd erfValue = _x < NC_LIBC_ERRORD_TINY ? (NcLibcDd){0.0, 0.0} : ErfSmall(_x);
    const NcLibcDd difference = NcLibcDdSum(1.0, -erfValue.high);
    return difference.high + (difference.low - erfValue.low);
  }
  if (_x >= NC_LIBC_ERRORD_ERFC_ZERO)
  {
    if (_x < INFINITY)
    {
      errno = ERANGE;
    }
    return 0.0;
  }
  int k;
  const NcLibcDd scaled = ErfcScaled(_x, &k);
  const double result = ScaleDown(scaled.high, -k);
  if (result < 0x1p-1022)
  {
    errno = ERANGE;
  }
  return result;
}

long double erfl(long double _x)
{
  return erf(_x);
}

long double erfcl(long double _x)
{
  return erfc(_x);
}
