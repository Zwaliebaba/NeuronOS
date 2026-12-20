// Math.c — the routines of math.h whose result is exact or one correctly rounded operation (stage 2b). Most work on
// the bits of a double. The remainders are done on the significands as integers and never by subtracting floating
// numbers over and over, and scaling by a power of two rounds once. The float forms widen to double, which is exact,
// and narrow what comes back, which is exact as well wherever the result is a value of a float; where it is not
// (scalbnf) the rounding is that of one float operation. The long double forms are the double ones: they are the same
// format.
//
// errno is set where C says an error occurs, and, where C says only that one may, as glibc 2.39 does, so that the
// reference compiler agrees (Build/RunReferenceTests.py). math_errhandling is MATH_ERRNO, and the rounding mode is
// always to nearest. A result that is exact is never a range error. The table, and what C leaves open:
//
//   sqrt, sqrtf, sqrtl      EDOM for an argument below zero (C17 7.12.7.5); not -0 and not a number.
//   fmod, remainder, and    EDOM for a divisor of zero or an infinite dividend, neither being a number that is not one
//   their f and l forms     (7.12.10.1, 7.12.10.2: C says a domain error "may" occur; glibc sets it).
//   remquo, remquof, l      Nothing: C leaves it implementation-defined and glibc sets nothing, though it returns the
//                           same not-a-number.
//   scalbn, scalbln, ldexp  ERANGE for a result that is infinite or zero from a finite number that is not zero
//   and the f and l forms   (7.12.6.13: "may"; glibc's rule). A subnormal result that is not exact is no error.
//   ilogb, ilogbf, ilogbl   EDOM for 0, an infinity and not a number (7.12.6.5: "may"; glibc's rule).
//   logb, logbf, logbl      Nothing for 0 (7.12.6.11: "may" be a pole error; glibc sets nothing).
//   nextafter, nexttoward   ERANGE for an infinite result from a finite number, and for a result that is zero or
//   and the f and l forms   subnormal from a number that is not zero (7.12.11.3: "may"; glibc's rule).
//   fdim, fdimf, fdiml      ERANGE for an infinite result from finite numbers (7.12.12.1: a range error "may" occur).
//   lrint, lround, llrint,  Nothing when the value does not fit, though C says a domain or range error "may" occur
//   llround and the forms   (7.12.9): glibc sets nothing.
//
// Nothing else sets it: the exact routines of the rest cannot go out of range or outside their domain.
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "NcLibc.h"

constexpr uint64_t NC_LIBC_MATH_SIGN_BIT = 0x8000000000000000ULL;
constexpr uint64_t NC_LIBC_MATH_FRACTION_MASK = 0x000FFFFFFFFFFFFFULL;
constexpr uint64_t NC_LIBC_MATH_HIDDEN_BIT = 0x0010000000000000ULL;
constexpr uint64_t NC_LIBC_MATH_INFINITY_BITS = 0x7FF0000000000000ULL;
constexpr uint64_t NC_LIBC_MATH_NAN_BITS = 0x7FF8000000000000ULL;
constexpr uint32_t NC_LIBC_MATH_FLOAT_SIGN_BIT = 0x80000000u;
constexpr uint32_t NC_LIBC_MATH_FLOAT_EXPONENT_MASK = 0x7F800000u;

/// An exponent given to scalbn counts up to this and no further: any more is zero or infinity whatever the value.
constexpr long NC_LIBC_MATH_SCALE_MAX = 5000;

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

static float FloatFromBits(uint32_t _bits)
{
  float value;
  memcpy(&value, &_bits, sizeof value);
  return value;
}

static double MakeNan(void)
{
  return DoubleFromBits(NC_LIBC_MATH_NAN_BITS);
}

// ---------------------------------------------------------------------------------------------------------------------
// Classification

