// MathExponential.c — the exponentials, logarithms, powers and hyperbolic functions of math.h, in float, each correctly
// rounded: its result is the float nearest the exact value, ties to even, subnormal results included.
//
// Every function has two paths. The fast one works in a double and has an error of a stated size, far smaller than a unit
// of a float. It rounds the double to a float at both ends of a radius around it that is several times that error (Ziv's
// test): if both give the same float, the exact value rounds to it too. Only when they differ, which is about one input in
// 2^17, is the value worked out again in a double-double (NcLibcMath.h), whose error is some 2^-90, and rounded once from
// that. The slow path runs rarely, so it is written for being short and clearly right.
//
// The error of each fast path is given where it is written, and was measured against MPFR on millions of inputs: no more
// than 2^-49.7 of the value for the one-argument functions, 2^-52 for hypotf and 2^-45.8 for powf. The test radius
// NC_LIBC_MATH_ZIV_RADIUS is 2^-42, over 2^7 times the largest of them, so that the rounding of the bounds themselves and any
// slack in an estimate cannot matter. A radius too wide costs speed and never a wrong answer.
//
// A function of one float is checked on all 2^32 inputs against MPFR by Build/CheckMath.py. A float that is a power of
// two or an integer gives an exact result for some functions: a fast path that lands on it exactly passes the test, and the
// slow one lands within 2^-90 of it and rounds to it. Nothing here keeps a list of inputs.
//
// errno is set as C says for a library that has it: EDOM for a result that is not a number from numbers, ERANGE for an
// infinity from finite numbers (an overflow, or a pole) and for a zero or subnormal result that is not exact, and nothing
// else. The rounding mode is always to nearest and there are no flags.
#include <errno.h>
#include <float.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "NcLibcMath.h"

/// Whether the doubles of the fast paths, rounded at both ends of their error, give one float.
constexpr double NC_LIBC_MATH_ZIV_RADIUS = 0x1p-42;

/// The test radius for powf, whose fast path has an error of up to 2^-43: the exponent of the result is a product of up to 2^8
/// with a logarithm of a relative error of 2^-51.
constexpr double NC_LIBC_MATH_POWER_ZIV_RADIUS = 0x1p-38;

/// How close, relative to a value, a double-double of powf must be to a float or to the midpoint between two for it to be
/// taken as exactly that: its error is some 2^-88, and a result of x^y that is not exactly one of them is not expected within
/// 2^-70 of it. That is an expectation about the hardest cases of a function of two floats, and no exhaustive check backs it.
constexpr double NC_LIBC_MATH_SNAP_RADIUS = 0x1p-80;

constexpr uint64_t NC_LIBC_MATH_FRACTION_MASK = 0x000FFFFFFFFFFFFFULL;
constexpr uint64_t NC_LIBC_MATH_ONE_BITS = 0x3FF0000000000000ULL;
constexpr uint32_t NC_LIBC_MATH_FLOAT_MAGNITUDE_MASK = 0x7FFFFFFFu;
constexpr uint32_t NC_LIBC_MATH_FLOAT_INFINITY_BITS = 0x7F800000u;
constexpr uint32_t NC_LIBC_MATH_FLOAT_NORMAL_BITS = 0x00800000u;

constexpr double NC_LIBC_MATH_SQRT2 = 1.4142135623730951;

/// A result this much smaller than the least normal float might be subnormal, and its exactness is a question.
constexpr double NC_LIBC_MATH_SUBNORMAL_LIMIT = 0x1p-125;

/// The terms of the series: expm1(r) = r + r^2 (1/2! + r/3! + ... + r^10/12!), good to 2^-51 of itself for |r| <= 0.347.
static const double g_expm1Coefficients[11] = {
  1.0 / 2.0,     1.0 / 6.0,      1.0 / 24.0,      1.0 / 120.0,      1.0 / 720.0,       1.0 / 5040.0,
  1.0 / 40320.0, 1.0 / 362880.0, 1.0 / 3628800.0, 1.0 / 39916800.0, 1.0 / 479001600.0,
};

/// 2 atanh(s) = 2 s (1 + s^2/3 + s^4/5 + ... + s^20/21), good to 2^-55 of itself for |s| <= 0.172.
static const double g_atanhCoefficients[10] = {
  1.0 / 3.0, 1.0 / 5.0, 1.0 / 7.0, 1.0 / 9.0, 1.0 / 11.0, 1.0 / 13.0, 1.0 / 15.0, 1.0 / 17.0, 1.0 / 19.0, 1.0 / 21.0,
};

