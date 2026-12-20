// MathGamma.c — lgammaf and tgammaf of math.h, each correctly rounded (stage 3): the result is the float nearest to the
// exact value, ties to even, subnormal results included. Build/CheckMath.py holds both to MPFR on every one of the 2^32
// inputs. There is no sign of the gamma function returned (C17 has no signgam).
//
// Each has the two tiers of the other functions of this library, and Ziv's test between them. The fast tier evaluates in
// double and has an error bound; if the interval of that half-width (the band, 2^-40 of the value) around its answer
// rounds to one float, that float is the answer. Otherwise the accurate tier does the same mathematics in double-double
// arithmetic, and its result is rounded once, to odd and then to float, which is exact. About one input in 2^15 goes
// on to the accurate tier (1 in 39000 for tgammaf and 1 in 33000 for lgammaf of a positive number, over every 13th float),
// and lgammaf of a negative number, which has no fast tier, always does.
//
// tgammaf. Every float x between -46 and 36 is written x = m + z with m the nearest integer (z from -1/2 up to 1/2), and
// then Gamma(x) = Gamma(1+z) (z+1) (z+2) ... (z+m-1) for m of 1 or more, and Gamma(1+z) / (x (x+1) ... (x-m)) for m of 0
// or less. Every factor is exact (the sum of a float and a small integer is a double), and Gamma(1+z) is the reciprocal
// of a series, c_0 + c_1 z + ... + c_34 z^34 (MathGammaTables.c, from the series of the logarithm of the gamma function in
// the values of the zeta function), whose terms for |z| at most 1/2 leave a remainder below 2^-110. A product of at most
// 46 factors and a series of 35 terms in double-double arithmetic are good to a relative 2^-96. In double the series is
// cut at c_20 (a remainder below 2^-56), and the bound of the relative error is 2^-45: the rounding of each of the 40
// operations of the series (2^-46.3 together, since the series is at least 0.56 and its terms add to at most 1.5), and
// of the 46 factors of the product (2^-47.5), which is a worst case; the largest error measured over every 13th float
// is 2^-49.4 (over every 13th float). Gamma is not evaluated where it overflows (x of 36 or more, where it is above 2^128) or underflows to zero
// (x of -46 or less, where it is below 2^-150): the result there is infinity, or a zero that is negative where the
// integer below x is odd.
//
// lgammaf. For a positive x, ln Gamma(x) = ln Gamma(Y) - ln(x (x+1) ... (Y-1)) where Y is x plus the integer that takes
// it to 16 or more, and ln Gamma(Y) is Stirling's series, (Y - 1/2) ln Y - Y + ln(2 pi)/2 + sum B_2k / (2k (2k-1) Y^(2k-1)),
// of which the first term left out after the 17th is below 2^-106 for Y of 16 or more (the remainder of the series is
// smaller than its first term left out, and of the sign of it). For a negative x the reflection gives ln |Gamma(x)| =
// ln(pi / |sin(pi r)|) - ln Gamma(1 - x), with r = x less the nearest integer, which is exact; r of zero is a pole. The
// logarithm moves its argument to the nearest j/64 by the series of the arctangent-hyperbolic, 2 s (1 + s^2/3 + s^4/5 +
// ...), with s = (m - c) / (m + c) at most 2^-7.5, to s^14 (the next term is below 2^-110). The accurate tier is good to
// an absolute 2^-96 of the larger of 1 and the result: that is a relative error where the result is large, and where it
// is small, which is near 1 and 2 (where it is exactly zero) and near the zeros of the function between the negative
// integers, the relative error is 2^-96 over the result. The result is no smaller than 2^-24.2 at a float next to 1 or
// 2, and no smaller than 2^-23.1 at a float next to one of the zeros below -2 (the nearest floats were found by
// bisecting the function), so the relative error is 2^-72 at worst. Build/CheckMath.py, which runs every input, found no
// input within that of a midpoint between two floats, and so there is no third tier. The fast tier, for a positive x
// only, is the same in double. Its absolute error is below 2^-43 of the larger of 1 and the result, from the rounding
// of the product of the shifted numbers (2^-49 of it, which is an absolute 2^-49 in its logarithm), of Stirling's terms
// and of the logarithm, itself good to a relative 2^-51: the largest measured over every 13th float is 2^-45.9.
//
// errno: EDOM for tgammaf of a negative integer and of minus infinity; ERANGE for an infinite result from a finite
// argument (a pole, an overflow) and for a zero or subnormal result, which is never exact. Nothing else sets it.
#include <errno.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "NcLibc.h"
#include "NcLibcMathGamma.h"

