// MathTrigonometricDouble.c — the trigonometric functions of math.h for double (stage 3b, piece 3): sin, cos, tan, asin,
// acos, atan and atan2, and the long double forms of each, which are the double ones. Each is within 1 unit in the last
// place (ulp) of the exact value on every input; the design bound of the finite results is 0.7 ulp, and
// Build/CheckMath.py measures the maximum against MPFR on millions of inputs (ADR-024 lists the figures). The special
// values are exact, as C23 Annex F says.
//
// Every function finds its answer as a double-double (the unevaluated sum of two doubles, NcLibcMath.h) or as a double
// plus a small correction, and rounds once at the end. Where a double is added to a correction, the correction is below a
// tenth of the sum, so that its own rounding error, a few units of 2^-53 of it, is below a tenth of a unit of the result.
//
// Reduction, for sin, cos and tan. x = |x| is written as k pi/2 + r with |r| at most pi/4 (and a hair more), the result
// is the sine, cosine or tangent of r of the quadrant k mod 4, and r is carried as a double-double.
//
//   Below 2^20 the multiple k (below 2^20) is the nearest integer to x 2/pi, and r = x - k P0 - k P1 - k P2 - k P3 with
//   pi/2 in four parts, three of 33 bits and a fourth that is the rest. The products of k and the first three are exact
//   (20 + 33 bits), x - k P0 is exact (the two are within a factor of 2 of each other) and so are the sums that follow,
//   which TwoSum makes exactly; the only roundings are the product k P3 (relative 2^-53, of a number below k 2^-100) and
//   the sum of the low parts, below 2^-98 at the worst, and the part of pi/2 beyond the four parts, below 2^-135 k. So
//   the absolute error of r is below 2^-130. A product x 2/pi that is off by a rounding can pick the neighbor of the
//   nearest integer, which leaves |r| a few units of 2^-33 beyond pi/4 and does no harm.
//
//   From 2^20 up, Payne and Hanek's method: x = m 2^e with m an integer of 53 bits, and x 2/pi modulo 4 depends only on
//   the bits of 2/pi of weight 2^-(e-1) and below, because the others multiply m 2^e into a multiple of 4. A window of
//   eight 32-bit words of 2/pi (the table has 1248 bits, enough for e of 971, the greatest) that starts at or before
//   weight 2^-(e-1) is multiplied by m in integers, in 32-bit limbs: that is x 2/pi modulo 4 to the weight of the window's
//   last bit, 2^-(222) or less times m, so an error below 2^-169 of a quarter turn. The two bits above the binary
//   point are the quadrant, and five limbs below it, 160 bits, are the fraction, from which the nearest integer is taken
//   (a fraction of a half or more goes up, and the remainder is minus the complement). That fraction, times pi/2 in
//   double-double, is r, to a relative 2^-100 of |r| plus an absolute 2^-160 pi/2.
//
//   How much of r survives cancellation: the double nearest to a multiple of pi/2 is the one the literature settles. No
//   double is nearer than about 2^-61 to a multiple of pi/2: the worst, 6381956970095103 2^797 (0x1.6ac5b262ca1ffp+849), has
//   |r| of 2^-60.9 (Kahan and McDonald's search, reported in Muller, Elementary Functions, 3rd ed., section 11.2). So the
//   relative error of r is below 2^-98 in the Payne and Hanek range and below 2^-68 below 2^20, where the nearest
//   double is nearer to no multiple than 2^-61 either; the polynomials below add about 2^-60 of their own.
//
// sin and cos of r (|r| at most pi/4 + 10^-9): for r below 1/4 the Taylor series to x^15 and x^16, whose remainders are
// below 2^-70; the correction beyond r (or 1) is below 1% of the result, so its error of a few units of 2^-53 is below
// 0.04 of a unit of the result. For r from 1/4 up, with a the multiple k/32 nearest to r (k from 8 to 25) and b = r - a
// (exact, below 1/64): sin r = sin a + (sin a (cos b - 1) + cos a sin b), and cos r = cos a - (sin a sin b + cos a (1 - cos b)),
// with sin a and cos a from a table of double-doubles (2^-106) and sin b and cos b - 1 from their Taylor series to b^7
// and b^8 (remainders below 2^-66 of b and 2^-63), the low part of r added to sin b. The bracket is below 1.6% of the
// result, so the whole of the arithmetic outside the final rounding costs at most 0.15 ulp: the result is within 0.65 ulp.
// tan r is the quotient of the double-double sine and cosine, whose own errors are below 2^-58 of them, so it is within
// 0.5 ulp and 2^-56 of the exact value. Where the multiple is odd, tan x is minus the cotangent of r: the quotient the
// other way.
//
// atan: u from 0 to 1 is moved to the nearest k/8 by atan u = atan(k/8) + atan t with t = (u - k/8)/(1 + u k/8), whose
// numerator is exact and whose denominator and quotient are double-double (2^-100), so that |t| is at most 1/16 with a
// relative error of 2^-100; atan t = t - t^3/3 + ... to t^13 leaves 2^-60 of t. The sum atan(k/8) + t is TwoSum, and what
// is left (below a unit of the sum's last place) is added to its low part, so the result is within 0.5 ulp and 2^-58.
// Above 1, atan q = pi/2 - atan(1/q), in double-double. From 2^60 on, atan q is pi/2 to the double, since pi/2 - 1/q is
// then within 2^-60 of pi/2, which is 2^-5 of a unit of the last place short of a rounding.
//
// asin x = atan(x / sqrt(1 - x^2)) and acos x = 2 atan(sqrt((1 - x)/(1 + x))), each in double-double throughout: x^2,
// 1 - x, 1 + x are exact there, the root and the quotients are good to 2^-100, and the arctangent turns a relative error
// of its argument into no more of its own, so the results are within 0.5 ulp and 2^-98. atan2(y, x) is the angle of
// (x, y): the quotient of the two magnitudes in double-double (after they are scaled by one power of two to lie near 1,
// where the quotient is not tiny), the arctangent of it or pi/2 minus the arctangent of its inverse, and pi minus that
// for a negative x. Where the two differ by 2^60 or more in magnitude the quotient is a plain division, and the angle is
// the quotient itself, or pi/2 or pi plus or minus a double correction, as for atan.
//
// errno: EDOM for sin, cos and tan of an infinity and for asin and acos of a magnitude above 1; ERANGE where the result is
// zero or subnormal and not exact, which is sin, tan, asin and atan of a subnormal argument and atan2 of a tiny quotient.
#include <errno.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "NcLibc.h"
#include "NcLibcMath.h"
#include "NcLibcMathTrig.h"
#include "NcLibcMathTrigonometricDouble.h"

