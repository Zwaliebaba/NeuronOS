// MathFmaDouble.c — fma of math.h (stage 3b): x * y + z rounded once to a double, correctly, for every input. Of the double
// functions this is the one held to correct rounding and not to one unit in the last place: Build/CheckMath.py measures
// it to one, and a run against mpfr_fma on 10 million triples found every result bit for bit the correctly rounded one.
// fmal is fma, as a long double is a double here.
//
// The method is integer arithmetic on the exact value. Each argument is a significand of 53 bits, normalized even where
// the argument is subnormal, times a power of two. The product of the two significands has 106 bits and is exact in two
// 64-bit words (partial products of 32 by 32 bits or fewer), and the third argument's significand is placed so that its
// top bit is at the same place, bit 105. The one of the greater exponent is the larger: it is shifted left to put its top
// bit at bit 200 of a number of 256 bits, and the other is shifted the same and then right by the difference of the
// exponents. A difference of 95 or less loses nothing. Beyond it bits are shifted off, and then the sum is that of a
// number at least 2^95 times greater than the other, so that it has at least 198 bits and is rounded at a place 145 bits
// above the bottom: of the bits below that place only whether they are all zero, below half or above half is asked, and a
// bit set at the bottom when anything was shifted off answers it, once one unit of the bottom is taken off when the other
// is subtracted (the shifted-off part is between 0 and that unit, so the difference lies between that and the next whole
// number). A difference of the exponents of 0 or 1 is the only one that cancels more than a bit of a subtraction, and
// nothing is shifted off there.
//
// The sum is rounded once, to nearest with ties to even, at the 53rd bit below its top or, where that is below 2^-1074, at
// 2^-1074: it is shifted right to that place, and the bit just under the place and whether any bit is under that decide
// the rounding. The carry of a round up goes on into the exponent field of the double's bits, which makes an infinity of
// the greatest double's carry and the least normal double of the greatest subnormal's. Nothing is rounded twice.
//
// The sign of an exact zero is that of Annex F: where the two numbers cancel exactly it is +0 (to nearest), and where the
// product is zero (an argument is) the sum is the double's own x * y + z, which has the sign rules of IEEE 754
// (-0 + -0 is -0, and +0 + -0 is +0), and exact. An infinity or a number that is not a number among the arguments is also
// settled by that double sum (infinity times zero is not a number, an infinity of the one sign and another of the other
// is not a number).
//
// errno: EDOM when the result is not a number and no argument is, ERANGE when the result is infinite and every argument
// is finite, and ERANGE when it is zero or subnormal and not exact.
#include <errno.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/// 2^52, the least significand of a normal double, and the mask of its fraction.
constexpr uint64_t NC_LIBC_FMA_HIDDEN_BIT = 0x0010000000000000u;
constexpr uint64_t NC_LIBC_FMA_FRACTION_MASK = 0x000FFFFFFFFFFFFFu;
constexpr uint64_t NC_LIBC_FMA_SIGN_BIT = 0x8000000000000000u;

/// The number of 64-bit words of the sum, and the places the top bit of the larger number is put at.
constexpr int NC_LIBC_FMA_WORDS = 4;
constexpr int NC_LIBC_FMA_LEFT = 95;

typedef struct Wide Wide;

/// An unsigned number of 256 bits, least significant word first.
struct Wide
{
  uint64_t word[NC_LIBC_FMA_WORDS];
};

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

static Wide WideFromWords(uint64_t _low, uint64_t _high)
{
  Wide result = {{_low, _high, 0, 0}};
  return result;
}

/// The number shifted left by 0 to 255 places. The bits that leave the top are not there: callers shift only so far as
/// the number's bit length allows.
static Wide WideShiftLeft(Wide _value, int _count)
{
  const int words = _count / 64;
  const int bits = _count % 64;
  Wide result = {{0, 0, 0, 0}};
  for (int index = NC_LIBC_FMA_WORDS - 1; index >= words; --index)
  {
    uint64_t word = _value.word[index - words] << bits;
    if (bits != 0 && index - words - 1 >= 0)
    {
      word |= _value.word[index - words - 1] >> (64 - bits);
    }
    result.word[index] = word;
  }
  return result;
}

