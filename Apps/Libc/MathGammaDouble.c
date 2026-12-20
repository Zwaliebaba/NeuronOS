// MathGammaDouble.c — lgamma and tgamma of math.h for double (stage 3b), and lgammal and tgammal, which are them as a long
// double is a double here. Each is within one unit in the last place (ulp) of the exact value on every input; the
// design bound is 0.52 ulp (the one rounding of a result known to 2^-90), and Build/CheckMath.py holds them to MPFR.
// There is no `signgam`: math.h has none. Every number below is two doubles (a double-double, NcLibcMath.h), whose
// operations are good to 2^-100 relative.
//
// tgamma. With m the nearest integer to x and z = x - m (exact, |z| at most 1/2), Gamma(x) = Gamma(1+z) (z+1) (z+2) ...
// (z+m-1) for m of 1 or more, and Gamma(1+z) / (z (z-1) ... (z+m)) for m of 0 or less. Each factor is a sum of two
// doubles, so it is exact as a double-double, and so is each product: the error of the 170 or so factors is 170 times
// 2^-102. Gamma(1+z) is the reciprocal of the series c_0 + c_1 z + ... + c_34 z^34 (MathGammaTables.c), whose remainder is
// below 2^-110. The result is about 2^-95 from exact, relative, and the rounding to a double is the one error left
// (it rounds a number of two doubles to one: 0.5 ulp). The product is kept scaled below 2^500 and its power of two
// kept beside it, applied at the end by scalbn, so that nothing overflows within it. A result in the subnormal range
// is rounded to a double first and then to the grid, which adds at most 0.25 of a unit of 2^-1074 to the 0.5. The result
// overflows from 171.62 up, and is a zero from -184 or so down, where its sign is the sign of the gamma function
// (negative on (-1, 0), (-3, -2) ... as the integer part of x is odd). For |x| below 2^-60 the result is 1/x, which
// differs from Gamma(x) = 1/x - 0.577 by less than a unit in the last place of 1/x divided by 2^8.
//
// lgamma. For x of 16 or more, Stirling's series (x - 1/2) ln x - x + ln(2 pi)/2 + sum B_2k / (2k (2k-1) x^(2k-1)) to k = 17,
// whose first omitted term is below 2^-106; ln of a double-double is the logarithm of its mantissa in [3/4, 3/2) moved to
// the nearest j/64 (a table of ln(j/64)), then twice the arctangent-hyperbolic series in s = (m - c) / (m + c), |s| below
// 2^-7.5, to s^15 (the omitted term is below 2^-120), plus a multiple of ln 2. Below 16 the argument is shifted up by an
// integer n to 16 or more, Gamma(x) = Gamma(x+n) / (x (x+1) ... (x+n-1)), and the logarithm of the product (in
// double-double) taken. That is good to an absolute 2^-94 of the largest term, 30 or so, and the result is not below
// 0.3 where it is used (the values 0.65 to 2.65 are not computed this way). Between 0.65 and 2.65, where lgamma has its
// zeros at 1 and 2, the series about 1 and about 2 are used: ln Gamma(1+z) = -gamma z + sum (-1)^k zeta(k) z^k / k, and
// ln Gamma(2+w) = (1-gamma) w + sum (-1)^k (zeta(k) - 1) w^k / k, to 48 terms (the table's header asserts the first term
// omitted is below 2^-70 of the first), which are relative to the result: the value is z (or w) times a sum that is not
// near zero. lgamma(1) = lgamma(2) = +0. For a negative x, ln |Gamma(x)| = ln pi - ln |sin(pi r)| - ln Gamma(1-x), r = x
// less the nearest integer (exact), with 1-x as a double-double and sin(pi r) from its series in double-double, or
// -ln |r| + (pi r)^2/6 where |r| is below 2^-30. Where the result is small, near the 29 zeros between -2 and -17 where
// the two sides cancel (the nearest double to the zero at -2.457... gives 5.6e-17, so an absolute 2^-94 would be a
// relative 2^-39), the series about the zero is used instead, ln |Gamma(x0 + t)| = c_1 t + ... + c_5 t^5 with the zero
// x0 in three doubles, so that t is good to 2^-150, and the coefficients (table) from the reflection formula, in the
// double-double of each: for |t| up to 2^-26 / |c_1|, which is a result of 1.5e-8 or less, where the radius of
// convergence is at least 2^26 times that. That is relative to the result, and where the series is not used the result is
// above 1.5e-8 and the relative error is below 2^-94 / 2^-26 = 2^-68. For |x| of 2^60 or more, lgamma is x (ln x - 1) to a
// relative 2^-60, and it overflows from 2.53e305 up. Zeros and poles: lgamma(0) and of a negative integer are +infinity.
//
// errno: EDOM for tgamma of a negative integer and of minus infinity; ERANGE for an infinite result from a finite
// argument (a pole, an overflow) and for a zero or subnormal result, which is never exact. Nothing else sets it.
#include <errno.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "NcLibc.h"
#include "NcLibcMath.h"
#include "NcLibcMathGamma.h"
#include "NcLibcMathGammaDouble.h"

