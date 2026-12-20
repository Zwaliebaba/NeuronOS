// MathTrigonometric.c — the trigonometric functions of math.h for float, each correctly rounded (stage 3): sinf, cosf,
// tanf, asinf, acosf, atanf and atan2f. The result is the float nearest to the exact value, ties to even, subnormal
// results included. Build/CheckMath.py holds all but atan2f to MPFR on every one of the 2^32 inputs, and atan2f on 20
// million random ones.
//
// Every function has two tiers, and Ziv's test between them.
//
//   The fast tier evaluates in double. The relative error of each function's result is below 2^-50: the bound of each
//   is argued at the function and was measured, over millions of arguments chosen to reach every exponent, at no more
//   than 4.2 units of 2^-53 (2^-51). NC_LIBC_TRIG_BAND_RELATIVE is 2^-46, sixteen times that. If y - band and y + band
//   round to the same float, no float midpoint lies between them, the exact value is inside the interval, and that
//   float is the answer. Fewer than one input in 2^20 fails the test, so the accurate tier is rare.
//
//   The accurate tier is the same mathematics in double-double arithmetic, and its result is rounded once, to odd and
//   then to float, which is exact. Its relative error is below 2^-100 for asinf, acosf, atanf and atan2f: each step is
//   good to 2^-104 and there are a few dozen. For sinf, cosf and tanf it is below 2^-71, and that is the reduction's:
//   the remainder after a multiple of pi/2 has an absolute error of 2^-101 at most, and no float is nearer a multiple
//   of pi/2 than 2^-29.2 (found by trying every float), so near one the relative error is 2^-71. The input nearest
//   a midpoint of two floats is 2^-33.5 of a float's width from it (acosf; the others are 2^-31 or farther), a
//   relative 2^-57, so the accurate tier decides them all, and there is no third tier. The full run of
//   Build/CheckMath.py is the proof of that for the six functions it runs on every input. For atan2f, whose 2^64 inputs
//   cannot be run, the bound is the argument: its error is 2^-100 against a float's width of 2^-24, and a pair of
//   inputs that came within 2^-100 of a midpoint would be one in 2^76 by chance, among fewer than 2^64 pairs (and fewer
//   yet that differ in their quotient, which is all the result depends on, and which is never itself a midpoint: a
//   quotient of two significands of 24 bits has no 25-bit form).
//
// The reduction of the argument of sinf, cosf and tanf to a multiple of pi/2 and a remainder is Cody and Waite's for
// |x| below 2^16, with pi/2 in three parts so that the product of the multiple and either of the first two is exact,
// and Payne and Hanek's above it, in integer arithmetic on 32-bit words of 2/pi (MathTrigTables.c). Both leave the
// remainder as a double-double and the quadrant as a number.
//
// errno: EDOM for sinf, cosf and tanf of an infinity and for asinf and acosf of a number whose magnitude is above 1;
// ERANGE where the result is zero or subnormal and not exact, which is the sine, tangent, arcsine and arctangent of
// a subnormal number and atan2f of a tiny quotient. Nothing else sets it.
#include <errno.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "NcLibc.h"
#include "NcLibcMathTrig.h"

/// The relative half-width of the interval the fast tier must round to one float for its answer to stand.
constexpr double NC_LIBC_TRIG_BAND_RELATIVE = 0x1p-46;

/// The number that, added to a double below 2^51 and taken away again, leaves it rounded to an integer, ties to even.
constexpr double NC_LIBC_TRIG_ROUND_MAGIC = 0x1.8p52;

/// An argument from here on is reduced by Payne and Hanek's method, and below by Cody and Waite's.
constexpr float NC_LIBC_TRIG_LARGE_ARGUMENT = 0x1p16f;

/// The terms of the accurate tier's series. Each leaves a remainder below 2^-100 for an argument of at most 1.
constexpr int NC_LIBC_TRIG_SERIES_STEPS = 14;

