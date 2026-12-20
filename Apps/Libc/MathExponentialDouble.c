// MathExponentialDouble.c — the exponentials, logarithms, hyperbolic functions, cube root and hypotenuse of math.h, in
// double, each within one unit in the last place (ulp) of the exact value (the owner's accuracy for double: not correctly
// rounded, but the design below keeps the error near 0.55 ulp, so that the measured maximum has room). pow is in
// MathPowerDouble.c, which uses the logarithm and the exponential here.
//
// The method, in short. Every function works out a value as a double-double (NcLibcMath.h) that is within 2^-58 of the
// exact result, relative, and rounds it once, to the double nearest its sum. The rounding is then the whole of the error but
// 2^-58: at most half an ulp and the 2^-58, which is 0.06 ulp at its worst (an ulp is between 2^-53 and 2^-52 of the value),
// so 0.56 ulp. The measured maximum is 0.54 (expm1, sinh). Each function says where its 2^-58 comes from. A double-double's own operations are within 2^-100 and do not count.
//
// exp: x = k ln2/128 + r, |r| <= ln2/256 = 0.00271. ln2/128 is split in a head of 35 bits and a tail, so that k times the head
//   is exact for any k of 18 bits (|x| <= 746 gives |k| < 137,800) and x - k head is exact (the two are within a factor of
//   2 of each other for k != 0, and for k = 0 it is x). r = (x - k head) - k tail, off by 2^-53 |r| at most (2^-61 absolute)
//   plus k tail's rounding, 2^-78. exp(r) - 1 = p = r + r^2 (1/2 + r/6 + ... + r^4/720) is cut after r^6/720 < 2^-60.7 and
//   evaluated in doubles, its rounding errors under 2^-71. The table gives 2^(j/128) = T.high + T.low to 2^-106, and
//   exp(x) = 2^m T (1 + p), where k = 128 m + j. T.high + (T.high p + T.low) has the rounding of T.high p, 2^-53 of 0.0027, and
//   that of the sum, which is the one rounding. All told 2^-60.
// exp2 is the same with x = k/128 + r (exact), and the coefficients of 2^r - 1. The error is 2^-60.
// A result below 2^-1022 is rounded once from the double-double to the grid of the subnormals (NcLibcExpdScale), so the one
// rounding is still the only one; a plain scaling by a power of two is exact in the normal range.
//
// expm1: |x| <= 0.35 uses x + x^2/2 as a double-double (the exact sum of x and the half of an exact square) and the rest
//   x^3 (1/6 + x/24 + ... + x^12/15!) in doubles: it is at most 0.0204 of the result, so its rounding is 2^-59 of it, and the
//   series is cut at 2^-67 of the result. Beyond 0.35 the result is at least 0.29 and the reduction of exp gives
//   2^m T (1 + p) - 1 as (2^m T.high - 1) exactly, plus 2^m (T.high p + T.low), which are within 2^-60 of the whole.
//   From 50 the -1 is below 2^-72 of the result and is dropped; below -38 the result is -1 after rounding.
//
// log: x = 2^e t, t in [1/sqrt 2, sqrt 2), t c = 1 + z with c a double from a table near the reciprocal of the middle of t's
//   interval of 1/128, so that |z| <= 0.0055. t c is formed exactly as a double-double (the product of two doubles is two
//   doubles) and so is z: z = (high of the product - 1) + its low. Then ln x = e ln2 - ln c + ln(1 + z), the table holding
//   -ln c to 2^-106 and ln(1 + z) = z - z^2/2 + z^3 (1/3 - z/4 + ... - z^9/12) with the first two terms as the exact
//   double-double sum of z and half an exact square and the rest in doubles: the tail is at most z^3/3 < 2^-24 of 0.0056, so
//   its rounding is below 2^-76 absolute, and the cut after z^12 is below 2^-90. Near 1 (|x - 1| <= 0.0056; x - 1 is exact)
//   there is no table: ln x = ln(1 + z) with z = x - 1, so that the result keeps its relative accuracy, the rounding
//   2^-53 z^2 / 3 of the tail being a relative 2^-69 of the result. Otherwise the result is at least 0.0055, the pieces cancel
//   at most by a factor of 3, and all told it is within 2^-68 of itself. log2 and log10 multiply the double-double by
//   1/ln2 and 1/ln10 (to 2^-106), so they are as good, and exact at the powers of 2 and of 10 whose exact value is a double.
// log1p(x) is the same with 1 + x formed as an exact double-double sum, its low part joined to z. asinh, acosh and atanh
//   form their argument of ln(1 + t) as a double-double, with operations good to 2^-100, and use the same routine.
//
// The hyperbolic functions: sinh = (E + E / (E + 1)) / 2 with E = expm1(|x|) as a double-double of 2^-59, tanh = E' / (E' + 2)
//   with E' = expm1(2 |x|), cosh = (e^|x| + e^-|x|) / 2 with e^|x| of 2^-60 and the reciprocal. Above 22 they are the exponential
//   alone, with a relative 2^-63 left out. Each result is a sum or quotient of positive double-doubles, or of the two terms of
//   E and E/(E + 1), so the errors do not grow by more than a factor of 2, which is 2^-58 in all.
//
// cbrt: x = 2^(3 q) f with f in [1, 8), three Halley steps in doubles (error well below 2^-40), then one correction by the exact
//   residual: with y the double and (f - y^3) taken as a double-double of 2^-100, y + (f - y^3) / (3 y^2) is within 2^-100
//   of the root (the second-order term is below 2^-104), and so rounded once. At a perfect cube of a double the residual
//   is exact and zero or the exact distance to it, and the result is the cube root exactly.
//
// hypot: scale so that the larger is in [1, 2), form the squares as exact double-doubles, add them, take the double-double
//   square root (2^-100), round once, scale back. A smaller operand under 2^-27 of the larger leaves the larger as the
//   rounded result (the excess is under 2^-55 of it, less than a quarter of an ulp's half).
//
// errno is set as the owner's rule says: EDOM when the result is a NaN from numbers, ERANGE when it is an infinity from finite
// numbers (an overflow, and the poles of log, log2, log10, log1p and atanh) or is zero or subnormal and not exact, and not
// otherwise. The rounding mode is always to nearest, nothing is contracted into a fused multiply-add, and there are no flags.
#include <errno.h>
#include <float.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "NcLibc.h"
#include "NcLibcMath.h"
#include "NcLibcMathExponentialDouble.h"