int NcLibcClassifyDouble(double _value)
{
  const uint64_t bits = DoubleBits(_value) & ~NC_LIBC_MATH_SIGN_BIT;
  if (bits >= NC_LIBC_MATH_INFINITY_BITS)
  {
    return bits == NC_LIBC_MATH_INFINITY_BITS ? FP_INFINITE : FP_NAN;
  }
  if (bits < NC_LIBC_MATH_HIDDEN_BIT)
  {
    return bits == 0 ? FP_ZERO : FP_SUBNORMAL;
  }
  return FP_NORMAL;
}

int NcLibcClassifyFloat(float _value)
{
  const uint32_t bits = FloatBits(_value) & ~NC_LIBC_MATH_FLOAT_SIGN_BIT;
  if (bits >= NC_LIBC_MATH_FLOAT_EXPONENT_MASK)
  {
    return bits == NC_LIBC_MATH_FLOAT_EXPONENT_MASK ? FP_INFINITE : FP_NAN;
  }
  if (bits < 0x00800000u)
  {
    return bits == 0 ? FP_ZERO : FP_SUBNORMAL;
  }
  return FP_NORMAL;
}

int NcLibcSignBitDouble(double _value)
{
  return (DoubleBits(_value) & NC_LIBC_MATH_SIGN_BIT) != 0 ? 1 : 0;
}

int NcLibcSignBitFloat(float _value)
{
  return (FloatBits(_value) & NC_LIBC_MATH_FLOAT_SIGN_BIT) != 0 ? 1 : 0;
}

int NcLibcIsUnordered(double _left, double _right)
{
  return _left != _left || _right != _right ? 1 : 0;
}

int NcLibcIsLessGreater(double _left, double _right)
{
  return _left < _right || _left > _right ? 1 : 0;
}

// ---------------------------------------------------------------------------------------------------------------------
// Sign

double fabs(double _value)
{
  return DoubleFromBits(DoubleBits(_value) & ~NC_LIBC_MATH_SIGN_BIT);
}

float fabsf(float _value)
{
  return FloatFromBits(FloatBits(_value) & ~NC_LIBC_MATH_FLOAT_SIGN_BIT);
}

long double fabsl(long double _value)
{
  return fabs(_value);
}

double copysign(double _magnitude, double _sign)
{
  return DoubleFromBits((DoubleBits(_magnitude) & ~NC_LIBC_MATH_SIGN_BIT) | (DoubleBits(_sign) & NC_LIBC_MATH_SIGN_BIT));
}

float copysignf(float _magnitude, float _sign)
{
  return FloatFromBits((FloatBits(_magnitude) & ~NC_LIBC_MATH_FLOAT_SIGN_BIT) | (FloatBits(_sign) & NC_LIBC_MATH_FLOAT_SIGN_BIT));
}

long double copysignl(long double _magnitude, long double _sign)
{
  return copysign(_magnitude, _sign);
}

/// The square root, correctly rounded: a number below zero has none, and is a domain error.
double sqrt(double _value)
{
  if (_value < 0.0)
  {
    errno = EDOM;
  }
  return __nc_sqrt(_value);
}

float sqrtf(float _value)
{
  if (_value < 0.0f)
  {
    errno = EDOM;
  }
  return __nc_sqrtf(_value);
}

long double sqrtl(long double _value)
{
  return sqrt(_value);
}

// ---------------------------------------------------------------------------------------------------------------------
// To an integer

double trunc(double _value)
{
  const uint64_t bits = DoubleBits(_value);
  const int exponent = (int)((bits >> 52) & 0x7FF) - 1023;
  if (exponent < 0)
  {
    // Less than one: zero, with the sign.
    return DoubleFromBits(bits & NC_LIBC_MATH_SIGN_BIT);
  }
  if (exponent >= 52)
  {
    // Already whole, or infinite, or not a number.
    return _value;
  }
  return DoubleFromBits(bits & ~(NC_LIBC_MATH_FRACTION_MASK >> exponent));
}

double floor(double _value)
{
  const double whole = trunc(_value);
  return _value < whole ? whole - 1.0 : whole;
}