// ---------------------------------------------------------------------------------------------------------------------
// The pieces of both paths

static uint64_t DoubleBits(double _value)
{
  uint64_t bits;
  memcpy(&bits, &_value, sizeof bits);
  return bits;
}

static double DoubleFromBits(uint64_t _bits)
{
  double value;
  memcpy(&value, &_bits, sizeof value);
  return value;
}

static uint32_t FloatBits(float _value)
{
  uint32_t bits;
  memcpy(&bits, &_value, sizeof bits);
  return bits;
}

static double Abs(double _value)
{
  return _value < 0.0 ? -_value : _value;
}

static NcLibcDd FromDouble(double _value)
{
  return (NcLibcDd){_value, 0.0};
}

static NcLibcDd Constant(int _which)
{
  return NcLibcMathConstants[_which];
}

/// Sets errno for a result worked out from finite numbers: ERANGE for an overflow, and for a result that is zero or
/// subnormal and not exact.
static float Settle(float _result, bool _isExact)
{
  const uint32_t magnitude = FloatBits(_result) & NC_LIBC_MATH_FLOAT_MAGNITUDE_MASK;
  if (magnitude >= NC_LIBC_MATH_FLOAT_INFINITY_BITS || (magnitude < NC_LIBC_MATH_FLOAT_NORMAL_BITS && !_isExact))
  {
    errno = ERANGE;
  }
  return _result;
}

static float DomainError(void)
{
  errno = EDOM;
  return NAN;
}

static float Pole(float _sign)
{
  errno = ERANGE;
  return _sign * INFINITY;
}

/// The float the double rounds to if it does so at both ends of its error, `_radius` of itself, which says the exact value
/// does as well.
static bool RoundsToOne(double _value, double _radius, float* _result)
{
  const double slack = Abs(_value) * _radius;
  const float low = (float)(_value - slack);
  const float high = (float)(_value + slack);
  *_result = low;
  return FloatBits(low) == FloatBits(high);
}

/// A positive double as 2^exponent times a mantissa in [sqrt(1/2), sqrt(2)).
static double SplitMantissa(double _value, int* _exponent)
{
  const uint64_t bits = DoubleBits(_value);
  int exponent = (int)(bits >> 52) - 1023;
  double mantissa = DoubleFromBits((bits & NC_LIBC_MATH_FRACTION_MASK) | NC_LIBC_MATH_ONE_BITS);
  if (mantissa > NC_LIBC_MATH_SQRT2)
  {
    mantissa *= 0.5;
    ++exponent;
  }
  *_exponent = exponent;
  return mantissa;
}

// ---------------------------------------------------------------------------------------------------------------------
// The fast path in a double

/// expm1(r) for |r| <= 0.347: the truncation of the series is 2^-51 of the value and the evaluation adds about 2^-52.
static double Expm1Series(double _r)
{
  double sum = g_expm1Coefficients[10];
  for (int index = 9; index >= 0; --index)
  {
    sum = g_expm1Coefficients[index] + _r * sum;
  }
  return _r + _r * _r * sum;
}

/// Splits t into n ln 2 + r with |r| <= 0.347 and returns expm1(r), so that exp(t) = 2^n (1 + that). The reduction is exact
/// but for the last rounding, 2^-53 of r, so the result is within about 2^-51 of itself.
static double ExpReduced(double _t, int* _n)
{
  const int n = (int)(_t * NcLibcMathConstants[NC_LIBC_MATH_LOG2E].high + (_t < 0.0 ? -0.5 : 0.5));
  const NcLibcDd split = Constant(NC_LIBC_MATH_LN2_SPLIT);
  const double r = (_t - (double)n * split.high) - (double)n * split.low;
  *_n = n;
  return Expm1Series(r);
}

/// exp(t) - 1, within 2^-49 of itself, for |t| < 90.
static double FastExpm1(double _t)
{
  int n;
  const double series = ExpReduced(_t, &n);
  return n == 0 ? series : (1.0 + series) * NcLibcPowerOfTwo(n) - 1.0;
}

/// exp(t), within 2^-49 of itself, for |t| < 90.
static double FastExp(double _t)
{
  int n;
  const double series = ExpReduced(_t, &n);
  return (1.0 + series) * NcLibcPowerOfTwo(n);
}

/// 2 atanh(s) for |s| <= 0.172, within 2^-52 of itself.
static double TwiceAtanh(double _s)
{
  const double square = _s * _s;
  double sum = g_atanhCoefficients[9];
  for (int index = 8; index >= 0; --index)
  {
    sum = g_atanhCoefficients[index] + square * sum;
  }
  return 2.0 * _s * (1.0 + square * sum);
}