/// The least magnitude, as bits, that sin, tan, asin and atan do not return as it stands: 2^-27, below which the
/// correction x^3/6 or x^3/3 is under a quarter of the spacing of the doubles at x.
constexpr uint64_t NC_LIBC_TRIGD_TINY_BITS = 0x3E40000000000000ULL;

/// The magnitudes from here on are reduced by Payne and Hanek's method, and those below by subtracting.
constexpr double NC_LIBC_TRIGD_LARGE_ARGUMENT = 0x1p20;

/// The number that, added to a double below 2^51 and taken away again, leaves it rounded to an integer, ties to even.
constexpr double NC_LIBC_TRIGD_ROUND_MAGIC = 0x1.8p52;

/// The remainder below this is the series' alone, and from here on the table of sin a and cos a is used.
constexpr double NC_LIBC_TRIGD_SERIES_LIMIT = 0.25;

/// A ratio of this many powers of two or more is as good as zero or infinity to the arctangent of atan2.
constexpr int NC_LIBC_TRIGD_RATIO_EXPONENT = 60;

typedef NcLibcDd Dd;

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

/// The sum of two doubles, exactly, where the first is the larger in magnitude or either is zero.
static Dd FastSum(double _large, double _small)
{
  const double sum = _large + _small;
  return (Dd){sum, _small - (sum - _large)};
}