double ceil(double _value)
{
  const double whole = trunc(_value);
  return _value > whole ? whole + 1.0 : whole;
}

double round(double _value)
{
  double whole = trunc(_value);
  // value - whole is exact, so half a unit is judged exactly, which adding a half and truncating does not do.
  if (fabs(_value - whole) >= 0.5)
  {
    whole += copysign(1.0, _value);
  }
  return whole;
}

double roundeven(double _value)
{
  double whole = trunc(_value);
  const double distance = fabs(_value - whole);
  // At half a unit the value is below 2^52, so whole converts.
  if (distance > 0.5 || (distance == 0.5 && ((long long)fabs(whole) & 1) != 0))
  {
    whole += copysign(1.0, _value);
  }
  return whole;
}

// The rounding mode is always to nearest, so these three are the same.
double rint(double _value)
{
  return roundeven(_value);
}

double nearbyint(double _value)
{
  return roundeven(_value);
}

float floorf(float _value)
{
  return (float)floor(_value);
}

float ceilf(float _value)
{
  return (float)ceil(_value);
}

float truncf(float _value)
{
  return (float)trunc(_value);
}

float roundf(float _value)
{
  return (float)round(_value);
}

float roundevenf(float _value)
{
  return (float)roundeven(_value);
}

float rintf(float _value)
{
  return (float)roundeven(_value);
}

float nearbyintf(float _value)
{
  return (float)roundeven(_value);
}

long double floorl(long double _value)
{
  return floor(_value);
}

long double ceill(long double _value)
{
  return ceil(_value);
}

long double truncl(long double _value)
{
  return trunc(_value);
}

long double roundl(long double _value)
{
  return round(_value);
}

long double roundevenl(long double _value)
{
  return roundeven(_value);
}

long double rintl(long double _value)
{
  return roundeven(_value);
}

long double nearbyintl(long double _value)
{
  return roundeven(_value);
}

/// The conversion of a whole number to an integer, which saturates and takes not a number to 0.
static long long SaturateToLongLong(double _value)
{
  if (_value != _value)
  {
    return 0;
  }
  if (_value >= 9223372036854775808.0)
  {
    return LLONG_MAX;
  }
  if (_value < -9223372036854775808.0)
  {
    return LLONG_MIN;
  }
  return (long long)_value;
}

long long llrint(double _value)
{
  return SaturateToLongLong(roundeven(_value));
}

long long llround(double _value)
{
  return SaturateToLongLong(round(_value));
}

long lrint(double _value)
{
  return (long)llrint(_value);
}

long lround(double _value)
{
  return (long)llround(_value);
}

long lrintf(float _value)
{
  return lrint(_value);
}

long lroundf(float _value)
{
  return lround(_value);
}

long long llrintf(float _value)
{
  return llrint(_value);
}

long long llroundf(float _value)
{
  return llround(_value);
}

long lrintl(long double _value)
{
  return lrint(_value);
}

long lroundl(long double _value)
{
  return lround(_value);
}

long long llrintl(long double _value)
{
  return llrint(_value);
}

long long llroundl(long double _value)
{
  return llround(_value);
}

// ---------------------------------------------------------------------------------------------------------------------
// Taking a double apart, and putting one together

/// A finite, nonzero value as mantissa x 2^exponent, the mantissa with its bit 52 set, so a subnormal's exponent is
/// below -1074.
static void Decompose(double _value, uint64_t* _mantissa, int* _exponent)
{
  const uint64_t bits = DoubleBits(_value);
  const uint64_t field = (bits >> 52) & 0x7FF;
  uint64_t mantissa = bits & NC_LIBC_MATH_FRACTION_MASK;
  int exponent;
  if (field == 0)
  {
    exponent = -1074;
  }
  else
  {
    mantissa |= NC_LIBC_MATH_HIDDEN_BIT;
    exponent = (int)field - 1075;
  }
  while ((mantissa & NC_LIBC_MATH_HIDDEN_BIT) == 0)
  {
    mantissa <<= 1;
    --exponent;
  }
  *_mantissa = mantissa;
  *_exponent = exponent;
}

