// NcLibcMathGammaDouble.h — the tables of lgamma and tgamma for double, which Build/MakeMathTables.py writes into
// MathGammaDoubleTables.c and MathGammaDouble.c reads, beside those of NcLibcMathGamma.h. No app includes it.
#pragma once

#include <stdint.h>

/// The coefficients of z^1 to z^48 of ln Gamma(1+z), and of w^1 to w^48 of ln Gamma(2+w), as two doubles each.
constexpr int NC_LIBC_GAMMAD_SERIES_TERMS = 48;
extern const double NcLibcGammaDoubleAtOne[2 * NC_LIBC_GAMMAD_SERIES_TERMS];
extern const double NcLibcGammaDoubleAtTwo[2 * NC_LIBC_GAMMAD_SERIES_TERMS];

/// The zeros of ln |Gamma(x)| from -2 down to -17, of which there are 29, and for each 14 doubles: the zero as the sum of
/// three, the radius within which a series about it is used, and the coefficients of t^1 to t^5 of ln |Gamma(x0 + t)|
/// as two doubles each.
constexpr int NC_LIBC_GAMMAD_ZERO_COUNT = 29;
constexpr int NC_LIBC_GAMMAD_ZERO_STRIDE = 14;
constexpr int NC_LIBC_GAMMAD_ZERO_TERMS = 5;
extern const double NcLibcGammaDoubleZeros[NC_LIBC_GAMMAD_ZERO_COUNT * NC_LIBC_GAMMAD_ZERO_STRIDE];