static Dd Negated(Dd _value)
{
  return (Dd){-_value.high, -_value.low};
}

static double SignedDouble(double _value, bool _isNegative)
{
  return _isNegative ? -_value : _value;
}

/// What a function that returns its argument for a tiny one returns: the argument, out of range if it is subnormal.
static double TinyResult(double _x)
{
  if ((DoubleBits(_x) & 0x7FFFFFFFFFFFFFFFULL) != 0 && (DoubleBits(_x) & 0x7FF0000000000000ULL) == 0)
  {
    errno = ERANGE;
  }
  return _x;
}

/// What sin, cos and tan give for a number that is not finite.
static double NonFinite(double _x)
{
  if ((DoubleBits(_x) & 0x7FFFFFFFFFFFFFFFULL) == 0x7FF0000000000000ULL)
  {
    errno = EDOM;
    return NAN;
  }
  return _x + _x;
}

// ---------------------------------------------------------------------------------------------------------------------
// The reduction of an argument to pi/2

/// Bits `_bit` to `_bit + 31` of a number in 32-bit limbs, least significant first.
static uint32_t Chunk(const uint32_t* _limbs, unsigned _bit)
{
  const unsigned limb = _bit >> 5;
  const unsigned shift = _bit & 31u;
  const uint64_t pair = ((uint64_t)_limbs[limb + 1] << 32) | _limbs[limb];
  return (uint32_t)(pair >> shift);
}

/// x = _magnitude (finite, at least 2^20) as a multiple of pi/2 and a remainder: the number returned is the multiple
/// modulo 4, and `_out` is x minus the multiple, between -pi/4 and pi/4.
static unsigned ReduceLarge(double _magnitude, Dd* _out)
{
  const uint64_t bits = DoubleBits(_magnitude);
  const uint64_t significand = (bits & 0x000FFFFFFFFFFFFFULL) | 0x0010000000000000ULL;
  // x = significand * 2^exponent, with the exponent from -32 to 971.
  const int exponent = (int)((bits >> 52) & 0x7FF) - 1075;
  // The first word of the window: the word whose first bit has weight at least 2^-(exponent-1), or the word 0.
  const unsigned first = exponent + 30 < 0 ? 0u : (unsigned)(exponent + 30) / 32u;
  const uint32_t multiplier[2] = {(uint32_t)significand, (uint32_t)(significand >> 32)};
  // The product of the multiplier and the eight words, in twelve limbs, least significant first.
  uint32_t product[12] = {0};
  for (unsigned index = 0; index < 8; ++index)
  {
    const uint64_t word = NcLibcTrigDoubleTwoOverPiWords[first + 7u - index];
    uint64_t carry = 0;
    for (unsigned part = 0; part < 2; ++part)
    {
      const uint64_t sum = (uint64_t)multiplier[part] * word + product[index + part] + carry;
      product[index + part] = (uint32_t)sum;
      carry = sum >> 32;
    }
    product[index + 2] = (uint32_t)carry;
  }
  // The product is x 2/pi (mod 4) times 2^point, where point is the weight of the window's last bit, 32 (first + 7), less
  // the exponent. It is between 222 and 256.
  const unsigned point = (unsigned)(32 * (int)(first + 7u) - exponent);
  unsigned quadrant = Chunk(product, point) & 3u;
  uint32_t fraction[5];
  for (unsigned index = 0; index < 5; ++index)
  {
    fraction[index] = Chunk(product, point - 32u * (index + 1u));
  }
  const bool isRoundedUp = (fraction[0] >> 31) != 0;
  if (isRoundedUp)
  {
    // A fraction of a half or more: the nearest integer is the next one, and the remainder is minus the complement.
    quadrant = (quadrant + 1u) & 3u;
    uint64_t borrow = 0;
    for (unsigned index = 5; index-- > 0;)
    {
      const uint64_t difference = (uint64_t)0 - fraction[index] - borrow;
      fraction[index] = (uint32_t)difference;
      borrow = difference >> 63;
    }
  }
  // The magnitude of the remainder in turns of pi/2: five exact doubles, added from the most significant.
  Dd turns = {(double)fraction[0] * 0x1p-32, 0.0};
  turns = NcLibcDdAdd(turns, (Dd){(double)fraction[1] * 0x1p-64, 0.0});
  turns = NcLibcDdAdd(turns, (Dd){(double)fraction[2] * 0x1p-96, 0.0});
  turns = NcLibcDdAdd(turns, (Dd){(double)fraction[3] * 0x1p-128, 0.0});
  turns = NcLibcDdAdd(turns, (Dd){(double)fraction[4] * 0x1p-160, 0.0});
  const Dd remainder = NcLibcDdMultiply(turns, (Dd){NcLibcTrigHalfPi[0], NcLibcTrigHalfPi[1]});
  *_out = isRoundedUp ? Negated(remainder) : remainder;
  return quadrant;
}