constexpr uint64_t NC_LIBC_EXPD_FRACTION_MASK = 0x000FFFFFFFFFFFFFULL;
constexpr uint64_t NC_LIBC_EXPD_ONE_BITS = 0x3FF0000000000000ULL;

/// The magic number that rounds a double of under 2^51 to an integer, to nearest, when added and taken away again.
constexpr double NC_LIBC_EXPD_ROUNDER = 0x1.8p52;

constexpr double NC_LIBC_EXPD_SQRT2 = 1.4142135623730951;

/// How near to 1 an argument of the logarithm is when it goes through the series alone: more than the table's 0.0055.
constexpr double NC_LIBC_EXPD_NEAR_ONE = 0.0056;

/// exp overflows above this, and its result is zero below the second one.
constexpr double NC_LIBC_EXPD_EXP_OVERFLOW = 709.79;
constexpr double NC_LIBC_EXPD_EXP_UNDERFLOW = -746.0;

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

static double Abs(double _value)
{
  // 0 + (-0) is +0, so that the magnitude of a negative zero is a positive one.
  return _value < 0.0 ? -_value : 0.0 + _value;
}

static NcLibcDd Pair(double _high, double _low)
{
  return (NcLibcDd){_high, _low};
}

/// `_value` times 2^`_exponent`, in two steps so that the power of two is always a double: exact where the result and the
/// middle are normal.
static double ScalePower(double _value, int _exponent)
{
  const int first = _exponent / 2;
  return (_value * NcLibcPowerOfTwo(first)) * NcLibcPowerOfTwo(_exponent - first);
}

/// Sets errno for a result of finite numbers that is positive: ERANGE for an overflow, and for zero or a subnormal.
static double SettlePositive(double _result)
{
  if (_result > DBL_MAX || _result < DBL_MIN)
  {
    errno = ERANGE;
  }
  return _result;
}

