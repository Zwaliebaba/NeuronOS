// MathFma.c — fmaf of math.h (stage 3): x * y + z rounded once to a float. Build/CheckMath.py holds it to MPFR on
// 20 million random inputs, spread over the exponents and a tenth of them special.
//
// The product of two floats has at most 48 bits and a range far inside a double's, so it is exact as a double. Adding
// the third is a sum of two doubles, and TwoSum has that sum exactly as two: the leading double and the error. The
// two are rounded to a float once, by way of a double made odd where the sum is not exactly it: a number of 53 bits
// rounded to odd and then to nearest at 24 bits or fewer is the number rounded to nearest, and that also holds when
// the float is subnormal or overflows.
//
// errno: EDOM when the result is not a number though no argument is (an infinity times zero, or two infinities that
// cancel), ERANGE when it is infinite and every argument is finite, and when it is zero or subnormal and not exact.
#include <errno.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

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

float fmaf(float _x, float _y, float _z)
{
  const double product = (double)_x * (double)_y;
  const double sum = product + (double)_z;
  const bool isAnyNan = _x != _x || _y != _y || _z != _z;
  const bool isAnyInfinite = (FloatBits(_x) & 0x7FFFFFFFu) == 0x7F800000u || (FloatBits(_y) & 0x7FFFFFFFu) == 0x7F800000u ||
                             (FloatBits(_z) & 0x7FFFFFFFu) == 0x7F800000u;
  if (sum != sum || isAnyInfinite)
  {
    // No error is left in an infinite or not-a-number sum, and its float is its own.
    if (sum != sum && !isAnyNan)
    {
      errno = EDOM;
    }
    return (float)sum;
  }
  // The error of the sum is exact, and the sum and the error do not overlap.
  const double virtualAddend = sum - product;
  const double error = (product - (sum - virtualAddend)) + ((double)_z - virtualAddend);
  uint64_t bits = DoubleBits(sum);
  if (error != 0.0 && (bits & 1u) == 0)
  {
    bits = (error > 0.0) == (sum > 0.0) ? bits + 1u : bits - 1u;
  }
  const float result = (float)DoubleFromBits(bits);
  const uint32_t resultMagnitude = FloatBits(result) & 0x7FFFFFFFu;
  if (resultMagnitude == 0x7F800000u)
  {
    errno = ERANGE;
  }
  else if (resultMagnitude < 0x00800000u && (error != 0.0 || (double)result != sum))
  {
    errno = ERANGE;
  }
  return result;
}