/// The half-width, relative to the larger of 1 and the result for lgammaf and to the result for tgammaf, of the interval
/// the fast tier must round to one float for its answer to stand: 2^-40, which is 32 times the bound of the fast tier of
/// tgammaf (2^-45) and 8 times that of lgammaf (2^-43).
constexpr double NC_LIBC_GAMMA_BAND = 0x1p-40;

/// The number that, added to a double below 2^51 and taken away again, leaves it rounded to an integer, ties to even.
constexpr double NC_LIBC_GAMMA_ROUND_MAGIC = 0x1.8p52;

/// An argument of the logarithm of the gamma function is moved up to this or more before Stirling's series is used.
constexpr double NC_LIBC_GAMMA_STIRLING_FROM = 16.0;

/// The terms of the series of the fast tiers: Stirling's (the first left out is below 2^-53 for 16 or more), the
/// reciprocal of the gamma function's (below 2^-56) and the arctangent-hyperbolic's (below 2^-64).
constexpr int NC_LIBC_GAMMA_FAST_STIRLING_TERMS = 6;
constexpr int NC_LIBC_GAMMA_FAST_RECIPROCAL_TERMS = 20;
constexpr int NC_LIBC_GAMMA_FAST_ATANH_TERMS = 3;

/// Where Gamma of a float overflows (x of this or more) and underflows to zero (x of the negative of this or less).
constexpr float NC_LIBC_GAMMA_OVERFLOW_FROM = 36.0f;
constexpr float NC_LIBC_GAMMA_UNDERFLOW_BELOW = -46.0f;

typedef struct DoubleDouble DoubleDouble;

/// A number as the sum of two doubles, the second at most half a unit in the last place of the first.
struct DoubleDouble
{
  double hi;
  double lo;
};

static uint32_t FloatBits(float _value)
{
  uint32_t bits;
  memcpy(&bits, &_value, sizeof bits);
  return bits;
}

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

// ---------------------------------------------------------------------------------------------------------------------
// Double-double arithmetic. The error of each operation is a few units of 2^-104 of the result, which is all the
// accurate tier needs; the sums that need more are exact (TwoSum, TwoProduct).

static DoubleDouble TwoSum(double _a, double _b)
{
  const double sum = _a + _b;
  const double virtualB = sum - _a;
  const double error = (_a - (sum - virtualB)) + (_b - virtualB);
  return (DoubleDouble){sum, error};
}

/// As TwoSum, for |_a| at least |_b| or _a zero.
static DoubleDouble FastTwoSum(double _a, double _b)
{
  const double sum = _a + _b;
  return (DoubleDouble){sum, _b - (sum - _a)};
}

/// The product of two doubles, exactly, by Dekker's splitting into halves of 26 bits.
static DoubleDouble TwoProduct(double _a, double _b)
{
  const double product = _a * _b;
  const double splitA = 134217729.0 * _a;
  const double highA = splitA - (splitA - _a);
  const double lowA = _a - highA;
  const double splitB = 134217729.0 * _b;
  const double highB = splitB - (splitB - _b);
  const double lowB = _b - highB;
  const double error = ((highA * highB - product) + highA * lowB + lowA * highB) + lowA * lowB;
  return (DoubleDouble){product, error};
}

static DoubleDouble DdNegate(DoubleDouble _a)
{
  return (DoubleDouble){-_a.hi, -_a.lo};
}

static DoubleDouble DdAdd(DoubleDouble _a, DoubleDouble _b)
{
  DoubleDouble high = TwoSum(_a.hi, _b.hi);
  const DoubleDouble low = TwoSum(_a.lo, _b.lo);
  high.lo += low.hi;
  high = FastTwoSum(high.hi, high.lo);
  high.lo += low.lo;
  return FastTwoSum(high.hi, high.lo);
}

static DoubleDouble DdSubtract(DoubleDouble _a, DoubleDouble _b)
{
  return DdAdd(_a, DdNegate(_b));
}