/// Whether any of the bits below position `_count` is set.
static bool WideAnyBelow(Wide _value, int _count)
{
  for (int index = 0; index < NC_LIBC_FMA_WORDS; ++index)
  {
    const int first = index * 64;
    if (_count <= first)
    {
      return false;
    }
    uint64_t word = _value.word[index];
    if (_count - first < 64)
    {
      word &= ((uint64_t)1 << (_count - first)) - 1u;
    }
    if (word != 0)
    {
      return true;
    }
  }
  return false;
}

static bool WideBit(Wide _value, int _position)
{
  if (_position < 0 || _position >= NC_LIBC_FMA_WORDS * 64)
  {
    return false;
  }
  return ((_value.word[_position / 64] >> (_position % 64)) & 1u) != 0;
}

/// The number shifted right by 0 or more places, and whether a bit that was set was shifted off.
static Wide WideShiftRight(Wide _value, int _count, bool* _lost)
{
  Wide result = {{0, 0, 0, 0}};
  *_lost = false;
  if (_count <= 0)
  {
    return _value;
  }
  if (_count >= NC_LIBC_FMA_WORDS * 64)
  {
    *_lost = WideAnyBelow(_value, NC_LIBC_FMA_WORDS * 64);
    return result;
  }
  *_lost = WideAnyBelow(_value, _count);
  const int words = _count / 64;
  const int bits = _count % 64;
  for (int index = 0; index + words < NC_LIBC_FMA_WORDS; ++index)
  {
    uint64_t word = _value.word[index + words] >> bits;
    if (bits != 0 && index + words + 1 < NC_LIBC_FMA_WORDS)
    {
      word |= _value.word[index + words + 1] << (64 - bits);
    }
    result.word[index] = word;
  }
  return result;
}

static Wide WideAdd(Wide _left, Wide _right)
{
  Wide result = {{0, 0, 0, 0}};
  uint64_t carry = 0;
  for (int index = 0; index < NC_LIBC_FMA_WORDS; ++index)
  {
    const uint64_t partial = _left.word[index] + _right.word[index];
    const uint64_t carryOne = partial < _left.word[index] ? 1u : 0u;
    const uint64_t sum = partial + carry;
    const uint64_t carryTwo = sum < partial ? 1u : 0u;
    result.word[index] = sum;
    carry = carryOne + carryTwo;
  }
  return result;
}

/// The left less the right, which is not more than it.
static Wide WideSubtract(Wide _left, Wide _right)
{
  Wide result = {{0, 0, 0, 0}};
  uint64_t borrow = 0;
  for (int index = 0; index < NC_LIBC_FMA_WORDS; ++index)
  {
    const uint64_t partial = _left.word[index] - _right.word[index];
    const uint64_t borrowOne = _left.word[index] < _right.word[index] ? 1u : 0u;
    const uint64_t difference = partial - borrow;
    const uint64_t borrowTwo = partial < borrow ? 1u : 0u;
    result.word[index] = difference;
    borrow = borrowOne + borrowTwo;
  }
  return result;
}

/// -1, 0 or 1 as the left is below, equal to or above the right.
static int WideCompare(Wide _left, Wide _right)
{
  for (int index = NC_LIBC_FMA_WORDS - 1; index >= 0; --index)
  {
    if (_left.word[index] != _right.word[index])
    {
      return _left.word[index] < _right.word[index] ? -1 : 1;
    }
  }
  return 0;
}

