// Decimal.c — exact conversions between binary floating point and decimal (stage 2b). What printf prints and strtod
// reads is rounded from the exact value, as C asks, and that takes arithmetic on numbers far wider than a machine word:
// a double is as small as 2^-1074, and its decimal expansion has 767 digits. The numbers here are a small kind of
// big integer, whose limbs are 32 bits so that a product of two of them fits in the 64 bits the machine has.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "NcLibc.h"

/// Limbs a big number holds. The widest ever made is 2667 bits (83.4 limbs): the numerator of a division of the longest
/// decimal text (800 digits, 2658 bits) by the largest power of five it meets (5^1124, 2610 bits), scaled to give a
/// 57-bit quotient. 96 limbs hold 3072 bits.
constexpr int NC_LIBC_BIG_LIMB_COUNT = 96;

typedef struct BigNumber BigNumber;

/// A non-negative integer, least significant limb first. `count` is the number of limbs in use and the top one is not
/// zero, so zero has a count of 0.
struct BigNumber
{
  uint32_t limbs[NC_LIBC_BIG_LIMB_COUNT];
  int count;
};

constexpr uint32_t NC_LIBC_TEN_TO_NINE = 1000000000u;
constexpr uint32_t NC_LIBC_FIVE_TO_THIRTEEN = 1220703125u;

constexpr uint64_t NC_LIBC_SIGN_BIT = 0x8000000000000000ULL;
constexpr uint64_t NC_LIBC_DOUBLE_FRACTION_MASK = 0x000FFFFFFFFFFFFFULL;

static void BigSet(BigNumber* _number, uint64_t _value)
{
  _number->limbs[0] = (uint32_t)_value;
  _number->limbs[1] = (uint32_t)(_value >> 32);
  _number->count = _value == 0 ? 0 : (_value >> 32) == 0 ? 1 : 2;
}

static bool BigIsZero(const BigNumber* _number)
{
  return _number->count == 0;
}

/// number = number * factor + addend.
static void BigMultiplySmall(BigNumber* _number, uint32_t _factor, uint32_t _addend)
{
  uint64_t carry = _addend;
  for (int index = 0; index < _number->count; ++index)
  {
    const uint64_t product = (uint64_t)_number->limbs[index] * _factor + carry;
    _number->limbs[index] = (uint32_t)product;
    carry = product >> 32;
  }
  // The widths above make a carry out of the last limb impossible, so it is never dropped here.
  if (carry != 0 && _number->count < NC_LIBC_BIG_LIMB_COUNT)
  {
    _number->limbs[_number->count] = (uint32_t)carry;
    ++_number->count;
  }
}

/// number = number / divisor, and gives the remainder.
static uint32_t BigDivideSmall(BigNumber* _number, uint32_t _divisor)
{
  uint64_t remainder = 0;
  for (int index = _number->count - 1; index >= 0; --index)
  {
    const uint64_t part = (remainder << 32) | _number->limbs[index];
    _number->limbs[index] = (uint32_t)(part / _divisor);
    remainder = part % _divisor;
  }
  while (_number->count > 0 && _number->limbs[_number->count - 1] == 0)
  {
    --_number->count;
  }
  return (uint32_t)remainder;
}

static void BigMultiplyPowerOfFive(BigNumber* _number, long long _exponent)
{
  while (_exponent >= 13)
  {
    BigMultiplySmall(_number, NC_LIBC_FIVE_TO_THIRTEEN, 0);
    _exponent -= 13;
  }
  uint32_t factor = 1;
  while (_exponent > 0)
  {
    factor *= 5;
    --_exponent;
  }
  BigMultiplySmall(_number, factor, 0);
}

static void BigMultiplyPowerOfTen(BigNumber* _number, long long _exponent)
{
  while (_exponent >= 9)
  {
    BigMultiplySmall(_number, NC_LIBC_TEN_TO_NINE, 0);
    _exponent -= 9;
  }
  uint32_t factor = 1;
  while (_exponent > 0)
  {
    factor *= 10;
    --_exponent;
  }
  BigMultiplySmall(_number, factor, 0);
}

static int BigBitLength(const BigNumber* _number)
{
  if (_number->count == 0)
  {
    return 0;
  }
  int length = (_number->count - 1) * 32;
  uint32_t top = _number->limbs[_number->count - 1];
  while (top != 0)
  {
    ++length;
    top >>= 1;
  }
  return length;
}