/// A result that is the argument itself, as the function is its argument to within a part in 2^55: a subnormal one is not
/// the exact value.
static double Tiny(double _x)
{
  if (_x != 0.0 && Abs(_x) < DBL_MIN)
  {
    errno = ERANGE;
  }
  return _x;
}

static double DomainError(void)
{
  errno = EDOM;
  return NAN;
}

static double Pole(double _sign)
{
  errno = ERANGE;
  return _sign * INFINITY;
}

static double Overflow(double _sign)
{
  errno = ERANGE;
  return _sign * INFINITY;
}

// ---------------------------------------------------------------------------------------------------------------------
// The exponential reduction

/// The table's part of the reduction: 2^(k/128) as T and the scale m with k = 128 m + j, and p the polynomial of the
/// remainder, the result being 2^m (T.high + (T.high p + T.low)).
static NcLibcDd Tabulate(int _k, double _p, int* _scale)
{
  const int index = _k & (NC_LIBC_EXPD_POWER_COUNT - 1);
  *_scale = (_k - index) / NC_LIBC_EXPD_POWER_COUNT;
  const NcLibcDd power = NcLibcExpdPowers[index];
  return NcLibcDdSum(power.high, power.high * _p + power.low);
}

NcLibcDd NcLibcExpdExpDd(double _high, double _low, int* _scale)
{
  const double rounded = (_high * NcLibcExpdReduction[0] + NC_LIBC_EXPD_ROUNDER) - NC_LIBC_EXPD_ROUNDER;
  const int k = (int)rounded;
  const double r = ((_high - rounded * NcLibcExpdReduction[1]) - rounded * NcLibcExpdReduction[2]) + _low;
  double poly = NcLibcExpdExpm1Coefficients[4];
  for (int index = 3; index >= 0; --index)
  {
    poly = poly * r + NcLibcExpdExpm1Coefficients[index];
  }
  return Tabulate(k, r + (r * r) * poly, _scale);
}

static NcLibcDd Exp2Dd(double _x, int* _scale)
{
  const double rounded = (_x * (double)NC_LIBC_EXPD_POWER_COUNT + NC_LIBC_EXPD_ROUNDER) - NC_LIBC_EXPD_ROUNDER;
  const double r = _x - rounded / (double)NC_LIBC_EXPD_POWER_COUNT;
  double poly = NcLibcExpdExp2Coefficients[NC_LIBC_EXPD_EXP2_TERMS - 1];
  for (int index = NC_LIBC_EXPD_EXP2_TERMS - 2; index >= 1; --index)
  {
    poly = poly * r + NcLibcExpdExp2Coefficients[index];
  }
  return Tabulate((int)rounded, r * NcLibcExpdExp2Coefficients[0] + (r * r) * poly, _scale);
}

/// The double-double rounded once to the grid of the subnormals after scaling by 2^`_scale`, where that is below 2^-1022 or
/// near it: the sum's integer part and its fraction are worked out in units of the least subnormal.
static double RoundToSubnormal(NcLibcDd _value, int _scale)
{
  const int shift = _scale + 1074;
  const double high = ScalePower(_value.high, shift);
  const double low = ScalePower(_value.low, shift);
  double whole = high;
  double fraction = 0.0;
  if (high < 0x1p52)
  {
    whole = (double)(uint64_t)high;
    fraction = high - whole;
  }
  bool isRoundedUp;
  if (fraction == 0.5)
  {
    // The low half is under half a unit in the last place of the high one, so only its sign breaks the tie.
    isRoundedUp = low > 0.0 || (low == 0.0 && (((uint64_t)whole) & 1u) != 0);
  }
  else
  {
    isRoundedUp = fraction > 0.5;
  }
  return ScalePower(whole + (isRoundedUp ? 1.0 : 0.0), -1074);
}

double NcLibcExpdScale(NcLibcDd _value, int _scale)
{
  if (_scale >= -1021)
  {
    return ScalePower(_value.high, _scale);
  }
  return RoundToSubnormal(_value, _scale);
}

// ---------------------------------------------------------------------------------------------------------------------
// The logarithm