/// ln of a mantissa in [sqrt(1/2), sqrt(2)], within 2^-51 of itself.
static double LogMantissa(double _mantissa)
{
  return TwiceAtanh((_mantissa - 1.0) / (_mantissa + 1.0));
}

/// ln(2^exponent m) as a sum that keeps the exponent's part exact: n times the head of ln 2 is exact.
static double LogParts(int _exponent, double _mantissa)
{
  const NcLibcDd split = Constant(NC_LIBC_MATH_LN2_SPLIT);
  return ((double)_exponent * split.high + LogMantissa(_mantissa)) + (double)_exponent * split.low;
}

/// ln(1 + u) for u > -1, within 2^-50 of itself. Where u is small the series is used on u itself, and the sum 1 + u that a
/// larger u makes is rounded by 2^-53, which log1p passes on to the result no larger.
static double FastLog1p(double _u)
{
  if (_u > -0.2 && _u < 0.2)
  {
    return TwiceAtanh(_u / (2.0 + _u));
  }
  int exponent;
  const double mantissa = SplitMantissa(1.0 + _u, &exponent);
  return LogParts(exponent, mantissa);
}

// ---------------------------------------------------------------------------------------------------------------------
// The slow path in a double-double

/// expm1(r) for |r| <= 0.35: the series for r / 256, and then the doubling expm1(2x) = expm1(x) (2 + expm1(x)) eight times.
/// The truncation is 2^-107 of the value, and the whole is within 2^-98.
static NcLibcDd DdExpm1Reduced(NcLibcDd _r)
{
  const NcLibcDd one = FromDouble(1.0);
  const NcLibcDd two = FromDouble(2.0);
  const NcLibcDd small = NcLibcDdScale(_r, -8);
  NcLibcDd sum = one;
  for (int term = 9; term >= 2; --term)
  {
    sum = NcLibcDdAdd(one, NcLibcDdDivideDouble(NcLibcDdMultiply(small, sum), (double)term));
  }
  NcLibcDd result = NcLibcDdMultiply(small, sum);
  for (int step = 0; step < 8; ++step)
  {
    result = NcLibcDdMultiply(result, NcLibcDdAdd(result, two));
  }
  return result;
}

/// Splits t into n ln 2 + r with |r| <= 0.35 and gives expm1(r), so that exp(t) = 2^n (1 + that).
static NcLibcDd DdExpParts(NcLibcDd _t, int* _n)
{
  const int n = (int)(_t.high * NcLibcMathConstants[NC_LIBC_MATH_LOG2E].high + (_t.high < 0.0 ? -0.5 : 0.5));
  NcLibcDd r = _t;
  if (n != 0)
  {
    r = NcLibcDdSubtract(_t, NcLibcDdMultiplyDouble(Constant(NC_LIBC_MATH_LN2), (double)n));
  }
  *_n = n;
  return DdExpm1Reduced(r);
}

/// exp(t), within 2^-97 of itself.
static NcLibcDd DdExp(NcLibcDd _t)
{
  int n;
  const NcLibcDd series = DdExpParts(_t, &n);
  return NcLibcDdScale(NcLibcDdAdd(FromDouble(1.0), series), n);
}

/// exp(t) - 1, within 2^-97 of itself.
static NcLibcDd DdExpm1(NcLibcDd _t)
{
  int n;
  const NcLibcDd series = DdExpParts(_t, &n);
  if (n == 0)
  {
    return series;
  }
  return NcLibcDdSubtract(NcLibcDdScale(NcLibcDdAdd(FromDouble(1.0), series), n), FromDouble(1.0));
}