/// The last term of the arctangent's series in the accurate tier, whose argument is at most 1/16: the next is below 2^-100.
constexpr int NC_LIBC_TRIG_ARCTANGENT_LAST = 13;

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

/// The square root of a number that is not negative: the root of the leading part, and one correction.
static DoubleDouble DdSquareRoot(DoubleDouble _a)
{
  if (_a.hi <= 0.0)
  {
    return (DoubleDouble){0.0, 0.0};
  }
  const double root = __nc_sqrt(_a.hi);
  const DoubleDouble residual = DdSubtract(_a, TwoProduct(root, root));
  return FastTwoSum(root, residual.hi / (2.0 * root));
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

/// Whether the interval of relative half-width NC_LIBC_TRIG_BAND_RELATIVE around a double lies within the rounding of
/// one float, which is then `*_out`.
static bool RoundsSurely(double _value, float* _out)
{
  const double half = (_value < 0.0 ? -_value : _value) * NC_LIBC_TRIG_BAND_RELATIVE;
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

/// What a function that returns its argument for a tiny one returns: the argument, out of range if it is subnormal.
static float TinyResult(float _x)
{
  return (FloatBits(_x) & 0x7FFFFFFFu) != 0 ? WithRange(_x) : _x;
}

static float Negated(float _value, bool _isNegative)
{
  return _isNegative ? -_value : _value;
}

// ---------------------------------------------------------------------------------------------------------------------
// The reduction of an argument to pi/2

/// x = _magnitude (finite, not negative) as a multiple of pi/2 and a remainder: the number returned is the multiple
/// modulo 4, and `_out` is x minus the multiple, between -pi/4 and pi/4, to an absolute error of 2^-102.
static unsigned ReduceLarge(float _magnitude, DoubleDouble* _out)
{
  // x = significand * 2^exponent, with the exponent at least -7. The bits of 2/pi that matter to x * 2/pi modulo 4 are
  // those below weight 2^(exponent+1) - 1 (the ones above multiply into multiples of 4), so the window of 128 of them
  // starts at the bit of weight 2^-(exponent-1), which is bit `start` of the table, whose word 0 is the 32 bits above
  // the point.
  const uint32_t bits = FloatBits(_magnitude);
  const uint32_t significand = (bits & 0x007FFFFFu) | 0x00800000u;
  const unsigned start = ((bits >> 23) - 150u) + 30u;
  const unsigned word = start >> 5;
  const unsigned shift = start & 31u;
  uint32_t window[4];
  for (unsigned index = 0; index < 4; ++index)
  {
    const uint64_t pair = ((uint64_t)NcLibcTrigTwoOverPiWords[word + index] << 32) | NcLibcTrigTwoOverPiWords[word + index + 1];
    window[index] = (uint32_t)(pair >> (32u - shift));
  }
  // The product of the significand and the window, as four 32-bit limbs, most significant first. The carry out of the
  // top is a multiple of 4 in x * 2/pi and is dropped: what is left is that number modulo 4, with the binary point
  // after the first two bits, so that the limbs are 2 + 30 bits, then 32, 32 and 32.
  uint32_t product[4];
  uint64_t carry = 0;
  for (unsigned index = 4; index-- > 0;)
  {
    const uint64_t part = (uint64_t)significand * window[index] + carry;
    product[index] = (uint32_t)part;
    carry = part >> 32;
  }
  unsigned quadrant = product[0] >> 30;
  uint32_t top = product[0] & 0x3FFFFFFFu;
  uint32_t second = product[1];
  uint32_t third = product[2];
  uint32_t fourth = product[3];
  const bool isRoundedUp = (top >> 29) != 0;
  if (isRoundedUp)
  {
    // The fraction is a half or more: the nearest integer is the next one, and the remainder is minus the complement.
    quadrant = (quadrant + 1u) & 3u;
    const uint32_t borrowFourth = fourth != 0 ? 1u : 0u;
    fourth = 0u - fourth;
    const uint32_t borrowThird = (third != 0 || borrowFourth != 0) ? 1u : 0u;
    third = 0u - third - borrowFourth;
    const uint32_t borrowSecond = (second != 0 || borrowThird != 0) ? 1u : 0u;
    second = 0u - second - borrowThird;
    top = 0x40000000u - top - borrowSecond;
  }
  // The magnitude of the remainder in turns of pi/2: four exact doubles, added from the most significant.
  DoubleDouble fraction = {(double)top * 0x1p-30, 0.0};
  fraction = DdAddDouble(fraction, (double)second * 0x1p-62);
  fraction = DdAddDouble(fraction, (double)third * 0x1p-94);
  fraction = DdAddDouble(fraction, (double)fourth * 0x1p-126);
  const DoubleDouble halfPi = {NcLibcTrigHalfPi[0], NcLibcTrigHalfPi[1]};
  const DoubleDouble remainder = DdMultiply(fraction, halfPi);
  *_out = isRoundedUp ? DdNegate(remainder) : remainder;
  return quadrant;
}

/// As ReduceLarge, for a magnitude below 2^16, by subtracting the multiple of pi/2 in its three parts. The multiple has
/// at most 15 bits, so its products with the first two parts (33 bits each) are exact, and so is the first
/// subtraction, because the two numbers are within a factor of 2 of each other; the error is that of the part of pi/2
/// beyond the three, 2^-105 times the multiple at most.
static unsigned ReduceSmall(float _magnitude, DoubleDouble* _out)
{
  const double value = (double)_magnitude;
  if (value < 0.78)
  {
    *_out = (DoubleDouble){value, 0.0};
    return 0;
  }
  const double multiple = (value * NcLibcTrigTwoOverPi + NC_LIBC_TRIG_ROUND_MAGIC) - NC_LIBC_TRIG_ROUND_MAGIC;
  const double first = value - multiple * NcLibcTrigHalfPiParts[0];
  const DoubleDouble difference = TwoSum(first, -(multiple * NcLibcTrigHalfPiParts[1]));
  *_out = TwoSum(difference.hi, difference.lo - multiple * NcLibcTrigHalfPiParts[2]);
  return (unsigned)(int)multiple & 3u;
}

static unsigned Reduce(float _magnitude, DoubleDouble* _out)
{
  return _magnitude < NC_LIBC_TRIG_LARGE_ARGUMENT ? ReduceSmall(_magnitude, _out) : ReduceLarge(_magnitude, _out);
}

// ---------------------------------------------------------------------------------------------------------------------
// Sine, cosine and tangent of the remainder

/// sin(high + low) for |high| at most pi/4 and a small low, to a relative error of 2^-51: the series to x^15, whose
/// next term is 2^-53 of the sum at most, and the roundings of the evaluation.
static double SineFast(double _high, double _low)
{
  const double square = _high * _high;
  double polynomial = NcLibcTrigSineCoefficients[NC_LIBC_TRIG_SINE_TERMS - 1];
  for (int index = NC_LIBC_TRIG_SINE_TERMS - 2; index >= 0; --index)
  {
    polynomial = NcLibcTrigSineCoefficients[index] + square * polynomial;
  }
  return _high + ((_high * square) * polynomial + _low);
}

/// cos(high + low), to a relative error of 2^-51 likewise.
static double CosineFast(double _high, double _low)
{
  const double square = _high * _high;
  double polynomial = NcLibcTrigCosineCoefficients[NC_LIBC_TRIG_COSINE_TERMS - 1];
  for (int index = NC_LIBC_TRIG_COSINE_TERMS - 2; index >= 0; --index)
  {
    polynomial = NcLibcTrigCosineCoefficients[index] + square * polynomial;
  }
  return 1.0 + (square * polynomial - _low * _high);
}

/// sin(r) for |r| at most pi/4 and a little more, as r (1 - z/(2 3) (1 - z/(4 5) (1 - ...))) with z = r^2, to 2^-97.
static DoubleDouble SineAccurate(DoubleDouble _r)
{
  const DoubleDouble square = DdMultiply(_r, _r);
  DoubleDouble sum = {1.0, 0.0};
  for (int step = NC_LIBC_TRIG_SERIES_STEPS; step >= 1; --step)
  {
    const DoubleDouble term = DdMultiply(square, sum);
    sum = DdSubtract((DoubleDouble){1.0, 0.0}, DdDivide(term, (DoubleDouble){(double)((2 * step) * (2 * step + 1)), 0.0}));
  }
  return DdMultiply(_r, sum);
}

/// cos(r) likewise: 1 - z/(1 2) (1 - z/(3 4) (1 - ...)).
static DoubleDouble CosineAccurate(DoubleDouble _r)
{
  const DoubleDouble square = DdMultiply(_r, _r);
  DoubleDouble sum = {1.0, 0.0};
  for (int step = NC_LIBC_TRIG_SERIES_STEPS; step >= 1; --step)
  {
    const DoubleDouble term = DdMultiply(square, sum);
    sum = DdSubtract((DoubleDouble){1.0, 0.0}, DdDivide(term, (DoubleDouble){(double)((2 * step - 1) * (2 * step)), 0.0}));
  }
  return sum;
}

/// What a function of the quadrant and of the sign of the argument needs of a call: a number that is not finite.
static float NonFinite(float _x)
{
  if ((FloatBits(_x) & 0x7FFFFFFFu) == 0x7F800000u)
  {
    errno = EDOM;
    return NAN;
  }
  return _x + _x;
}

float sinf(float _x)
{
  const uint32_t magnitudeBits = FloatBits(_x) & 0x7FFFFFFFu;
  if (magnitudeBits >= 0x7F800000u)
  {
    return NonFinite(_x);
  }
  // Below 2^-12 the sine, x (1 - x^2/6), is within 2^-26.5 of x and so rounds to it, being closer than half a place.
  if (magnitudeBits < 0x39800000u)
  {
    return TinyResult(_x);
  }
  DoubleDouble r;
  const unsigned quadrant = Reduce(FloatFromBits(magnitudeBits), &r);
  const bool isNegative = ((FloatBits(_x) >> 31) != 0) != ((quadrant & 2u) != 0);
  const double value = (quadrant & 1u) != 0 ? CosineFast(r.hi, r.lo) : SineFast(r.hi, r.lo);
  float result;
  if (RoundsSurely(isNegative ? -value : value, &result))
  {
    return result;
  }
  const DoubleDouble exact = (quadrant & 1u) != 0 ? CosineAccurate(r) : SineAccurate(r);
  return DdToFloat(isNegative ? DdNegate(exact) : exact);
}

float cosf(float _x)
{
  const uint32_t magnitudeBits = FloatBits(_x) & 0x7FFFFFFFu;
  if (magnitudeBits >= 0x7F800000u)
  {
    return NonFinite(_x);
  }
  // Below 2^-13 the cosine, 1 - x^2/2, is within 2^-27 of 1, closer than half a place below it.
  if (magnitudeBits < 0x39000000u)
  {
    return 1.0f;
  }
  DoubleDouble r;
  const unsigned quadrant = Reduce(FloatFromBits(magnitudeBits), &r);
  const bool isNegative = ((quadrant + 1u) & 2u) != 0;
  const double value = (quadrant & 1u) != 0 ? SineFast(r.hi, r.lo) : CosineFast(r.hi, r.lo);
  float result;
  if (RoundsSurely(isNegative ? -value : value, &result))
  {
    return result;
  }
  const DoubleDouble exact = (quadrant & 1u) != 0 ? SineAccurate(r) : CosineAccurate(r);
  return DdToFloat(isNegative ? DdNegate(exact) : exact);
}

float tanf(float _x)
{
  const uint32_t magnitudeBits = FloatBits(_x) & 0x7FFFFFFFu;
  if (magnitudeBits >= 0x7F800000u)
  {
    return NonFinite(_x);
  }
  // Below 2^-12 the tangent, x (1 + x^2/3), is within 2^-25.5 of x, which is closer than half a place.
  if (magnitudeBits < 0x39800000u)
  {
    return TinyResult(_x);
  }
  DoubleDouble r;
  const unsigned quadrant = Reduce(FloatFromBits(magnitudeBits), &r);
  // The tangent of an odd multiple of pi/2 plus r is minus the cotangent of r.
  const bool isOdd = (quadrant & 1u) != 0;
  const bool isNegative = ((FloatBits(_x) >> 31) != 0) != isOdd;
  const double sine = SineFast(r.hi, r.lo);
  const double cosine = CosineFast(r.hi, r.lo);
  const double value = isOdd ? cosine / sine : sine / cosine;
  float result;
  if (RoundsSurely(isNegative ? -value : value, &result))
  {
    return result;
  }
  const DoubleDouble exact = isOdd ? DdDivide(CosineAccurate(r), SineAccurate(r)) : DdDivide(SineAccurate(r), CosineAccurate(r));
  return DdToFloat(isNegative ? DdNegate(exact) : exact);
}

// ---------------------------------------------------------------------------------------------------------------------
// The arctangent

/// arctan(u) for u from 0 to 1 (a little more is fine), to a relative error of 2^-50: u is moved to the nearest k/8 by
/// arctan(u) = arctan(k/8) + arctan(t) with t = (u - k/8) / (1 + u k/8), |t| at most 1/16, and the series of arctan(t)
/// to t^13 leaves 2^-56 of t. The numerator is exact, and the denominator and the quotient have a relative error of 2^-52
/// together, in a number that is a sixteenth of the result at most.
static double ArctangentUnitFast(double _u)
{
  const int step = (int)(_u * 8.0 + 0.5);
  const double center = (double)step * 0.125;
  const double t = (_u - center) / (1.0 + _u * center);
  const double square = t * t;
  double polynomial = NcLibcTrigArctangentCoefficients[NC_LIBC_TRIG_ARCTANGENT_TERMS - 1];
  for (int index = NC_LIBC_TRIG_ARCTANGENT_TERMS - 2; index >= 0; --index)
  {
    polynomial = NcLibcTrigArctangentCoefficients[index] + square * polynomial;
  }
  return NcLibcTrigArctangentTable[2 * step] + (NcLibcTrigArctangentTable[2 * step + 1] + (t + (t * square) * polynomial));
}

/// arctan(q) for q from 0 to 2^278, to a relative error of 2^-50: above 1 it is pi/2 minus arctan(1/q).
static double ArctangentFast(double _q)
{
  if (_q <= 1.0)
  {
    return ArctangentUnitFast(_q);
  }
  return (NcLibcTrigHalfPi[0] - ArctangentUnitFast(1.0 / _q)) + NcLibcTrigHalfPi[1];
}

/// arctan(u) for u from 0 to 1, as above and to 2^-100: the series of arctan(t) in z = t^2 to z^13, from the top.
static DoubleDouble ArctangentUnitAccurate(DoubleDouble _u)
{
  const int step = (int)(_u.hi * 8.0 + 0.5);
  const double center = (double)step * 0.125;
  const DoubleDouble t = DdDivide(DdAddDouble(_u, -center), DdAddDouble(DdMultiplyDouble(_u, center), 1.0));
  const DoubleDouble square = DdMultiply(t, t);
  const DoubleDouble one = {1.0, 0.0};
  DoubleDouble sum = DdDivide(one, (DoubleDouble){(double)(2 * NC_LIBC_TRIG_ARCTANGENT_LAST + 1), 0.0});
  for (int index = NC_LIBC_TRIG_ARCTANGENT_LAST - 1; index >= 0; --index)
  {
    sum = DdSubtract(DdDivide(one, (DoubleDouble){(double)(2 * index + 1), 0.0}), DdMultiply(square, sum));
  }
  const DoubleDouble table = {NcLibcTrigArctangentTable[2 * step], NcLibcTrigArctangentTable[2 * step + 1]};
  return DdAdd(table, DdMultiply(t, sum));
}

static DoubleDouble ArctangentAccurate(DoubleDouble _q)
{
  if (_q.hi <= 1.0)
  {
    return ArctangentUnitAccurate(_q);
  }
  const DoubleDouble halfPi = {NcLibcTrigHalfPi[0], NcLibcTrigHalfPi[1]};
  return DdSubtract(halfPi, ArctangentUnitAccurate(DdDivide((DoubleDouble){1.0, 0.0}, _q)));
}

float atanf(float _x)
{
  const uint32_t magnitudeBits = FloatBits(_x) & 0x7FFFFFFFu;
  const bool isNegative = (FloatBits(_x) >> 31) != 0;
  if (magnitudeBits >= 0x7F800000u)
  {
    return magnitudeBits == 0x7F800000u ? Negated(NcLibcTrigPiFloats[1], isNegative) : _x + _x;
  }
  // Below 2^-12 the arctangent, x (1 - x^2/3), is within 2^-25.5 of x, which is closer than half a place.
  if (magnitudeBits < 0x39800000u)
  {
    return TinyResult(_x);
  }
  const double magnitude = (double)FloatFromBits(magnitudeBits);
  float result;
  const double value = ArctangentFast(magnitude);
  if (RoundsSurely(isNegative ? -value : value, &result))
  {
    return result;
  }
  const DoubleDouble exact = ArctangentAccurate((DoubleDouble){magnitude, 0.0});
  return DdToFloat(isNegative ? DdNegate(exact) : exact);
}

/// The arctangent of |y|/|x| for finite numbers that are not zero, put in the half-plane of x and given the sign of y.
float atan2f(float _y, float _x)
{
  const uint32_t yBits = FloatBits(_y);
  const uint32_t xBits = FloatBits(_x);
  const uint32_t yMagnitude = yBits & 0x7FFFFFFFu;
  const uint32_t xMagnitude = xBits & 0x7FFFFFFFu;
  const bool isYNegative = (yBits >> 31) != 0;
  const bool isXNegative = (xBits >> 31) != 0;
  if (yMagnitude > 0x7F800000u || xMagnitude > 0x7F800000u)
  {
    return _y + _x;
  }
  if (yMagnitude == 0)
  {
    return isXNegative ? Negated(NcLibcTrigPiFloats[0], isYNegative) : _y;
  }
  if (xMagnitude == 0)
  {
    return Negated(NcLibcTrigPiFloats[1], isYNegative);
  }
  if (yMagnitude == 0x7F800000u)
  {
    if (xMagnitude != 0x7F800000u)
    {
      return Negated(NcLibcTrigPiFloats[1], isYNegative);
    }
    return Negated(NcLibcTrigPiFloats[isXNegative ? 3 : 2], isYNegative);
  }
  if (xMagnitude == 0x7F800000u)
  {
    return isXNegative ? Negated(NcLibcTrigPiFloats[0], isYNegative) : Negated(0.0f, isYNegative);
  }
  const double yMagnitudeValue = (double)FloatFromBits(yMagnitude);
  const double xMagnitudeValue = (double)FloatFromBits(xMagnitude);
  float result;
  double value = ArctangentFast(yMagnitudeValue / xMagnitudeValue);
  if (isXNegative)
  {
    value = (NcLibcTrigPi[0] - value) + NcLibcTrigPi[1];
  }
  if (RoundsSurely(isYNegative ? -value : value, &result))
  {
    return WithRange(result);
  }
  DoubleDouble exact = ArctangentAccurate(DdDivide((DoubleDouble){yMagnitudeValue, 0.0}, (DoubleDouble){xMagnitudeValue, 0.0}));
  if (isXNegative)
  {
    exact = DdSubtract((DoubleDouble){NcLibcTrigPi[0], NcLibcTrigPi[1]}, exact);
  }
  return WithRange(DdToFloat(isYNegative ? DdNegate(exact) : exact));
}

// ---------------------------------------------------------------------------------------------------------------------
// The arcsine and arccosine, by way of the arctangent

/// A number whose magnitude is above 1 has no arcsine or arccosine; a number that is not a number gives itself.
static float OutsideDomain(float _x)
{
  if ((FloatBits(_x) & 0x7FFFFFFFu) > 0x7F800000u)
  {
    return _x + _x;
  }
  errno = EDOM;
  return NAN;
}

/// arcsin(x) = arctan(x / sqrt(1 - x^2)): in the fast tier the root is of (1-x)(1+x), which has a relative error of
/// 2^-51, so that the arctangent's argument has 2^-51, which the arctangent turns into an absolute error of 2^-52 at
/// most: 2^-50 of the result in all.
float asinf(float _x)
{
  const uint32_t magnitudeBits = FloatBits(_x) & 0x7FFFFFFFu;
  const bool isNegative = (FloatBits(_x) >> 31) != 0;
  if (magnitudeBits > 0x3F800000u)
  {
    return OutsideDomain(_x);
  }
  if (magnitudeBits == 0x3F800000u)
  {
    return Negated(NcLibcTrigPiFloats[1], isNegative);
  }
  // Below 2^-12 the arcsine, x (1 + x^2/6), is within 2^-26.5 of x.
  if (magnitudeBits < 0x39800000u)
  {
    return TinyResult(_x);
  }
  const double magnitude = (double)FloatFromBits(magnitudeBits);
  const double value = ArctangentFast(magnitude / __nc_sqrt((1.0 - magnitude) * (1.0 + magnitude)));
  float result;
  if (RoundsSurely(isNegative ? -value : value, &result))
  {
    return result;
  }
  // 1 - x^2 is exact as a double-double, and the root and the quotient are good to 2^-102.
  const DoubleDouble root = DdSquareRoot(DdSubtract((DoubleDouble){1.0, 0.0}, TwoProduct(magnitude, magnitude)));
  const DoubleDouble exact = ArctangentAccurate(DdDivide((DoubleDouble){magnitude, 0.0}, root));
  return DdToFloat(isNegative ? DdNegate(exact) : exact);
}

/// arccos(x) = 2 arctan(sqrt((1 - x) / (1 + x))): the argument of the arctangent has a relative error of 2^-51 in the
/// fast tier and the arctangent halves its effect at most, which leaves 2^-50 in all.
float acosf(float _x)
{
  const uint32_t magnitudeBits = FloatBits(_x) & 0x7FFFFFFFu;
  const bool isNegative = (FloatBits(_x) >> 31) != 0;
  if (magnitudeBits > 0x3F800000u)
  {
    return OutsideDomain(_x);
  }
  if (magnitudeBits == 0x3F800000u)
  {
    return isNegative ? NcLibcTrigPiFloats[0] : 0.0f;
  }
  const double x = (double)_x;
  const double value = 2.0 * ArctangentFast(__nc_sqrt((1.0 - x) / (1.0 + x)));
  float result;
  if (RoundsSurely(value, &result))
  {
    return result;
  }
  // 1 - x and 1 + x are exact as double-doubles.
  const DoubleDouble ratio = DdDivide(TwoSum(1.0, -x), TwoSum(1.0, x));
  DoubleDouble exact = ArctangentAccurate(DdSquareRoot(ratio));
  exact.hi *= 2.0;
  exact.lo *= 2.0;
  return DdToFloat(exact);
}
