// MathExtendedPrecision.c — the third tier of powf (MathExponential.c): a^y rounded to a float from a value with a
// relative error below 2^-140, in 256-bit fixed-point arithmetic, for the few inputs the double-double tier cannot decide.
//
// The numbers are two's complement integers of eight 32-bit limbs read as value / 2^192, so a fraction has 192 bits and
// the integer part 64 (the sign included). The routines are the schoolbook ones: add, multiply into sixteen limbs and keep
// the middle eight, divide by a 32-bit number, and restoring division bit by bit for the one division of two big numbers.
// It is slow, which does not matter, since it runs for about one input in 2^54 (see MathExponential.c).
//
// log2(a) is E + log2(mu), with a = 2^E mu and mu in [sqrt(1/2), sqrt(2)). ln(mu) is 2 atanh(s) with s = (mu - 1) / (mu + 1),
// whose series s + s^3/3 + s^5/5 + ... runs until a term is below 2^-192 (|s| <= 0.172, so some 38 terms), and log2 is that
// times 1/ln 2 (MathTables.c). The product y log2(a) is split into the integer n nearest it and a fraction f, |f| <= 1/2;
// 2^f is exp(f ln 2), by the series of exp until a term is below 2^-192 (|f ln 2| <= 0.35, some 45 terms); and the result
// is 2^n times that.
//
// The error. Every multiplication and division truncates, an error below 2^-192 of the result of it, and the series have
// fewer than 100 terms each, so ln(mu) and exp(f ln 2) are within 2^-184 absolute. Then log2(a) is within 2^-183. A float
// that is not 1 has |log2(a)| >= 2^-24.5, and |y log2(a)| is below 160 where this runs, so |y| < 2^32 and the product y
// log2(a) is within 2^-151 absolute; that is a relative error of 2^-151 of the exponential at the end, so the whole is
// within 2^-150 relative, and the bound below, 2^-135, is what the rounding is tested against. If the result lies within
// 2^-135 relative of a midpoint the answer is a guess, to the nearer side. For a pair of floats whose power is not exactly
// a float or a midpoint (MathExponential.c decides those in integers and never comes here) the chance of that is about
// 2 * 2^-135 / 2^-24 = 2^-110 for each, and there are fewer than 2^64 pairs: the expected number of pairs that are guessed
// is below 2^-46. That is the argument, as it is for atan2f in MathTrigonometric.c, and no run can show it.
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "NcLibcMath.h"

constexpr int NC_LIBC_BIG_LIMBS = 8;

/// The fraction's limbs: 192 bits.
constexpr int NC_LIBC_BIG_FRACTION_LIMBS = 6;

typedef struct Big Big;

struct Big
{
  uint32_t limb[NC_LIBC_BIG_LIMBS];
};

static bool IsNegative(Big _value)
{
  return (_value.limb[NC_LIBC_BIG_LIMBS - 1] >> 31) != 0;
}

static bool IsZero(Big _value)
{
  for (int index = 0; index < NC_LIBC_BIG_LIMBS; ++index)
  {
    if (_value.limb[index] != 0)
    {
      return false;
    }
  }
  return true;
}

static Big Add(Big _left, Big _right)
{
  Big result;
  uint64_t carry = 0;
  for (int index = 0; index < NC_LIBC_BIG_LIMBS; ++index)
  {
    const uint64_t sum = (uint64_t)_left.limb[index] + _right.limb[index] + carry;
    result.limb[index] = (uint32_t)sum;
    carry = sum >> 32;
  }
  return result;
}

static Big Negate(Big _value)
{
  Big result;
  uint64_t carry = 1;
  for (int index = 0; index < NC_LIBC_BIG_LIMBS; ++index)
  {
    const uint64_t sum = (uint64_t)(uint32_t)~_value.limb[index] + carry;
    result.limb[index] = (uint32_t)sum;
    carry = sum >> 32;
  }
  return result;
}

static Big Subtract(Big _left, Big _right)
{
  return Add(_left, Negate(_right));
}

static Big Magnitude(Big _value)
{
  return IsNegative(_value) ? Negate(_value) : _value;
}

/// Compares two numbers as unsigned: -1, 0 or 1.
static int CompareUnsigned(Big _left, Big _right)
{
  for (int index = NC_LIBC_BIG_LIMBS - 1; index >= 0; --index)
  {
    if (_left.limb[index] != _right.limb[index])
    {
      return _left.limb[index] < _right.limb[index] ? -1 : 1;
    }
  }
  return 0;
}