/// ln(1 + u) for u > -1. Below 2^-5 it is 2 atanh(u / (2 + u)) by its series, to z^8 (z < 2^-12, so the rest is 2^-111);
/// above, one step of Halley's iteration from the fast path's answer, which is good to 2^-50 and so becomes good to 2^-150
/// before the rounding of the arithmetic, 2^-97 absolute. The result is within 2^-97 of itself, relative, for |u| >= 2^-5
/// and 2^-100 below.
static NcLibcDd DdLog1p(NcLibcDd _u)
{
  const NcLibcDd one = FromDouble(1.0);
  if (Abs(_u.high) < 0x1p-5)
  {
    const NcLibcDd s = NcLibcDdDivide(_u, NcLibcDdAdd(FromDouble(2.0), _u));
    const NcLibcDd z = NcLibcDdMultiply(s, s);
    NcLibcDd sum = NcLibcDdDivideDouble(one, 17.0);
    for (int term = 7; term >= 0; --term)
    {
      sum = NcLibcDdAdd(NcLibcDdDivideDouble(one, (double)(2 * term + 1)), NcLibcDdMultiply(z, sum));
    }
    return NcLibcDdScale(NcLibcDdMultiply(s, sum), 1);
  }
  const NcLibcDd v = NcLibcDdAdd(one, _u);
  const double guess = FastLog1p(_u.high);
  const NcLibcDd e = DdExp(FromDouble(guess));
  const NcLibcDd step = NcLibcDdScale(NcLibcDdDivide(NcLibcDdSubtract(v, e), NcLibcDdAdd(v, e)), 1);
  return NcLibcDdAdd(FromDouble(guess), step);
}

/// ln of a positive double, as ln(2^e m) = e ln 2 + ln m.
static NcLibcDd DdLog(double _x, int* _exponent, NcLibcDd* _logMantissa)
{
  int exponent;
  const double mantissa = SplitMantissa(_x, &exponent);
  *_exponent = exponent;
  *_logMantissa = DdLog1p(FromDouble(mantissa - 1.0));
  if (exponent == 0)
  {
    return *_logMantissa;
  }
  return NcLibcDdAdd(NcLibcDdMultiplyDouble(Constant(NC_LIBC_MATH_LN2), (double)exponent), *_logMantissa);
}

// ---------------------------------------------------------------------------------------------------------------------
// The exponentials

float expf(float _x)
{
  if (_x != _x)
  {
    return _x;
  }
  if (_x > 89.0f)
  {
    return _x == INFINITY ? _x : Pole(1.0f);
  }
  if (_x < -104.0f)
  {
    // Below ln(2^-150): half the least subnormal.
    if (_x == -INFINITY)
    {
      return 0.0f;
    }
    errno = ERANGE;
    return 0.0f;
  }
  if (_x == 0.0f)
  {
    return 1.0f;
  }
  // The fast path is within 2^-49.
  float result;
  if (!RoundsToOne(FastExp((double)_x), NC_LIBC_MATH_ZIV_RADIUS, &result))
  {
    int n;
    const NcLibcDd series = DdExpParts(FromDouble((double)_x), &n);
    result = NcLibcDdToFloat(NcLibcDdScale(NcLibcDdAdd(FromDouble(1.0), series), n));
  }
  return Settle(result, false);
}

float exp2f(float _x)
{
  if (_x != _x)
  {
    return _x;
  }
  if (_x >= 128.0f)
  {
    return _x == INFINITY ? _x : Pole(1.0f);
  }
  if (_x < -150.0f)
  {
    if (_x == -INFINITY)
    {
      return 0.0f;
    }
    errno = ERANGE;
    return 0.0f;
  }
  const int n = (int)((double)_x + (_x < 0.0f ? -0.5 : 0.5));
  // Exact: |x| < 2^8 and n an integer.
  const double fraction = (double)_x - (double)n;
  if (fraction == 0.0)
  {
    // An integer: the result is a power of two, a float itself down to 2^-149, and half the least subnormal below it.
    return Settle((float)NcLibcPowerOfTwo(n), n >= -149);
  }
  // The fast path is within 2^-49: the argument of exp is 2^-53 of 0.347 off.
  const double series = Expm1Series(fraction * NcLibcMathConstants[NC_LIBC_MATH_LN2].high);
  float result;
  if (!RoundsToOne((1.0 + series) * NcLibcPowerOfTwo(n), NC_LIBC_MATH_ZIV_RADIUS, &result))
  {
    const NcLibcDd r = NcLibcDdMultiply(FromDouble(fraction), Constant(NC_LIBC_MATH_LN2));
    result = NcLibcDdToFloat(NcLibcDdScale(NcLibcDdAdd(FromDouble(1.0), DdExpm1Reduced(r)), n));
  }
  return Settle(result, false);
}

float expm1f(float _x)
{
  if (_x != _x || _x == 0.0f)
  {
    return _x;
  }
  if (_x > 89.0f)
  {
    return _x == INFINITY ? _x : Pole(1.0f);
  }
  if (_x <= -18.0f)
  {
    // 1 - exp(x) is less than half a float's gap below -1.
    return -1.0f;
  }
  float result;
  if (!RoundsToOne(FastExpm1((double)_x), NC_LIBC_MATH_ZIV_RADIUS, &result))
  {
    result = NcLibcDdToFloat(DdExpm1(FromDouble((double)_x)));
  }
  return Settle(result, false);
}

