// NcLibcMathExponentialDouble.h — the tables of the double exponentials, logarithms and their kin (MathExponentialDouble.c,
// MathPowerDouble.c), which MathExponentialDoubleTables.c holds and Build/MakeMathTables.py writes. No app includes it.
#pragma once

#include "NcLibcMath.h"

/// 2^(j/128), j = 0 to 127, as a double-double.
constexpr int NC_LIBC_EXPD_POWER_COUNT = 128;

/// The logarithm table covers the mantissas in [1/sqrt 2, sqrt 2) in steps of 1/128: i = floor(128 t) from 90 to 181.
constexpr int NC_LIBC_EXPD_LOG_FIRST = 90;
constexpr int NC_LIBC_EXPD_LOG_COUNT = 92;

constexpr int NC_LIBC_EXPD_EXPM1_TERMS = 14;
constexpr int NC_LIBC_EXPD_EXP2_TERMS = 6;
constexpr int NC_LIBC_EXPD_LOG_TERMS = 10;

typedef struct NcLibcExpdLogEntry NcLibcExpdLogEntry;

struct NcLibcExpdLogEntry
{
  /// A double near 1 / (the middle of the interval).
  double reciprocal;
  /// -ln(reciprocal).
  NcLibcDd negativeLog;
};

extern const NcLibcDd NcLibcExpdPowers[NC_LIBC_EXPD_POWER_COUNT];
extern const NcLibcExpdLogEntry NcLibcExpdLogTable[NC_LIBC_EXPD_LOG_COUNT];
/// 128 / ln 2; ln 2 / 128 as its first 35 bits; the double nearest the rest.
extern const double NcLibcExpdReduction[3];
/// 1/k! for k = 2 to 15.
extern const double NcLibcExpdExpm1Coefficients[NC_LIBC_EXPD_EXPM1_TERMS];
/// (ln 2)^k / k! for k = 1 to 6.
extern const double NcLibcExpdExp2Coefficients[NC_LIBC_EXPD_EXP2_TERMS];
/// (-1)^(i+1) / i for i = 3 to 12.
extern const double NcLibcExpdLogCoefficients[NC_LIBC_EXPD_LOG_TERMS];

/// ln(_value) for a finite positive value, as a double-double good to some 2^-75 of the result, which keeps its relative
/// accuracy near 1 (MathExponentialDouble.c).
NcLibcDd NcLibcExpdLogPositive(double _value);

/// exp(_high + _low) as `result` * 2^`*_scale`, with `result` near 1 and good to 2^-60. The sum is normalized and |_high| is
/// at most 746.
NcLibcDd NcLibcExpdExpDd(double _high, double _low, int* _scale);

/// `_value` * 2^`_scale` rounded once to a double: a subnormal result is rounded from the whole of the double-double, and an
/// overflow is infinity. The value is near 1 and normalized.
double NcLibcExpdScale(NcLibcDd _value, int _scale);