/// ln(1 + z) for |z| <= 0.0056, z = _high + _low with _low far below _high, as a double-double.
static NcLibcDd Log1pSeries(double _high, double _low)
{
  const NcLibcDd square = NcLibcDdProduct(_high, _high);
  const NcLibcDd head = NcLibcDdSum(_high, -0.5 * square.high);
  double poly = NcLibcExpdLogCoefficients[NC_LIBC_EXPD_LOG_TERMS - 1];
  for (int index = NC_LIBC_EXPD_LOG_TERMS - 2; index >= 0; --index)
  {
    poly = poly * _high + NcLibcExpdLogCoefficients[index];
  }
  const double tail = (square.high * _high) * poly;
  const double low = head.low + ((_low - 0.5 * square.low) - _high * _low) + tail;
  return NcLibcDdSum(head.high, low);
}

/// ln of _high + _low, a positive number with _low under half a unit in the last place of _high, through the table.
static NcLibcDd LogThroughTable(double _high, double _low)
{
  int exponent = 0;
  if (_high < 0x1p-1022)
  {
    _high *= 0x1p54;
    _low *= 0x1p54;
    exponent = -54;
  }
  const uint64_t bits = DoubleBits(_high);
  const int fieldExponent = (int)((bits >> 52) & 0x7FF) - 1023;
  exponent += fieldExponent;
  double mantissa = DoubleFromBits((bits & NC_LIBC_EXPD_FRACTION_MASK) | NC_LIBC_EXPD_ONE_BITS);
  double lowScaled = ScalePower(_low, -fieldExponent);
  if (mantissa > NC_LIBC_EXPD_SQRT2)
  {
    mantissa *= 0.5;
    lowScaled *= 0.5;
    ++exponent;
  }
  const NcLibcExpdLogEntry entry = NcLibcExpdLogTable[(int)(mantissa * 128.0) - NC_LIBC_EXPD_LOG_FIRST];
  const NcLibcDd product = NcLibcDdProduct(mantissa, entry.reciprocal);
  const NcLibcDd z = NcLibcDdSum(product.high - 1.0, product.low + lowScaled * entry.reciprocal);
  const NcLibcDd series = Log1pSeries(z.high, z.low);
  // e ln2, the head's multiple exact.
  const NcLibcDd ln2 = NcLibcMathConstants[NC_LIBC_MATH_LN2_SPLIT];
  const NcLibcDd scaled = Pair((double)exponent * ln2.high, (double)exponent * ln2.low);
  return NcLibcDdAdd(NcLibcDdAdd(scaled, entry.negativeLog), series);
}

NcLibcDd NcLibcExpdLogPositive(double _value)
{
  const double distance = _value - 1.0;
  if (_value > 0.5 && _value < 2.0 && Abs(distance) <= NC_LIBC_EXPD_NEAR_ONE)
  {
    return Log1pSeries(distance, 0.0);
  }
  return LogThroughTable(_value, 0.0);
}

/// ln(1 + t) for a normalized double-double t above -1.
static NcLibcDd Log1pDd(NcLibcDd _t)
{
  if (Abs(_t.high) <= NC_LIBC_EXPD_NEAR_ONE)
  {
    return Log1pSeries(_t.high, _t.low);
  }
  const NcLibcDd sum = NcLibcDdSum(1.0, _t.high);
  const NcLibcDd whole = NcLibcDdSum(sum.high, sum.low + _t.low);
  return LogThroughTable(whole.high, whole.low);
}

// ---------------------------------------------------------------------------------------------------------------------
// exp, exp2 and expm1

double exp(double _x)
{
  if (_x != _x)
  {
    return _x;
  }
  if (_x > NC_LIBC_EXPD_EXP_OVERFLOW)
  {
    return _x == INFINITY ? _x : Overflow(1.0);
  }
  if (_x < NC_LIBC_EXPD_EXP_UNDERFLOW)
  {
    if (_x != -INFINITY)
    {
      errno = ERANGE;
    }
    return 0.0;
  }
  int scale;
  const NcLibcDd value = NcLibcExpdExpDd(_x, 0.0, &scale);
  return SettlePositive(NcLibcExpdScale(value, scale));
}