// ---------------------------------------------------------------------------------------------------------------------
// The logarithms

float logf(float _x)
{
  if (_x != _x)
  {
    return _x;
  }
  if (_x < 0.0f)
  {
    return DomainError();
  }
  if (_x == 0.0f)
  {
    return Pole(-1.0f);
  }
  if (_x == INFINITY)
  {
    return _x;
  }
  if (_x == 1.0f)
  {
    return 0.0f;
  }
  int exponent;
  const double mantissa = SplitMantissa((double)_x, &exponent);
  float result;
  // The fast path is within 2^-50.
  if (!RoundsToOne(LogParts(exponent, mantissa), NC_LIBC_MATH_ZIV_RADIUS, &result))
  {
    NcLibcDd logMantissa;
    result = NcLibcDdToFloat(DdLog((double)_x, &exponent, &logMantissa));
  }
  return result;
}

float log2f(float _x)
{
  if (_x != _x)
  {
    return _x;
  }
  if (_x < 0.0f)
  {
    return DomainError();
  }
  if (_x == 0.0f)
  {
    return Pole(-1.0f);
  }
  if (_x == INFINITY)
  {
    return _x;
  }
  if (_x == 1.0f)
  {
    return 0.0f;
  }
  int exponent;
  const double mantissa = SplitMantissa((double)_x, &exponent);
  float result;
  // The fast path is within 2^-50: a power of two has mantissa 1 and its logarithm exact.
  if (!RoundsToOne((double)exponent + LogMantissa(mantissa) * NcLibcMathConstants[NC_LIBC_MATH_LOG2E].high, NC_LIBC_MATH_ZIV_RADIUS,
                   &result))
  {
    NcLibcDd logMantissa;
    DdLog((double)_x, &exponent, &logMantissa);
    const NcLibcDd scaled = NcLibcDdMultiply(logMantissa, Constant(NC_LIBC_MATH_LOG2E));
    result = NcLibcDdToFloat(NcLibcDdAdd(FromDouble((double)exponent), scaled));
  }
  return result;
}

float log10f(float _x)
{
  if (_x != _x)
  {
    return _x;
  }
  if (_x < 0.0f)
  {
    return DomainError();
  }
  if (_x == 0.0f)
  {
    return Pole(-1.0f);
  }
  if (_x == INFINITY)
  {
    return _x;
  }
  if (_x == 1.0f)
  {
    return 0.0f;
  }
  int exponent;
  const double mantissa = SplitMantissa((double)_x, &exponent);
  float result;
  // The fast path is within 2^-50: a power of ten comes within that of its exact result, which is a float.
  if (!RoundsToOne(LogParts(exponent, mantissa) * NcLibcMathConstants[NC_LIBC_MATH_LOG10E].high, NC_LIBC_MATH_ZIV_RADIUS, &result))
  {
    NcLibcDd logMantissa;
    const NcLibcDd natural = DdLog((double)_x, &exponent, &logMantissa);
    result = NcLibcDdToFloat(NcLibcDdMultiply(natural, Constant(NC_LIBC_MATH_LOG10E)));
  }
  return result;
}

float log1pf(float _x)
{
  if (_x != _x || _x == 0.0f)
  {
    return _x;
  }
  if (_x < -1.0f)
  {
    return DomainError();
  }
  if (_x == -1.0f)
  {
    return Pole(-1.0f);
  }
  if (_x == INFINITY)
  {
    return _x;
  }
  float result;
  // The fast path is within 2^-50.
  if (!RoundsToOne(FastLog1p((double)_x), NC_LIBC_MATH_ZIV_RADIUS, &result))
  {
    result = NcLibcDdToFloat(DdLog1p(FromDouble((double)_x)));
  }
  return Settle(result, false);
}

// ---------------------------------------------------------------------------------------------------------------------
// The hyperbolic functions and their inverses

float sinhf(float _x)
{
  if (_x != _x || _x == 0.0f || _x == INFINITY || _x == -INFINITY)
  {
    return _x;
  }
  const float sign = _x < 0.0f ? -1.0f : 1.0f;
  const double a = Abs((double)_x);
  if (a > 90.0)
  {
    return Pole(sign);
  }
  // sinh a = (e + e / (1 + e)) / 2 with e = expm1(a): the two are of one sign, so nothing cancels. Within 2^-48.
  float result;
  const double e = FastExpm1(a);
  if (!RoundsToOne(0.5 * (e + e / (1.0 + e)), NC_LIBC_MATH_ZIV_RADIUS, &result))
  {
    const NcLibcDd em = DdExpm1(FromDouble(a));
    const NcLibcDd sum = NcLibcDdAdd(em, NcLibcDdDivide(em, NcLibcDdAdd(FromDouble(1.0), em)));
    result = NcLibcDdToFloat(NcLibcDdScale(sum, -1));
  }
  return Settle(sign * result, false);
}