/// Twice the number, dropping the bit that falls off, and the number or'ed with `_bit` in the least bit.
static Big ShiftLeftOne(Big _value, uint32_t _bit)
{
  Big result;
  uint32_t carry = _bit;
  for (int index = 0; index < NC_LIBC_BIG_LIMBS; ++index)
  {
    result.limb[index] = (_value.limb[index] << 1) | carry;
    carry = _value.limb[index] >> 31;
  }
  return result;
}

/// Half the number, rounded down, with the sign kept.
static Big ShiftRightOne(Big _value)
{
  Big result;
  uint32_t carry = _value.limb[NC_LIBC_BIG_LIMBS - 1] & 0x80000000u;
  for (int index = NC_LIBC_BIG_LIMBS - 1; index >= 0; --index)
  {
    const uint32_t next = _value.limb[index] << 31;
    result.limb[index] = (_value.limb[index] >> 1) | carry;
    carry = next;
  }
  return result;
}

static Big Multiply(Big _left, Big _right)
{
  const bool isNegative = IsNegative(_left) != IsNegative(_right);
  const Big left = Magnitude(_left);
  const Big right = Magnitude(_right);
  uint32_t product[2 * NC_LIBC_BIG_LIMBS] = {0};
  for (int row = 0; row < NC_LIBC_BIG_LIMBS; ++row)
  {
    uint64_t carry = 0;
    for (int column = 0; column < NC_LIBC_BIG_LIMBS; ++column)
    {
      const uint64_t sum = (uint64_t)left.limb[row] * right.limb[column] + product[row + column] + carry;
      product[row + column] = (uint32_t)sum;
      carry = sum >> 32;
    }
    product[row + NC_LIBC_BIG_LIMBS] = (uint32_t)carry;
  }
  Big result;
  for (int index = 0; index < NC_LIBC_BIG_LIMBS; ++index)
  {
    result.limb[index] = product[index + NC_LIBC_BIG_FRACTION_LIMBS];
  }
  return isNegative ? Negate(result) : result;
}

/// The number divided by a positive 32-bit integer, truncated toward zero.
static Big DivideSmall(Big _value, uint32_t _divisor)
{
  const bool isNegative = IsNegative(_value);
  const Big magnitude = Magnitude(_value);
  Big result;
  uint64_t remainder = 0;
  for (int index = NC_LIBC_BIG_LIMBS - 1; index >= 0; --index)
  {
    const uint64_t current = (remainder << 32) | magnitude.limb[index];
    result.limb[index] = (uint32_t)(current / _divisor);
    remainder = current % _divisor;
  }
  return isNegative ? Negate(result) : result;
}

/// The quotient of two positive numbers, truncated: restoring division on the bits of the numerator and 192 zeros.
static Big Divide(Big _numerator, Big _denominator)
{
  Big quotient = {{0}};
  Big remainder = {{0}};
  for (int step = 0; step < 32 * NC_LIBC_BIG_LIMBS + 32 * NC_LIBC_BIG_FRACTION_LIMBS; ++step)
  {
    uint32_t bit = 0;
    if (step < 32 * NC_LIBC_BIG_LIMBS)
    {
      const int position = 32 * NC_LIBC_BIG_LIMBS - 1 - step;
      bit = (_numerator.limb[position / 32] >> (position % 32)) & 1u;
    }
    remainder = ShiftLeftOne(remainder, bit);
    uint32_t quotientBit = 0;
    if (CompareUnsigned(remainder, _denominator) >= 0)
    {
      remainder = Subtract(remainder, _denominator);
      quotientBit = 1;
    }
    quotient = ShiftLeftOne(quotient, quotientBit);
  }
  return quotient;
}

/// A double, exactly: its significand shifted to where the fraction's 192 bits put it.
static Big FromDouble(double _value)
{
  Big result = {{0}};
  uint64_t bits;
  memcpy(&bits, &_value, sizeof bits);
  const int exponent = (int)((bits >> 52) & 0x7FF);
  if (exponent == 0)
  {
    return result;
  }
  const uint64_t significand = (bits & 0x000FFFFFFFFFFFFFULL) | 0x0010000000000000ULL;
  const int shift = exponent - 1075 + 32 * NC_LIBC_BIG_FRACTION_LIMBS;
  for (int bit = 0; bit < 53; ++bit)
  {
    const int position = bit + shift;
    if (((significand >> bit) & 1u) != 0 && position >= 0 && position < 32 * NC_LIBC_BIG_LIMBS)
    {
      result.limb[position / 32] |= 1u << (position % 32);
    }
  }
  return (bits >> 63) != 0 ? Negate(result) : result;
}

