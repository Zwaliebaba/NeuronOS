// NcLibcMath.h — what the library's mathematics files share, and no app includes: the double-double number, the
// operations on it, and the constants that need more than a double.
//
// A double-double is the unevaluated sum of two doubles, `high` + `low`, with `low` at most half a unit in the last place
// of `high`: some 106 bits. The functions that return a correctly rounded float compute most inputs in a double with a
// stated error, and fall back to a double-double where that error could change the rounding of the float. Every
// operation below is within 2^-100 of the exact result, relative, and none looks at the rounding mode (it is always to
// nearest), sets errno or raises anything. A value is finite and in range: they do not test for infinity or NaN.
#pragma once

#include <stdint.h>

typedef struct NcLibcDd NcLibcDd;

struct NcLibcDd
{
  double high;
  double low;
};

/// The constants in NcLibcMathConstants, which MathTables.c holds and Build/MakeMathTables.py writes.
constexpr int NC_LIBC_MATH_LN2 = 0; // ln 2
/// ln 2 again, `high` its first 40 bits so that an integer of up to 12 bits times it is exact, and `low` the rest.
constexpr int NC_LIBC_MATH_LN2_SPLIT = 1;
constexpr int NC_LIBC_MATH_LOG2E = 2;  // 1 / ln 2
constexpr int NC_LIBC_MATH_LOG10E = 3; // 1 / ln 10
constexpr int NC_LIBC_MATH_CONSTANT_COUNT = 4;

extern const NcLibcDd NcLibcMathConstants[NC_LIBC_MATH_CONSTANT_COUNT];

/// ln 2 and 1 / ln 2 as 256-bit fixed-point numbers of 192 fractional bits, in eight 32-bit limbs, least significant first,
/// for MathExtendedPrecision.c.
extern const uint32_t NcLibcMathBigLn2[8];
extern const uint32_t NcLibcMathBigLog2e[8];

/// a^y rounded to a float, for a float a > 0 and y that are not 1 and 0, with a relative error below 2^-140 that is
/// checked against a band of 2^-135 (MathExtendedPrecision.c). |y log2 a| is below 160.
float NcLibcPowerExtended(double _a, double _y);

/// The exact sum, and the exact product, of two doubles, as a double-double. The product splits each factor into halves
/// of 26 bits, so it is exact only where no factor is near the top of the exponent range: below 2^996 in magnitude.
NcLibcDd NcLibcDdSum(double _left, double _right);
NcLibcDd NcLibcDdProduct(double _left, double _right);

NcLibcDd NcLibcDdAdd(NcLibcDd _left, NcLibcDd _right);
NcLibcDd NcLibcDdSubtract(NcLibcDd _left, NcLibcDd _right);
NcLibcDd NcLibcDdMultiply(NcLibcDd _left, NcLibcDd _right);
NcLibcDd NcLibcDdMultiplyDouble(NcLibcDd _left, double _right);
NcLibcDd NcLibcDdDivide(NcLibcDd _left, NcLibcDd _right);
NcLibcDd NcLibcDdDivideDouble(NcLibcDd _left, double _right);

/// The square root of a positive value.
NcLibcDd NcLibcDdSqrt(NcLibcDd _value);

/// The value times 2^`_exponent`, which is exact. The exponent is within 1000 and the result stays in the range of a
/// double.
NcLibcDd NcLibcDdScale(NcLibcDd _value, int _exponent);

/// The float nearest the value, ties to even, rounded once from the whole of it, subnormal results included. A value too
/// large for a float is infinity. The value is normalized, so that `low` cannot carry it across a midpoint that `high`
/// is not on.
float NcLibcDdToFloat(NcLibcDd _value);

/// The spacing of the floats at a positive magnitude, as a double: 2^-23 of the power of two it is at least, and 2^-149
/// below the normal numbers. A magnitude within the range of a double.
double NcLibcFloatUnit(double _magnitude);

/// 2^`_exponent`, from -1022 to 1023.
double NcLibcPowerOfTwo(int _exponent);
