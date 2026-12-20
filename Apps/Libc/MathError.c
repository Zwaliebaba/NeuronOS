// MathError.c — the error function and its complement of math.h for float, each correctly rounded (stage 3): erff and
// erfcf. The result is the float nearest to the exact value, ties to even, subnormal results included, and erfcf is
// right down to where it underflows, at 10.0541954 (the first float whose erfc is not above 2^-150), because it is
// computed from exp(-x^2) and a function of x that is not small there. Build/CheckMath.py holds both to MPFR on every
// one of the 2^32 inputs. fmaf is in MathFma.c.
//
// Both functions have two tiers, and Ziv's test between them, as the trigonometric functions do (MathTrigonometric.c).
//
//   The fast tier evaluates in double. The relative error of its result is below 2^-50: the bound is argued at each
//   function and was measured, over millions of arguments chosen to reach every exponent, at no more than 3 units of
//   2^-53 (below 2^-51). NC_LIBC_ERROR_BAND_RELATIVE is 2^-46, more than thirty times that. If y - band and y + band round to the
//   same float, no float midpoint lies between them, the exact value is inside the interval, and that float is the
//   answer. About one input in 2^21 fails the test, and the accurate tier decides those.
//
//   The accurate tier is the same mathematics in double-double arithmetic, to a relative error measured at no more
//   than 0.1 unit of 2^-100, and its result is rounded once, to odd and then to float, which is exact. The input nearest
//   a midpoint of two floats is 2^-32.6 of a float's width from it (for all 2^32 inputs of both functions, found by the
//   full runs of CheckMath.py), a relative 2^-56 or so, far above that error, so the accurate tier decides them all and there is no third tier.
//
// The method is Taylor's series about the nearest of a table of centers k/8, whose terms are found by a recurrence and
// not stored. With h = x - c, |h| at most 1/16:
//
//   erf(c + h) = erf(c) + F S(h), with F = 2/sqrt(pi) exp(-c^2) and S(h) the integral from 0 to h of
//   w(t) = exp(-2ct - t^2), whose series sum b_n t^n has b_0 = 1, b_1 = -2c and (n+1) b_(n+1) = -2c b_n - 2 b_(n-1)
//   (from w' = -(2c + 2t) w), so that S(h) = sum b_n h^(n+1) / (n+1). The table holds erf(c) and F for the 33 centers
//   from 0 to 4, as two doubles each. Above 4 the error function rounds to 1: erfc(4) is 1.5e-8, below 2^-25.
//
//   erfcx(x) = exp(x^2) erfc(x) satisfies y' = 2xy - 2/sqrt(pi), so that its series about c, sum a_n h^n, has
//   a_1 = 2c a_0 - 2/sqrt(pi) and (n+1) a_(n+1) = 2c a_n + 2 a_(n-1) for n at least 1. The table holds erfcx(c) as two
//   doubles for the 78 centers k/8 from 1/2 to 10 1/8. The terms of this series fall at least as fast as (h/c)^n times
//   a constant, and, for the smaller centers, as (1/16)^n, so that 20 terms leave less than 2^-60 of the sum in the fast
//   tier, and 32 less than 2^-110 in the accurate.
//
// erfc(x) for x of 1/2 or more is exp(-x^2) erfcx(x), where x^2 is exact as a double (x has 24 bits) and exp is
// computed here: exp(-s) = 2^-k exp(r) for r = k ln2 - s and k the nearest integer to s/ln2, a polynomial of the
// Taylor series in the fast tier and the series to r^25 in the accurate. Below 1/2 it is 1 - erf(x), which loses
// nothing to cancellation as erf(x) is less than 0.53 there; for a negative argument it is 2 - erfc(-x) or 1 + erf(-x).
// The errors: the table values are to 2^-53 relative, the recurrence adds a few units of 2^-53 to the series' sum at
// most (its terms are not above e^(2ch) = 3.5 times the first at the largest center and step, and are far below that at
// most), and the exponential has the 2^-53 of its polynomial and the 2^-54 of r. The sum is the 2^-51 above.
//
// errno: ERANGE where the result is subnormal (it is never exact), which is erff of a number whose magnitude is below
// 2^-126 and erfcf from 9.19 up, and for erfcf of 10.0541954 or more, where it is zero. Nothing else sets it.
#include <errno.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "NcLibc.h"
#include "NcLibcMathError.h"