static DoubleDouble DdAddDouble(DoubleDouble _a, double _b)
{
  DoubleDouble sum = TwoSum(_a.hi, _b);
  sum.lo += _a.lo;
  return FastTwoSum(sum.hi, sum.lo);
}

static DoubleDouble DdMultiply(DoubleDouble _a, DoubleDouble _b)
{
  DoubleDouble product = TwoProduct(_a.hi, _b.hi);
  product.lo += _a.hi * _b.lo + _a.lo * _b.hi;
  return FastTwoSum(product.hi, product.lo);
}

static DoubleDouble DdMultiplyDouble(DoubleDouble _a, double _b)
{
  DoubleDouble product = TwoProduct(_a.hi, _b);
  product.lo += _a.lo * _b;
  return FastTwoSum(product.hi, product.lo);
}

/// The quotient, from three corrections of a quotient of the leading parts.
static DoubleDouble DdDivide(DoubleDouble _a, DoubleDouble _b)
{
  const double first = _a.hi / _b.hi;
  DoubleDouble remainder = DdSubtract(_a, DdMultiplyDouble(_b, first));
  const double second = remainder.hi / _b.hi;
  remainder = DdSubtract(remainder, DdMultiplyDouble(_b, second));
  const double third = remainder.hi / _b.hi;
  return DdAddDouble(FastTwoSum(first, second), third);
}

/// The float nearest to a double-double whose parts do not overlap, ties to even, rounded once. Going by way of the
/// double the sum rounds to would round twice, so the double is first made odd where the value is not exactly it: a
/// number of 53 bits rounded to odd and then to nearest at 24 bits or fewer is the number rounded to nearest.
static float DdToFloat(DoubleDouble _a)
{
  uint64_t bits = DoubleBits(_a.hi);
  if (_a.lo != 0.0 && (bits & 1u) == 0)
  {
    bits = (_a.lo > 0.0) == (_a.hi > 0.0) ? bits + 1u : bits - 1u;
  }
  return (float)DoubleFromBits(bits);
}

/// The entry of a table of double-doubles.
static DoubleDouble Entry(const double* _table, int _index)
{
  return (DoubleDouble){_table[2 * _index], _table[2 * _index + 1]};
}

/// Whether the interval of the half-width around a double lies within the rounding of one float, which is then `*_out`.
static bool RoundsSurely(double _value, double _halfWidth, float* _out)
{
  const float below = (float)(_value - _halfWidth);
  *_out = below;
  return below == (float)(_value + _halfWidth);
}

/// What a result needs of errno: an infinity from a finite argument, or a number below the least normal one (zero, or
/// subnormal), neither of which is ever exact here, is out of range.
static float WithRange(float _result)
{
  if ((FloatBits(_result) & 0x7FFFFFFFu) < 0x00800000u || (FloatBits(_result) & 0x7FFFFFFFu) == 0x7F800000u)
  {
    errno = ERANGE;
  }
  return _result;
}

static double AbsoluteValue(double _value)
{
  return _value < 0.0 ? -_value : _value;
}

// ---------------------------------------------------------------------------------------------------------------------
// The logarithm

/// ln(y) for a double-double y above zero, to a relative error of 2^-100: y = 2^e m with m from 3/4 to 3/2, then
/// ln m = ln c + 2 atanh(s) with c the nearest j/64 and s = (m - c) / (m + c), at most 2^-7.5 in magnitude.
static DoubleDouble DdLog(DoubleDouble _y)
{
  const uint64_t bits = DoubleBits(_y.hi);
  int exponent = (int)((bits >> 52) & 0x7FFu) - 1023;
  double mantissa = DoubleFromBits((bits & 0x000FFFFFFFFFFFFFull) | 0x3FF0000000000000ull);
  if (mantissa >= 1.5)
  {
    mantissa *= 0.5;
    ++exponent;
  }
  const DoubleDouble m = {mantissa, _y.lo * DoubleFromBits((uint64_t)(1023 - exponent) << 52)};
  const int step = (int)(m.hi * 64.0 + 0.5);
  const double center = (double)step * 0.015625;
  const DoubleDouble s = DdDivide(DdAddDouble(m, -center), DdAddDouble(m, center));
  const DoubleDouble square = DdMultiply(s, s);
  DoubleDouble polynomial = Entry(NcLibcGammaAtanhCoefficients, NC_LIBC_GAMMA_ATANH_TERMS - 1);
  for (int index = NC_LIBC_GAMMA_ATANH_TERMS - 2; index >= 0; --index)
  {
    polynomial = DdAdd(Entry(NcLibcGammaAtanhCoefficients, index), DdMultiply(square, polynomial));
  }
  DoubleDouble series = DdMultiply(s, DdAddDouble(DdMultiply(square, polynomial), 1.0));
  series.hi *= 2.0;
  series.lo *= 2.0;
  const DoubleDouble reduced = DdAdd(Entry(NcLibcGammaLogTable, step - NC_LIBC_GAMMA_LOG_FIRST), series);
  return DdAdd(DdMultiplyDouble(Entry(NcLibcGammaLn2, 0), (double)exponent), reduced);
}

