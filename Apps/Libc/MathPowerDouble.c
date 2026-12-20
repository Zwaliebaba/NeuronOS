// MathPowerDouble.c — pow of math.h, in double, within one unit in the last place (ulp) of the exact value, with the special
// values of C23 Annex F.10.4.5 exact.
//
// For a finite positive x and finite y, x^y = exp(y ln x). The logarithm is the double-double of MathExponentialDouble.c,
// ln x = L + dL with |dL| <= 2^-75 |L| near x = 1 (the series alone) and an absolute 2^-76 elsewhere (the table, where |L| is at
// least 0.0055). y L is formed as a double-double (2^-100), and exp of it is the exponential's reduction with the low half
// added to the remainder, which is within 2^-60 (MathExponentialDouble.c). The error of the result, relative, is therefore
// the sum of
//   - the absolute error of y ln x, which is |y| |dL|. |y L| is at most 746 for a result that does not overflow or underflow.
//     Near 1 (|x - 1| <= 0.0056) dL is the rounding of the series' tail, at most 2^-52 (|L|^3 / 3) < 2^-53.6 |L|^3, so
//     |y dL| <= 746 * 2^-53.6 * 0.0056^2 < 2^-58.5. Away from 1 |L| is at least 0.0055 and so |y| <= 746 / 0.0055 < 2^17.1,
//     and dL is below 2^-76 (the tail's rounding and the double-double sums), which gives |y dL| < 2^-58.9;
//   - the exponential's own 2^-60 and the product's 2^-100.
// All three together are under 2^-57, 0.06 ulp, so with the one rounding of the result it is within 0.56 ulp (measured: 0.51). That is the
// bound over the whole range, including |y L| up to the thresholds, where the result is scaled by 2^m exactly (a rounding
// only for a subnormal result, and that one is rounded once from the double-double, MathExponentialDouble.c).
//
// A result that is a double is returned exactly: the error being 0.06 ulp, the double nearest is the exact one. That includes
// pow(2, 10), pow(4, 0.5), pow(x, 1) and pow(x, 2) where x^2 fits, and the powers of ten that are doubles.
//
// errno: EDOM for a negative finite x and a finite y that is not an integer; ERANGE for an infinity from finite arguments
// (an overflow, and the pole of zero to a negative power) and for a zero or subnormal result that is not exact. A subnormal
// result is exact where x is a power of two and the exponent makes an integer power of it, or where x = M 2^a with M odd and
// y a small positive integer with M^y below 2^53 and a y no less than -1074. (An exact subnormal power of a number that is a
// perfect power with a fractional exponent, such as (9 2^-420)^2.5, is also exact and is reported as an underflow here.)
#include <errno.h>
#include <float.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "NcLibc.h"
#include "NcLibcMath.h"
#include "NcLibcMathExponentialDouble.h"

static uint64_t DoubleBits(double _value)
{
  uint64_t bits;
  memcpy(&bits, &_value, sizeof bits);
  return bits;
}

static double Abs(double _value)
{
  return _value < 0.0 ? -_value : 0.0 + _value;
}

/// Whether a finite or infinite number is a whole number.
static bool IsInteger(double _value)
{
  const double magnitude = Abs(_value);
  if (magnitude >= 0x1p52)
  {
    return true;
  }
  return (magnitude + 0x1p52) - 0x1p52 == magnitude;
}

/// Whether a number is an odd whole number: none from 2^53 up is.
static bool IsOddInteger(double _value)
{
  const double magnitude = Abs(_value);
  return magnitude < 0x1p53 && IsInteger(magnitude) && !IsInteger(magnitude * 0.5);
}

/// Whether the exact power of x is a subnormal double, for a result that rounded to one: x^y with x = M 2^a, M odd.
static bool IsExactSubnormalPower(double _magnitude, double _exponent)
{
  const uint64_t bits = DoubleBits(_magnitude);
  const int field = (int)((bits >> 52) & 0x7FF);
  uint64_t mantissa = bits & 0x000FFFFFFFFFFFFFULL;
  int exponent = -1074;
  if (field != 0)
  {
    mantissa |= 0x0010000000000000ULL;
    exponent = field - 1075;
  }
  while ((mantissa & 1u) == 0)
  {
    mantissa >>= 1;
    ++exponent;
  }
  if (mantissa == 1)
  {
    // A power of two: 2^(a y) is exact when a y is a whole number, whose double-double product tells.
    const double a = (double)exponent;
    const double high = a * _exponent;
    const NcLibcDd product = NcLibcDdProduct(a, _exponent);
    return product.low == 0.0 && IsInteger(high) && high >= -1074.0;
  }
  if (!IsInteger(_exponent) || _exponent < 1.0 || _exponent > 64.0)
  {
    return false;
  }
  // M^y below 2^53, or it has too many bits for a subnormal.
  uint64_t power = 1;
  for (int count = 0; count < (int)_exponent; ++count)
  {
    if (power > (0x0020000000000000ULL / mantissa))
    {
      return false;
    }
    power *= mantissa;
  }
  return (double)exponent * _exponent >= -1074.0;
}

double pow(double _x, double _y)
{
  if (_y == 0.0 || _x == 1.0)
  {
    return 1.0;
  }
  if (_x != _x || _y != _y)
  {
    return NAN;
  }
  const double magnitude = Abs(_x);
  const bool yIsInteger = IsInteger(_y);
  const bool yIsOdd = IsOddInteger(_y);
  if (Abs(_y) > DBL_MAX)
  {
    if (magnitude == 1.0)
    {
      return 1.0;
    }
    return ((magnitude > 1.0) == (_y > 0.0)) ? INFINITY : 0.0;
  }
  const bool xIsNegative = (DoubleBits(_x) >> 63) != 0;
  if (magnitude > DBL_MAX)
  {
    const bool isNegative = xIsNegative && yIsOdd;
    if (_y > 0.0)
    {
      return isNegative ? -INFINITY : INFINITY;
    }
    return isNegative ? -0.0 : 0.0;
  }
  if (_x == 0.0)
  {
    const bool isNegative = xIsNegative && yIsOdd;
    if (_y < 0.0)
    {
      errno = ERANGE;
      return isNegative ? -INFINITY : INFINITY;
    }
    return isNegative ? -0.0 : 0.0;
  }
  if (xIsNegative && !yIsInteger)
  {
    errno = EDOM;
    return NAN;
  }
  const bool isNegative = xIsNegative && yIsOdd;
  if (magnitude == 1.0)
  {
    return isNegative ? -1.0 : 1.0;
  }
  if (Abs(_y) > 0x1p100)
  {
    // |y ln x| is at least 2^47 whichever way: an overflow or an underflow, and y is even.
    errno = ERANGE;
    return ((magnitude > 1.0) == (_y > 0.0)) ? INFINITY : 0.0;
  }
  const NcLibcDd product = NcLibcDdMultiplyDouble(NcLibcExpdLogPositive(magnitude), _y);
  double result;
  if (product.high > 710.0)
  {
    result = INFINITY;
  }
  else if (product.high < -746.0)
  {
    result = 0.0;
  }
  else
  {
    int scale;
    const NcLibcDd value = NcLibcExpdExpDd(product.high, product.low, &scale);
    result = NcLibcExpdScale(value, scale);
  }
  if (result > DBL_MAX || result == 0.0 || (result < DBL_MIN && !IsExactSubnormalPower(magnitude, _y)))
  {
    errno = ERANGE;
  }
  return isNegative ? -result : result;
}

long double powl(long double _x, long double _y)
{
  return pow(_x, _y);
}