/// The width of the table of the logarithm's centers j/64.
constexpr double NC_LIBC_GAMMAD_STIRLING_FROM = 16.0;
constexpr double NC_LIBC_GAMMAD_HUGE = 0x1p60;

/// The ranges of the series about 1 and 2.
constexpr double NC_LIBC_GAMMAD_ONE_FROM = 0.65;
constexpr double NC_LIBC_GAMMAD_ONE_TO = 1.35;
constexpr double NC_LIBC_GAMMAD_TWO_TO = 2.65;

/// The arguments from which tgamma overflows and below which it is a zero.
constexpr double NC_LIBC_GAMMAD_TGAMMA_OVERFLOW = 172.0;
constexpr double NC_LIBC_GAMMAD_TGAMMA_ZERO = -185.0;

static NcLibcDd DdOf(double _value)
{
  return (NcLibcDd){_value, 0.0};
}

static NcLibcDd DdOfTable(const double* _table, int _index)
{
  return (NcLibcDd){_table[2 * _index], _table[2 * _index + 1]};
}

/// ln of a positive double-double, to a relative 2^-100 of the larger of it and 1.
static NcLibcDd LogDd(NcLibcDd _value)
{
  int exponent;
  frexp(_value.high, &exponent);
  NcLibcDd scaled = {scalbn(_value.high, -exponent), scalbn(_value.low, -exponent)};
  if (scaled.high < 0.75)
  {
    scaled.high *= 2.0;
    scaled.low *= 2.0;
    --exponent;
  }
  const int step = (int)(scaled.high * 64.0 + 0.5);
  const double center = (double)step / 64.0;
  const NcLibcDd s = NcLibcDdDivide(NcLibcDdSubtract(scaled, DdOf(center)), NcLibcDdAdd(scaled, DdOf(center)));
  const NcLibcDd square = NcLibcDdMultiply(s, s);
  NcLibcDd series = DdOfTable(NcLibcGammaAtanhCoefficients, NC_LIBC_GAMMA_ATANH_TERMS - 1);
  for (int index = NC_LIBC_GAMMA_ATANH_TERMS - 2; index >= 0; --index)
  {
    series = NcLibcDdAdd(NcLibcDdMultiply(series, square), DdOfTable(NcLibcGammaAtanhCoefficients, index));
  }
  const NcLibcDd ratio = NcLibcDdMultiplyDouble(NcLibcDdMultiply(s, NcLibcDdAdd(DdOf(1.0), NcLibcDdMultiply(square, series))), 2.0);
  const NcLibcDd logCenter = DdOfTable(NcLibcGammaLogTable, step - NC_LIBC_GAMMA_LOG_FIRST);
  const NcLibcDd logExponent = NcLibcDdMultiplyDouble(DdOfTable(NcLibcGammaLn2, 0), (double)exponent);
  return NcLibcDdAdd(NcLibcDdAdd(logExponent, logCenter), ratio);
}

/// ln Gamma(y) for a double-double y of 16 or more and below 2^60, by Stirling's series.
static NcLibcDd LgammaStirling(NcLibcDd _y)
{
  NcLibcDd result = NcLibcDdMultiply(NcLibcDdSubtract(_y, DdOf(0.5)), LogDd(_y));
  result = NcLibcDdSubtract(result, _y);
  result = NcLibcDdAdd(result, DdOfTable(NcLibcGammaHalfLn2Pi, 0));
  const NcLibcDd inverse = NcLibcDdDivide(DdOf(1.0), _y);
  const NcLibcDd square = NcLibcDdMultiply(inverse, inverse);
  NcLibcDd series = DdOfTable(NcLibcGammaStirling, NC_LIBC_GAMMA_STIRLING_TERMS - 1);
  for (int index = NC_LIBC_GAMMA_STIRLING_TERMS - 2; index >= 0; --index)
  {
    series = NcLibcDdAdd(NcLibcDdMultiply(series, square), DdOfTable(NcLibcGammaStirling, index));
  }
  return NcLibcDdAdd(result, NcLibcDdMultiply(series, inverse));
}