float coshf(float _x)
{
  if (_x != _x)
  {
    return _x;
  }
  if (_x == 0.0f)
  {
    return 1.0f;
  }
  if (_x == INFINITY || _x == -INFINITY)
  {
    return INFINITY;
  }
  const double a = Abs((double)_x);
  if (a > 90.0)
  {
    return Pole(1.0f);
  }
  // cosh a = (exp(a) + 1 / exp(a)) / 2. Within 2^-48.
  float result;
  const double e = FastExp(a);
  if (!RoundsToOne(0.5 * (e + 1.0 / e), NC_LIBC_MATH_ZIV_RADIUS, &result))
  {
    const NcLibcDd big = DdExp(FromDouble(a));
    const NcLibcDd sum = NcLibcDdAdd(big, NcLibcDdDivide(FromDouble(1.0), big));
    result = NcLibcDdToFloat(NcLibcDdScale(sum, -1));
  }
  return Settle(result, false);
}

float tanhf(float _x)
{
  if (_x != _x || _x == 0.0f)
  {
    return _x;
  }
  const float sign = _x < 0.0f ? -1.0f : 1.0f;
  const double a = Abs((double)_x);
  if (a >= 10.0)
  {
    // 1 - tanh a is below 2^-28, less than half a float's gap below 1.
    return sign;
  }
  // tanh a = e / (e + 2) with e = expm1(2a). Within 2^-48.
  float result;
  const double e = FastExpm1(2.0 * a);
  if (!RoundsToOne(e / (e + 2.0), NC_LIBC_MATH_ZIV_RADIUS, &result))
  {
    const NcLibcDd em = DdExpm1(FromDouble(2.0 * a));
    result = NcLibcDdToFloat(NcLibcDdDivide(em, NcLibcDdAdd(em, FromDouble(2.0))));
  }
  return Settle(sign * result, false);
}

float asinhf(float _x)
{
  if (_x != _x || _x == 0.0f || _x == INFINITY || _x == -INFINITY)
  {
    return _x;
  }
  const float sign = _x < 0.0f ? -1.0f : 1.0f;
  const double a = Abs((double)_x);
  // asinh a = ln(1 + u) with u = a + a^2 / (1 + sqrt(1 + a^2)). Within 2^-50.
  float result;
  const double square = a * a;
  if (!RoundsToOne(FastLog1p(a + square / (1.0 + sqrt(1.0 + square))), NC_LIBC_MATH_ZIV_RADIUS, &result))
  {
    const NcLibcDd exactSquare = NcLibcDdProduct(a, a);
    const NcLibcDd root = NcLibcDdSqrt(NcLibcDdAdd(FromDouble(1.0), exactSquare));
    const NcLibcDd u = NcLibcDdAdd(FromDouble(a), NcLibcDdDivide(exactSquare, NcLibcDdAdd(FromDouble(1.0), root)));
    result = NcLibcDdToFloat(DdLog1p(u));
  }
  return Settle(sign * result, false);
}

float acoshf(float _x)
{
  if (_x != _x)
  {
    return _x;
  }
  if (_x < 1.0f)
  {
    return DomainError();
  }
  if (_x == INFINITY)
  {
    return _x;
  }
  if (_x == 1.0f)
  {
    return 0.0f;
  }
  // acosh x = ln(1 + u) with t = x - 1 and u = t + sqrt(t (t + 2)). Within 2^-50.
  float result;
  const double t = (double)_x - 1.0;
  if (!RoundsToOne(FastLog1p(t + sqrt(t * (t + 2.0))), NC_LIBC_MATH_ZIV_RADIUS, &result))
  {
    const NcLibcDd exactT = NcLibcDdSum((double)_x, -1.0);
    const NcLibcDd root = NcLibcDdSqrt(NcLibcDdMultiply(exactT, NcLibcDdAdd(exactT, FromDouble(2.0))));
    result = NcLibcDdToFloat(DdLog1p(NcLibcDdAdd(exactT, root)));
  }
  return result;
}

