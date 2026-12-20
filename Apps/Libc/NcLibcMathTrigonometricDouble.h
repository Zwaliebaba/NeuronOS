// NcLibcMathTrigonometricDouble.h — the tables of the double trigonometric functions of math.h, which
// Build/MakeMathTables.py writes into MathTrigonometricDoubleTables.c and MathTrigonometricDouble.c reads. No app
// includes it.
#pragma once

#include <stdint.h>

/// 2/pi as 32-bit words, most significant first: word 0 is the integer part, which is zero, and word w holds the bits of
/// weight 2^-(32w-31) down to 2^-(32w). Enough words for every exponent of a double and 190 bits beyond.
constexpr int NC_LIBC_TRIG_DOUBLE_TWO_OVER_PI_WORDS = 40;
extern const uint32_t NcLibcTrigDoubleTwoOverPiWords[NC_LIBC_TRIG_DOUBLE_TWO_OVER_PI_WORDS];

/// pi/2 in four parts: three of 33 significant bits and the rest as a double.
extern const double NcLibcTrigDoubleHalfPiParts[4];

/// pi, pi/2, pi/4 and 3pi/4, each the double nearest to it.
extern const double NcLibcTrigDoublePi[4];

/// sin(k/32) and cos(k/32) for k = 8 to 25, each as two doubles, high part first: sin high, sin low, cos high, cos low.
constexpr int NC_LIBC_TRIG_DOUBLE_TABLE_FIRST = 8;
constexpr int NC_LIBC_TRIG_DOUBLE_TABLE_LAST = 25;
extern const double NcLibcTrigDoubleSineCosineTable[4 * (NC_LIBC_TRIG_DOUBLE_TABLE_LAST - NC_LIBC_TRIG_DOUBLE_TABLE_FIRST + 1)];