/// The positive double that is exactly mantissa x 2^exponent. It is the caller's to know that there is one: the bits
/// shifted out are zeros.
static double AssembleExact(uint64_t _mantissa, int _exponent)
{
  while (_mantissa >= (NC_LIBC_MATH_HIDDEN_BIT << 1))
  {
    _mantissa >>= 1;
    ++_exponent;
  }
  while (_exponent < -1074)
  {
    _mantissa >>= 1;
    ++_exponent;
  }
  while (_mantissa < NC_LIBC_MATH_HIDDEN_BIT && _exponent > -1074)
  {
    _mantissa <<= 1;
    --_exponent;
  }
  // The leading one of a normal number adds one to the exponent field, and a subnormal has the field 0.
  return DoubleFromBits(((uint64_t)(_exponent + 1074) << 52) + _mantissa);
}

/// (value x 2^shift) mod modulus, where value is below modulus and modulus is nonzero, a few bits at a time.
static uint64_t ReduceModulo(uint64_t _value, int _shift, uint64_t _modulus)
{
  int modulusBits = 0;
  for (uint64_t rest = _modulus; rest != 0; rest >>= 1)
  {
    ++modulusBits;
  }
  // The most bits the value can take on without leaving 64.
  const int chunk = 64 - modulusBits;
  _value %= _modulus;
  while (_shift > 0)
  {
    const int step = _shift < chunk ? _shift : chunk;
    _value = (_value << step) % _modulus;
    _shift -= step;
  }
  return _value;
}

// ---------------------------------------------------------------------------------------------------------------------
// Remainders

/// Sets errno to EDOM where the remainder of the left by the right is a number that is not a number although neither is
/// one: a divisor of zero, or a dividend that is infinite.
static void RemainderDomain(double _left, double _right)
{
  const uint64_t leftMagnitude = DoubleBits(_left) & ~NC_LIBC_MATH_SIGN_BIT;
  const uint64_t rightMagnitude = DoubleBits(_right) & ~NC_LIBC_MATH_SIGN_BIT;
  if (leftMagnitude <= NC_LIBC_MATH_INFINITY_BITS && rightMagnitude <= NC_LIBC_MATH_INFINITY_BITS &&
      (rightMagnitude == 0 || leftMagnitude == NC_LIBC_MATH_INFINITY_BITS))
  {
    errno = EDOM;
  }
}

double fmod(double _left, double _right)
{
  RemainderDomain(_left, _right);
  const uint64_t leftMagnitude = DoubleBits(_left) & ~NC_LIBC_MATH_SIGN_BIT;
  const uint64_t rightMagnitude = DoubleBits(_right) & ~NC_LIBC_MATH_SIGN_BIT;
  if (rightMagnitude == 0 || leftMagnitude >= NC_LIBC_MATH_INFINITY_BITS || rightMagnitude > NC_LIBC_MATH_INFINITY_BITS)
  {
    return MakeNan();
  }
  if (leftMagnitude == 0 || rightMagnitude == NC_LIBC_MATH_INFINITY_BITS)
  {
    return _left;
  }
  uint64_t leftMantissa;
  uint64_t rightMantissa;
  int leftExponent;
  int rightExponent;
  Decompose(DoubleFromBits(leftMagnitude), &leftMantissa, &leftExponent);
  Decompose(DoubleFromBits(rightMagnitude), &rightMantissa, &rightExponent);
  if (leftExponent < rightExponent || (leftExponent == rightExponent && leftMantissa < rightMantissa))
  {
    return _left;
  }
  const uint64_t signBit = DoubleBits(_left) & NC_LIBC_MATH_SIGN_BIT;
  const uint64_t rest = ReduceModulo(leftMantissa, leftExponent - rightExponent, rightMantissa);
  if (rest == 0)
  {
    return DoubleFromBits(signBit);
  }
  return DoubleFromBits(DoubleBits(AssembleExact(rest, rightExponent)) | signBit);
}