/// z times the sum of the 48 coefficients times powers of z: the series about 1 or 2 of ln Gamma.
static NcLibcDd LgammaSeries(NcLibcDd _z, const double* _coefficients)
{
  NcLibcDd sum = DdOfTable(_coefficients, NC_LIBC_GAMMAD_SERIES_TERMS - 1);
  for (int index = NC_LIBC_GAMMAD_SERIES_TERMS - 2; index >= 0; --index)
  {
    sum = NcLibcDdAdd(NcLibcDdMultiply(sum, _z), DdOfTable(_coefficients, index));
  }
  return NcLibcDdMultiply(sum, _z);
}

/// ln Gamma(y) for a double-double y from 0 up to 2^60, not an argument whose value is a power-of-two scale from 0.
static NcLibcDd LgammaPositive(NcLibcDd _y)
{
  if (_y.high >= NC_LIBC_GAMMAD_STIRLING_FROM)
  {
    return LgammaStirling(_y);
  }
  if (_y.high >= NC_LIBC_GAMMAD_ONE_FROM && _y.high <= NC_LIBC_GAMMAD_ONE_TO)
  {
    const NcLibcDd z = NcLibcDdSubtract(_y, DdOf(1.0));
    return z.high == 0.0 ? DdOf(0.0) : LgammaSeries(z, NcLibcGammaDoubleAtOne);
  }
  if (_y.high > NC_LIBC_GAMMAD_ONE_TO && _y.high <= NC_LIBC_GAMMAD_TWO_TO)
  {
    const NcLibcDd w = NcLibcDdSubtract(_y, DdOf(2.0));
    return w.high == 0.0 ? DdOf(0.0) : LgammaSeries(w, NcLibcGammaDoubleAtTwo);
  }
  // Shift up to 16 or more: Gamma(y) = Gamma(y+n) / (y (y+1) ... (y+n-1)).
  const int count = (int)ceil(NC_LIBC_GAMMAD_STIRLING_FROM - _y.high);
  NcLibcDd product = _y;
  for (int index = 1; index < count; ++index)
  {
    product = NcLibcDdMultiply(product, NcLibcDdAdd(_y, DdOf((double)index)));
  }
  const NcLibcDd shifted = NcLibcDdAdd(_y, DdOf((double)count));
  return NcLibcDdSubtract(LgammaStirling(shifted), LogDd(product));
}

/// sin(pi r) for a magnitude r of at most 1/2 and at least 2^-30, as a double-double.
static NcLibcDd SinePi(double _r)
{
  const NcLibcDd u = NcLibcDdMultiplyDouble(DdOfTable(NcLibcGammaPi, 0), _r);
  const NcLibcDd square = NcLibcDdMultiply(u, u);
  NcLibcDd series = DdOfTable(NcLibcGammaSine, NC_LIBC_GAMMA_SINE_TERMS - 1);
  for (int index = NC_LIBC_GAMMA_SINE_TERMS - 2; index >= 0; --index)
  {
    series = NcLibcDdAdd(NcLibcDdMultiply(series, square), DdOfTable(NcLibcGammaSine, index));
  }
  return NcLibcDdMultiply(u, NcLibcDdAdd(DdOf(1.0), NcLibcDdMultiply(square, series)));
}

/// ln |Gamma(x)| for a negative x that is not an integer.
static NcLibcDd LgammaNegative(double _x)
{
  // Near a zero of the function the two terms below cancel, and the series about the zero is exact to a relative 2^-100.
  if (_x > -17.5 && _x < -2.4)
  {
    for (int index = 0; index < NC_LIBC_GAMMAD_ZERO_COUNT; ++index)
    {
      const double* zero = NcLibcGammaDoubleZeros + index * NC_LIBC_GAMMAD_ZERO_STRIDE;
      // The distance from the zero: x less its first part is exact where x is near it, and the other two parts are far smaller.
      const double distance = (_x - zero[0]) - zero[1];
      if (distance <= zero[3] && distance >= -zero[3])
      {
        const NcLibcDd t = NcLibcDdAdd(NcLibcDdSum(_x - zero[0], -zero[1]), DdOf(-zero[2]));
        NcLibcDd series = DdOfTable(zero + 4, NC_LIBC_GAMMAD_ZERO_TERMS - 1);
        for (int term = NC_LIBC_GAMMAD_ZERO_TERMS - 2; term >= 0; --term)
        {
          series = NcLibcDdAdd(NcLibcDdMultiply(series, t), DdOfTable(zero + 4, term));
        }
        return NcLibcDdMultiply(series, t);
      }
    }
  }
  const double r = _x - round(_x);
  const double magnitude = r < 0.0 ? -r : r;
  const NcLibcDd reflected = LgammaPositive(NcLibcDdSum(1.0, -_x));
  NcLibcDd logTerm;
  if (magnitude < 0x1p-30)
  {
    const double correction = 1.6449340668482264 * magnitude * magnitude;
    logTerm = NcLibcDdSubtract(DdOf(correction), LogDd(DdOf(magnitude)));
  }
  else
  {
    logTerm = NcLibcDdSubtract(LogDd(DdOfTable(NcLibcGammaPi, 0)), LogDd(SinePi(magnitude)));
  }
  return NcLibcDdSubtract(logTerm, reflected);
}