static void BigShiftLeft(BigNumber* _number, int _bits)
{
  if (_number->count == 0 || _bits <= 0)
  {
    return;
  }
  const int limbShift = _bits / 32;
  const int bitShift = _bits % 32;
  int count = _number->count + limbShift + 1;
  if (count > NC_LIBC_BIG_LIMB_COUNT)
  {
    count = NC_LIBC_BIG_LIMB_COUNT;
  }
  for (int index = count - 1; index >= 0; --index)
  {
    const int source = index - limbShift;
    uint32_t value = 0;
    if (source >= 0 && source < _number->count)
    {
      value = _number->limbs[source] << bitShift;
    }
    if (bitShift != 0 && source - 1 >= 0 && source - 1 < _number->count)
    {
      value |= _number->limbs[source - 1] >> (32 - bitShift);
    }
    _number->limbs[index] = value;
  }
  while (count > 0 && _number->limbs[count - 1] == 0)
  {
    --count;
  }
  _number->count = count;
}

static void BigShiftRightOne(BigNumber* _number)
{
  uint32_t carry = 0;
  for (int index = _number->count - 1; index >= 0; --index)
  {
    const uint32_t limb = _number->limbs[index];
    _number->limbs[index] = (limb >> 1) | carry;
    carry = limb << 31;
  }
  while (_number->count > 0 && _number->limbs[_number->count - 1] == 0)
  {
    --_number->count;
  }
}

/// Less than 0, 0 or more than 0 as left is below, equal to or above right.
static int BigCompare(const BigNumber* _left, const BigNumber* _right)
{
  if (_left->count != _right->count)
  {
    return _left->count < _right->count ? -1 : 1;
  }
  for (int index = _left->count - 1; index >= 0; --index)
  {
    if (_left->limbs[index] != _right->limbs[index])
    {
      return _left->limbs[index] < _right->limbs[index] ? -1 : 1;
    }
  }
  return 0;
}

/// left = left - right, where left is not below right.
static void BigSubtract(BigNumber* _left, const BigNumber* _right)
{
  uint64_t borrow = 0;
  for (int index = 0; index < _left->count; ++index)
  {
    const uint64_t take = (index < _right->count ? _right->limbs[index] : 0u) + borrow;
    const uint64_t have = _left->limbs[index];
    borrow = have < take ? 1 : 0;
    _left->limbs[index] = (uint32_t)(have - take);
  }
  while (_left->count > 0 && _left->limbs[_left->count - 1] == 0)
  {
    --_left->count;
  }
}

/// Rounds `_top` x 2^`_lsbExponent`, with something more below its least bit if `_isSticky`, to a binary format, ties to
/// even, and gives the format's bits without the sign. The format has `_mantissaBits` bits after the leading one, its
/// least subnormal is worth 2^`_minLsbExponent`, and its exponent field is `_exponentFieldMax` for infinity. What the
/// caller gives with `_isSticky` has at least 56 bits, three more than a double keeps, so the least bit kept is always
/// above the top's own.
static uint64_t RoundToFormat(uint64_t _top, bool _isSticky, long long _lsbExponent, int _mantissaBits, int _minLsbExponent,
                              uint64_t _exponentFieldMax, bool* _isOutOfRange)
{
  const uint64_t infinityBits = _exponentFieldMax << _mantissaBits;
  *_isOutOfRange = false;
  if (_top == 0)
  {
    return 0;
  }
  int length = 0;
  for (uint64_t rest = _top; rest != 0; rest >>= 1)
  {
    ++length;
  }
  // The least bit kept is worth 2^target: the one that leaves the precision's worth of bits, and no lower than a
  // subnormal's.
  long long target = _lsbExponent + length - (_mantissaBits + 1);
  if (target < _minLsbExponent)
  {
    target = _minLsbExponent;
  }
  const long long shift = target - _lsbExponent;
  uint64_t mantissa;
  // Whether the result is not the exact value: a bit was dropped, or the value had bits below the top.
  bool isInexact = _isSticky;
  // Whether the value was a subnormal one that rounded up to the least normal number, and is too small all the same: it
  // is tiny if it is still below that number when rounded to the format's full precision with no least exponent.
  bool isTinyUntilRounded = false;
  if (shift <= 0)
  {
    mantissa = _top << (int)(-shift);
  }
  else
  {
    uint64_t remainder;
    uint64_t half;
    if (shift >= 65)
    {
      // Everything is below half the least bit that is kept.
      mantissa = 0;
      remainder = 0;
      half = 1;
    }
    else if (shift == 64)
    {
      mantissa = 0;
      remainder = _top;
      half = NC_LIBC_SIGN_BIT;
    }
    else
    {
      mantissa = _top >> (int)shift;
      remainder = _top & ((1ULL << (int)shift) - 1);
      half = 1ULL << (int)(shift - 1);
    }
    isInexact = isInexact || remainder != 0 || shift >= 65;
    if (remainder > half || (remainder == half && (_isSticky || (mantissa & 1) != 0)))
    {
      if (target == _minLsbExponent && mantissa == (1ULL << _mantissaBits) - 1)
      {
        // The value is the greatest subnormal number and a fraction f of the next step: the precision's grid below the
        // least normal number is half as coarse, so the value is tiny until f reaches three quarters.
        isTinyUntilRounded = shift == 1 || remainder < half + (half >> 1);
      }
      ++mantissa;
    }
  }
  const long long biased = target - _minLsbExponent;
  if (biased > (long long)_exponentFieldMax)
  {
    *_isOutOfRange = true;
    return infinityBits;
  }
  // The leading one of a normal number is in the mantissa, and adds one to the exponent field. A subnormal has none and
  // its field is 0; a mantissa that rounded up past the top carries into the next exponent without anything further.
  const uint64_t bits = ((uint64_t)biased << _mantissaBits) + mantissa;
  if (bits >= infinityBits)
  {
    *_isOutOfRange = true;
    return infinityBits;
  }
  // Too small, as glibc's strtod has it: a zero or a subnormal number that is not the value, or the least normal number
  // from a value that was tiny when rounded to the full precision of the format.
  *_isOutOfRange = ((bits >> _mantissaBits) == 0 && isInexact) || isTinyUntilRounded;
  return bits;
}