/// As ReduceLarge, for a magnitude below 2^20, by subtracting the multiple of pi/2 in its four parts.
static unsigned ReduceSmall(double _magnitude, Dd* _out)
{
  if (_magnitude < 0.78)
  {
    *_out = (Dd){_magnitude, 0.0};
    return 0;
  }
  const double multiple = (_magnitude * NcLibcTrigTwoOverPi + NC_LIBC_TRIGD_ROUND_MAGIC) - NC_LIBC_TRIGD_ROUND_MAGIC;
  const double first = _magnitude - multiple * NcLibcTrigDoubleHalfPiParts[0];
  const Dd second = NcLibcDdSum(first, -(multiple * NcLibcTrigDoubleHalfPiParts[1]));
  const Dd third = NcLibcDdSum(second.high, -(multiple * NcLibcTrigDoubleHalfPiParts[2]));
  const double low = (second.low + third.low) - multiple * NcLibcTrigDoubleHalfPiParts[3];
  *_out = NcLibcDdSum(third.high, low);
  return (unsigned)(int)multiple & 3u;
}

static unsigned Reduce(double _magnitude, Dd* _out)
{
  return _magnitude < NC_LIBC_TRIGD_LARGE_ARGUMENT ? ReduceSmall(_magnitude, _out) : ReduceLarge(_magnitude, _out);
}

// ---------------------------------------------------------------------------------------------------------------------
// Sine, cosine and tangent of the remainder

/// The index in the table of sin a and cos a of the multiple of 1/32 nearest to a number from 1/4 up.
static unsigned TableRow(double _high)
{
  int step = (int)(_high * 32.0 + 0.5);
  if (step > NC_LIBC_TRIG_DOUBLE_TABLE_LAST)
  {
    step = NC_LIBC_TRIG_DOUBLE_TABLE_LAST;
  }
  return 4u * (unsigned)(step - NC_LIBC_TRIG_DOUBLE_TABLE_FIRST);
}

/// sin(b) and cos(b) - 1 for the offset b from the table's multiple of 1/32 (below 1/64 in magnitude), whose low part is
/// `_low`: the series to b^7 and b^8, whose remainders are below 2^-66 of b and 2^-63.
static void OffsetSeries(double _b, double _low, double* _sine, double* _cosineMinusOne)
{
  const double square = _b * _b;
  *_sine = (_b + (_b * square) *
                   (NcLibcTrigSineCoefficients[0] + square * (NcLibcTrigSineCoefficients[1] + square * NcLibcTrigSineCoefficients[2]))) +
           _low;
  *_cosineMinusOne =
    square *
    (NcLibcTrigCosineCoefficients[0] +
     square * (NcLibcTrigCosineCoefficients[1] + square * (NcLibcTrigCosineCoefficients[2] + square * NcLibcTrigCosineCoefficients[3])));
}