double exp2(double _x)
{
  if (_x != _x)
  {
    return _x;
  }
  if (_x >= 1024.0)
  {
    return _x == INFINITY ? _x : Overflow(1.0);
  }
  if (_x < -1076.0)
  {
    if (_x != -INFINITY)
    {
      errno = ERANGE;
    }
    return 0.0;
  }
  int scale;
  const NcLibcDd value = Exp2Dd(_x, &scale);
  const double result = NcLibcExpdScale(value, scale);
  // 2^x is exact for a whole number x, as far down as the least subnormal.
  if (result < DBL_MIN && _x >= -1074.0 && _x == (double)(int)_x)
  {
    return result;
  }
  return SettlePositive(result);
}

/// expm1 of a finite number of magnitude at most 50, as a double-double.
static NcLibcDd Expm1Dd(double _x)
{
  const double magnitude = Abs(_x);
  if (magnitude < 0x1p-60)
  {
    return Pair(_x, 0.0);
  }
  if (magnitude <= 0.35)
  {
    const NcLibcDd square = NcLibcDdProduct(_x, _x);
    const NcLibcDd head = NcLibcDdSum(_x, 0.5 * square.high);
    double poly = NcLibcExpdExpm1Coefficients[NC_LIBC_EXPD_EXPM1_TERMS - 1];
    for (int index = NC_LIBC_EXPD_EXPM1_TERMS - 2; index >= 1; --index)
    {
      poly = poly * _x + NcLibcExpdExpm1Coefficients[index];
    }
    const double tail = (square.high * _x) * poly;
    return NcLibcDdSum(head.high, head.low + 0.5 * square.low + tail);
  }
  int scale;
  const NcLibcDd value = NcLibcExpdExpDd(_x, 0.0, &scale);
  const double high = ScalePower(value.high, scale);
  const double low = ScalePower(value.low, scale);
  const NcLibcDd difference = NcLibcDdSum(high, -1.0);
  return NcLibcDdSum(difference.high, difference.low + low);
}

double expm1(double _x)
{
  if (_x != _x || _x == INFINITY)
  {
    return _x;
  }
  if (_x == -INFINITY)
  {
    return -1.0;
  }
  if (_x > NC_LIBC_EXPD_EXP_OVERFLOW)
  {
    return Overflow(1.0);
  }
  if (Abs(_x) < 0x1p-60)
  {
    return Tiny(_x);
  }
  if (_x < -38.0)
  {
    return -1.0;
  }
  if (_x >= 50.0)
  {
    int scale;
    const NcLibcDd value = NcLibcExpdExpDd(_x, 0.0, &scale);
    return SettlePositive(NcLibcExpdScale(value, scale));
  }
  return Expm1Dd(_x).high;
}

// ---------------------------------------------------------------------------------------------------------------------
// The logarithms

double log(double _x)
{
  if (_x != _x)
  {
    return _x;
  }
  if (_x <= 0.0)
  {
    return _x == 0.0 ? Pole(-1.0) : DomainError();
  }
  if (_x == INFINITY)
  {
    return _x;
  }
  return NcLibcExpdLogPositive(_x).high;
}

double log2(double _x)
{
  if (_x != _x)
  {
    return _x;
  }
  if (_x <= 0.0)
  {
    return _x == 0.0 ? Pole(-1.0) : DomainError();
  }
  if (_x == INFINITY)
  {
    return _x;
  }
  return NcLibcDdMultiply(NcLibcExpdLogPositive(_x), NcLibcMathConstants[NC_LIBC_MATH_LOG2E]).high;
}

double log10(double _x)
{
  if (_x != _x)
  {
    return _x;
  }
  if (_x <= 0.0)
  {
    return _x == 0.0 ? Pole(-1.0) : DomainError();
  }
  if (_x == INFINITY)
  {
    return _x;
  }
  return NcLibcDdMultiply(NcLibcExpdLogPositive(_x), NcLibcMathConstants[NC_LIBC_MATH_LOG10E]).high;
}

double log1p(double _x)
{
  if (_x != _x || _x == INFINITY)
  {
    return _x;
  }
  if (_x <= -1.0)
  {
    return _x == -1.0 ? Pole(-1.0) : DomainError();
  }
  if (Abs(_x) < 0x1p-60)
  {
    return Tiny(_x);
  }
  return Log1pDd(Pair(_x, 0.0)).high;
}