static double DoubleFromBits(uint64_t _bits)
{
  double value;
  memcpy(&value, &_bits, sizeof value);
  return value;
}

static float FloatFromBits(uint32_t _bits)
{
  float value;
  memcpy(&value, &_bits, sizeof value);
  return value;
}

double NcLibcBinaryToDoubleWithRange(uint64_t _mantissa, bool _isSticky, int _exponent, bool _isNegative, bool* _isOutOfRange)
{
  const uint64_t bits = RoundToFormat(_mantissa, _isSticky, _exponent, 52, -1074, 2047, _isOutOfRange);
  return DoubleFromBits(_isNegative ? bits | NC_LIBC_SIGN_BIT : bits);
}

float NcLibcBinaryToFloatWithRange(uint64_t _mantissa, bool _isSticky, int _exponent, bool _isNegative, bool* _isOutOfRange)
{
  const uint32_t bits = (uint32_t)RoundToFormat(_mantissa, _isSticky, _exponent, 23, -149, 255, _isOutOfRange);
  return FloatFromBits(_isNegative ? bits | 0x80000000u : bits);
}

double NcLibcBinaryToDouble(uint64_t _mantissa, bool _isSticky, int _exponent, bool _isNegative)
{
  bool isOutOfRange;
  return NcLibcBinaryToDoubleWithRange(_mantissa, _isSticky, _exponent, _isNegative, &isOutOfRange);
}

float NcLibcBinaryToFloat(uint64_t _mantissa, bool _isSticky, int _exponent, bool _isNegative)
{
  bool isOutOfRange;
  return NcLibcBinaryToFloatWithRange(_mantissa, _isSticky, _exponent, _isNegative, &isOutOfRange);
}

/// The digit at `_index` of the digits being converted: the last of a digit string that was cut short is the '1' that
/// stands for what was left out.
static uint32_t DigitAt(const char* _digits, int _count, bool _isCut, int _index)
{
  if (_isCut && _index == _count - 1)
  {
    return 1;
  }
  return (uint32_t)(_digits[_index] - '0');
}