/// The remainder of the left by the right as IEEE 754 has it, which is what is left of the left after the nearest whole
/// number of rights, ties to even, is taken away. `*_quotient` gets the low three bits of that number, with the sign of
/// the quotient.
static double RemainderAndQuotient(double _left, double _right, int* _quotient)
{
  *_quotient = 0;
  const uint64_t leftMagnitude = DoubleBits(_left) & ~NC_LIBC_MATH_SIGN_BIT;
  const uint64_t rightMagnitude = DoubleBits(_right) & ~NC_LIBC_MATH_SIGN_BIT;
  if (rightMagnitude == 0 || leftMagnitude >= NC_LIBC_MATH_INFINITY_BITS || rightMagnitude > NC_LIBC_MATH_INFINITY_BITS)
  {
    return MakeNan();
  }
  if (leftMagnitude == 0 || rightMagnitude == NC_LIBC_MATH_INFINITY_BITS)
  {
    return _left;
  }
  uint64_t leftMantissa;
  uint64_t rightMantissa;
  int leftExponent;
  int rightExponent;
  Decompose(DoubleFromBits(leftMagnitude), &leftMantissa, &leftExponent);
  Decompose(DoubleFromBits(rightMagnitude), &rightMantissa, &rightExponent);

  // Both as whole numbers of 2^exponent, the right one not above 2^57 once it is scaled.
  const int exponent = leftExponent < rightExponent ? leftExponent : rightExponent;
  const int leftShift = leftExponent - exponent;
  const int rightShift = rightExponent - exponent;
  if (rightShift > 4)
  {
    // The left is below a sixteenth of the right: the quotient is 0 and the remainder is the left.
    return _left;
  }
  const uint64_t divisor = rightMantissa << rightShift;
  // Eight divisors at a time give the quotient's low three bits along with the remainder.
  const uint64_t eights = ReduceModulo(leftMantissa, leftShift, divisor << 3);
  uint64_t quotientBits = eights / divisor;
  uint64_t rest = eights % divisor;
  bool isFlipped = false;
  if (rest * 2 > divisor || (rest * 2 == divisor && (quotientBits & 1) != 0))
  {
    rest = divisor - rest;
    ++quotientBits;
    isFlipped = true;
  }
  const bool isLeftNegative = (DoubleBits(_left) & NC_LIBC_MATH_SIGN_BIT) != 0;
  const bool isRightNegative = (DoubleBits(_right) & NC_LIBC_MATH_SIGN_BIT) != 0;
  *_quotient = isLeftNegative != isRightNegative ? -(int)(quotientBits & 7) : (int)(quotientBits & 7);
  if (rest == 0)
  {
    return DoubleFromBits(DoubleBits(_left) & NC_LIBC_MATH_SIGN_BIT);
  }
  const double magnitude = AssembleExact(rest, exponent);
  return isLeftNegative != isFlipped ? -magnitude : magnitude;
}

double remainder(double _left, double _right)
{
  RemainderDomain(_left, _right);
  int quotient;
  return RemainderAndQuotient(_left, _right, &quotient);
}

double remquo(double _left, double _right, int* _quotient)
{
  return RemainderAndQuotient(_left, _right, _quotient);
}

float fmodf(float _left, float _right)
{
  return (float)fmod(_left, _right);
}

float remainderf(float _left, float _right)
{
  return (float)remainder(_left, _right);
}

float remquof(float _left, float _right, int* _quotient)
{
  return (float)remquo(_left, _right, _quotient);
}

long double fmodl(long double _left, long double _right)
{
  return fmod(_left, _right);
}

long double remainderl(long double _left, long double _right)
{
  return remainder(_left, _right);
}

long double remquol(long double _left, long double _right, int* _quotient)
{
  return remquo(_left, _right, _quotient);
}

// ---------------------------------------------------------------------------------------------------------------------
// Taking a number apart