// ---------------------------------------------------------------------------------------------------------------------
// The hyperbolic functions

constexpr double NC_LIBC_EXPD_HYPERBOLIC_TINY = 0x1p-27;

/// Above this the exponential alone is the hyperbolic sine or cosine, to 2^-63.
constexpr double NC_LIBC_EXPD_HYPERBOLIC_LARGE = 22.0;

/// The hyperbolic functions overflow below this.
constexpr double NC_LIBC_EXPD_HYPERBOLIC_OVERFLOW = 711.0;

/// exp(|x|) / 2 for |x| at least 22, rounded once.
static double HalfExponential(double _magnitude)
{
  int scale;
  const NcLibcDd value = NcLibcExpdExpDd(_magnitude, 0.0, &scale);
  return NcLibcExpdScale(value, scale - 1);
}

double sinh(double _x)
{
  if (_x != _x || _x == 0.0 || Abs(_x) > DBL_MAX)
  {
    return _x;
  }
  const double magnitude = Abs(_x);
  const double sign = _x < 0.0 ? -1.0 : 1.0;
  if (magnitude < NC_LIBC_EXPD_HYPERBOLIC_TINY)
  {
    return Tiny(_x);
  }
  if (magnitude >= NC_LIBC_EXPD_HYPERBOLIC_OVERFLOW)
  {
    return Overflow(sign);
  }
  double result;
  if (magnitude >= NC_LIBC_EXPD_HYPERBOLIC_LARGE)
  {
    result = HalfExponential(magnitude);
  }
  else
  {
    const NcLibcDd e = Expm1Dd(magnitude);
    const NcLibcDd fraction = NcLibcDdDivide(e, NcLibcDdAdd(e, Pair(1.0, 0.0)));
    result = 0.5 * NcLibcDdAdd(e, fraction).high;
  }
  if (result > DBL_MAX)
  {
    errno = ERANGE;
  }
  return sign * result;
}

double cosh(double _x)
{
  if (_x != _x)
  {
    return _x;
  }
  const double magnitude = Abs(_x);
  if (magnitude > DBL_MAX)
  {
    return magnitude;
  }
  if (magnitude < NC_LIBC_EXPD_HYPERBOLIC_TINY)
  {
    return 1.0;
  }
  if (magnitude >= NC_LIBC_EXPD_HYPERBOLIC_OVERFLOW)
  {
    return Overflow(1.0);
  }
  double result;
  if (magnitude >= NC_LIBC_EXPD_HYPERBOLIC_LARGE)
  {
    result = HalfExponential(magnitude);
  }
  else
  {
    int scale;
    const NcLibcDd value = NcLibcExpdExpDd(magnitude, 0.0, &scale);
    const NcLibcDd reciprocal = NcLibcDdDivide(Pair(1.0, 0.0), value);
    const NcLibcDd up = Pair(ScalePower(value.high, scale - 1), ScalePower(value.low, scale - 1));
    const NcLibcDd down = Pair(ScalePower(reciprocal.high, -scale - 1), ScalePower(reciprocal.low, -scale - 1));
    result = NcLibcDdAdd(up, down).high;
  }
  if (result > DBL_MAX)
  {
    errno = ERANGE;
  }
  return result;
}

double tanh(double _x)
{
  if (_x != _x || _x == 0.0)
  {
    return _x;
  }
  const double magnitude = Abs(_x);
  const double sign = _x < 0.0 ? -1.0 : 1.0;
  if (magnitude < NC_LIBC_EXPD_HYPERBOLIC_TINY)
  {
    return Tiny(_x);
  }
  if (magnitude >= NC_LIBC_EXPD_HYPERBOLIC_LARGE)
  {
    return sign;
  }
  const NcLibcDd e = Expm1Dd(2.0 * magnitude);
  return sign * NcLibcDdDivide(e, NcLibcDdAdd(e, Pair(2.0, 0.0))).high;
}

/// Above this ln(2 x) is asinh and acosh of x to 2^-57.
constexpr double NC_LIBC_EXPD_INVERSE_LARGE = 0x1p28;

