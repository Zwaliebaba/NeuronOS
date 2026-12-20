// Apps/CompilerTests/MathErrno.c
//
// What the routines of math.h set errno to, and the square root's domain error (stage 3). A line is the call, what it
// returned (`nan` for a number that is not a number, whose sign differs from one machine to the next) and what errno
// is afterwards, cleared before each call; the first line is whether math_errhandling has MATH_ERRNO (the reference's
// has MATH_ERREXCEPT as well, which this library does not, so that bit is not printed). Where C says an error occurs
// (the square root of a number below zero) the library does as C asks; where it says one may, the library does what
// glibc 2.39 does, which is the reference compiler's library: a domain error for fmod and remainder of a zero divisor
// or an infinite dividend and for ilogb of 0, an infinity or not a number; a range error for a scaling whose result is
// infinite or zero from a finite number that is not zero, for a neighbor that is infinite, or zero or subnormal where
// the number it came from was not zero, and for an infinite fdim of finite numbers; and nothing for remquo, logb, and the
// conversions to integers. An exact result is never an error. The values come from the reference as well, so that a
// line is kept only where the two agree.
//
// What is left out: the forms for long double, since the reference compiles `long double` as a double while its
// library's are of 80 bits; nexttoward and nexttowardf, whose second argument is one; the values of lrint, lround,
// llrint and llround outside the range of their type, which C leaves open and glibc does not saturate; and the
// quotient remquo gives, of which only three bits are fixed. The known-answer tests of NccCoreTests (MathErrorTests)
// have the forms for long double and nexttoward. The arguments go through a function the optimizer cannot see through,
// so that the reference makes each call as a program does, instead of folding it without errno.
//
// expect status: 0
// expect output: 1
// expect output: sqrt(D(-1.0)) nan 33
// expect output: sqrt(D(-INFINITY)) nan 33
// expect output: sqrt(D(-5e-324)) nan 33
// expect output: sqrt(D(-0.0)) -0x0p+0 0
// expect output: sqrt(D(NAN)) nan 0
// expect output: sqrt(D(0.0)) 0x0p+0 0
// expect output: sqrt(D(INFINITY)) inf 0
// expect output: sqrt(D(4.0)) 0x1p+1 0
// expect output: sqrt(D(2.0)) 0x1.6a09e667f3bcdp+0 0
// expect output: sqrtf(F(-1.0f)) nan 33
// expect output: sqrtf(F(-INFINITY)) nan 33
// expect output: sqrtf(F(-1e-45f)) nan 33
// expect output: sqrtf(F(-0.0f)) -0x0p+0 0
// expect output: sqrtf(F(NAN)) nan 0
// expect output: sqrtf(F(0.0f)) 0x0p+0 0
// expect output: sqrtf(F(INFINITY)) inf 0
// expect output: sqrtf(F(2.0f)) 0x1.6a09e6p+0 0
// expect output: fmod(D(1.0), D(0.0)) nan 33
// expect output: fmod(D(0.0), D(0.0)) nan 33
// expect output: fmod(D(INFINITY), D(1.0)) nan 33
// expect output: fmod(D(-INFINITY), D(1.0)) nan 33
// expect output: fmod(D(NAN), D(1.0)) nan 0
// expect output: fmod(D(1.0), D(NAN)) nan 0
// expect output: fmod(D(NAN), D(0.0)) nan 0
// expect output: fmod(D(INFINITY), D(NAN)) nan 0
// expect output: fmod(D(1.0), D(INFINITY)) 0x1p+0 0
// expect output: fmod(D(5.0), D(3.0)) 0x1p+1 0
// expect output: fmod(D(-5.0), D(3.0)) -0x1p+1 0
// expect output: fmod(D(0.0), D(3.0)) 0x0p+0 0
// expect output: fmodf(F(1.0f), F(0.0f)) nan 33
// expect output: fmodf(F(INFINITY), F(1.0f)) nan 33
// expect output: fmodf(F(NAN), F(1.0f)) nan 0
// expect output: fmodf(F(5.5f), F(2.0f)) 0x1.8p+0 0
// expect output: remainder(D(1.0), D(0.0)) nan 33
// expect output: remainder(D(0.0), D(0.0)) nan 33
// expect output: remainder(D(INFINITY), D(1.0)) nan 33
// expect output: remainder(D(-INFINITY), D(1.0)) nan 33
// expect output: remainder(D(NAN), D(1.0)) nan 0
// expect output: remainder(D(1.0), D(NAN)) nan 0
// expect output: remainder(D(1.0), D(INFINITY)) 0x1p+0 0
// expect output: remainder(D(5.0), D(3.0)) -0x1p+0 0
// expect output: remainder(D(0.0), D(3.0)) 0x0p+0 0
// expect output: remainderf(F(1.0f), F(0.0f)) nan 33
// expect output: remainderf(F(INFINITY), F(1.0f)) nan 33
// expect output: remainderf(F(NAN), F(1.0f)) nan 0
// expect output: remainderf(F(5.5f), F(2.0f)) -0x1p-1 0
// expect output: remquo(D(1.0), D(0.0), &quotient) nan 0
// expect output: remquo(D(INFINITY), D(1.0), &quotient) nan 0
// expect output: remquo(D(NAN), D(1.0), &quotient) nan 0
// expect output: remquo(D(5.0), D(3.0), &quotient) -0x1p+0 0
// expect output: remquof(F(1.0f), F(0.0f), &quotient) nan 0
// expect output: remquof(F(INFINITY), F(1.0f), &quotient) nan 0
// expect output: ldexp(D(DBL_MAX), 1) inf 34
// expect output: ldexp(D(-DBL_MAX), 1) -inf 34
// expect output: ldexp(D(1.0), 2000) inf 34
// expect output: ldexp(D(1.0), -2000) 0x0p+0 34
// expect output: ldexp(D(1.0), -1075) 0x0p+0 34
// expect output: ldexp(D(0.5), -1074) 0x0p+0 34
// expect output: ldexp(D(-0.5), -1074) -0x0p+0 34
// expect output: ldexp(D(5e-324), -1) 0x0p+0 34
// expect output: ldexp(D(1.0), -1074) 0x0.0000000000001p-1022 0
// expect output: ldexp(D(0.75), -1074) 0x0.0000000000001p-1022 0
// expect output: ldexp(D(3.0), -1075) 0x0.0000000000002p-1022 0
// expect output: ldexp(D(DBL_MIN), -1) 0x0.8p-1022 0
// expect output: ldexp(D(1.0000000000000002), -1074) 0x0.0000000000001p-1022 0
// expect output: ldexp(D(DBL_MAX), 0) 0x1.fffffffffffffp+1023 0
// expect output: ldexp(D(0.0), 5000) 0x0p+0 0
// expect output: ldexp(D(-0.0), -5000) -0x0p+0 0
// expect output: ldexp(D(INFINITY), 5) inf 0
// expect output: ldexp(D(-INFINITY), -5) -inf 0
// expect output: ldexp(D(NAN), 5) nan 0
// expect output: ldexp(D(1.5), 10) 0x1.8p+10 0
// expect output: scalbn(D(DBL_MAX), 1) inf 34
// expect output: scalbn(D(1.0), -2000) 0x0p+0 34
// expect output: scalbn(D(0.5), -1074) 0x0p+0 34
// expect output: scalbn(D(0.75), -1074) 0x0.0000000000001p-1022 0
// expect output: scalbn(D(0.0), 3) 0x0p+0 0
// expect output: scalbn(D(INFINITY), 3) inf 0
// expect output: scalbln(D(DBL_MAX), 1) inf 34
// expect output: scalbln(D(1.0), -2000) 0x0p+0 34
// expect output: scalbln(D(1.0), 5000000000L) inf 34
// expect output: scalbln(D(1.0), -5000000000L) 0x0p+0 34
// expect output: scalbln(D(0.5), -1074) 0x0p+0 34
// expect output: scalbln(D(0.75), -1074) 0x0.0000000000001p-1022 0
// expect output: scalbln(D(NAN), 3) nan 0
// expect output: ldexpf(F(FLT_MAX), 1) inf 34
// expect output: ldexpf(F(-FLT_MAX), 1) -inf 34
// expect output: ldexpf(F(1.0f), 200) inf 34
// expect output: ldexpf(F(1.0f), -200) 0x0p+0 34
// expect output: ldexpf(F(1.0f), -149) 0x1p-149 0
// expect output: ldexpf(F(0.5f), -149) 0x0p+0 34
// expect output: ldexpf(F(0.75f), -149) 0x1p-149 0
// expect output: ldexpf(F(1e-45f), -1) 0x0p+0 34
// expect output: ldexpf(F(FLT_MIN), -1) 0x1p-127 0
// expect output: ldexpf(F(1.5f), 4) 0x1.8p+4 0
// expect output: ldexpf(F(0.0f), 500) 0x0p+0 0
// expect output: ldexpf(F(INFINITY), 5) inf 0
// expect output: ldexpf(F(NAN), 5) nan 0
// expect output: scalbnf(F(FLT_MAX), 1) inf 34
// expect output: scalbnf(F(1.0f), -200) 0x0p+0 34
// expect output: scalbnf(F(0.5f), -149) 0x0p+0 34
// expect output: scalbnf(F(0.75f), -149) 0x1p-149 0
// expect output: scalbnf(F(1.0f), 3) 0x1p+3 0
// expect output: scalblnf(F(FLT_MAX), 1) inf 34
// expect output: scalblnf(F(1.0f), -200) 0x0p+0 34
// expect output: scalblnf(F(0.5f), -149) 0x0p+0 34
// expect output: scalblnf(F(0.75f), -149) 0x1p-149 0
// expect output: scalblnf(F(1.0f), 3) 0x1p+3 0
// expect output: ilogb(D(0.0)) -2147483648 33
// expect output: ilogb(D(-0.0)) -2147483648 33
// expect output: ilogb(D(INFINITY)) 2147483647 33
// expect output: ilogb(D(-INFINITY)) 2147483647 33
// expect output: ilogb(D(NAN)) -2147483648 33
// expect output: ilogb(D(1.0)) 0 0
// expect output: ilogb(D(5e-324)) -1074 0
// expect output: ilogb(D(1e300)) 996 0
// expect output: ilogbf(F(0.0f)) -2147483648 33
// expect output: ilogbf(F(INFINITY)) 2147483647 33
// expect output: ilogbf(F(NAN)) -2147483648 33
// expect output: ilogbf(F(8.0f)) 3 0
// expect output: ilogbf(F(1e-45f)) -149 0
// expect output: logb(D(0.0)) -inf 0
// expect output: logb(D(-0.0)) -inf 0
// expect output: logb(D(INFINITY)) inf 0
// expect output: logb(D(-INFINITY)) inf 0
// expect output: logb(D(NAN)) nan 0
// expect output: logb(D(1.0)) 0x0p+0 0
// expect output: logb(D(5e-324)) -0x1.0c8p+10 0
// expect output: logbf(F(0.0f)) -inf 0
// expect output: logbf(F(INFINITY)) inf 0
// expect output: logbf(F(NAN)) nan 0
// expect output: logbf(F(12.0f)) 0x1.8p+1 0
// expect output: nextafter(D(DBL_MAX), D(INFINITY)) inf 34
// expect output: nextafter(D(-DBL_MAX), D(-INFINITY)) -inf 34
// expect output: nextafter(D(INFINITY), D(0.0)) 0x1.fffffffffffffp+1023 0
// expect output: nextafter(D(-INFINITY), D(0.0)) -0x1.fffffffffffffp+1023 0
// expect output: nextafter(D(INFINITY), D(INFINITY)) inf 0
// expect output: nextafter(D(5e-324), D(0.0)) 0x0p+0 34
// expect output: nextafter(D(-5e-324), D(0.0)) -0x0p+0 34
// expect output: nextafter(D(5e-324), D(1.0)) 0x0.0000000000002p-1022 34
// expect output: nextafter(D(1e-310), D(0.0)) 0x0.012688b70e62ap-1022 34
// expect output: nextafter(D(1e-310), D(1.0)) 0x0.012688b70e62cp-1022 34
// expect output: nextafter(D(DBL_MIN), D(0.0)) 0x0.fffffffffffffp-1022 34
// expect output: nextafter(D(-DBL_MIN), D(0.0)) -0x0.fffffffffffffp-1022 34
// expect output: nextafter(D(DBL_MIN), D(1.0)) 0x1.0000000000001p-1022 0
// expect output: nextafter(D(-DBL_MIN), D(-1.0)) -0x1.0000000000001p-1022 0
// expect output: nextafter(D(0.0), D(1.0)) 0x0.0000000000001p-1022 0
// expect output: nextafter(D(-0.0), D(-1.0)) -0x0.0000000000001p-1022 0
// expect output: nextafter(D(0.0), D(0.0)) 0x0p+0 0
// expect output: nextafter(D(0.0), D(NAN)) nan 0
// expect output: nextafter(D(NAN), D(1.0)) nan 0
// expect output: nextafter(D(1.0), D(2.0)) 0x1.0000000000001p+0 0
// expect output: nextafter(D(1.0), D(1.0)) 0x1p+0 0
// expect output: nextafter(D(1.0), D(0.0)) 0x1.fffffffffffffp-1 0
// expect output: nextafter(D(DBL_MAX), D(0.0)) 0x1.ffffffffffffep+1023 0
// expect output: nextafterf(F(FLT_MAX), F(INFINITY)) inf 34
// expect output: nextafterf(F(-FLT_MAX), F(-INFINITY)) -inf 34
// expect output: nextafterf(F(INFINITY), F(0.0f)) 0x1.fffffep+127 0
// expect output: nextafterf(F(1e-45f), F(0.0f)) 0x0p+0 34
// expect output: nextafterf(F(1e-45f), F(1.0f)) 0x1p-148 34
// expect output: nextafterf(F(1e-40f), F(0.0f)) 0x1.16c1p-133 34
// expect output: nextafterf(F(FLT_MIN), F(0.0f)) 0x1.fffffcp-127 34
// expect output: nextafterf(F(-FLT_MIN), F(0.0f)) -0x1.fffffcp-127 34
// expect output: nextafterf(F(FLT_MIN), F(1.0f)) 0x1.000002p-126 0
// expect output: nextafterf(F(0.0f), F(1.0f)) 0x1p-149 0
// expect output: nextafterf(F(0.0f), F(-1.0f)) -0x1p-149 0
// expect output: nextafterf(F(0.0f), F(NAN)) nan 0
// expect output: nextafterf(F(1.0f), F(2.0f)) 0x1.000002p+0 0
// expect output: nextafterf(F(1.0f), F(1.0f)) 0x1p+0 0
// expect output: fdim(D(DBL_MAX), D(-DBL_MAX)) inf 34
// expect output: fdim(D(DBL_MAX), D(-1e292)) inf 34
// expect output: fdim(D(INFINITY), D(1.0)) inf 0
// expect output: fdim(D(INFINITY), D(-INFINITY)) inf 0
// expect output: fdim(D(INFINITY), D(INFINITY)) 0x0p+0 0
// expect output: fdim(D(1.0), D(INFINITY)) 0x0p+0 0
// expect output: fdim(D(1.0), D(2.0)) 0x0p+0 0
// expect output: fdim(D(5.0), D(3.0)) 0x1p+1 0
// expect output: fdim(D(NAN), D(1.0)) nan 0
// expect output: fdim(D(1.0), D(NAN)) nan 0
// expect output: fdimf(F(FLT_MAX), F(-FLT_MAX)) inf 34
// expect output: fdimf(F(INFINITY), F(-INFINITY)) inf 0
// expect output: fdimf(F(1.0f), F(2.0f)) 0x0p+0 0
// expect output: fdimf(F(5.0f), F(3.0f)) 0x1p+1 0
// expect output: fdimf(F(NAN), F(1.0f)) nan 0
// expect output: lrint(D(2.5)) 2 0
// expect output: lround(D(2.5)) 3 0
// expect output: llrint(D(-3.5)) -4 0
// expect output: llround(D(-3.5)) -4 0
// expect output: lrintf(F(0.5f)) 0 0
// expect output: lroundf(F(0.5f)) 1 0
// expect output: llrintf(F(1.5f)) 2 0
// expect output: llroundf(F(1.5f)) 2 0
// expect output: nan("") nan 0
// expect output: nan("1") nan 0
// expect output: nan("quiet") nan 0
// expect output: nanf("") nan 0
// expect output: nanf("7") nan 0