double modf(double _value, double* _whole)
{
  if (fabs(_value) == HUGE_VAL)
  {
    *_whole = _value;
    return copysign(0.0, _value);
  }
  const double whole = trunc(_value);
  *_whole = whole;
  // The difference is exact, and a whole number's has the sign of the value.
  return copysign(_value - whole, _value);
}

float modff(float _value, float* _whole)
{
  double whole;
  const double fraction = modf(_value, &whole);
  *_whole = (float)whole;
  return (float)fraction;
}

long double modfl(long double _value, long double* _whole)
{
  double whole;
  const double fraction = modf(_value, &whole);
  *_whole = whole;
  return fraction;
}

double frexp(double _value, int* _exponent)
{
  *_exponent = 0;
  uint64_t bits = DoubleBits(_value);
  if ((bits & ~NC_LIBC_MATH_SIGN_BIT) >= NC_LIBC_MATH_INFINITY_BITS || (bits & ~NC_LIBC_MATH_SIGN_BIT) == 0)
  {
    return _value;
  }
  int adjust = 0;
  if (((bits >> 52) & 0x7FF) == 0)
  {
    // A subnormal is made normal by 2^54, which is exact.
    bits = DoubleBits(_value * 18014398509481984.0);
    adjust = -54;
  }
  *_exponent = (int)((bits >> 52) & 0x7FF) - 1022 + adjust;
  return DoubleFromBits((bits & ~(0x7FFULL << 52)) | (1022ULL << 52));
}

float frexpf(float _value, int* _exponent)
{
  return (float)frexp(_value, _exponent);
}

long double frexpl(long double _value, int* _exponent)
{
  return frexp(_value, _exponent);
}

double scalbln(double _value, long _exponent)
{
  const uint64_t magnitude = DoubleBits(_value) & ~NC_LIBC_MATH_SIGN_BIT;
  if (magnitude >= NC_LIBC_MATH_INFINITY_BITS || magnitude == 0)
  {
    return _value;
  }
  if (_exponent > NC_LIBC_MATH_SCALE_MAX)
  {
    _exponent = NC_LIBC_MATH_SCALE_MAX;
  }
  if (_exponent < -NC_LIBC_MATH_SCALE_MAX)
  {
    _exponent = -NC_LIBC_MATH_SCALE_MAX;
  }
  uint64_t mantissa;
  int exponent;
  Decompose(DoubleFromBits(magnitude), &mantissa, &exponent);
  // Rounded once, to the nearest, whether the result is normal, subnormal or too large.
  const double result = NcLibcBinaryToDouble(mantissa, false, exponent + (int)_exponent, (DoubleBits(_value) & NC_LIBC_MATH_SIGN_BIT) != 0);
  const uint64_t resultMagnitude = DoubleBits(result) & ~NC_LIBC_MATH_SIGN_BIT;
  if (resultMagnitude == 0 || resultMagnitude == NC_LIBC_MATH_INFINITY_BITS)
  {
    errno = ERANGE;
  }
  return result;
}

/// The float the scaling of a float gives, which is out of range if it is infinite or zero. The double before it is
/// exact, so that there is one rounding, to a float.
static float ScaleFloat(float _value, long _exponent)
{
  const float result = (float)scalbln(_value, _exponent);
  const uint32_t resultMagnitude = FloatBits(result) & ~NC_LIBC_MATH_FLOAT_SIGN_BIT;
  if ((resultMagnitude == 0 || resultMagnitude == NC_LIBC_MATH_FLOAT_EXPONENT_MASK) &&
      (FloatBits(_value) & ~NC_LIBC_MATH_FLOAT_SIGN_BIT) != 0 &&
      (FloatBits(_value) & ~NC_LIBC_MATH_FLOAT_SIGN_BIT) < NC_LIBC_MATH_FLOAT_EXPONENT_MASK)
  {
    errno = ERANGE;
  }
  return result;
}

double scalbn(double _value, int _exponent)
{
  return scalbln(_value, _exponent);
}