/// The number of bits up to the highest one that is set: 0 for zero.
static int WideBitLength(Wide _value)
{
  for (int index = NC_LIBC_FMA_WORDS - 1; index >= 0; --index)
  {
    uint64_t word = _value.word[index];
    if (word != 0)
    {
      int length = index * 64;
      while (word != 0)
      {
        word >>= 1;
        ++length;
      }
      return length;
    }
  }
  return 0;
}

/// The significand of a finite double that is not zero as an integer from 2^52 up to 2^53, and the exponent of its least
/// bit: the value is significand times 2^exponent. A subnormal is shifted up to the same form.
static uint64_t Unpack(uint64_t _bits, int* _exponent)
{
  const int field = (int)((_bits >> 52) & 0x7FFu);
  uint64_t significand = _bits & NC_LIBC_FMA_FRACTION_MASK;
  if (field != 0)
  {
    *_exponent = field - 1075;
    return significand | NC_LIBC_FMA_HIDDEN_BIT;
  }
  int exponent = -1074;
  while (significand < NC_LIBC_FMA_HIDDEN_BIT)
  {
    significand <<= 1;
    --exponent;
  }
  *_exponent = exponent;
  return significand;
}

/// The product of two numbers below 2^53, exactly, in 106 bits: the low and the high 64-bit word.
static Wide Multiply53(uint64_t _left, uint64_t _right)
{
  const uint64_t leftLow = _left & 0xFFFFFFFFu;
  const uint64_t leftHigh = _left >> 32;
  const uint64_t rightLow = _right & 0xFFFFFFFFu;
  const uint64_t rightHigh = _right >> 32;
  const uint64_t lowLow = leftLow * rightLow;
  const uint64_t middle = leftLow * rightHigh + leftHigh * rightLow;
  const uint64_t highHigh = leftHigh * rightHigh;
  const uint64_t low = lowLow + (middle << 32);
  const uint64_t carry = low < lowLow ? 1u : 0u;
  const uint64_t high = highHigh + (middle >> 32) + carry;
  return WideFromWords(low, high);
}