/// sin(high + low) for high from 0 to pi/4 and a little more, and a low of at most half a unit in the last place of high.
static Dd SineKernel(double _high, double _low)
{
  if (_high < NC_LIBC_TRIGD_SERIES_LIMIT)
  {
    const double square = _high * _high;
    double polynomial = NcLibcTrigSineCoefficients[NC_LIBC_TRIG_SINE_TERMS - 1];
    for (int index = NC_LIBC_TRIG_SINE_TERMS - 2; index >= 0; --index)
    {
      polynomial = NcLibcTrigSineCoefficients[index] + square * polynomial;
    }
    return FastSum(_high, (_high * square) * polynomial + _low);
  }
  const unsigned row = TableRow(_high);
  // The columns are sin high, sin low, cos high and cos low.
  const double* entry = &NcLibcTrigDoubleSineCosineTable[row];
  double sine;
  double cosineMinusOne;
  OffsetSeries(_high - (double)(NC_LIBC_TRIG_DOUBLE_TABLE_FIRST + (int)(row / 4u)) * 0.03125, _low, &sine, &cosineMinusOne);
  return FastSum(entry[0], (entry[1] + entry[0] * cosineMinusOne) + entry[2] * sine);
}

/// cos(high + low), likewise.
static Dd CosineKernel(double _high, double _low)
{
  if (_high < NC_LIBC_TRIGD_SERIES_LIMIT)
  {
    const double square = _high * _high;
    double polynomial = NcLibcTrigCosineCoefficients[NC_LIBC_TRIG_COSINE_TERMS - 1];
    for (int index = NC_LIBC_TRIG_COSINE_TERMS - 2; index >= 0; --index)
    {
      polynomial = NcLibcTrigCosineCoefficients[index] + square * polynomial;
    }
    return FastSum(1.0, square * polynomial - _low * _high);
  }
  const unsigned row = TableRow(_high);
  const double* entry = &NcLibcTrigDoubleSineCosineTable[row];
  double sine;
  double cosineMinusOne;
  OffsetSeries(_high - (double)(NC_LIBC_TRIG_DOUBLE_TABLE_FIRST + (int)(row / 4u)) * 0.03125, _low, &sine, &cosineMinusOne);
  return FastSum(entry[2], (entry[3] + entry[2] * cosineMinusOne) - entry[0] * sine);
}

/// The sine and the cosine of a remainder, which may be negative.
static Dd SineOf(Dd _r)
{
  return _r.high < 0.0 ? Negated(SineKernel(-_r.high, -_r.low)) : SineKernel(_r.high, _r.low);
}

static Dd CosineOf(Dd _r)
{
  return _r.high < 0.0 ? CosineKernel(-_r.high, -_r.low) : CosineKernel(_r.high, _r.low);
}

double sin(double _x)
{
  const uint64_t magnitudeBits = DoubleBits(_x) & 0x7FFFFFFFFFFFFFFFULL;
  if (magnitudeBits >= 0x7FF0000000000000ULL)
  {
    return NonFinite(_x);
  }
  if (magnitudeBits < NC_LIBC_TRIGD_TINY_BITS)
  {
    return TinyResult(_x);
  }
  Dd r;
  const unsigned quadrant = Reduce(DoubleFromBits(magnitudeBits), &r);
  const bool isNegative = ((DoubleBits(_x) >> 63) != 0) != ((quadrant & 2u) != 0);
  const Dd value = (quadrant & 1u) != 0 ? CosineOf(r) : SineOf(r);
  return SignedDouble(value.high, isNegative);
}

double cos(double _x)
{
  const uint64_t magnitudeBits = DoubleBits(_x) & 0x7FFFFFFFFFFFFFFFULL;
  if (magnitudeBits >= 0x7FF0000000000000ULL)
  {
    return NonFinite(_x);
  }
  // Below 2^-27 the cosine, 1 - x^2/2, is within 2^-55 of 1, closer than half the spacing of the numbers below it.
  if (magnitudeBits < NC_LIBC_TRIGD_TINY_BITS)
  {
    return 1.0;
  }
  Dd r;
  const unsigned quadrant = Reduce(DoubleFromBits(magnitudeBits), &r);
  const bool isNegative = ((quadrant + 1u) & 2u) != 0;
  const Dd value = (quadrant & 1u) != 0 ? SineOf(r) : CosineOf(r);
  return SignedDouble(value.high, isNegative);
}