#include <errno.h>
#include <float.h>
#include <math.h>
#include <stdio.h>

// A value the optimizer cannot see through, so that a call is made at run time and sets errno, as it does in a program
// whose arguments are not constants.
static double D(double _value)
{
  volatile double held = _value;
  return held;
}

static float F(float _value)
{
  volatile float held = _value;
  return held;
}

static void ShowDouble(const char* _text, double _value, int _error)
{
  if (_value != _value)
  {
    printf("%s nan %d\n", _text, _error);
  }
  else
  {
    printf("%s %a %d\n", _text, _value, _error);
  }
}

static void ShowInteger(const char* _text, long long _value, int _error)
{
  printf("%s %lld %d\n", _text, _value, _error);
}

// errno is cleared, the call is made, and what it set is printed with what it returned.
#define SHOW(call)                     \
  do                                   \
  {                                    \
    errno = 0;                         \
    const double value_ = (call);      \
    const int error_ = errno;          \
    ShowDouble(#call, value_, error_); \
  } while (0)
#define SHOW_INTEGER(call)              \
  do                                    \
  {                                     \
    errno = 0;                          \
    const long long value_ = (call);    \
    const int error_ = errno;           \
    ShowInteger(#call, value_, error_); \
  } while (0)

int main(void)
{
  printf("%d\n", (math_errhandling & MATH_ERRNO) != 0);
  int quotient = 0;

  // The square root: a domain error for a number below zero, and for nothing else.
  SHOW(sqrt(D(-1.0)));
  SHOW(sqrt(D(-INFINITY)));
  SHOW(sqrt(D(-5e-324)));
  SHOW(sqrt(D(-0.0)));
  SHOW(sqrt(D(NAN)));
  SHOW(sqrt(D(0.0)));
  SHOW(sqrt(D(INFINITY)));
  SHOW(sqrt(D(4.0)));
  SHOW(sqrt(D(2.0)));
  SHOW(sqrtf(F(-1.0f)));
  SHOW(sqrtf(F(-INFINITY)));
  SHOW(sqrtf(F(-1e-45f)));
  SHOW(sqrtf(F(-0.0f)));
  SHOW(sqrtf(F(NAN)));
  SHOW(sqrtf(F(0.0f)));
  SHOW(sqrtf(F(INFINITY)));
  SHOW(sqrtf(F(2.0f)));

  // fmod and remainder: a domain error for a divisor of zero or an infinite dividend, and for nothing else.
  SHOW(fmod(D(1.0), D(0.0)));
  SHOW(fmod(D(0.0), D(0.0)));
  SHOW(fmod(D(INFINITY), D(1.0)));
  SHOW(fmod(D(-INFINITY), D(1.0)));
  SHOW(fmod(D(NAN), D(1.0)));
  SHOW(fmod(D(1.0), D(NAN)));
  SHOW(fmod(D(NAN), D(0.0)));
  SHOW(fmod(D(INFINITY), D(NAN)));
  SHOW(fmod(D(1.0), D(INFINITY)));
  SHOW(fmod(D(5.0), D(3.0)));
  SHOW(fmod(D(-5.0), D(3.0)));
  SHOW(fmod(D(0.0), D(3.0)));
  SHOW(fmodf(F(1.0f), F(0.0f)));
  SHOW(fmodf(F(INFINITY), F(1.0f)));
  SHOW(fmodf(F(NAN), F(1.0f)));
  SHOW(fmodf(F(5.5f), F(2.0f)));
  SHOW(remainder(D(1.0), D(0.0)));
  SHOW(remainder(D(0.0), D(0.0)));
  SHOW(remainder(D(INFINITY), D(1.0)));
  SHOW(remainder(D(-INFINITY), D(1.0)));
  SHOW(remainder(D(NAN), D(1.0)));
  SHOW(remainder(D(1.0), D(NAN)));
  SHOW(remainder(D(1.0), D(INFINITY)));
  SHOW(remainder(D(5.0), D(3.0)));
  SHOW(remainder(D(0.0), D(3.0)));
  SHOW(remainderf(F(1.0f), F(0.0f)));
  SHOW(remainderf(F(INFINITY), F(1.0f)));
  SHOW(remainderf(F(NAN), F(1.0f)));
  SHOW(remainderf(F(5.5f), F(2.0f)));

  // remquo has the same results and sets nothing, as glibc does: C leaves it open.
  SHOW(remquo(D(1.0), D(0.0), &quotient));
  SHOW(remquo(D(INFINITY), D(1.0), &quotient));
  SHOW(remquo(D(NAN), D(1.0), &quotient));
  SHOW(remquo(D(5.0), D(3.0), &quotient));
  SHOW(remquof(F(1.0f), F(0.0f), &quotient));
  SHOW(remquof(F(INFINITY), F(1.0f), &quotient));

  // Scaling: a range error for an infinite result, or a zero one, from a finite number that is not zero. A subnormal
  // result is none, whether it is exact or not.
  SHOW(ldexp(D(DBL_MAX), 1));
  SHOW(ldexp(D(-DBL_MAX), 1));
  SHOW(ldexp(D(1.0), 2000));
  SHOW(ldexp(D(1.0), -2000));
  SHOW(ldexp(D(1.0), -1075));
  SHOW(ldexp(D(0.5), -1074));
  SHOW(ldexp(D(-0.5), -1074));
  SHOW(ldexp(D(5e-324), -1));
  SHOW(ldexp(D(1.0), -1074));
  SHOW(ldexp(D(0.75), -1074));
  SHOW(ldexp(D(3.0), -1075));
  SHOW(ldexp(D(DBL_MIN), -1));
  SHOW(ldexp(D(1.0000000000000002), -1074));
  SHOW(ldexp(D(DBL_MAX), 0));
  SHOW(ldexp(D(0.0), 5000));
  SHOW(ldexp(D(-0.0), -5000));
  SHOW(ldexp(D(INFINITY), 5));
  SHOW(ldexp(D(-INFINITY), -5));
  SHOW(ldexp(D(NAN), 5));
  SHOW(ldexp(D(1.5), 10));
  SHOW(scalbn(D(DBL_MAX), 1));
  SHOW(scalbn(D(1.0), -2000));
  SHOW(scalbn(D(0.5), -1074));
  SHOW(scalbn(D(0.75), -1074));
  SHOW(scalbn(D(0.0), 3));
  SHOW(scalbn(D(INFINITY), 3));
  SHOW(scalbln(D(DBL_MAX), 1));
  SHOW(scalbln(D(1.0), -2000));
  SHOW(scalbln(D(1.0), 5000000000L));
  SHOW(scalbln(D(1.0), -5000000000L));
  SHOW(scalbln(D(0.5), -1074));
  SHOW(scalbln(D(0.75), -1074));
  SHOW(scalbln(D(NAN), 3));
  SHOW(ldexpf(F(FLT_MAX), 1));
  SHOW(ldexpf(F(-FLT_MAX), 1));
  SHOW(ldexpf(F(1.0f), 200));
  SHOW(ldexpf(F(1.0f), -200));
  SHOW(ldexpf(F(1.0f), -149));
  SHOW(ldexpf(F(0.5f), -149));
  SHOW(ldexpf(F(0.75f), -149));
  SHOW(ldexpf(F(1e-45f), -1));
  SHOW(ldexpf(F(FLT_MIN), -1));
  SHOW(ldexpf(F(1.5f), 4));
  SHOW(ldexpf(F(0.0f), 500));
  SHOW(ldexpf(F(INFINITY), 5));
  SHOW(ldexpf(F(NAN), 5));
  SHOW(scalbnf(F(FLT_MAX), 1));
  SHOW(scalbnf(F(1.0f), -200));
  SHOW(scalbnf(F(0.5f), -149));
  SHOW(scalbnf(F(0.75f), -149));
  SHOW(scalbnf(F(1.0f), 3));
  SHOW(scalblnf(F(FLT_MAX), 1));
  SHOW(scalblnf(F(1.0f), -200));
  SHOW(scalblnf(F(0.5f), -149));
  SHOW(scalblnf(F(0.75f), -149));
  SHOW(scalblnf(F(1.0f), 3));

  // ilogb: a domain error for zero, an infinity and a number that is not a number. logb sets nothing, for zero too.
  SHOW_INTEGER(ilogb(D(0.0)));
  SHOW_INTEGER(ilogb(D(-0.0)));
  SHOW_INTEGER(ilogb(D(INFINITY)));
  SHOW_INTEGER(ilogb(D(-INFINITY)));
  SHOW_INTEGER(ilogb(D(NAN)));
  SHOW_INTEGER(ilogb(D(1.0)));
  SHOW_INTEGER(ilogb(D(5e-324)));
  SHOW_INTEGER(ilogb(D(1e300)));
  SHOW_INTEGER(ilogbf(F(0.0f)));
  SHOW_INTEGER(ilogbf(F(INFINITY)));
  SHOW_INTEGER(ilogbf(F(NAN)));
  SHOW_INTEGER(ilogbf(F(8.0f)));
  SHOW_INTEGER(ilogbf(F(1e-45f)));
  SHOW(logb(D(0.0)));
  SHOW(logb(D(-0.0)));
  SHOW(logb(D(INFINITY)));
  SHOW(logb(D(-INFINITY)));
  SHOW(logb(D(NAN)));
  SHOW(logb(D(1.0)));
  SHOW(logb(D(5e-324)));
  SHOW(logbf(F(0.0f)));
  SHOW(logbf(F(INFINITY)));
  SHOW(logbf(F(NAN)));
  SHOW(logbf(F(12.0f)));

  // The neighbors: a range error for an infinite result from a finite number, and for a result that is zero or
  // subnormal from a number that is not zero.
  SHOW(nextafter(D(DBL_MAX), D(INFINITY)));
  SHOW(nextafter(D(-DBL_MAX), D(-INFINITY)));
  SHOW(nextafter(D(INFINITY), D(0.0)));
  SHOW(nextafter(D(-INFINITY), D(0.0)));
  SHOW(nextafter(D(INFINITY), D(INFINITY)));
  SHOW(nextafter(D(5e-324), D(0.0)));
  SHOW(nextafter(D(-5e-324), D(0.0)));
  SHOW(nextafter(D(5e-324), D(1.0)));
  SHOW(nextafter(D(1e-310), D(0.0)));
  SHOW(nextafter(D(1e-310), D(1.0)));
  SHOW(nextafter(D(DBL_MIN), D(0.0)));
  SHOW(nextafter(D(-DBL_MIN), D(0.0)));
  SHOW(nextafter(D(DBL_MIN), D(1.0)));
  SHOW(nextafter(D(-DBL_MIN), D(-1.0)));
  SHOW(nextafter(D(0.0), D(1.0)));
  SHOW(nextafter(D(-0.0), D(-1.0)));
  SHOW(nextafter(D(0.0), D(0.0)));
  SHOW(nextafter(D(0.0), D(NAN)));
  SHOW(nextafter(D(NAN), D(1.0)));
  SHOW(nextafter(D(1.0), D(2.0)));
  SHOW(nextafter(D(1.0), D(1.0)));
  SHOW(nextafter(D(1.0), D(0.0)));
  SHOW(nextafter(D(DBL_MAX), D(0.0)));
  SHOW(nextafterf(F(FLT_MAX), F(INFINITY)));
  SHOW(nextafterf(F(-FLT_MAX), F(-INFINITY)));
  SHOW(nextafterf(F(INFINITY), F(0.0f)));
  SHOW(nextafterf(F(1e-45f), F(0.0f)));
  SHOW(nextafterf(F(1e-45f), F(1.0f)));
  SHOW(nextafterf(F(1e-40f), F(0.0f)));
  SHOW(nextafterf(F(FLT_MIN), F(0.0f)));
  SHOW(nextafterf(F(-FLT_MIN), F(0.0f)));
  SHOW(nextafterf(F(FLT_MIN), F(1.0f)));
  SHOW(nextafterf(F(0.0f), F(1.0f)));
  SHOW(nextafterf(F(0.0f), F(-1.0f)));
  SHOW(nextafterf(F(0.0f), F(NAN)));
  SHOW(nextafterf(F(1.0f), F(2.0f)));
  SHOW(nextafterf(F(1.0f), F(1.0f)));

  // fdim: a range error for an infinite difference of finite numbers.
  SHOW(fdim(D(DBL_MAX), D(-DBL_MAX)));
  SHOW(fdim(D(DBL_MAX), D(-1e292)));
  SHOW(fdim(D(INFINITY), D(1.0)));
  SHOW(fdim(D(INFINITY), D(-INFINITY)));
  SHOW(fdim(D(INFINITY), D(INFINITY)));
  SHOW(fdim(D(1.0), D(INFINITY)));
  SHOW(fdim(D(1.0), D(2.0)));
  SHOW(fdim(D(5.0), D(3.0)));
  SHOW(fdim(D(NAN), D(1.0)));
  SHOW(fdim(D(1.0), D(NAN)));
  SHOW(fdimf(F(FLT_MAX), F(-FLT_MAX)));
  SHOW(fdimf(F(INFINITY), F(-INFINITY)));
  SHOW(fdimf(F(1.0f), F(2.0f)));
  SHOW(fdimf(F(5.0f), F(3.0f)));
  SHOW(fdimf(F(NAN), F(1.0f)));

  // To integers: nothing is set for a number that is whole, in the type or not, as glibc does. Values that are out of
  // the type's range are not printed: C leaves them open.
  SHOW_INTEGER(lrint(D(2.5)));
  SHOW_INTEGER(lround(D(2.5)));
  SHOW_INTEGER(llrint(D(-3.5)));
  SHOW_INTEGER(llround(D(-3.5)));
  SHOW_INTEGER(lrintf(F(0.5f)));
  SHOW_INTEGER(lroundf(F(0.5f)));
  SHOW_INTEGER(llrintf(F(1.5f)));
  SHOW_INTEGER(llroundf(F(1.5f)));

  // Not a number, made.
  SHOW(nan(""));
  SHOW(nan("1"));
  SHOW(nan("quiet"));
  SHOW(nanf(""));
  SHOW(nanf("7"));
  return 0;
}