/// The relative half-width of the interval the fast tier must round to one float for its answer to stand.
constexpr double NC_LIBC_ERROR_BAND_RELATIVE = 0x1p-46;

/// The number that, added to a double below 2^51 and taken away again, leaves it rounded to an integer, ties to even.
constexpr double NC_LIBC_ERROR_ROUND_MAGIC = 0x1.8p52;

/// The terms of the series of the fast and of the accurate tier: erf's w (b_0 to b_N), erfcx (a_0 to a_N) and the
/// exponential's (r^n/n! to n = N).
constexpr int NC_LIBC_ERROR_ERF_FAST_LAST = 16;
constexpr int NC_LIBC_ERROR_ERF_ACCURATE_LAST = 28;
constexpr int NC_LIBC_ERROR_ERFCX_FAST_LAST = 20;
constexpr int NC_LIBC_ERROR_ERFCX_ACCURATE_LAST = 32;
constexpr int NC_LIBC_ERROR_EXP_ACCURATE_LAST = 25;

/// The magnitudes from which erff is 1: 4.
constexpr uint32_t NC_LIBC_ERROR_ERF_ONE_BITS = 0x40800000u;

/// The least magnitude whose erfc is zero when rounded to a float: the first float whose erfc is not above 2^-150.
constexpr uint32_t NC_LIBC_ERROR_ERFC_ZERO_BITS = 0x4120ddfcu;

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