double tan(double _x)
{
  const uint64_t magnitudeBits = DoubleBits(_x) & 0x7FFFFFFFFFFFFFFFULL;
  if (magnitudeBits >= 0x7FF0000000000000ULL)
  {
    return NonFinite(_x);
  }
  if (magnitudeBits < NC_LIBC_TRIGD_TINY_BITS)
  {
    return TinyResult(_x);
  }
  Dd r;
  const unsigned quadrant = Reduce(DoubleFromBits(magnitudeBits), &r);
  // The tangent of an odd multiple of pi/2 plus r is minus the cotangent of r.
  const bool isOdd = (quadrant & 1u) != 0;
  const bool isNegative = ((DoubleBits(_x) >> 63) != 0) != isOdd;
  const Dd sine = SineOf(r);
  const Dd cosine = CosineOf(r);
  const Dd value = isOdd ? NcLibcDdDivide(cosine, sine) : NcLibcDdDivide(sine, cosine);
  return SignedDouble(value.high, isNegative);
}

// ---------------------------------------------------------------------------------------------------------------------
// The arctangent

/// atan(u) for u = high + low from 0 to 1 (a hair more is fine), to a relative error of 2^-58.
static Dd ArctangentUnit(double _high, double _low)
{
  const int step = (int)(_high * 8.0 + 0.5);
  const double center = (double)step * 0.125;
  // t = (u - center) / (1 + u center), in double-double: the numerator is exact, the denominator is 1 + the exact product.
  const Dd numerator = NcLibcDdSum(_high - center, _low);
  const Dd product = NcLibcDdProduct(center, _high);
  const Dd denominator = NcLibcDdAdd(NcLibcDdSum(1.0, product.high), (Dd){product.low + center * _low, 0.0});
  const Dd t = NcLibcDdDivide(numerator, denominator);
  const double square = t.high * t.high;
  double polynomial = NcLibcTrigArctangentCoefficients[NC_LIBC_TRIG_ARCTANGENT_TERMS - 1];
  for (int index = NC_LIBC_TRIG_ARCTANGENT_TERMS - 2; index >= 0; --index)
  {
    polynomial = NcLibcTrigArctangentCoefficients[index] + square * polynomial;
  }
  const double correction = (t.high * square) * polynomial;
  const Dd sum = NcLibcDdSum(NcLibcTrigArctangentTable[2 * step], t.high);
  return FastSum(sum.high, sum.low + ((NcLibcTrigArctangentTable[2 * step + 1] + t.low) + correction));
}

/// atan(q) for q = high + low from 0 up to 2^60, in double-double.
static Dd ArctangentAny(Dd _q)
{
  if (_q.high <= 1.0)
  {
    return ArctangentUnit(_q.high, _q.low);
  }
  const Dd inverse = NcLibcDdDivide((Dd){1.0, 0.0}, _q);
  const Dd halfPi = {NcLibcTrigHalfPi[0], NcLibcTrigHalfPi[1]};
  return NcLibcDdSubtract(halfPi, ArctangentUnit(inverse.high, inverse.low));
}

double atan(double _x)
{
  const uint64_t magnitudeBits = DoubleBits(_x) & 0x7FFFFFFFFFFFFFFFULL;
  const bool isNegative = (DoubleBits(_x) >> 63) != 0;
  if (magnitudeBits >= 0x7FF0000000000000ULL)
  {
    return magnitudeBits == 0x7FF0000000000000ULL ? SignedDouble(NcLibcTrigDoublePi[1], isNegative) : _x + _x;
  }
  // Below 2^-27 the arctangent, x (1 - x^2/3), is within a quarter of the spacing of x.
  if (magnitudeBits < NC_LIBC_TRIGD_TINY_BITS)
  {
    return TinyResult(_x);
  }
  const double magnitude = DoubleFromBits(magnitudeBits);
  if (magnitude >= 0x1p60)
  {
    return SignedDouble(NcLibcTrigDoublePi[1], isNegative);
  }
  return SignedDouble(ArctangentAny((Dd){magnitude, 0.0}).high, isNegative);
}