/// ln(y) for a double above zero (and normal) to a relative error of 2^-51: the same, with the series to s^6.
static double LogFast(double _y)
{
  const uint64_t bits = DoubleBits(_y);
  int exponent = (int)((bits >> 52) & 0x7FFu) - 1023;
  double mantissa = DoubleFromBits((bits & 0x000FFFFFFFFFFFFFull) | 0x3FF0000000000000ull);
  if (mantissa >= 1.5)
  {
    mantissa *= 0.5;
    ++exponent;
  }
  const int step = (int)(mantissa * 64.0 + 0.5);
  const double center = (double)step * 0.015625;
  const double s = (mantissa - center) / (mantissa + center);
  const double square = s * s;
  double polynomial = NcLibcGammaAtanhCoefficients[2 * (NC_LIBC_GAMMA_FAST_ATANH_TERMS - 1)];
  for (int index = NC_LIBC_GAMMA_FAST_ATANH_TERMS - 2; index >= 0; --index)
  {
    polynomial = NcLibcGammaAtanhCoefficients[2 * index] + square * polynomial;
  }
  const double series = 2.0 * (s + (s * square) * polynomial);
  const int row = 2 * (step - NC_LIBC_GAMMA_LOG_FIRST);
  const double high = (double)exponent * NcLibcGammaLn2[0] + NcLibcGammaLogTable[row];
  return high + (((double)exponent * NcLibcGammaLn2[1] + NcLibcGammaLogTable[row + 1]) + series);
}

// ---------------------------------------------------------------------------------------------------------------------
// The logarithm of the gamma function of a positive number

/// How many numbers x, x+1, ... are multiplied to take x up to NC_LIBC_GAMMA_STIRLING_FROM or more: none for x already
/// there, and from 1 to 17 for another.
static int Shifts(double _x)
{
  return _x >= NC_LIBC_GAMMA_STIRLING_FROM ? 0 : (int)(NC_LIBC_GAMMA_STIRLING_FROM - _x) + 1;
}

/// ln Gamma(x) for a double-double above zero, to an absolute error of 2^-96 of the larger of 1 and the result.
static DoubleDouble LgammaAccurate(DoubleDouble _x)
{
  const int shifts = Shifts(_x.hi);
  DoubleDouble product = {1.0, 0.0};
  for (int index = 0; index < shifts; ++index)
  {
    product = DdMultiply(product, DdAddDouble(_x, (double)index));
  }
  const DoubleDouble y = DdAddDouble(_x, (double)shifts);
  const DoubleDouble one = {1.0, 0.0};
  const DoubleDouble u = DdDivide(one, y);
  const DoubleDouble square = DdMultiply(u, u);
  DoubleDouble polynomial = Entry(NcLibcGammaStirling, NC_LIBC_GAMMA_STIRLING_TERMS - 1);
  for (int index = NC_LIBC_GAMMA_STIRLING_TERMS - 2; index >= 0; --index)
  {
    polynomial = DdAdd(Entry(NcLibcGammaStirling, index), DdMultiply(square, polynomial));
  }
  DoubleDouble result = DdSubtract(DdMultiply(DdAddDouble(y, -0.5), DdLog(y)), y);
  result = DdAdd(result, Entry(NcLibcGammaHalfLn2Pi, 0));
  result = DdAdd(result, DdMultiply(u, polynomial));
  if (shifts > 0)
  {
    result = DdSubtract(result, DdLog(product));
  }
  return result;
}

