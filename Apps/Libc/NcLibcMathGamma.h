// NcLibcMathGamma.h — the tables of lgammaf and tgammaf, which Build/MakeMathTables.py writes into MathGammaTables.c and
// MathGamma.c reads. No app includes it.
#pragma once

#include <stdint.h>

/// ln 2, pi and ln(2 pi)/2, each as two doubles, high part first.
extern const double NcLibcGammaLn2[2];
extern const double NcLibcGammaPi[2];
extern const double NcLibcGammaHalfLn2Pi[2];

/// ln(j/64) for j = 48 to 96, as two doubles each, high part first: the logarithm moves its argument to the nearest j/64.
constexpr int NC_LIBC_GAMMA_LOG_FIRST = 48;
constexpr int NC_LIBC_GAMMA_LOG_COUNT = 49;
extern const double NcLibcGammaLogTable[2 * NC_LIBC_GAMMA_LOG_COUNT];

/// 1/(2k+1) for k = 1 to 7, as two doubles each: the series of the arctangent-hyperbolic.
constexpr int NC_LIBC_GAMMA_ATANH_TERMS = 7;
extern const double NcLibcGammaAtanhCoefficients[2 * NC_LIBC_GAMMA_ATANH_TERMS];

/// B_2k / (2k (2k-1)) for k = 1 to 17, as two doubles each: the coefficients of 1/x^(2k-1) in Stirling's series.
constexpr int NC_LIBC_GAMMA_STIRLING_TERMS = 17;
extern const double NcLibcGammaStirling[2 * NC_LIBC_GAMMA_STIRLING_TERMS];

/// The coefficients c_0 to c_34 of 1/Gamma(1+z), as two doubles each.
constexpr int NC_LIBC_GAMMA_RECIPROCAL_TERMS = 34;
extern const double NcLibcGammaReciprocal[2 * (NC_LIBC_GAMMA_RECIPROCAL_TERMS + 1)];

/// (-1)^k / (2k+1)! for k = 1 to 17, as two doubles each: the sine's series after its first term.
constexpr int NC_LIBC_GAMMA_SINE_TERMS = 17;
extern const double NcLibcGammaSine[2 * NC_LIBC_GAMMA_SINE_TERMS];
