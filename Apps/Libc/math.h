// math.h — the library's (Design/Compiler.md, "The stages"). Stage 2b gave the routines whose result is exact or is one
// correctly rounded operation (Math.c); stage 3b gives the float mathematics, each function correctly rounded
// (MathTrigonometric.c, MathExponential.c, MathError.c, MathGamma.c, MathFma.c), and the double mathematics, each
// function within one unit in the last place and fma exact (the Math*Double.c files; ADR-024). sqrt and sqrtf are
// ordinary functions that set errno and then use the instruction, which is the built-in __nc_sqrt or __nc_sqrtf
// (NcLibc.h). The rounding mode is always to nearest, there are no exception flags, and math_errhandling is MATH_ERRNO:
// errno is set where C says an error occurs, and where it says one may, as glibc does (Math.c has the table).
#pragma once

#include <stddef.h>

#include "Nc/Nc.h"

#define HUGE_VAL ((double)(1.0f / 0.0f))
#define HUGE_VALF (1.0f / 0.0f)
#define HUGE_VALL ((long double)(1.0f / 0.0f))
#define INFINITY (1.0f / 0.0f)
#define NAN (0.0f / 0.0f)

// The same numbers as the platform the reference compiler runs on gives them.
#define FP_NAN 0
#define FP_INFINITE 1
#define FP_ZERO 2
#define FP_SUBNORMAL 3
#define FP_NORMAL 4

#define FP_ILOGB0 (-2147483647 - 1)
#define FP_ILOGBNAN (-2147483647 - 1)

#define MATH_ERRNO 1
#define MATH_ERREXCEPT 2
#define math_errhandling MATH_ERRNO

typedef float float_t;
typedef double double_t;

/// The classes of a number, and the sign of one, for the macros below, which choose between the two by size.
int NcLibcClassifyFloat(float _value);
int NcLibcClassifyDouble(double _value);
int NcLibcSignBitFloat(float _value);
int NcLibcSignBitDouble(double _value);
int NcLibcIsUnordered(double _left, double _right);
int NcLibcIsLessGreater(double _left, double _right);

#define fpclassify(x) (sizeof(x) == sizeof(float) ? NcLibcClassifyFloat((float)(x)) : NcLibcClassifyDouble((double)(x)))
#define isfinite(x) (fpclassify(x) >= FP_ZERO)
#define isinf(x) (fpclassify(x) == FP_INFINITE)
#define isnan(x) (fpclassify(x) == FP_NAN)
#define isnormal(x) (fpclassify(x) == FP_NORMAL)
#define signbit(x) (sizeof(x) == sizeof(float) ? NcLibcSignBitFloat((float)(x)) : NcLibcSignBitDouble((double)(x)))

// A comparison with a number that is not a number is false and raises nothing here, so these are the operators.
#define isgreater(x, y) ((x) > (y))
#define isgreaterequal(x, y) ((x) >= (y))
#define isless(x, y) ((x) < (y))
#define islessequal(x, y) ((x) <= (y))
#define islessgreater(x, y) NcLibcIsLessGreater((double)(x), (double)(y))
#define isunordered(x, y) NcLibcIsUnordered((double)(x), (double)(y))

/// The square root, correctly rounded: EDOM for a number below zero, and the instruction for the rest.
double sqrt(double _value);
float sqrtf(float _value);
long double sqrtl(long double _value);

double fabs(double _value);
float fabsf(float _value);
long double fabsl(long double _value);
double copysign(double _magnitude, double _sign);
float copysignf(float _magnitude, float _sign);
long double copysignl(long double _magnitude, long double _sign);

/// To an integer, in the direction the name says. `round` goes half away from zero, `roundeven`, `rint` and `nearbyint`
/// half to even.
double floor(double _value);
float floorf(float _value);
long double floorl(long double _value);
double ceil(double _value);
float ceilf(float _value);
long double ceill(long double _value);
double trunc(double _value);
float truncf(float _value);
long double truncl(long double _value);
double round(double _value);
float roundf(float _value);
long double roundl(long double _value);
double roundeven(double _value);
float roundevenf(float _value);
long double roundevenl(long double _value);
double rint(double _value);
float rintf(float _value);
long double rintl(long double _value);
double nearbyint(double _value);
float nearbyintf(float _value);
long double nearbyintl(long double _value);