double asinh(double _x)
{
  if (_x != _x || _x == 0.0 || Abs(_x) > DBL_MAX)
  {
    return _x;
  }
  const double magnitude = Abs(_x);
  const double sign = _x < 0.0 ? -1.0 : 1.0;
  if (magnitude < NC_LIBC_EXPD_HYPERBOLIC_TINY)
  {
    return Tiny(_x);
  }
  NcLibcDd result;
  if (magnitude >= NC_LIBC_EXPD_INVERSE_LARGE)
  {
    result = NcLibcDdAdd(NcLibcExpdLogPositive(magnitude), NcLibcMathConstants[NC_LIBC_MATH_LN2]);
  }
  else
  {
    // asinh(x) = ln(1 + t), t = x + x^2 / (1 + sqrt(1 + x^2)).
    const NcLibcDd square = NcLibcDdProduct(magnitude, magnitude);
    const NcLibcDd root = NcLibcDdSqrt(NcLibcDdAdd(square, Pair(1.0, 0.0)));
    const NcLibcDd fraction = NcLibcDdDivide(square, NcLibcDdAdd(root, Pair(1.0, 0.0)));
    result = Log1pDd(NcLibcDdAdd(fraction, Pair(magnitude, 0.0)));
  }
  return sign * result.high;
}

double acosh(double _x)
{
  if (_x != _x || _x == INFINITY)
  {
    return _x;
  }
  if (_x < 1.0)
  {
    return DomainError();
  }
  if (_x == 1.0)
  {
    return 0.0;
  }
  if (_x >= NC_LIBC_EXPD_INVERSE_LARGE)
  {
    return NcLibcDdAdd(NcLibcExpdLogPositive(_x), NcLibcMathConstants[NC_LIBC_MATH_LN2]).high;
  }
  // acosh(x) = ln(1 + t), t = d + sqrt(d (d + 2)), d = x - 1.
  const NcLibcDd distance = NcLibcDdSum(_x, -1.0);
  const NcLibcDd next = NcLibcDdSum(_x, 1.0);
  const NcLibcDd root = NcLibcDdSqrt(NcLibcDdMultiply(distance, next));
  return Log1pDd(NcLibcDdAdd(distance, root)).high;
}

double atanh(double _x)
{
  if (_x != _x)
  {
    return _x;
  }
  const double magnitude = Abs(_x);
  if (magnitude > 1.0)
  {
    return DomainError();
  }
  if (magnitude == 1.0)
  {
    return Pole(_x);
  }
  if (magnitude == 0.0)
  {
    return _x;
  }
  if (magnitude < NC_LIBC_EXPD_HYPERBOLIC_TINY)
  {
    return Tiny(_x);
  }
  // atanh(x) = ln(1 + 2 x / (1 - x)) / 2.
  const NcLibcDd t = NcLibcDdDivide(Pair(2.0 * magnitude, 0.0), NcLibcDdSum(1.0, -magnitude));
  const double result = 0.5 * Log1pDd(t).high;
  return _x < 0.0 ? -result : result;
}

// ---------------------------------------------------------------------------------------------------------------------
// cbrt and hypot

double cbrt(double _x)
{
  if (_x != _x || _x == 0.0 || Abs(_x) > DBL_MAX)
  {
    return _x;
  }
  double magnitude = Abs(_x);
  // A subnormal is made normal by 2^120, whose cube root is 2^40.
  int scale = 0;
  if (magnitude < 0x1p-1000)
  {
    magnitude *= 0x1p120;
    scale = -40;
  }
  const uint64_t bits = DoubleBits(magnitude);
  const int exponent = (int)((bits >> 52) & 0x7FF) - 1023;
  // exponent = 3 q + remainder, the remainder 0 to 2, and the root is 2^q times the root of f in [1, 8).
  int remainder = exponent % 3;
  if (remainder < 0)
  {
    remainder += 3;
  }
  const int quotient = (exponent - remainder) / 3;
  const double f = DoubleFromBits((bits & NC_LIBC_EXPD_FRACTION_MASK) | NC_LIBC_EXPD_ONE_BITS) * NcLibcPowerOfTwo(remainder);
  double y = 1.5;
  for (int step = 0; step < 3; ++step)
  {
    const double cube = y * y * y;
    y = y * (cube + 2.0 * f) / (2.0 * cube + f);
  }
  // The residual f - y^3 exactly enough, and the Newton correction from it.
  const NcLibcDd square = NcLibcDdProduct(y, y);
  const NcLibcDd cube = NcLibcDdProduct(square.high, y);
  const double cubeTail = square.low * y;
  const NcLibcDd difference = NcLibcDdSum(f, -cube.high);
  const double residual = difference.high + ((difference.low - cube.low) - cubeTail);
  const double root = y + residual / (3.0 * square.high);
  const double result = ScalePower(root, quotient + scale);
  return _x < 0.0 ? -result : result;
}