float atanhf(float _x)
{
  if (_x != _x || _x == 0.0f)
  {
    return _x;
  }
  const float sign = _x < 0.0f ? -1.0f : 1.0f;
  const double a = Abs((double)_x);
  if (a > 1.0)
  {
    return DomainError();
  }
  if (a == 1.0)
  {
    return Pole(sign);
  }
  // atanh a = ln(1 + u) / 2 with u = 2a / (1 - a), and 1 - a exact for a >= 1/2. Within 2^-50.
  float result;
  if (!RoundsToOne(0.5 * FastLog1p(2.0 * a / (1.0 - a)), NC_LIBC_MATH_ZIV_RADIUS, &result))
  {
    const NcLibcDd u = NcLibcDdDivide(FromDouble(2.0 * a), NcLibcDdSum(1.0, -a));
    result = NcLibcDdToFloat(NcLibcDdScale(DdLog1p(u), -1));
  }
  return Settle(sign * result, false);
}

// ---------------------------------------------------------------------------------------------------------------------
// The cube root and the hypotenuse

float cbrtf(float _x)
{
  if (_x != _x || _x == 0.0f || _x == INFINITY || _x == -INFINITY)
  {
    return _x;
  }
  const double sign = _x < 0.0f ? -1.0 : 1.0;
  const double a = Abs((double)_x);
  // The exponent's third and a mantissa's worth of correction start within about 6%, and three steps of Halley's iteration
  // y (y^3 + 2a) / (2 y^3 + a), each cubic, make it as good as a double. Then one step of Newton's, taken in double-double
  // where the cube of y is exact enough, makes it good to 2^-100: the cube root of a float is never halfway between
  // floats, since a cube with a 25-bit mantissa has more than 24 bits.
  double y = DoubleFromBits(DoubleBits(a) / 3 + 0x2A9F7A0000000000ULL);
  for (int step = 0; step < 3; ++step)
  {
    const double cube = y * y * y;
    y = y * (cube + 2.0 * a) / (2.0 * cube + a);
  }
  const NcLibcDd cube = NcLibcDdMultiplyDouble(NcLibcDdProduct(y, y), y);
  const NcLibcDd excess = NcLibcDdSubtract(cube, FromDouble(a));
  const double correction = excess.high / (3.0 * y * y);
  NcLibcDd root = NcLibcDdSum(y, -correction);
  root.high *= sign;
  root.low *= sign;
  return NcLibcDdToFloat(root);
}

float hypotf(float _x, float _y)
{
  if (_x == INFINITY || _x == -INFINITY || _y == INFINITY || _y == -INFINITY)
  {
    return INFINITY;
  }
  if (_x != _x || _y != _y)
  {
    return _x + _y;
  }
  const double x = Abs((double)_x);
  const double y = Abs((double)_y);
  if (x == 0.0 && y == 0.0)
  {
    return 0.0f;
  }
  // The squares are exact and their sum has one rounding, and the root another: within 2^-52. A result that may be
  // subnormal goes to the slow path, which says whether it is exact.
  float result;
  const double fast = sqrt(x * x + y * y);
  if (fast >= NC_LIBC_MATH_SUBNORMAL_LIMIT && RoundsToOne(fast, NC_LIBC_MATH_ZIV_RADIUS, &result))
  {
    return Settle(result, false);
  }
  // x^2 + y^2 exactly, and its root to 2^-100, which is exactly the float when that is the root of a square.
  const NcLibcDd root = NcLibcDdSqrt(NcLibcDdSum(x * x, y * y));
  result = NcLibcDdToFloat(root);
  return Settle(result, root.low == 0.0 && (double)result == root.high);
}

// ---------------------------------------------------------------------------------------------------------------------
// The power

/// Whether a finite float is an integer, and whether an odd one.
static bool IsInteger(float _value)
{
  return Abs((double)_value) >= 16777216.0 || (double)_value == (double)(int)_value;
}

static bool IsOddInteger(float _value)
{
  return Abs((double)_value) < 16777216.0 && (double)_value == (double)(int)_value && (((int)_value) & 1) != 0;
}

/// A double-double within NC_LIBC_MATH_SNAP_RADIUS of a float, or of the midpoint between two floats, is taken to be that
/// float or midpoint exactly: it is the sum of its two halves rounded to a double-double, and the exact result of a power
/// is one of them (x^y = 1025^2 is exactly halfway) or is not near either.
static NcLibcDd SnapToFloatGrid(NcLibcDd _value)
{
  const double unit = NcLibcFloatUnit(_value.high);
  const double scaled = _value.high / unit;
  const uint32_t whole = (uint32_t)scaled;
  const double fraction = scaled - (double)whole;
  const double offset = _value.low / unit;
  for (int half = 0; half <= 2; ++half)
  {
    if (Abs((fraction - 0.5 * (double)half) + offset) <= NC_LIBC_MATH_SNAP_RADIUS * scaled)
    {
      return FromDouble(((double)whole + 0.5 * (double)half) * unit);
    }
  }
  return _value;
}