static Big FromConstant(const uint32_t* _words)
{
  Big result;
  for (int index = 0; index < NC_LIBC_BIG_LIMBS; ++index)
  {
    result.limb[index] = _words[index];
  }
  return result;
}

float NcLibcPowerExtended(double _a, double _y)
{
  // a = 2^exponent mu, mu in [sqrt(1/2), sqrt(2)).
  uint64_t bits;
  memcpy(&bits, &_a, sizeof bits);
  int exponent = (int)(bits >> 52) - 1023;
  bits = (bits & 0x000FFFFFFFFFFFFFULL) | 0x3FF0000000000000ULL;
  double mu;
  memcpy(&mu, &bits, sizeof mu);
  if (mu > 1.4142135623730951)
  {
    mu *= 0.5;
    ++exponent;
  }
  const Big one = FromDouble(1.0);
  Big half = {{0}};
  half.limb[NC_LIBC_BIG_FRACTION_LIMBS - 1] = 0x80000000u;

  // ln(mu) = 2 atanh(s), s = (mu - 1) / (mu + 1).
  const Big numerator = Subtract(FromDouble(mu), one);
  Big s = Divide(Magnitude(numerator), Add(FromDouble(mu), one));
  if (IsNegative(numerator))
  {
    s = Negate(s);
  }
  const Big square = Multiply(s, s);
  Big power = s;
  Big sum = s;
  for (uint32_t term = 1; term < 100; ++term)
  {
    power = Multiply(power, square);
    if (IsZero(power))
    {
      break;
    }
    sum = Add(sum, DivideSmall(power, 2 * term + 1));
  }
  const Big logMu = Multiply(ShiftLeftOne(sum, 0), FromConstant(NcLibcMathBigLog2e));
  const Big logA = Add(FromDouble((double)exponent), logMu);
  const Big t = Multiply(logA, FromDouble(_y));

  // t = n + f with n the integer nearest it, floor(t + 1/2), whose limbs are the two above the fraction.
  const Big shifted = Add(t, half);
  const int64_t n = (int64_t)(((uint64_t)shifted.limb[NC_LIBC_BIG_LIMBS - 1] << 32) | shifted.limb[NC_LIBC_BIG_LIMBS - 2]);
  const Big fraction = Subtract(Subtract(shifted, FromDouble((double)n)), half);

  // 2^f = exp(f ln 2).
  const Big u = Multiply(fraction, FromConstant(NcLibcMathBigLn2));
  Big termValue = one;
  Big value = one;
  for (uint32_t term = 1; term < 100; ++term)
  {
    termValue = DivideSmall(Multiply(termValue, u), term);
    if (IsZero(termValue))
    {
      break;
    }
    value = Add(value, termValue);
  }

  // The result is 2^resultExponent w with w in [1, 2). A float has p significant bits there: 24, or fewer below 2^-126.
  int resultExponent = (int)n;
  if (value.limb[NC_LIBC_BIG_FRACTION_LIMBS] == 0)
  {
    value = ShiftLeftOne(value, 0);
    --resultExponent;
  }
  if (resultExponent >= 128)
  {
    return INFINITY;
  }
  int precision = 24;
  if (resultExponent < -126)
  {
    precision = resultExponent + 150;
  }
  if (precision < -2)
  {
    return 0.0f;
  }
  // The value in units of the float's gap: its integer part is the float below it, and its fraction decides the rounding.
  Big scaled = value;
  for (int step = precision - 1; step > 0; --step)
  {
    scaled = ShiftLeftOne(scaled, 0);
  }
  for (int step = precision - 1; step < 0; ++step)
  {
    scaled = ShiftRightOne(scaled);
  }
  const uint32_t whole = scaled.limb[NC_LIBC_BIG_FRACTION_LIMBS];
  scaled.limb[NC_LIBC_BIG_FRACTION_LIMBS] = 0;
  scaled.limb[NC_LIBC_BIG_FRACTION_LIMBS + 1] = 0;
  // Within 2^-135 of a midpoint this is a guess, to the nearer side as far as the arithmetic can say: see the header.
  const bool isRoundedUp = CompareUnsigned(scaled, half) >= 0;
  const double rounded = (double)(whole + (isRoundedUp ? 1u : 0u)) * NcLibcPowerOfTwo(resultExponent - precision + 1);
  return rounded >= 0x1p128 ? INFINITY : (float)rounded;
}