double fma(double _x, double _y, double _z)
{
  const uint64_t xBits = DoubleBits(_x);
  const uint64_t yBits = DoubleBits(_y);
  const uint64_t zBits = DoubleBits(_z);
  const bool isAllFinite = ((xBits >> 52) & 0x7FFu) != 0x7FFu && ((yBits >> 52) & 0x7FFu) != 0x7FFu && ((zBits >> 52) & 0x7FFu) != 0x7FFu;
  if (!isAllFinite)
  {
    // An infinity or a number that is not a number: the double sum is the answer, and no rounding is in it. Where only z is
    // one, it is the answer, whatever the product is (it may overflow as a double though it does not as a sum).
    const bool isProductFinite = ((xBits >> 52) & 0x7FFu) != 0x7FFu && ((yBits >> 52) & 0x7FFu) != 0x7FFu;
    const double result = isProductFinite ? _z : _x * _y + _z;
    if (result != result && _x == _x && _y == _y && _z == _z)
    {
      errno = EDOM;
    }
    return result;
  }
  if (_x == 0.0 || _y == 0.0)
  {
    // The product is an exact zero, and the sum is z itself or the sum of two zeros.
    return _x * _y + _z;
  }

  int xExponent;
  int yExponent;
  const uint64_t xSignificand = Unpack(xBits & ~NC_LIBC_FMA_SIGN_BIT, &xExponent);
  const uint64_t ySignificand = Unpack(yBits & ~NC_LIBC_FMA_SIGN_BIT, &yExponent);
  Wide product = Multiply53(xSignificand, ySignificand);
  int productExponent = xExponent + yExponent;
  if (!WideBit(product, 105))
  {
    product = WideShiftLeft(product, 1);
    --productExponent;
  }
  const bool productNegative = ((xBits ^ yBits) & NC_LIBC_FMA_SIGN_BIT) != 0;
  const bool isZeroAdded = _z == 0.0;
  const bool zNegative = (zBits & NC_LIBC_FMA_SIGN_BIT) != 0;
  Wide addend = WideFromWords(0, 0);
  int addendExponent = 0;
  if (!isZeroAdded)
  {
    int exponent;
    const uint64_t significand = Unpack(zBits & ~NC_LIBC_FMA_SIGN_BIT, &exponent);
    addend = WideShiftLeft(WideFromWords(significand, 0), 53);
    addendExponent = exponent - 53;
  }

  // The larger of the two is the one of the greater exponent: both have their top bit at 105.
  const bool isProductLarger = isZeroAdded || productExponent >= addendExponent;
  const Wide large = isProductLarger ? product : addend;
  const Wide small = isProductLarger ? addend : product;
  const int largeExponent = isProductLarger ? productExponent : addendExponent;
  const int distance = isZeroAdded ? 0 : (isProductLarger ? productExponent - addendExponent : addendExponent - productExponent);
  bool negative = isProductLarger ? productNegative : zNegative;
  const bool isSubtraction = !isZeroAdded && productNegative != zNegative;

  Wide sum = WideShiftLeft(large, NC_LIBC_FMA_LEFT);
  bool isSticky = false;
  Wide shifted = WideFromWords(0, 0);
  if (!isZeroAdded)
  {
    shifted = WideShiftRight(WideShiftLeft(small, NC_LIBC_FMA_LEFT), distance, &isSticky);
  }
  if (isSubtraction)
  {
    const int order = WideCompare(sum, shifted);
    if (order == 0)
    {
      // An exact cancellation is +0 to nearest.
      return 0.0;
    }
    if (order < 0)
    {
      // Only the equal exponents get here, and nothing was shifted off.
      sum = WideSubtract(shifted, sum);
      negative = !negative;
    }
    else
    {
      sum = WideSubtract(sum, shifted);
      if (isSticky)
      {
        sum = WideSubtract(sum, WideFromWords(1, 0));
      }
    }
  }
  else
  {
    sum = WideAdd(sum, shifted);
  }
  if (isSticky)
  {
    sum.word[0] |= 1u;
  }

  // Round at the 53rd bit of the sum, or at 2^-1074 where that is higher.
  const int length = WideBitLength(sum);
  const int scale = largeExponent - NC_LIBC_FMA_LEFT;
  int place = length - 53;
  if (-1074 - scale > place)
  {
    place = -1074 - scale;
  }
  uint64_t kept;
  bool isInexact = false;
  if (place <= 0)
  {
    kept = sum.word[0] << (-place);
  }
  else
  {
    bool lost;
    kept = WideShiftRight(sum, place, &lost).word[0];
    const bool roundBit = WideBit(sum, place - 1);
    const bool isBelow = WideAnyBelow(sum, place - 1);
    isInexact = roundBit || isBelow;
    if (roundBit && (isBelow || (kept & 1u) != 0))
    {
      ++kept;
    }
  }
  const int lowestExponent = place + scale;
  uint64_t bits;
  if (kept < NC_LIBC_FMA_HIDDEN_BIT)
  {
    bits = kept;
  }
  else
  {
    const int field = lowestExponent + 1075;
    if (field >= 2047)
    {
      errno = ERANGE;
      return DoubleFromBits((negative ? NC_LIBC_FMA_SIGN_BIT : 0u) | 0x7FF0000000000000u);
    }
    bits = ((uint64_t)field << 52) + (kept - NC_LIBC_FMA_HIDDEN_BIT);
    if (bits >= 0x7FF0000000000000u)
    {
      errno = ERANGE;
    }
  }
  if (bits < NC_LIBC_FMA_HIDDEN_BIT && isInexact)
  {
    errno = ERANGE;
  }
  return DoubleFromBits(bits | (negative ? NC_LIBC_FMA_SIGN_BIT : 0u));
}

long double fmal(long double _x, long double _y, long double _z)
{
  return fma(_x, _y, _z);
}
