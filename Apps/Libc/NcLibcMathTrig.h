// NcLibcMathTrig.h — the tables of the trigonometric functions of math.h, which Build/MakeMathTables.py writes into
// MathTrigTables.c and MathTrigonometric.c reads. No app includes it.
#pragma once

#include <stdint.h>

/// 2/pi as 32-bit words, most significant first: word 0 is the integer part, which is zero, and word w holds the bits of
/// weight 2^-(32w-31) down to 2^-(32w). Enough words for every exponent of a float.
constexpr int NC_LIBC_TRIG_TWO_OVER_PI_WORDS = 11;
extern const uint32_t NcLibcTrigTwoOverPiWords[NC_LIBC_TRIG_TWO_OVER_PI_WORDS];

/// pi/2 in three parts: two of 33 significant bits and the rest as a double.
extern const double NcLibcTrigHalfPiParts[3];
extern const double NcLibcTrigTwoOverPi;

/// pi and pi/2 as the sum of two doubles, high part first, and the floats nearest to pi, pi/2, pi/4 and 3pi/4.
extern const double NcLibcTrigPi[2];
extern const double NcLibcTrigHalfPi[2];
extern const float NcLibcTrigPiFloats[4];

/// The Taylor coefficients of the sine (x^3 to x^15), the cosine (x^2 to x^16) and the arctangent (x^3 to x^13).
constexpr int NC_LIBC_TRIG_SINE_TERMS = 7;
constexpr int NC_LIBC_TRIG_COSINE_TERMS = 8;
constexpr int NC_LIBC_TRIG_ARCTANGENT_TERMS = 6;
extern const double NcLibcTrigSineCoefficients[NC_LIBC_TRIG_SINE_TERMS];
extern const double NcLibcTrigCosineCoefficients[NC_LIBC_TRIG_COSINE_TERMS];
extern const double NcLibcTrigArctangentCoefficients[NC_LIBC_TRIG_ARCTANGENT_TERMS];

/// arctan(k/8) for k = 0 to 8, each as two doubles, high part first.
constexpr int NC_LIBC_TRIG_ARCTANGENT_STEPS = 8;
extern const double NcLibcTrigArctangentTable[2 * (NC_LIBC_TRIG_ARCTANGENT_STEPS + 1)];