double lgamma(double _x)
{
  if (_x != _x)
  {
    return _x;
  }
  if (_x == INFINITY || _x == -INFINITY)
  {
    return INFINITY;
  }
  if (_x == 0.0 || (_x < 0.0 && floor(_x) == _x))
  {
    errno = ERANGE;
    return INFINITY;
  }
  double result;
  if (_x < 0.0)
  {
    const NcLibcDd value = LgammaNegative(_x);
    result = value.high + value.low;
  }
  else if (_x >= NC_LIBC_GAMMAD_HUGE)
  {
    // x (ln x - 1), the terms after it being below 2^-60 of it, formed from x scaled by 2^-100 so that nothing overflows.
    const NcLibcDd factor = NcLibcDdSubtract(LogDd(DdOf(_x)), DdOf(1.0));
    const NcLibcDd product = NcLibcDdMultiplyDouble(factor, scalbn(_x, -100));
    result = scalbn(product.high + product.low, 100);
  }
  else if (_x < 0x1p-100)
  {
    const NcLibcDd value = LogDd(DdOf(_x));
    result = -value.high;
  }
  else
  {
    const NcLibcDd value = LgammaPositive(DdOf(_x));
    result = value.high + value.low;
  }
  if (result == INFINITY)
  {
    errno = ERANGE;
  }
  return result;
}

double tgamma(double _x)
{
  if (_x != _x || _x == INFINITY)
  {
    return _x;
  }
  if (_x == -INFINITY || (_x < 0.0 && floor(_x) == _x))
  {
    errno = EDOM;
    return NAN;
  }
  const double magnitude = _x < 0.0 ? -_x : _x;
  if (magnitude < 0x1p-60)
  {
    // This is also +-0, whose reciprocal is the infinity of its sign.
    const double result = 1.0 / _x;
    if (result == INFINITY || result == -INFINITY)
    {
      errno = ERANGE;
    }
    return result;
  }
  if (_x >= NC_LIBC_GAMMAD_TGAMMA_OVERFLOW)
  {
    errno = ERANGE;
    return INFINITY;
  }
  if (_x <= NC_LIBC_GAMMAD_TGAMMA_ZERO)
  {
    errno = ERANGE;
    const double half = floor(_x) * 0.5;
    return half == floor(half) ? 0.0 : -0.0;
  }
  const int nearest = (int)round(_x);
  const double z = _x - (double)nearest;
  NcLibcDd reciprocal = DdOfTable(NcLibcGammaReciprocal, NC_LIBC_GAMMA_RECIPROCAL_TERMS);
  for (int index = NC_LIBC_GAMMA_RECIPROCAL_TERMS - 1; index >= 0; --index)
  {
    reciprocal = NcLibcDdAdd(NcLibcDdMultiplyDouble(reciprocal, z), DdOfTable(NcLibcGammaReciprocal, index));
  }
  NcLibcDd product = DdOf(1.0);
  int scale = 0;
  double result;
  if (nearest >= 1)
  {
    for (int index = 1; index < nearest; ++index)
    {
      product = NcLibcDdMultiply(product, NcLibcDdSum(z, (double)index));
      if (product.high > 0x1p500)
      {
        product = NcLibcDdScale(product, -500);
        scale += 500;
      }
    }
    const NcLibcDd quotient = NcLibcDdDivide(product, reciprocal);
    result = scalbn(quotient.high + quotient.low, scale);
  }
  else
  {
    for (int index = 0; index <= -nearest; ++index)
    {
      product = NcLibcDdMultiply(product, NcLibcDdSum(z, -(double)index));
      if (product.high > 0x1p500 || product.high < -0x1p500)
      {
        product = NcLibcDdScale(product, -500);
        scale += 500;
      }
    }
    const NcLibcDd quotient = NcLibcDdDivide(DdOf(1.0), NcLibcDdMultiply(reciprocal, product));
    result = scalbn(quotient.high + quotient.low, -scale);
  }
  if (result == INFINITY || result == -INFINITY || (result < 0x1p-1022 && result > -0x1p-1022))
  {
    errno = ERANGE;
  }
  return result;
}

long double lgammal(long double _x)
{
  return lgamma(_x);
}

long double tgammal(long double _x)
{
  return tgamma(_x);
}