/// ln Gamma(x) for a double above zero, as above in double: to an absolute 2^-43 of the larger of 1 and the result.
static double LgammaFast(double _x)
{
  const int shifts = Shifts(_x);
  double product = _x;
  for (int index = 1; index < shifts; ++index)
  {
    product *= _x + (double)index;
  }
  const double y = _x + (double)shifts;
  const double u = 1.0 / y;
  const double square = u * u;
  double polynomial = NcLibcGammaStirling[2 * (NC_LIBC_GAMMA_FAST_STIRLING_TERMS - 1)];
  for (int index = NC_LIBC_GAMMA_FAST_STIRLING_TERMS - 2; index >= 0; --index)
  {
    polynomial = NcLibcGammaStirling[2 * index] + square * polynomial;
  }
  const double result = ((y - 0.5) * LogFast(y) - y) + (NcLibcGammaHalfLn2Pi[0] + u * polynomial);
  return shifts > 0 ? result - LogFast(product) : result;
}

/// sin(pi r) for |r| of at most 1/2, to a relative error of 2^-100.
static DoubleDouble SinePi(double _r)
{
  const DoubleDouble u = DdMultiplyDouble(Entry(NcLibcGammaPi, 0), _r);
  const DoubleDouble square = DdMultiply(u, u);
  DoubleDouble polynomial = Entry(NcLibcGammaSine, NC_LIBC_GAMMA_SINE_TERMS - 1);
  for (int index = NC_LIBC_GAMMA_SINE_TERMS - 2; index >= 0; --index)
  {
    polynomial = DdAdd(Entry(NcLibcGammaSine, index), DdMultiply(square, polynomial));
  }
  return DdMultiply(u, DdAddDouble(DdMultiply(square, polynomial), 1.0));
}

/// ln |Gamma(x)| for a negative number that is not an integer, by the reflection ln(pi / |sin(pi x)|) - ln Gamma(1 - x),
/// in which pi x is pi r, r being x less the nearest integer, which is exact. The terms are as large as ln Gamma(1 - x)
/// is, and the sum is as small as 2^-30 of that at the zeros of the function, which no float is nearer to.
static DoubleDouble LgammaNegativeAccurate(double _x)
{
  const double nearest = (_x + NC_LIBC_GAMMA_ROUND_MAGIC) - NC_LIBC_GAMMA_ROUND_MAGIC;
  DoubleDouble sine = SinePi(_x - nearest);
  if (sine.hi < 0.0)
  {
    sine = DdNegate(sine);
  }
  const DoubleDouble reflected = DdLog(DdDivide(Entry(NcLibcGammaPi, 0), sine));
  return DdSubtract(reflected, LgammaAccurate(TwoSum(1.0, -_x)));
}

float lgammaf(float _x)
{
  const uint32_t magnitude = FloatBits(_x) & 0x7FFFFFFFu;
  if (magnitude >= 0x7F800000u)
  {
    return magnitude == 0x7F800000u ? INFINITY : _x + _x;
  }
  if (magnitude == 0)
  {
    errno = ERANGE;
    return INFINITY;
  }
  const double x = (double)_x;
  if (x == 1.0 || x == 2.0)
  {
    return 0.0f;
  }
  if (_x < 0.0f)
  {
    // From 2^23 every float is an integer; below, an integer is where x is its own nearest integer.
    if (magnitude >= 0x4B000000u || x == (x + NC_LIBC_GAMMA_ROUND_MAGIC) - NC_LIBC_GAMMA_ROUND_MAGIC)
    {
      errno = ERANGE;
      return INFINITY;
    }
    return WithRange(DdToFloat(LgammaNegativeAccurate(x)));
  }
  float result;
  const double value = LgammaFast(x);
  if (RoundsSurely(value, NC_LIBC_GAMMA_BAND * (AbsoluteValue(value) > 1.0 ? AbsoluteValue(value) : 1.0), &result))
  {
    return WithRange(result);
  }
  return WithRange(DdToFloat(LgammaAccurate((DoubleDouble){x, 0.0})));
}

