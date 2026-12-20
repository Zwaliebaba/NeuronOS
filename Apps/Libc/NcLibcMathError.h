// NcLibcMathError.h — the tables of the error functions of math.h, which Build/MakeMathTables.py writes into
// MathErrorTables.c and MathError.c reads. No app includes it.
#pragma once

#include <stdint.h>

/// 2/sqrt(pi) as two doubles, high part first.
extern const double NcLibcErrorTwoOverRootPi[2];

/// ln 2 as three doubles, and as its first 32 bits and the rest; 1/ln 2.
extern const double NcLibcErrorLn2[3];
extern const double NcLibcErrorLn2Short[2];
extern const double NcLibcErrorInverseLn2;

/// The coefficients 1/n! of x^2 to x^16 of the exponential.
constexpr int NC_LIBC_ERROR_EXP_TERMS = 15;
extern const double NcLibcErrorExpCoefficients[NC_LIBC_ERROR_EXP_TERMS];

/// The centers k/8 of the error function's table are k = 0 to 32, and four doubles each: erf(k/8) as two, then
/// 2/sqrt(pi) exp(-(k/8)^2) as two.
constexpr int NC_LIBC_ERROR_ERF_STEPS = 32;
extern const double NcLibcErrorErfTable[4 * (NC_LIBC_ERROR_ERF_STEPS + 1)];

/// The centers k/8 of exp(x^2) erfc(x)'s table are k = 4 to 81, and two doubles each.
constexpr int NC_LIBC_ERROR_ERFCX_FIRST = 4;
constexpr int NC_LIBC_ERROR_ERFCX_LAST = 81;
extern const double NcLibcErrorErfcxTable[2 * (NC_LIBC_ERROR_ERFCX_LAST - NC_LIBC_ERROR_ERFCX_FIRST + 1)];