double ldexp(double _value, int _exponent)
{
  return scalbln(_value, _exponent);
}

float scalblnf(float _value, long _exponent)
{
  return ScaleFloat(_value, _exponent);
}

float scalbnf(float _value, int _exponent)
{
  return ScaleFloat(_value, _exponent);
}

float ldexpf(float _value, int _exponent)
{
  return ScaleFloat(_value, _exponent);
}

long double scalblnl(long double _value, long _exponent)
{
  return scalbln(_value, _exponent);
}

long double scalbnl(long double _value, int _exponent)
{
  return scalbln(_value, _exponent);
}

long double ldexpl(long double _value, int _exponent)
{
  return scalbln(_value, _exponent);
}

int ilogb(double _value)
{
  const uint64_t magnitude = DoubleBits(_value) & ~NC_LIBC_MATH_SIGN_BIT;
  if (magnitude > NC_LIBC_MATH_INFINITY_BITS)
  {
    errno = EDOM;
    return FP_ILOGBNAN;
  }
  if (magnitude == NC_LIBC_MATH_INFINITY_BITS)
  {
    errno = EDOM;
    return INT_MAX;
  }
  if (magnitude == 0)
  {
    errno = EDOM;
    return FP_ILOGB0;
  }
  uint64_t mantissa;
  int exponent;
  Decompose(DoubleFromBits(magnitude), &mantissa, &exponent);
  return exponent + 52;
}

int ilogbf(float _value)
{
  return ilogb(_value);
}

int ilogbl(long double _value)
{
  return ilogb(_value);
}

double logb(double _value)
{
  const uint64_t magnitude = DoubleBits(_value) & ~NC_LIBC_MATH_SIGN_BIT;
  if (magnitude > NC_LIBC_MATH_INFINITY_BITS)
  {
    return _value;
  }
  if (magnitude == NC_LIBC_MATH_INFINITY_BITS)
  {
    return DoubleFromBits(magnitude);
  }
  if (magnitude == 0)
  {
    return DoubleFromBits(NC_LIBC_MATH_SIGN_BIT | NC_LIBC_MATH_INFINITY_BITS);
  }
  return (double)ilogb(_value);
}

float logbf(float _value)
{
  return (float)logb(_value);
}

long double logbl(long double _value)
{
  return logb(_value);
}

// ---------------------------------------------------------------------------------------------------------------------
// Neighbors, and the lesser and the greater

/// What a neighbor found sets: out of range if it is infinite where the number it came from was finite, or is zero or
/// subnormal where that number was not zero.
static void NeighborRange(double _from, double _neighbor)
{
  const uint64_t neighborMagnitude = DoubleBits(_neighbor) & ~NC_LIBC_MATH_SIGN_BIT;
  const uint64_t fromMagnitude = DoubleBits(_from) & ~NC_LIBC_MATH_SIGN_BIT;
  if (neighborMagnitude == NC_LIBC_MATH_INFINITY_BITS ? fromMagnitude < NC_LIBC_MATH_INFINITY_BITS
                                                      : (neighborMagnitude < NC_LIBC_MATH_HIDDEN_BIT && fromMagnitude != 0))
  {
    errno = ERANGE;
  }
}

double nextafter(double _from, double _toward)
{
  if (_from != _from || _toward != _toward)
  {
    return _from + _toward;
  }
  if (_from == _toward)
  {
    return _toward;
  }
  if (_from == 0.0)
  {
    // The least subnormal, toward where the other is.
    return DoubleFromBits((DoubleBits(_toward) & NC_LIBC_MATH_SIGN_BIT) | 1);
  }
  uint64_t bits = DoubleBits(_from);
  // Away from zero, which is one more in the bits, when the other is further on the same side of it.
  if ((_from < _toward) == (_from > 0.0))
  {
    ++bits;
  }
  else
  {
    --bits;
  }
  const double neighbor = DoubleFromBits(bits);
  NeighborRange(_from, neighbor);
  return neighbor;
}