/// The exponent of a finite positive double, as floor(log2): a subnormal number's too.
static int Exponent(double _magnitude)
{
  const uint64_t bits = DoubleBits(_magnitude);
  const int field = (int)(bits >> 52);
  if (field != 0)
  {
    return field - 1023;
  }
  int exponent = -1023;
  for (uint64_t rest = bits; rest != 0; rest >>= 1)
  {
    ++exponent;
  }
  return exponent - 52;
}

/// A finite double times 2^_exponent, which the caller knows to be exact and in range, in two steps so that neither factor
/// leaves the range of a double.
static double Scaled(double _value, int _exponent)
{
  const int half = _exponent / 2;
  return (_value * NcLibcPowerOfTwo(half)) * NcLibcPowerOfTwo(_exponent - half);
}

/// The angle of the point (_x, _y), from -pi to pi.
double atan2(double _y, double _x)
{
  const uint64_t yBits = DoubleBits(_y);
  const uint64_t xBits = DoubleBits(_x);
  const uint64_t yMagnitude = yBits & 0x7FFFFFFFFFFFFFFFULL;
  const uint64_t xMagnitude = xBits & 0x7FFFFFFFFFFFFFFFULL;
  const bool isYNegative = (yBits >> 63) != 0;
  const bool isXNegative = (xBits >> 63) != 0;
  if (yMagnitude > 0x7FF0000000000000ULL || xMagnitude > 0x7FF0000000000000ULL)
  {
    return _y + _x;
  }
  if (yMagnitude == 0)
  {
    return isXNegative ? SignedDouble(NcLibcTrigDoublePi[0], isYNegative) : _y;
  }
  if (xMagnitude == 0)
  {
    return SignedDouble(NcLibcTrigDoublePi[1], isYNegative);
  }
  if (yMagnitude == 0x7FF0000000000000ULL)
  {
    if (xMagnitude != 0x7FF0000000000000ULL)
    {
      return SignedDouble(NcLibcTrigDoublePi[1], isYNegative);
    }
    return SignedDouble(NcLibcTrigDoublePi[isXNegative ? 3 : 2], isYNegative);
  }
  if (xMagnitude == 0x7FF0000000000000ULL)
  {
    return isXNegative ? SignedDouble(NcLibcTrigDoublePi[0], isYNegative) : SignedDouble(0.0, isYNegative);
  }
  const double yValue = DoubleFromBits(yMagnitude);
  const double xValue = DoubleFromBits(xMagnitude);
  const int difference = Exponent(yValue) - Exponent(xValue);
  if (difference >= NC_LIBC_TRIGD_RATIO_EXPONENT)
  {
    // pi/2 less or plus x/y, which is below 2^-59: the sum of the double pi/2 and a double correction.
    const double ratio = xValue / yValue;
    const double correction = isXNegative ? NcLibcTrigHalfPi[1] + ratio : NcLibcTrigHalfPi[1] - ratio;
    return SignedDouble(NcLibcTrigHalfPi[0] + correction, isYNegative);
  }
  if (difference <= -NC_LIBC_TRIGD_RATIO_EXPONENT)
  {
    const double ratio = yValue / xValue;
    if (!isXNegative)
    {
      // The angle is the quotient, which is not exact: it is out of range where it is zero or subnormal.
      if ((DoubleBits(ratio) & 0x7FF0000000000000ULL) == 0)
      {
        errno = ERANGE;
      }
      return SignedDouble(ratio, isYNegative);
    }
    return SignedDouble(NcLibcTrigPi[0] + (NcLibcTrigPi[1] - ratio), isYNegative);
  }
  // The two magnitudes within 2^60 of each other, scaled to near 1: the larger from 1 to 2.
  const int scale = (difference > 0 ? Exponent(yValue) : Exponent(xValue));
  const double a = Scaled(yValue, -scale);
  const double b = Scaled(xValue, -scale);
  Dd angle;
  if (a <= b)
  {
    const Dd quotient = NcLibcDdDivideDouble((Dd){a, 0.0}, b);
    angle = ArctangentUnit(quotient.high, quotient.low);
  }
  else
  {
    const Dd quotient = NcLibcDdDivideDouble((Dd){b, 0.0}, a);
    const Dd halfPi = {NcLibcTrigHalfPi[0], NcLibcTrigHalfPi[1]};
    angle = NcLibcDdSubtract(halfPi, ArctangentUnit(quotient.high, quotient.low));
  }
  if (isXNegative)
  {
    angle = NcLibcDdSubtract((Dd){NcLibcTrigPi[0], NcLibcTrigPi[1]}, angle);
  }
  return SignedDouble(angle.high, isYNegative);
}