/// The format's bits, without the sign, nearest to 0.`_digits` x 10^`_exponent`. The exponent below which the value is
/// less than half the least subnormal, and the one from which it is more than the largest finite value, are the
/// caller's: they spare working out a power of ten that has no use.
static uint64_t ConvertDecimal(const char* _digits, int _count, int _exponent, int _mantissaBits, int _minLsbExponent,
                               uint64_t _exponentFieldMax, long long _overflowExponent, long long _underflowExponent, bool* _isOutOfRange)
{
  *_isOutOfRange = false;
  long long exponent = _exponent;
  int first = 0;
  while (first < _count && _digits[first] == '0')
  {
    ++first;
    --exponent;
  }
  int end = _count;
  while (end > first && _digits[end - 1] == '0')
  {
    --end;
  }
  if (first == end)
  {
    return 0;
  }
  if (exponent >= _overflowExponent)
  {
    *_isOutOfRange = true;
    return _exponentFieldMax << _mantissaBits;
  }
  if (exponent <= _underflowExponent)
  {
    *_isOutOfRange = true;
    return 0;
  }

  const char* digits = _digits + first;
  int count = end - first;
  bool isCut = false;
  if (count > NC_LIBC_DECIMAL_DIGITS_MAX)
  {
    // The last digit that is kept is not zero (the trailing zeros are gone), so something nonzero is left out, and it
    // is the '1' that stands for it.
    count = NC_LIBC_DECIMAL_DIGITS_MAX;
    isCut = true;
  }

  // The digits as an integer, nine at a time.
  BigNumber digitsValue;
  BigSet(&digitsValue, 0);
  for (int at = 0; at < count;)
  {
    uint32_t chunk = 0;
    uint32_t scale = 1;
    for (int used = 0; used < 9 && at < count; ++used, ++at)
    {
      chunk = chunk * 10 + DigitAt(digits, count, isCut, at);
      scale *= 10;
    }
    BigMultiplySmall(&digitsValue, scale, chunk);
  }

  // The value is the integer times 10^power.
  const long long power = exponent - count;
  uint64_t top;
  bool isSticky = false;
  long long lsbExponent;
  if (power >= 0)
  {
    BigMultiplyPowerOfTen(&digitsValue, power);
    const int length = BigBitLength(&digitsValue);
    if (length <= 64)
    {
      top = (uint64_t)digitsValue.limbs[0] | ((uint64_t)(digitsValue.count > 1 ? digitsValue.limbs[1] : 0u) << 32);
      lsbExponent = 0;
    }
    else
    {
      // The top 64 bits, and whether any bit below them is set.
      const int drop = length - 64;
      top = 0;
      for (int bit = 0; bit < 64; ++bit)
      {
        const int at = drop + bit;
        top |= (uint64_t)((digitsValue.limbs[at / 32] >> (at % 32)) & 1u) << bit;
      }
      for (int at = 0; at < drop && !isSticky; ++at)
      {
        isSticky = ((digitsValue.limbs[at / 32] >> (at % 32)) & 1u) != 0;
      }
      lsbExponent = drop;
    }
  }
  else
  {
    // The value is digits / (5^k x 2^k). Divide the digits, scaled by a power of two, by 5^k so that the quotient has 56
    // or 57 bits, which is more than any format here needs by at least two, and keep what is left over as the sticky bit.
    const long long k = -power;
    BigNumber divisor;
    BigSet(&divisor, 1);
    BigMultiplyPowerOfFive(&divisor, k);
    const int scale = BigBitLength(&divisor) + 56 - BigBitLength(&digitsValue);
    if (scale > 0)
    {
      BigShiftLeft(&digitsValue, scale);
    }
    else
    {
      BigShiftLeft(&divisor, -scale);
    }
    // The two now differ in length by 56 bits. Subtract the divisor shifted up by 56 and down again, a bit at a time.
    BigShiftLeft(&divisor, 56);
    uint64_t quotient = 0;
    for (int bit = 56; bit >= 0; --bit)
    {
      if (BigCompare(&digitsValue, &divisor) >= 0)
      {
        BigSubtract(&digitsValue, &divisor);
        quotient |= 1ULL << bit;
      }
      BigShiftRightOne(&divisor);
    }
    top = quotient;
    isSticky = !BigIsZero(&digitsValue);
    lsbExponent = -(long long)scale - k;
  }
  return RoundToFormat(top, isSticky, lsbExponent, _mantissaBits, _minLsbExponent, _exponentFieldMax, _isOutOfRange);
}

double NcLibcDecimalToDoubleWithRange(const char* _digits, int _count, int _exponent, bool _isNegative, bool* _isOutOfRange)
{
  // 10^310 is beyond the largest double, and anything below 10^-324 is less than half the least one.
  const uint64_t bits = ConvertDecimal(_digits, _count, _exponent, 52, -1074, 2047, 311, -324, _isOutOfRange);
  return DoubleFromBits(_isNegative ? bits | NC_LIBC_SIGN_BIT : bits);
}