double nexttoward(double _from, long double _toward)
{
  return nextafter(_from, _toward);
}

float nexttowardf(float _from, long double _toward)
{
  if (_from != _from || _toward != _toward)
  {
    return _from + (float)_toward;
  }
  if ((double)_from == _toward)
  {
    return (float)_toward;
  }
  if (_from == 0.0f)
  {
    return FloatFromBits((_toward < 0 ? NC_LIBC_MATH_FLOAT_SIGN_BIT : 0u) | 1u);
  }
  uint32_t bits = FloatBits(_from);
  if ((_from < _toward) == (_from > 0.0f))
  {
    ++bits;
  }
  else
  {
    --bits;
  }
  const float neighbor = FloatFromBits(bits);
  const uint32_t neighborMagnitude = bits & ~NC_LIBC_MATH_FLOAT_SIGN_BIT;
  if (neighborMagnitude == NC_LIBC_MATH_FLOAT_EXPONENT_MASK
        ? (FloatBits(_from) & ~NC_LIBC_MATH_FLOAT_SIGN_BIT) < NC_LIBC_MATH_FLOAT_EXPONENT_MASK
        : neighborMagnitude < 0x00800000u)
  {
    errno = ERANGE;
  }
  return neighbor;
}

float nextafterf(float _from, float _toward)
{
  return nexttowardf(_from, _toward);
}

long double nextafterl(long double _from, long double _toward)
{
  return nextafter(_from, _toward);
}

long double nexttowardl(long double _from, long double _toward)
{
  return nextafter(_from, _toward);
}

// A number that is not a number gives way to the other. Where the two are equal, which includes zeros of both signs,
// the right one is given, as the reference platform does.
double fmax(double _left, double _right)
{
  if (_left != _left)
  {
    return _right;
  }
  if (_right != _right)
  {
    return _left;
  }
  return _left > _right ? _left : _right;
}

double fmin(double _left, double _right)
{
  if (_left != _left)
  {
    return _right;
  }
  if (_right != _right)
  {
    return _left;
  }
  return _left < _right ? _left : _right;
}

double fdim(double _left, double _right)
{
  if (_left != _left || _right != _right)
  {
    return _left + _right;
  }
  if (_left > _right)
  {
    const double difference = _left - _right;
    if (fabs(difference) == HUGE_VAL && fabs(_left) != HUGE_VAL && fabs(_right) != HUGE_VAL)
    {
      errno = ERANGE;
    }
    return difference;
  }
  return 0.0;
}

float fmaxf(float _left, float _right)
{
  return (float)fmax(_left, _right);
}

float fminf(float _left, float _right)
{
  return (float)fmin(_left, _right);
}

float fdimf(float _left, float _right)
{
  if (_left != _left || _right != _right)
  {
    return _left + _right;
  }
  if (_left > _right)
  {
    const float difference = _left - _right;
    if (fabsf(difference) == HUGE_VALF && fabsf(_left) != HUGE_VALF && fabsf(_right) != HUGE_VALF)
    {
      errno = ERANGE;
    }
    return difference;
  }
  return 0.0f;
}

long double fmaxl(long double _left, long double _right)
{
  return fmax(_left, _right);
}

long double fminl(long double _left, long double _right)
{
  return fmin(_left, _right);
}

long double fdiml(long double _left, long double _right)
{
  return fdim(_left, _right);
}

// ---------------------------------------------------------------------------------------------------------------------
// Not a number, made

/// A quiet number that is not a number. C lets the string say what kind (7.12.11.2: "the n-char-sequence ... is
/// interpreted in an implementation-defined manner"), and this library has one kind: the string is not read, and the
/// answer is P-code's own, the positive quiet one. `nan("")` is that, as C asks, and so is any other string.
double nan(const char* _text)
{
  (void)_text;
  return MakeNan();
}

float nanf(const char* _text)
{
  (void)_text;
  return (float)MakeNan();
}

long double nanl(const char* _text)
{
  (void)_text;
  return MakeNan();
}