// ---------------------------------------------------------------------------------------------------------------------
// The gamma function

/// The integer nearest to x (halves go up) for |x| below 2^31.
static int NearestInteger(double _x)
{
  const double shifted = _x + 0.5;
  int truncated = (int)shifted;
  if ((double)truncated > shifted)
  {
    --truncated;
  }
  return truncated;
}

/// Gamma(x) for a float between -46 and 36 that is not zero or a negative integer, to a relative error of 2^-45.
static double GammaFast(double _x)
{
  const int nearest = NearestInteger(_x);
  const double z = _x - (double)nearest;
  double reciprocal = NcLibcGammaReciprocal[2 * NC_LIBC_GAMMA_FAST_RECIPROCAL_TERMS];
  for (int index = NC_LIBC_GAMMA_FAST_RECIPROCAL_TERMS - 1; index >= 0; --index)
  {
    reciprocal = NcLibcGammaReciprocal[2 * index] + z * reciprocal;
  }
  if (nearest >= 1)
  {
    double product = 1.0;
    for (int index = 1; index < nearest; ++index)
    {
      product *= z + (double)index;
    }
    return product / reciprocal;
  }
  double product = _x;
  for (int index = 1; index <= -nearest; ++index)
  {
    product *= _x + (double)index;
  }
  return 1.0 / (reciprocal * product);
}

/// As GammaFast, in double-double arithmetic, to a relative error of 2^-96.
static DoubleDouble GammaAccurate(double _x)
{
  const int nearest = NearestInteger(_x);
  const double z = _x - (double)nearest;
  DoubleDouble reciprocal = Entry(NcLibcGammaReciprocal, NC_LIBC_GAMMA_RECIPROCAL_TERMS);
  for (int index = NC_LIBC_GAMMA_RECIPROCAL_TERMS - 1; index >= 0; --index)
  {
    reciprocal = DdAdd(Entry(NcLibcGammaReciprocal, index), DdMultiplyDouble(reciprocal, z));
  }
  const DoubleDouble one = {1.0, 0.0};
  if (nearest >= 1)
  {
    DoubleDouble product = one;
    for (int index = 1; index < nearest; ++index)
    {
      product = DdMultiplyDouble(product, z + (double)index);
    }
    return DdDivide(product, reciprocal);
  }
  DoubleDouble product = {_x, 0.0};
  for (int index = 1; index <= -nearest; ++index)
  {
    product = DdMultiplyDouble(product, _x + (double)index);
  }
  return DdDivide(one, DdMultiply(reciprocal, product));
}

float tgammaf(float _x)
{
  const uint32_t magnitude = FloatBits(_x) & 0x7FFFFFFFu;
  const bool isNegative = (FloatBits(_x) >> 31) != 0;
  if (magnitude >= 0x7F800000u)
  {
    if (magnitude > 0x7F800000u)
    {
      return _x + _x;
    }
    if (isNegative)
    {
      errno = EDOM;
      return NAN;
    }
    return _x;
  }
  if (magnitude == 0)
  {
    errno = ERANGE;
    return isNegative ? -INFINITY : INFINITY;
  }
  if (_x >= NC_LIBC_GAMMA_OVERFLOW_FROM)
  {
    errno = ERANGE;
    return INFINITY;
  }
  const double x = (double)_x;
  if (isNegative)
  {
    // From 2^23 every float is an integer; below, an integer is where x is its own nearest integer.
    if (magnitude >= 0x4B000000u || x == (x + NC_LIBC_GAMMA_ROUND_MAGIC) - NC_LIBC_GAMMA_ROUND_MAGIC)
    {
      errno = EDOM;
      return NAN;
    }
    if (_x <= NC_LIBC_GAMMA_UNDERFLOW_BELOW)
    {
      // Gamma is negative where the integer below x is odd, which is where the integer toward zero is even.
      errno = ERANGE;
      return (((uint32_t)(int32_t)_x) & 1u) == 0 ? -0.0f : 0.0f;
    }
  }
  float result;
  const double value = GammaFast(x);
  if (RoundsSurely(value, NC_LIBC_GAMMA_BAND * AbsoluteValue(value), &result))
  {
    return WithRange(result);
  }
  return WithRange(DdToFloat(GammaAccurate(x)));
}