/// Whether hypot of two subnormals whose result `_n` is the integer of the grid is exactly that: na^2 + nb^2 = n^2, which a
/// wrapped product of 64 bits and the size of the difference together decide.
static bool IsExactSquareSum(double _a, double _b, double _result)
{
  const double na = ScalePower(_a, 1074);
  const double nb = ScalePower(_b, 1074);
  const double n = ScalePower(_result, 1074);
  const uint64_t ia = (uint64_t)na;
  const uint64_t ib = (uint64_t)nb;
  const uint64_t in = (uint64_t)n;
  const uint64_t wrapped = ia * ia + ib * ib - in * in;
  return wrapped == 0 && Abs((na * na + nb * nb) - n * n) < 0x1p60;
}

double hypot(double _x, double _y)
{
  double a = Abs(_x);
  double b = Abs(_y);
  const double larger = a < b ? b : a;
  const double smaller = a < b ? a : b;
  if (a == INFINITY || b == INFINITY)
  {
    return INFINITY;
  }
  if (a != a)
  {
    return a;
  }
  if (b != b)
  {
    return b;
  }
  if (a < b)
  {
    const double swap = a;
    a = b;
    b = swap;
  }
  if (b == 0.0)
  {
    return a;
  }
  if (b < a * 0x1p-27)
  {
    if (a < DBL_MIN)
    {
      errno = ERANGE;
    }
    return a;
  }
  // Make the larger normal and far from the ends of the exponents.
  int scale = 0;
  if (a < 0x1p-900)
  {
    a *= 0x1p200;
    b *= 0x1p200;
    scale = -200;
  }
  const int exponent = (int)((DoubleBits(a) >> 52) & 0x7FF) - 1023;
  const double scaledA = ScalePower(a, -exponent);
  const double scaledB = ScalePower(b, -exponent);
  const NcLibcDd sum = NcLibcDdAdd(NcLibcDdProduct(scaledA, scaledA), NcLibcDdProduct(scaledB, scaledB));
  const NcLibcDd root = NcLibcDdSqrt(sum);
  const double result = NcLibcExpdScale(root, exponent + scale);
  if (result > DBL_MAX)
  {
    errno = ERANGE;
  }
  else if (result < DBL_MIN && !IsExactSquareSum(larger, smaller, result))
  {
    errno = ERANGE;
  }
  return result;
}

// ---------------------------------------------------------------------------------------------------------------------
// The long double functions, which are double

long double expl(long double _x)
{
  return exp(_x);
}

long double exp2l(long double _x)
{
  return exp2(_x);
}

long double expm1l(long double _x)
{
  return expm1(_x);
}

long double logl(long double _x)
{
  return log(_x);
}

long double log2l(long double _x)
{
  return log2(_x);
}

long double log10l(long double _x)
{
  return log10(_x);
}

long double log1pl(long double _x)
{
  return log1p(_x);
}

long double sinhl(long double _x)
{
  return sinh(_x);
}

long double coshl(long double _x)
{
  return cosh(_x);
}

long double tanhl(long double _x)
{
  return tanh(_x);
}

long double asinhl(long double _x)
{
  return asinh(_x);
}

long double acoshl(long double _x)
{
  return acosh(_x);
}

long double atanhl(long double _x)
{
  return atanh(_x);
}

long double cbrtl(long double _x)
{
  return cbrt(_x);
}

long double hypotl(long double _x, long double _y)
{
  return hypot(_x, _y);
}