/// |x|^y for a positive finite x and a finite y that is not zero, which is 2^t with t = y log2(x). The magnitude of the
/// result, rounded, and whether it is exact. The fast path has t within 2^-44 absolute (a logarithm good to 2^-51
/// relative, times a y of up to 2^8 as much as it matters), and so the result within 2^-43.
static float PowerMagnitude(double _a, double _y, bool* _isExact)
{
  *_isExact = false;
  int exponent;
  const double mantissa = SplitMantissa(_a, &exponent);
  const double fastLog2 = (double)exponent + LogMantissa(mantissa) * NcLibcMathConstants[NC_LIBC_MATH_LOG2E].high;
  const double fastT = fastLog2 * _y;
  if (fastT > 130.0)
  {
    return INFINITY;
  }
  if (fastT < -152.0)
  {
    return 0.0f;
  }
  const int n = (int)(fastT + (fastT < 0.0 ? -0.5 : 0.5));
  const double fraction = fastT - (double)n;
  const double fast = (1.0 + Expm1Series(fraction * NcLibcMathConstants[NC_LIBC_MATH_LN2].high)) * NcLibcPowerOfTwo(n);
  float result;
  if (fast >= NC_LIBC_MATH_SUBNORMAL_LIMIT && RoundsToOne(fast, NC_LIBC_MATH_POWER_ZIV_RADIUS, &result))
  {
    return result;
  }
  // The same in a double-double: its logarithm is within 2^-95 and the product with y keeps that.
  const NcLibcDd logMantissa = DdLog1p(FromDouble(mantissa - 1.0));
  const NcLibcDd log2 = NcLibcDdAdd(FromDouble((double)exponent), NcLibcDdMultiply(logMantissa, Constant(NC_LIBC_MATH_LOG2E)));
  const NcLibcDd t = NcLibcDdMultiplyDouble(log2, _y);
  const int whole = (int)(t.high + (t.high < 0.0 ? -0.5 : 0.5));
  const NcLibcDd r = NcLibcDdMultiply(NcLibcDdSubtract(t, FromDouble((double)whole)), Constant(NC_LIBC_MATH_LN2));
  const NcLibcDd value = NcLibcDdScale(NcLibcDdAdd(FromDouble(1.0), DdExpm1Reduced(r)), whole);
  const NcLibcDd snapped = SnapToFloatGrid(value);
  result = NcLibcDdToFloat(snapped);
  *_isExact = snapped.low == 0.0 && (double)result == snapped.high;
  return result;
}

float powf(float _x, float _y)
{
  // C23 F.10.4.5, in its order.
  if (_y == 0.0f || _x == 1.0f)
  {
    return 1.0f;
  }
  if (_x != _x || _y != _y)
  {
    return _x + _y;
  }
  const bool isYInfinite = _y == INFINITY || _y == -INFINITY;
  const bool isYNegative = _y < 0.0f;
  if (isYInfinite)
  {
    if (_x == -1.0f)
    {
      return 1.0f;
    }
    // |x| below 1 goes to zero as y grows and to infinity as it falls, above 1 the other way.
    const bool isBelowOne = Abs((double)_x) < 1.0;
    return isBelowOne == isYNegative ? INFINITY : 0.0f;
  }
  const bool isYOdd = IsOddInteger(_y);
  const bool isXNegative = _x < 0.0f || (_x == 0.0f && 1.0f / _x < 0.0f);
  const float oddSign = isXNegative && isYOdd ? -1.0f : 1.0f;
  if (_x == INFINITY || _x == -INFINITY)
  {
    return isYNegative ? oddSign * 0.0f : oddSign * INFINITY;
  }
  if (_x == 0.0f)
  {
    if (isYNegative)
    {
      return Pole(oddSign);
    }
    return oddSign * 0.0f;
  }
  if (isXNegative && !IsInteger(_y))
  {
    return DomainError();
  }
  bool isExact;
  const float magnitude = PowerMagnitude(Abs((double)_x), (double)_y, &isExact);
  return Settle(oddSign * magnitude, isExact);
}