// ---------------------------------------------------------------------------------------------------------------------
// The arcsine and arccosine

/// A number whose magnitude is above 1 has no arcsine or arccosine; a number that is not a number gives itself.
static double OutsideDomain(double _x)
{
  if ((DoubleBits(_x) & 0x7FFFFFFFFFFFFFFFULL) > 0x7FF0000000000000ULL)
  {
    return _x + _x;
  }
  errno = EDOM;
  return NAN;
}

double asin(double _x)
{
  const uint64_t magnitudeBits = DoubleBits(_x) & 0x7FFFFFFFFFFFFFFFULL;
  const bool isNegative = (DoubleBits(_x) >> 63) != 0;
  if (magnitudeBits > 0x3FF0000000000000ULL)
  {
    return OutsideDomain(_x);
  }
  if (magnitudeBits == 0x3FF0000000000000ULL)
  {
    return SignedDouble(NcLibcTrigDoublePi[1], isNegative);
  }
  // Below 2^-27 the arcsine, x (1 + x^2/6), is within a quarter of the spacing of x.
  if (magnitudeBits < NC_LIBC_TRIGD_TINY_BITS)
  {
    return TinyResult(_x);
  }
  const double magnitude = DoubleFromBits(magnitudeBits);
  // 1 - x^2 is exact as a double-double, and the root and the quotient are good to 2^-100.
  const Dd root = NcLibcDdSqrt(NcLibcDdSubtract((Dd){1.0, 0.0}, NcLibcDdProduct(magnitude, magnitude)));
  const Dd angle = ArctangentAny(NcLibcDdDivide((Dd){magnitude, 0.0}, root));
  return SignedDouble(angle.high, isNegative);
}

double acos(double _x)
{
  const uint64_t magnitudeBits = DoubleBits(_x) & 0x7FFFFFFFFFFFFFFFULL;
  const bool isNegative = (DoubleBits(_x) >> 63) != 0;
  if (magnitudeBits > 0x3FF0000000000000ULL)
  {
    return OutsideDomain(_x);
  }
  if (magnitudeBits == 0x3FF0000000000000ULL)
  {
    return isNegative ? NcLibcTrigDoublePi[0] : 0.0;
  }
  // 1 - x and 1 + x are exact as double-doubles.
  const Dd ratio = NcLibcDdDivide(NcLibcDdSum(1.0, -_x), NcLibcDdSum(1.0, _x));
  const Dd angle = ArctangentAny(NcLibcDdSqrt(ratio));
  return 2.0 * angle.high;
}

// ---------------------------------------------------------------------------------------------------------------------
// The long double forms, which are the double ones

long double sinl(long double _x)
{
  return sin(_x);
}

long double cosl(long double _x)
{
  return cos(_x);
}

long double tanl(long double _x)
{
  return tan(_x);
}

long double asinl(long double _x)
{
  return asin(_x);
}

long double acosl(long double _x)
{
  return acos(_x);
}

long double atanl(long double _x)
{
  return atan(_x);
}

long double atan2l(long double _y, long double _x)
{
  return atan2(_y, _x);
}