/// To an integer type. A value outside the type's range gives its largest or smallest value, and not a number gives 0, as
/// the conversion of P-code does.
long lrint(double _value);
long lrintf(float _value);
long lrintl(long double _value);
long long llrint(double _value);
long long llrintf(float _value);
long long llrintl(long double _value);
long lround(double _value);
long lroundf(float _value);
long lroundl(long double _value);
long long llround(double _value);
long long llroundf(float _value);
long long llroundl(long double _value);

/// The remainders are exact. `remquo` gives the low three bits of the quotient, with its sign.
double fmod(double _left, double _right);
float fmodf(float _left, float _right);
long double fmodl(long double _left, long double _right);
double remainder(double _left, double _right);
float remainderf(float _left, float _right);
long double remainderl(long double _left, long double _right);
double remquo(double _left, double _right, int* _quotient);
float remquof(float _left, float _right, int* _quotient);
long double remquol(long double _left, long double _right, int* _quotient);

double modf(double _value, double* _whole);
float modff(float _value, float* _whole);
long double modfl(long double _value, long double* _whole);
double frexp(double _value, int* _exponent);
float frexpf(float _value, int* _exponent);
long double frexpl(long double _value, int* _exponent);
double ldexp(double _value, int _exponent);
float ldexpf(float _value, int _exponent);
long double ldexpl(long double _value, int _exponent);
double scalbn(double _value, int _exponent);
float scalbnf(float _value, int _exponent);
long double scalbnl(long double _value, int _exponent);
double scalbln(double _value, long _exponent);
float scalblnf(float _value, long _exponent);
long double scalblnl(long double _value, long _exponent);

int ilogb(double _value);
int ilogbf(float _value);
int ilogbl(long double _value);
double logb(double _value);
float logbf(float _value);
long double logbl(long double _value);

double nextafter(double _from, double _toward);
float nextafterf(float _from, float _toward);
long double nextafterl(long double _from, long double _toward);
double nexttoward(double _from, long double _toward);
float nexttowardf(float _from, long double _toward);
long double nexttowardl(long double _from, long double _toward);

double fmin(double _left, double _right);
float fminf(float _left, float _right);
long double fminl(long double _left, long double _right);
double fmax(double _left, double _right);
float fmaxf(float _left, float _right);
long double fmaxl(long double _left, long double _right);
double fdim(double _left, double _right);
float fdimf(float _left, float _right);
long double fdiml(long double _left, long double _right);

/// The exponentials, in float, correctly rounded. errno is ERANGE for an overflow and for a zero or subnormal result that is
/// not exact.
float expf(float _value);
float exp2f(float _value);
float expm1f(float _value);

/// The logarithms. errno is EDOM for an argument below zero (below -1 for log1p), and ERANGE where the result is an
/// infinity from a finite argument: log(0) and log1p(-1).
float logf(float _value);
float log2f(float _value);
float log10f(float _value);
float log1pf(float _value);

/// The hyperbolic functions and their inverses. errno is EDOM for acosh below 1 and for atanh beyond 1 and -1, and ERANGE
/// for an overflow, for atanh at 1 and -1, and for a zero or subnormal result that is not exact.
float sinhf(float _value);
float coshf(float _value);
float tanhf(float _value);
float asinhf(float _value);
float acoshf(float _value);
float atanhf(float _value);

/// The cube root, and the hypotenuse, which is infinity when either argument is, even if the other is not a number.
float cbrtf(float _value);
float hypotf(float _left, float _right);

/// The power, with the special cases of C23 F.10.4.5. errno is EDOM for a negative base and an exponent that is not an
/// integer, and ERANGE for an overflow, for a zero or subnormal result that is not exact, and for a pole: a zero to a negative
/// power.
float powf(float _base, float _exponent);