float NcLibcDecimalToFloatWithRange(const char* _digits, int _count, int _exponent, bool _isNegative, bool* _isOutOfRange)
{
  // 10^39 is beyond the largest float, and anything below 10^-46 is less than half the least one.
  const uint32_t bits = (uint32_t)ConvertDecimal(_digits, _count, _exponent, 23, -149, 255, 40, -46, _isOutOfRange);
  return FloatFromBits(_isNegative ? bits | 0x80000000u : bits);
}

double NcLibcDecimalToDouble(const char* _digits, int _count, int _exponent, bool _isNegative)
{
  bool isOutOfRange;
  return NcLibcDecimalToDoubleWithRange(_digits, _count, _exponent, _isNegative, &isOutOfRange);
}

float NcLibcDecimalToFloat(const char* _digits, int _count, int _exponent, bool _isNegative)
{
  bool isOutOfRange;
  return NcLibcDecimalToFloatWithRange(_digits, _count, _exponent, _isNegative, &isOutOfRange);
}

void NcLibcDecimalRound(double _magnitude, bool _isFixed, int _count, NcLibcDecimal* _out)
{
  _out->count = 0;
  _out->exponent = 0;

  uint64_t bits;
  memcpy(&bits, &_magnitude, sizeof bits);
  bits &= ~NC_LIBC_SIGN_BIT;
  const uint64_t field = bits >> 52;
  const uint64_t fraction = bits & NC_LIBC_DOUBLE_FRACTION_MASK;
  if (bits == 0)
  {
    return;
  }
  // The value is mantissa x 2^power2.
  uint64_t mantissa = field == 0 ? fraction : fraction | (1ULL << 52);
  int power2 = field == 0 ? -1074 : (int)field - 1075;
  while ((mantissa & 1) == 0 && power2 < 0)
  {
    mantissa >>= 1;
    ++power2;
  }

  // A power of two below one is a power of five over a power of ten, so the value is an integer times 10^-k, and the
  // integer's digits are the value's, exactly.
  BigNumber number;
  BigSet(&number, mantissa);
  int fractionDigits = 0;
  if (power2 >= 0)
  {
    BigShiftLeft(&number, power2);
  }
  else
  {
    fractionDigits = -power2;
    BigMultiplyPowerOfFive(&number, fractionDigits);
  }

  // Divide by 10^9 for nine digits at a time, which come out from the least significant. Those of the top chunk that
  // would lead with zeros are not made.
  char reversed[NC_LIBC_DECIMAL_DIGITS_MAX];
  int length = 0;
  while (!BigIsZero(&number))
  {
    uint32_t chunk = BigDivideSmall(&number, NC_LIBC_TEN_TO_NINE);
    for (int used = 0; used < 9; ++used)
    {
      if (chunk == 0 && BigIsZero(&number))
      {
        break;
      }
      reversed[length] = (char)('0' + chunk % 10);
      ++length;
      chunk /= 10;
    }
  }
  for (int index = 0; index < length; ++index)
  {
    _out->digits[index] = reversed[length - 1 - index];
  }
  const long long exponent = (long long)length - fractionDigits;

  // How many of the digits stay. The weight of digit i, counted from 1, is 10^(exponent - i).
  const long long keep = _isFixed ? exponent + _count : _count;
  if (keep < length)
  {
    if (keep < 0)
    {
      // Even the first digit is more than a place below the one that is kept: less than half.
      return;
    }
    const int kept = (int)keep;
    const char roundDigit = _out->digits[kept];
    bool isMore = false;
    for (int index = kept + 1; index < length && !isMore; ++index)
    {
      isMore = _out->digits[index] != '0';
    }
    const bool isOdd = kept > 0 && ((_out->digits[kept - 1] - '0') & 1) != 0;
    length = kept;
    long long carriedExponent = exponent;
    if (roundDigit > '5' || (roundDigit == '5' && (isMore || isOdd)))
    {
      int at = kept - 1;
      while (at >= 0 && _out->digits[at] == '9')
      {
        _out->digits[at] = '0';
        --at;
      }
      if (at >= 0)
      {
        ++_out->digits[at];
      }
      else
      {
        // It carried out of the first digit: 99.5 became 100.
        _out->digits[0] = '1';
        length = 1;
        ++carriedExponent;
      }
    }
    while (length > 0 && _out->digits[length - 1] == '0')
    {
      --length;
    }
    if (length == 0)
    {
      return;
    }
    _out->count = length;
    _out->exponent = (int)carriedExponent;
    return;
  }
  while (length > 0 && _out->digits[length - 1] == '0')
  {
    --length;
  }
  _out->count = length;
  _out->exponent = (int)exponent;
}