static float FloatFromBits(uint32_t _bits)
{
  float value;
  memcpy(&value, &_bits, sizeof value);
  return value;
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

/// The quotient by a double, from three corrections of a quotient of the leading part.
static DoubleDouble DdDivideDouble(DoubleDouble _a, double _b)
{
  const double first = _a.hi / _b;
  DoubleDouble remainder = DdSubtract(_a, TwoProduct(first, _b));
  const double second = remainder.hi / _b;
  remainder = DdSubtract(remainder, TwoProduct(second, _b));
  const double third = remainder.hi / _b;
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

/// Whether the interval of relative half-width NC_LIBC_ERROR_BAND_RELATIVE around a double lies within the rounding of
/// one float, which is then `*_out`.
static bool RoundsSurely(double _value, float* _out)
{
  const double half = (_value < 0.0 ? -_value : _value) * NC_LIBC_ERROR_BAND_RELATIVE;
  const float below = (float)(_value - half);
  *_out = below;
  return below == (float)(_value + half);
}

/// The result when its magnitude is below the least normal number: it is not exact, so errno says it is out of range.
static float WithRange(float _result)
{
  if ((FloatBits(_result) & 0x7FFFFFFFu) < 0x00800000u)
  {
    errno = ERANGE;
  }
  return _result;
}

// ---------------------------------------------------------------------------------------------------------------------
// The exponential of a number that is not positive

/// The integer nearest to s / ln 2, as a double.
static double ExponentialMultiple(double _s)
{
  return (_s * NcLibcErrorInverseLn2 + NC_LIBC_ERROR_ROUND_MAGIC) - NC_LIBC_ERROR_ROUND_MAGIC;
}

/// 2^-k for k from 0 to 1000.
static double PowerOfTwoBelow(double _k)
{
  return DoubleFromBits((uint64_t)(1023 - (int)_k) << 52);
}

/// exp(-s) for s from 0 to 104, to a relative error of 2^-52 at most: 2^-k exp(r) with r = k ln2 - s between -0.35 and
/// 0.35. The product of k and the first part of ln2, which has 32 bits, is exact, and so is the difference from s (the
/// two are within a factor of 2 of each other when k is not 0, and s alone is r when it is); the rest of ln2 and the
/// final sum add 2^-54 to r, which is that much relative error of the result. The polynomial's remainder is below 2^-70
/// and its rounding is 2^-53 at most, as the sum is 1 + r + (r^2 times a number below 0.5).
static double ExponentialNegativeFast(double _s)
{
  const double multiple = ExponentialMultiple(_s);
  const double r = (multiple * NcLibcErrorLn2Short[0] - _s) + multiple * NcLibcErrorLn2Short[1];
  double polynomial = NcLibcErrorExpCoefficients[NC_LIBC_ERROR_EXP_TERMS - 1];
  for (int index = NC_LIBC_ERROR_EXP_TERMS - 2; index >= 0; --index)
  {
    polynomial = NcLibcErrorExpCoefficients[index] + r * polynomial;
  }
  return (1.0 + (r + (r * r) * polynomial)) * PowerOfTwoBelow(multiple);
}

/// exp(-s) as a double-double, to a relative error of 2^-97: r is formed from ln2 in three parts, and the series
/// 1 + r/1 (1 + r/2 (1 + ...)) is taken to r^25/25!, which is below 2^-120 for |r| of 0.35.
static DoubleDouble ExponentialNegativeAccurate(double _s)
{
  const double multiple = ExponentialMultiple(_s);
  DoubleDouble r = DdAdd((DoubleDouble){-_s, 0.0}, TwoProduct(multiple, NcLibcErrorLn2[0]));
  r = DdAdd(r, TwoProduct(multiple, NcLibcErrorLn2[1]));
  r = DdAddDouble(r, multiple * NcLibcErrorLn2[2]);
  DoubleDouble sum = {1.0, 0.0};
  for (int step = NC_LIBC_ERROR_EXP_ACCURATE_LAST; step >= 1; --step)
  {
    sum = DdAddDouble(DdDivideDouble(DdMultiply(r, sum), (double)step), 1.0);
  }
  const double scale = PowerOfTwoBelow(multiple);
  return (DoubleDouble){sum.hi * scale, sum.lo * scale};
}

// ---------------------------------------------------------------------------------------------------------------------
// The error function

/// erf(x) for x from 0 to 4 (not including it), to a relative error of 2^-51: the table's erf(c), whose rounding is 2^-53,
/// plus F S(h), which is at most 0.07 of the sum, so that its rounding, and the series' (the recurrence for the b_n has
/// each term with a few units of 2^-53, the sum of the terms is below e^(1/2)) and F's (2^-53) come to 2^-52 of the
/// result at the most; where c is 0 the sum is F S(h) alone and that is the error. The series is cut after b_16, whose
/// next term is below 2^-60 of the sum, the factor of each term being 2ch/n at most, 1/2n for c at most 4.
static double ErfFast(double _x)
{
  const int step = (int)(_x * 8.0 + 0.5);
  const double center = (double)step * 0.125;
  const double h = _x - center;
  const double* row = &NcLibcErrorErfTable[4 * step];
  double b[NC_LIBC_ERROR_ERF_FAST_LAST + 1];
  b[0] = 1.0;
  b[1] = -2.0 * center;
  for (int index = 1; index < NC_LIBC_ERROR_ERF_FAST_LAST; ++index)
  {
    b[index + 1] = (-2.0 * center * b[index] - 2.0 * b[index - 1]) / (double)(index + 1);
  }
  double sum = b[NC_LIBC_ERROR_ERF_FAST_LAST] / (double)(NC_LIBC_ERROR_ERF_FAST_LAST + 1);
  for (int index = NC_LIBC_ERROR_ERF_FAST_LAST - 1; index >= 0; --index)
  {
    sum = b[index] / (double)(index + 1) + h * sum;
  }
  return row[0] + (row[1] + row[2] * (h * sum));
}

/// erf(x) for the same, to a relative error of 2^-98: the same series, in double-double and to b_28.
static DoubleDouble ErfAccurate(double _x)
{
  const int step = (int)(_x * 8.0 + 0.5);
  const double center = (double)step * 0.125;
  const double h = _x - center;
  const double* row = &NcLibcErrorErfTable[4 * step];
  DoubleDouble b[NC_LIBC_ERROR_ERF_ACCURATE_LAST + 1];
  b[0] = (DoubleDouble){1.0, 0.0};
  b[1] = (DoubleDouble){-2.0 * center, 0.0};
  for (int index = 1; index < NC_LIBC_ERROR_ERF_ACCURATE_LAST; ++index)
  {
    const DoubleDouble numerator =
      DdSubtract(DdMultiplyDouble(b[index], -2.0 * center), (DoubleDouble){2.0 * b[index - 1].hi, 2.0 * b[index - 1].lo});
    b[index + 1] = DdDivideDouble(numerator, (double)(index + 1));
  }
  DoubleDouble sum = DdDivideDouble(b[NC_LIBC_ERROR_ERF_ACCURATE_LAST], (double)(NC_LIBC_ERROR_ERF_ACCURATE_LAST + 1));
  for (int index = NC_LIBC_ERROR_ERF_ACCURATE_LAST - 1; index >= 0; --index)
  {
    sum = DdAdd(DdDivideDouble(b[index], (double)(index + 1)), DdMultiplyDouble(sum, h));
  }
  const DoubleDouble integral = DdMultiplyDouble(sum, h);
  const DoubleDouble factor = {row[2], row[3]};
  return DdAdd((DoubleDouble){row[0], row[1]}, DdMultiply(factor, integral));
}

/// The coefficients a_1 to a_N of the series of exp(x^2) erfc(x) about the center k/8 whose a_0 is the table's, in the
/// fast tier. a_1 is 2c a_0 - 2/sqrt(pi) from a product that is exact and a difference of two numbers that are within a
/// factor of 2.
static double ErfcxFast(double _x)
{
  const int step = (int)(_x * 8.0 + 0.5);
  const double center = (double)step * 0.125;
  const double h = _x - center;
  const double* row = &NcLibcErrorErfcxTable[2 * (step - NC_LIBC_ERROR_ERFCX_FIRST)];
  double a[NC_LIBC_ERROR_ERFCX_FAST_LAST + 1];
  DoubleDouble product = TwoProduct(2.0 * center, row[0]);
  product.lo += 2.0 * center * row[1];
  a[1] = (product.hi - NcLibcErrorTwoOverRootPi[0]) + (product.lo - NcLibcErrorTwoOverRootPi[1]);
  a[0] = row[0];
  for (int index = 1; index < NC_LIBC_ERROR_ERFCX_FAST_LAST; ++index)
  {
    a[index + 1] = (2.0 * center * a[index] + 2.0 * a[index - 1]) / (double)(index + 1);
  }
  double sum = a[NC_LIBC_ERROR_ERFCX_FAST_LAST];
  for (int index = NC_LIBC_ERROR_ERFCX_FAST_LAST - 1; index >= 1; --index)
  {
    sum = a[index] + h * sum;
  }
  return row[0] + (row[1] + h * sum);
}

/// The same as a double-double, to a relative error of 2^-98, in 32 terms.
static DoubleDouble ErfcxAccurate(double _x)
{
  const int step = (int)(_x * 8.0 + 0.5);
  const double center = (double)step * 0.125;
  const double h = _x - center;
  const double* row = &NcLibcErrorErfcxTable[2 * (step - NC_LIBC_ERROR_ERFCX_FIRST)];
  DoubleDouble a[NC_LIBC_ERROR_ERFCX_ACCURATE_LAST + 1];
  a[0] = (DoubleDouble){row[0], row[1]};
  a[1] = DdSubtract(DdMultiplyDouble(a[0], 2.0 * center), (DoubleDouble){NcLibcErrorTwoOverRootPi[0], NcLibcErrorTwoOverRootPi[1]});
  for (int index = 1; index < NC_LIBC_ERROR_ERFCX_ACCURATE_LAST; ++index)
  {
    const DoubleDouble numerator =
      DdAdd(DdMultiplyDouble(a[index], 2.0 * center), (DoubleDouble){2.0 * a[index - 1].hi, 2.0 * a[index - 1].lo});
    a[index + 1] = DdDivideDouble(numerator, (double)(index + 1));
  }
  DoubleDouble sum = a[NC_LIBC_ERROR_ERFCX_ACCURATE_LAST];
  for (int index = NC_LIBC_ERROR_ERFCX_ACCURATE_LAST - 1; index >= 0; --index)
  {
    sum = DdAdd(a[index], DdMultiplyDouble(sum, h));
  }
  return sum;
}

float erff(float _x)
{
  const uint32_t bits = FloatBits(_x);
  const uint32_t magnitudeBits = bits & 0x7FFFFFFFu;
  const bool isNegative = (bits >> 31) != 0;
  if (magnitudeBits > 0x7F800000u || magnitudeBits == 0)
  {
    return _x + _x;
  }
  if (magnitudeBits >= NC_LIBC_ERROR_ERF_ONE_BITS)
  {
    return isNegative ? -1.0f : 1.0f;
  }
  const double magnitude = (double)FloatFromBits(magnitudeBits);
  const double value = ErfFast(magnitude);
  float result;
  if (RoundsSurely(isNegative ? -value : value, &result))
  {
    return WithRange(result);
  }
  const DoubleDouble exact = ErfAccurate(magnitude);
  return WithRange(DdToFloat(isNegative ? DdNegate(exact) : exact));
}

/// erfc(x) for x of at least 1/2 and below 10.0541954, as exp(-x^2) erfcx(x), the product having a relative error of
/// 2^-51 at most (the exponential's 2^-52, the series' 2^-52 and the product's rounding).
static double ErfcPositiveFast(double _x)
{
  return ExponentialNegativeFast(_x * _x) * ErfcxFast(_x);
}

static DoubleDouble ErfcPositiveAccurate(double _x)
{
  return DdMultiply(ExponentialNegativeAccurate(_x * _x), ErfcxAccurate(_x));
}

float erfcf(float _x)
{
  const uint32_t bits = FloatBits(_x);
  const uint32_t magnitudeBits = bits & 0x7FFFFFFFu;
  const bool isNegative = (bits >> 31) != 0;
  if (magnitudeBits > 0x7F800000u)
  {
    return _x + _x;
  }
  // Past 4 the complement of a negative number is 2: it is 2 less than 1.6e-8, and a float below 2 is 2^-23 away.
  if (isNegative ? magnitudeBits >= NC_LIBC_ERROR_ERF_ONE_BITS : magnitudeBits >= NC_LIBC_ERROR_ERFC_ZERO_BITS)
  {
    if (isNegative)
    {
      return 2.0f;
    }
    if (magnitudeBits != 0x7F800000u)
    {
      errno = ERANGE;
    }
    return 0.0f;
  }
  const double magnitude = (double)FloatFromBits(magnitudeBits);
  const bool isSmall = magnitude < 0.5;
  double value;
  if (isSmall)
  {
    value = isNegative ? 1.0 + ErfFast(magnitude) : 1.0 - ErfFast(magnitude);
  }
  else
  {
    value = isNegative ? 2.0 - ErfcPositiveFast(magnitude) : ErfcPositiveFast(magnitude);
  }
  float result;
  if (RoundsSurely(value, &result))
  {
    return WithRange(result);
  }
  DoubleDouble exact;
  if (isSmall)
  {
    exact =
      isNegative ? DdAdd((DoubleDouble){1.0, 0.0}, ErfAccurate(magnitude)) : DdSubtract((DoubleDouble){1.0, 0.0}, ErfAccurate(magnitude));
  }
  else
  {
    exact = isNegative ? DdSubtract((DoubleDouble){2.0, 0.0}, ErfcPositiveAccurate(magnitude)) : ErfcPositiveAccurate(magnitude);
  }
  return WithRange(DdToFloat(exact));
}
