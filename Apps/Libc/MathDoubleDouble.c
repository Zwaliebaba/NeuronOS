// MathDoubleDouble.c — the double-double number of NcLibcMath.h: addition, multiplication, division and the square root
// to some 2^-100, and the one rounding of it to a float. A double-double is the sum of two doubles, and the operations
// are the published ones (error-free transformations of Knuth, Dekker and Veltkamp, and the accurate forms of
// Joldes, Muller and Popescu's "Tight and rigorous error bounds for basic building blocks of double-word arithmetic").
// There is no fused multiply-add here, because P-code has none: a product is split into halves by Veltkamp's method,
// which is exact with doubles of 53 bits and no fused operations, and the library's code is compiled so that the
// reference compiler fuses none either.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "NcLibc.h"
#include "NcLibcMath.h"

/// 2^27 + 1, which splits a double into a high half of 26 bits and a low half of 26 bits.
constexpr double NC_LIBC_MATH_SPLITTER = 134217729.0;

constexpr uint64_t NC_LIBC_MATH_EXPONENT_MASK = 0x7FF0000000000000ULL;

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

double NcLibcPowerOfTwo(int _exponent)
{
  return DoubleFromBits((uint64_t)(_exponent + 1023) << 52);
}

/// The sum of two doubles, exactly, in any order (Knuth).
NcLibcDd NcLibcDdSum(double _left, double _right)
{
  const double sum = _left + _right;
  const double virtualRight = sum - _left;
  const double error = (_left - (sum - virtualRight)) + (_right - virtualRight);
  return (NcLibcDd){sum, error};
}

/// The sum of two doubles, exactly, where the first is the larger in magnitude or the second is zero (Dekker).
static NcLibcDd FastSum(double _large, double _small)
{
  const double sum = _large + _small;
  return (NcLibcDd){sum, _small - (sum - _large)};
}

NcLibcDd NcLibcDdProduct(double _left, double _right)
{
  const double product = _left * _right;
  const double leftScaled = _left * NC_LIBC_MATH_SPLITTER;
  const double leftHigh = leftScaled - (leftScaled - _left);
  const double leftLow = _left - leftHigh;
  const double rightScaled = _right * NC_LIBC_MATH_SPLITTER;
  const double rightHigh = rightScaled - (rightScaled - _right);
  const double rightLow = _right - rightHigh;
  const double error = (((leftHigh * rightHigh - product) + leftHigh * rightLow) + leftLow * rightHigh) + leftLow * rightLow;
  return (NcLibcDd){product, error};
}

NcLibcDd NcLibcDdAdd(NcLibcDd _left, NcLibcDd _right)
{
  const NcLibcDd high = NcLibcDdSum(_left.high, _right.high);
  const NcLibcDd low = NcLibcDdSum(_left.low, _right.low);
  const NcLibcDd middle = FastSum(high.high, high.low + low.high);
  return FastSum(middle.high, middle.low + low.low);
}

NcLibcDd NcLibcDdSubtract(NcLibcDd _left, NcLibcDd _right)
{
  return NcLibcDdAdd(_left, (NcLibcDd){-_right.high, -_right.low});
}

NcLibcDd NcLibcDdMultiply(NcLibcDd _left, NcLibcDd _right)
{
  const NcLibcDd product = NcLibcDdProduct(_left.high, _right.high);
  return FastSum(product.high, product.low + (_left.high * _right.low + _left.low * _right.high));
}

NcLibcDd NcLibcDdMultiplyDouble(NcLibcDd _left, double _right)
{
  const NcLibcDd product = NcLibcDdProduct(_left.high, _right);
  return FastSum(product.high, product.low + _left.low * _right);
}

NcLibcDd NcLibcDdDivide(NcLibcDd _left, NcLibcDd _right)
{
  // Three quotients of 53 bits each, the remainder taken out after each.
  const double first = _left.high / _right.high;
  NcLibcDd remainder = NcLibcDdSubtract(_left, NcLibcDdMultiplyDouble(_right, first));
  const double second = remainder.high / _right.high;
  remainder = NcLibcDdSubtract(remainder, NcLibcDdMultiplyDouble(_right, second));
  const double third = remainder.high / _right.high;
  const NcLibcDd head = FastSum(first, second);
  return NcLibcDdAdd(head, (NcLibcDd){third, 0.0});
}

NcLibcDd NcLibcDdDivideDouble(NcLibcDd _left, double _right)
{
  return NcLibcDdDivide(_left, (NcLibcDd){_right, 0.0});
}

NcLibcDd NcLibcDdSqrt(NcLibcDd _value)
{
  // One Newton step from the root of the high half, whose square is taken exactly.
  const double root = __nc_sqrt(_value.high);
  const NcLibcDd square = NcLibcDdProduct(root, root);
  const double remainder = ((_value.high - square.high) - square.low) + _value.low;
  return FastSum(root, remainder / (2.0 * root));
}

NcLibcDd NcLibcDdScale(NcLibcDd _value, int _exponent)
{
  const double factor = NcLibcPowerOfTwo(_exponent);
  return (NcLibcDd){_value.high * factor, _value.low * factor};
}

double NcLibcFloatUnit(double _magnitude)
{
  return _magnitude < 0x1p-126 ? 0x1p-149 : DoubleFromBits(DoubleBits(_magnitude) & NC_LIBC_MATH_EXPONENT_MASK) * 0x1p-23;
}

float NcLibcDdToFloat(NcLibcDd _value)
{
  // Not a finite number, or zero: the conversion of the high half is the answer, and keeps a zero's sign.
  if (_value.high - _value.high != 0.0 || _value.high == 0.0)
  {
    return (float)_value.high;
  }
  const double sign = _value.high < 0.0 ? -1.0 : 1.0;
  const double magnitude = sign * _value.high;
  // Positive when the low half pushes away from zero.
  const double push = sign * _value.low;
  // The spacing of the floats at this magnitude: 2^-23 of its power of two, and 2^-149 below the normal numbers.
  const double unit = NcLibcFloatUnit(magnitude);
  // Exact: a power of two divides, and the quotient is below 2^24.
  const double scaled = magnitude / unit;
  const uint32_t whole = (uint32_t)scaled;
  const double fraction = scaled - (double)whole;
  // The low half is less than a unit in the last place of the high one, which is far less than the gap between a
  // fraction and a half unless the fraction is a half, and then only its sign decides, and zero goes to even.
  bool isRoundedUp;
  if (fraction == 0.5)
  {
    isRoundedUp = push > 0.0 || (push == 0.0 && (whole & 1u) != 0);
  }
  else
  {
    isRoundedUp = fraction > 0.5;
  }
  return (float)(sign * ((double)(whole + (isRoundedUp ? 1u : 0u)) * unit));
}