/// The trigonometric functions of float, each correctly rounded (MathTrigonometric.c). The arguments of the arc functions
/// are in -1 to 1, and atan2f gives the angle of the point (_x, _y) from -pi to pi.
float sinf(float _x);
float cosf(float _x);
float tanf(float _x);
float asinf(float _x);
float acosf(float _x);
float atanf(float _x);
float atan2f(float _y, float _x);

/// The error function and its complement, and the fused multiply-add, for float, each correctly rounded
/// (MathError.c). fmaf is _x * _y + _z rounded once.
float erff(float _x);
float erfcf(float _x);
float fmaf(float _x, float _y, float _z);

/// A quiet number that is not a number, whatever the string. The string is not read.
double nan(const char* _text);
float nanf(const char* _text);
long double nanl(const char* _text);

/// The logarithm of the absolute value of the gamma function and the gamma function itself, for float, each correctly
/// rounded (MathGamma.c). The gamma function is infinite at zero and not defined at a negative integer.
float lgammaf(float _x);
float tgammaf(float _x);

/// The trigonometric functions of double, each within one unit in the last place (MathTrigonometricDouble.c). The
/// arguments of the arc functions are in -1 to 1, and atan2 gives the angle of the point (_x, _y) from -pi to pi. errno is
/// EDOM for sin, cos and tan of an infinity and for asin and acos beyond 1 in magnitude, and ERANGE where the result is
/// zero or subnormal and not exact.
double sin(double _x);
double cos(double _x);
double tan(double _x);
double asin(double _x);
double acos(double _x);
double atan(double _x);
double atan2(double _y, double _x);
long double sinl(long double _x);
long double cosl(long double _x);
long double tanl(long double _x);
long double asinl(long double _x);
long double acosl(long double _x);
long double atanl(long double _x);
long double atan2l(long double _y, long double _x);
/// The exponentials, logarithms, powers and hyperbolic functions of double, each within one unit in the last place
/// (MathExponentialDouble.c, MathPowerDouble.c), with the special values of C23 Annex F. errno is EDOM for a result that is not
/// a number from numbers, and ERANGE for an infinity from finite numbers (an overflow or a pole) and for a zero or subnormal
/// result that is not exact. A long double function is the double one.
double exp(double _x);
double exp2(double _x);
double expm1(double _x);
double log(double _x);
double log2(double _x);
double log10(double _x);
double log1p(double _x);
double pow(double _base, double _exponent);
double cbrt(double _x);
double hypot(double _x, double _y);
double sinh(double _x);
double cosh(double _x);
double tanh(double _x);
double asinh(double _x);
double acosh(double _x);
double atanh(double _x);
long double expl(long double _x);
long double exp2l(long double _x);
long double expm1l(long double _x);
long double logl(long double _x);
long double log2l(long double _x);
long double log10l(long double _x);
long double log1pl(long double _x);
long double powl(long double _base, long double _exponent);
long double cbrtl(long double _x);
long double hypotl(long double _x, long double _y);
long double sinhl(long double _x);
long double coshl(long double _x);
long double tanhl(long double _x);
long double asinhl(long double _x);
long double acoshl(long double _x);
long double atanhl(long double _x);
/// The fused multiply-add for double: _x * _y + _z rounded once, correctly, whatever the arguments (MathFmaDouble.c).
double fma(double _x, double _y, double _z);
long double fmal(long double _x, long double _y, long double _z);

/// The error function and its complement for double, each within one unit in the last place (MathErrorDouble.c). errno
/// is ERANGE where the result is zero or subnormal and not exact.
double erf(double _x);
double erfc(double _x);
long double erfl(long double _x);
long double erfcl(long double _x);

/// The logarithm of the absolute value of the gamma function and the gamma function itself, for double, each within one
/// unit in the last place (MathGammaDouble.c). There is no signgam. lgamma is +infinity at zero and at a negative integer
/// and tgamma is infinite at +-0 and not defined at a negative integer.
double lgamma(double _x);
double tgamma(double _x);
long double lgammal(long double _x);
long double tgammal(long double _x);
