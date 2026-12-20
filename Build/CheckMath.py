#!/usr/bin/env python3
# CheckMath.py — holds the library's float mathematics to MPFR (ADR-024).
#
# The owner's accuracy is that a float function of <math.h> rounds correctly. This script checks it: it builds the
# library's mathematics (Apps/Libc/Math*.c, with Errno.c and Decimal.c, which they use) natively with the pinned clang,
# renames every name those files define to nc_<name> so that nothing meets glibc's, and runs it beside a driver that
# links MPFR.
#
# A function of one argument is checked on every one of the 2^32 inputs. Deciding each with MPFR alone would take
# hours for the slow functions, so the driver decides an input first from glibc's long double function, which is 64
# bits on x86-64 and so carries some 40 bits more than a float needs: an input whose reference lies further than
# FILTER_ULP_FRACTION of a float's unit from the midpoint between two floats can only round one way. Every other input
# goes to MPFR: those near a midpoint, those whose result is infinite, zero, subnormal or not a number, and a random
# one in SAMPLE_ONE_IN of all the rest, which also checks the filter. A function whose long double reference is not
# trusted to be that close (lgammaf and tgammaf, whose relative error grows near a zero of the result) is decided by
# MPFR on every input. A function of two or three arguments is checked on random inputs, spread over the exponents,
# and on the special values paired with each other; every one of those is decided by MPFR.
#
# errno is checked on every input too: EDOM when a number comes out not a number from numbers that were, ERANGE when an
# infinity comes from finite numbers or a result is zero or subnormal and not exact, and nothing otherwise.
#
# The double functions are held to a weaker target, the owner's: at most one unit in the last place (ulp) of error. A
# double cannot be checked on every input, so each function runs on --random inputs, half of them drawn uniformly over
# the bit patterns of the finite doubles, which spreads them over the exponents, and half uniformly over a range
# DOUBLE_FUNCTIONS names for the function, where its interesting behavior lies (the first few periods of a sine, the
# span in which exp neither overflows nor underflows); and on the special values, ones every function meets (zeros,
# infinities, a NaN, the least and greatest doubles, plus and minus one, a half and two) and thresholds the table
# names (where exp overflows, a pole of lgamma), alone for a function of one argument and paired with one another for
# two or three. The reference is MPFR at 256 bits, not rounded to a double. The error of a result y is |y - r| / ulp(r)
# in MPFR, where ulp(r) is 2^(max(floor(log2 |r|), -1022) - 52), and it fails when it is over one. A NaN reference
# wants a NaN, a reference that rounds to an infinity wants that infinity, and an infinity is otherwise allowed only
# where |r| is over DBL_MAX. On the special values the answer must also be exact, bit for bit and zero signs
# included, wherever the correctly rounded result is the exact one (sin(-0) is -0, exp(0) is 1, pow(x, +-0) is 1); where
# MPFR's convention is not C's Annex F, F wins and the driver says so. errno is judged on the value the function
# returned, and the driver sets it to zero first: EDOM when that value is a NaN and no argument was, ERANGE when it is
# an infinity from finite arguments or is zero or subnormal and not r, and untouched otherwise. The function's name
# alone says which precision runs: --functions sin,expf checks the double sin and the float expf.
#
# It runs on Linux, on demand and not in CI: it needs MPFR and GMP (Ubuntu's libmpfr-dev) and a few hours of processor
# time for the full set. --functions picks some, and --one-in checks a sample of the inputs. The hard cases it finds,
# the inputs closest to a midpoint, are written by --table for the known-answer tests CI runs; for a double function
# they are the inputs of the greatest error, on lines of their own (see TABLE_DOUBLE below).
#
# Nothing beyond the Python standard library, a clang, MPFR and GMP.

import argparse
import math
import os
import pathlib
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

REPOSITORY = pathlib.Path(__file__).resolve().parent.parent
LIBC = REPOSITORY / "Apps" / "Libc"

# The library's files that hold the mathematics, and what they need.
SOURCES = sorted(LIBC.glob("Math*.c")) + [LIBC / "Errno.c", LIBC / "Decimal.c"]

# Of one float unit, how far a long double reference must be from a midpoint for its rounding to be trusted.
FILTER_ULP_FRACTION = "0x1p-20L"

# One input in this many that the filter decides is decided by MPFR as well.
SAMPLE_ONE_IN = 256

# How many random inputs a function of more than one float gets, and each double function.
FLOAT_RANDOM = 20_000_000
DOUBLE_RANDOM = 1_000_000

# How many of the inputs closest to a midpoint each function keeps for the table.
HARD_KEPT = 24

# name: (arguments, MPFR's call, glibc's long double reference or None, MPFR on every input)
FUNCTIONS = {
  "expf": (1, "mpfr_exp", "expl", False),
  "exp2f": (1, "mpfr_exp2", "exp2l", False),
  "expm1f": (1, "mpfr_expm1", "expm1l", False),
  "logf": (1, "mpfr_log", "logl", False),
  "log2f": (1, "mpfr_log2", "log2l", False),
  "log10f": (1, "mpfr_log10", "log10l", False),
  "log1pf": (1, "mpfr_log1p", "log1pl", False),
  "sinf": (1, "mpfr_sin", "sinl", False),
  "cosf": (1, "mpfr_cos", "cosl", False),
  "tanf": (1, "mpfr_tan", "tanl", False),
  "asinf": (1, "mpfr_asin", "asinl", False),
  "acosf": (1, "mpfr_acos", "acosl", False),
  "atanf": (1, "mpfr_atan", "atanl", False),
  "sinhf": (1, "mpfr_sinh", "sinhl", False),
  "coshf": (1, "mpfr_cosh", "coshl", False),
  "tanhf": (1, "mpfr_tanh", "tanhl", False),
  "asinhf": (1, "mpfr_asinh", "asinhl", False),
  "acoshf": (1, "mpfr_acosh", "acoshl", False),
  "atanhf": (1, "mpfr_atanh", "atanhl", False),
  "cbrtf": (1, "mpfr_cbrt", "cbrtl", False),
  "erff": (1, "mpfr_erf", "erfl", False),
  "erfcf": (1, "mpfr_erfc", "erfcl", False),
  "lgammaf": (1, "CheckLgamma", None, True),
  "tgammaf": (1, "mpfr_gamma", None, True),
  "atan2f": (2, "mpfr_atan2", None, True),
  "hypotf": (2, "mpfr_hypot", None, True),
  "powf": (2, "mpfr_pow", None, True),
  "fmaf": (3, "mpfr_fma", None, True),
}

# The double functions. A function is named without a suffix: the name alone picks the precision.
#
# A range for an argument is (kind, low, high): "u" uniform over [low, high], "l" log-uniform over [low, high] (both
# positive, so that every exponent in it is as likely as any other), "s" the same with a random sign, "i" a uniform
# whole number. The driver draws a range of the argument at random, so listing several mixes them. The thresholds are
# the values at which something changes, magnitudes only: the driver tries each of them, its two neighbors and all of
# those negated, as special values.
DBL_MAX = sys.float_info.max
PI = math.pi


def P(exponent):
  return math.ldexp(1.0, exponent)


def U(low, high):
  return ("u", low, high)


def L(low, high):
  return ("l", low, high)


def S(low, high):
  return ("s", low, high)


def W(low, high):
  return ("i", low, high)


# Trigonometry: the first periods, where the result is not small and the reduction is the ordinary one; arguments from
# 2^20 to 2^60, where a reduction by pi needs more than a double's worth of it; and a small span.
TRIG = [U(-8 * PI, 8 * PI), S(P(20), P(60)), U(-2.0, 2.0)]
# The argument for which reducing by pi/2 loses the most bits of any double (a published worst case).
TRIG_WORST = float.fromhex("0x1.6ac5b262ca1ffp+849")
TRIG_EDGES = [PI / 4, PI / 2, PI, 3 * PI / 2, 2 * PI, P(-27), P(-26), P(-54), P(20), P(30), P(53), P(100), 1e22, 1e300,
              TRIG_WORST]
UNIT = [U(-1.0, 1.0), S(P(-30), 1.0)]
ATAN_RANGES = [U(-8.0, 8.0), S(P(-30), P(30))]
LOG_RANGES = [U(0.0, 4.0), L(P(-60), P(60))]
# exp overflows above log(DBL_MAX) and its result is subnormal or zero below log(DBL_MIN).
EXP_OVERFLOW = math.log(DBL_MAX)
EXP_FLOOR = math.log(sys.float_info.min)
EXP_ZERO = -1075 * math.log(2.0)
LGAMMA_OVERFLOW = 2.5563e305

# name: (arguments, MPFR's call, ranges of each argument, thresholds)
DOUBLE_FUNCTIONS = {
  "sin": (1, "mpfr_sin", [TRIG], TRIG_EDGES),
  "cos": (1, "mpfr_cos", [TRIG], TRIG_EDGES),
  "tan": (1, "mpfr_tan", [TRIG], TRIG_EDGES),
  "asin": (1, "mpfr_asin", [UNIT], [1.0, P(-27), P(-54), 0.9999, 0.7071067811865476]),
  "acos": (1, "mpfr_acos", [UNIT], [1.0, P(-27), P(-54), 0.9999, 0.7071067811865476]),
  "atan": (1, "mpfr_atan", [ATAN_RANGES], [0.4375, 0.6875, 1.1875, 2.4375, P(-27), P(27), P(54), 1e300]),
  "atan2": (2, "mpfr_atan2", [ATAN_RANGES, ATAN_RANGES], [P(-1022), P(-30), P(30), P(1023), 3.0]),
  # exp and exp2 and expm1 span the whole of what does not overflow, which is all that an exponential has to offer.
  "exp": (1, "mpfr_exp", [[U(EXP_ZERO - 1, EXP_OVERFLOW + 1), U(-1.0, 1.0)]],
          [EXP_OVERFLOW, EXP_FLOOR, EXP_ZERO, 709.0, 745.0, P(-54), P(-28)]),
  "exp2": (1, "mpfr_exp2", [[U(-1080.0, 1030.0), U(-1.0, 1.0)]], [1023.0, 1024.0, 1022.0, 1074.0, 1075.0, P(-54)]),
  "expm1": (1, "mpfr_expm1", [[U(-40.0, EXP_OVERFLOW + 1), U(-1.0, 1.0)]],
            [EXP_OVERFLOW, 37.42994775023705, P(-54), P(-28), math.log(1.5), 0.5 * math.log(2)]),
  # log of a positive number: the span (0, 4] where the argument is near one, then every exponent.
  "log": (1, "mpfr_log", [LOG_RANGES], [1.0, P(-1022), P(1023), math.e, 1.0 - P(-4)]),
  "log2": (1, "mpfr_log2", [LOG_RANGES], [1.0, 2.0, 4.0, 8.0, P(-1022), P(-1074), P(1023), 3.0]),
  "log10": (1, "mpfr_log10", [LOG_RANGES], [1.0, 10.0, 100.0, 1e5, 1e22, 1e-5, P(-1022), P(1023)]),
  "log1p": (1, "mpfr_log1p", [[U(-1.0, 4.0), L(P(-60), P(60)), U(-0.5, 0.5)]],
            [1.0, P(-53), P(-54), P(-27), 0.5, P(1023)]),
  "sinh": (1, "mpfr_sinh", [[U(-711.0, 711.0), U(-1.0, 1.0)]], [710.4758600739439, EXP_OVERFLOW, 22.0, P(-28), 20.0]),
  "cosh": (1, "mpfr_cosh", [[U(-711.0, 711.0), U(-1.0, 1.0)]], [710.4758600739439, EXP_OVERFLOW, 22.0, P(-28), 20.0]),
  "tanh": (1, "mpfr_tanh", [[U(-20.0, 20.0), U(-1.0, 1.0)]],
           [22.0, 19.06154746539849, 0.5493061443340549, P(-28), 40.0]),
  "asinh": (1, "mpfr_asinh", [[U(-8.0, 8.0), S(P(-30), P(500))]], [P(28), P(-28), 2.0, P(500), P(1000), 1.0]),
  "acosh": (1, "mpfr_acosh", [[U(1.0, 8.0), L(P(-30), P(500)), U(1.0, 1.001)]], [1.0, 2.0, P(28), P(500), P(1000)]),
  "atanh": (1, "mpfr_atanh", [[U(-1.0, 1.0), S(P(-30), 1.0)]], [1.0, P(-28), P(-54), 0.5, 0.5493061443340549]),
  "cbrt": (1, "mpfr_cbrt", [[U(-1000.0, 1000.0), S(P(-300), P(300))]], [8.0, 27.0, 1000.0, P(300), P(-300), 125.0]),
  # hypot of two numbers from a few units to either end of the exponents, where a naive square would overflow.
  "hypot": (2, "mpfr_hypot", [[U(-8.0, 8.0), S(P(-500), P(500))], [U(-8.0, 8.0), S(P(-500), P(500))]],
            [3.0, 4.0, P(500), P(511), P(512), P(-500), P(1023), P(-1022), P(-1074)]),
  # pow(x, y): the positive bases that give a result worth measuring and the integer exponents with which a negative
  # base is defined.
  "pow": (2, "mpfr_pow", [[U(0.0, 8.0), L(P(-30), P(30)), U(-8.0, 8.0)], [U(-60.0, 60.0), W(-20.0, 20.0)]],
          [3.0, 10.0, 1023.0, 1024.0, 1074.0, 1075.0, P(52) + 1, P(53), P(63), 0.1, P(-1022), P(1023)]),
  "erf": (1, "mpfr_erf", [[U(-6.0, 6.0), U(-1.0, 1.0)]], [6.0, 5.921, P(-28), 0.84375, 1.25, P(-1022)]),
  "erfc": (1, "mpfr_erfc", [[U(-6.0, 28.0), U(-1.0, 1.0)]], [26.55, 27.2264, 28.0, P(-56), 0.84375, 1.25, 6.0]),
  # lgamma has its zeros at 1 and 2 and its poles at every integer up to zero; tgamma overflows at 171.62 and, for a
  # small positive x, near 5.6e-309, and its result is zero or tiny at the large negative non-integers.
  "lgamma": (1, "CheckLgamma", [[U(-20.0, 20.0), U(0.0, 200.0), L(1.0, P(1000))]],
             [1.0, 2.0, 3.0, 4.0, 2.5, 0.5, 1.5, P(-70), 1e-300, P(52), P(58), LGAMMA_OVERFLOW, 2.5, P(1023)]),
  "tgamma": (1, "mpfr_gamma", [[U(-30.0, 30.0), U(0.0, 172.0), U(-190.0, -170.0)]],
             [1.0, 2.0, 3.0, 4.0, 171.62437695630272, 171.0, 172.0, 170.5, 180.5, 184.0, 185.0, P(52) - 0.5,
              P(51) + 0.5, 1e-300, 5.56e-309, P(-1022), P(-1074), P(53)]),
  "fma": (3, "mpfr_fma", [[U(-8.0, 8.0), S(P(-300), P(300))]] * 3,
          [P(500), P(-500), 1.0 + P(-52), 1.0 - P(-53), 3.0, P(-537)]),
}

DRIVER = r"""
#include <errno.h>
#include <float.h>
#include <math.h>
#include <mpfr.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int* nc_NcLibcErrno(void);
@DECLARATIONS@

typedef struct Hard { long double distance; uint32_t in[3]; uint32_t out; int error; } Hard;

static Hard g_hard[@HARD_KEPT@];
static int g_hardCount;
static unsigned long long g_cases, g_wrong, g_errnoWrong, g_byMpfr, g_sampled, g_filterWrong;
static int g_shown;

static float FloatOf(uint32_t _bits) { float value; memcpy(&value, &_bits, 4); return value; }
static uint32_t BitsOf(float _value) { uint32_t bits; memcpy(&bits, &_value, 4); return bits; }

static int CheckLgamma(mpfr_ptr _out, mpfr_srcptr _in, mpfr_rnd_t _round)
{
  int sign;
  return mpfr_lgamma(_out, &sign, _in, _round);
}

// MPFR's answer, rounded once to a float with subnormals, and the errno C asks for.
static float Expected(int _arguments, int (*_one)(mpfr_ptr, mpfr_srcptr, mpfr_rnd_t),
                      int (*_two)(mpfr_ptr, mpfr_srcptr, mpfr_srcptr, mpfr_rnd_t),
                      int (*_three)(mpfr_ptr, mpfr_srcptr, mpfr_srcptr, mpfr_srcptr, mpfr_rnd_t), const float* _in,
                      int* _error)
{
  mpfr_t a, b, c, y;
  mpfr_inits2(24, a, b, c, y, (mpfr_ptr)0);
  mpfr_set_flt(a, _in[0], MPFR_RNDN);
  mpfr_set_flt(b, _arguments > 1 ? _in[1] : 0.0f, MPFR_RNDN);
  mpfr_set_flt(c, _arguments > 2 ? _in[2] : 0.0f, MPFR_RNDN);
  mpfr_clear_flags();
  int inexact = _arguments == 1   ? _one(y, a, MPFR_RNDN)
                : _arguments == 2 ? _two(y, a, b, MPFR_RNDN)
                                  : _three(y, a, b, c, MPFR_RNDN);
  inexact = mpfr_subnormalize(y, inexact, MPFR_RNDN);
  const float result = mpfr_get_flt(y, MPFR_RNDN);
  mpfr_clears(a, b, c, y, (mpfr_ptr)0);
  int anyNan = 0, allFinite = 1;
  for (int index = 0; index < _arguments; ++index)
  {
    anyNan |= isnan(_in[index]);
    allFinite &= isfinite(_in[index]);
  }
  *_error = 0;
  if (isnan(result) && !anyNan)
  {
    *_error = EDOM;
  }
  else if (isinf(result) && allFinite)
  {
    *_error = ERANGE;
  }
  else if (inexact != 0 && fabsf(result) < FLT_MIN)
  {
    *_error = ERANGE;
  }
  return result;
}

static int Same(float _left, float _right)
{
  return (isnan(_left) && isnan(_right)) || BitsOf(_left) == BitsOf(_right);
}

static void Keep(long double _distance, const float* _in, int _arguments, float _out, int _error)
{
  // The table stays sorted by distance, nearest first, and holds the nearest @HARD_KEPT@ seen.
  if (g_hardCount == @HARD_KEPT@ && _distance >= g_hard[g_hardCount - 1].distance)
  {
    return;
  }
  int at = g_hardCount < @HARD_KEPT@ ? g_hardCount++ : g_hardCount - 1;
  while (at > 0 && g_hard[at - 1].distance > _distance)
  {
    g_hard[at] = g_hard[at - 1];
    --at;
  }
  g_hard[at].distance = _distance;
  for (int index = 0; index < 3; ++index)
  {
    g_hard[at].in[index] = index < _arguments ? BitsOf(_in[index]) : 0;
  }
  g_hard[at].out = BitsOf(_out);
  g_hard[at].error = _error;
}

static void Report(const char* _name, int _arguments, const float* _in, float _ours, int _oursError, float _expected,
                   int _error)
{
  if (!Same(_ours, _expected))
  {
    ++g_wrong;
  }
  else if (_oursError != _error)
  {
    ++g_errnoWrong;
  }
  else
  {
    return;
  }
  if (g_shown++ < 20)
  {
    printf("WRONG %s", _name);
    for (int index = 0; index < _arguments; ++index)
    {
      printf(" %08x", BitsOf(_in[index]));
    }
    printf(" ours %08x errno %d expected %08x errno %d\n", BitsOf(_ours), _oursError, BitsOf(_expected), _error);
  }
}

// One float, its result through the filter or MPFR. The distance from the midpoint, for Keep, is in float units.
static void CheckOne(const char* _name, float (*_ours)(float), long double (*_reference)(long double),
                     int (*_mpfr)(mpfr_ptr, mpfr_srcptr, mpfr_rnd_t), int _everyByMpfr, uint32_t _bits,
                     unsigned long long* _random)
{
  const float in = FloatOf(_bits);
  *nc_NcLibcErrno() = 0;
  const float ours = _ours(in);
  const int oursError = *nc_NcLibcErrno();
  ++g_cases;
  *_random = *_random * 6364136223846793005ULL + 1442695040888963407ULL;
  const int sampled = (*_random >> 33) % @SAMPLE_ONE_IN@ == 0;
  if (!_everyByMpfr && isfinite(in))
  {
    const long double reference = _reference((long double)in);
    const float nearest = (float)reference;
    if (isfinite(reference) && isfinite(nearest) && fabsf(nearest) >= FLT_MIN)
    {
      const float other = nextafterf(nearest, reference > nearest ? INFINITY : -INFINITY);
      const long double unit = fabsl((long double)other - (long double)nearest);
      const long double distance = fabsl(reference - ((long double)nearest + (long double)other) / 2) / unit;
      if (isfinite(other) && distance > @FILTER_ULP_FRACTION@)
      {
        if (!sampled)
        {
          Report(_name, 1, &in, ours, oursError, nearest, 0);
          return;
        }
        ++g_sampled;
        int error;
        const float expected = Expected(1, _mpfr, NULL, NULL, &in, &error);
        if (!Same(expected, nearest) || error != 0)
        {
          ++g_filterWrong;
          printf("FILTER %s %08x reference %08x mpfr %08x\n", _name, _bits, BitsOf(nearest), BitsOf(expected));
        }
        Report(_name, 1, &in, ours, oursError, expected, error);
        return;
      }
      ++g_byMpfr;
      int error;
      const float expected = Expected(1, _mpfr, NULL, NULL, &in, &error);
      Keep(distance, &in, 1, expected, error);
      Report(_name, 1, &in, ours, oursError, expected, error);
      return;
    }
  }
  ++g_byMpfr;
  int error;
  const float expected = Expected(1, _mpfr, NULL, NULL, &in, &error);
  Report(_name, 1, &in, ours, oursError, expected, error);
}

// A float spread over the exponents: a random sign, exponent and fraction, a tenth of them special.
static float RandomFloat(unsigned long long* _random)
{
  static const uint32_t SPECIAL[] = {0x00000000u, 0x80000000u, 0x3f800000u, 0xbf800000u, 0x7f800000u, 0xff800000u,
                                     0x7fc00000u, 0x00000001u, 0x00800000u, 0x7f7fffffu, 0x40000000u, 0x3f000000u,
                                     0xbf000000u, 0x40400000u, 0xc0000000u, 0x4b000000u};
  *_random = *_random * 6364136223846793005ULL + 1442695040888963407ULL;
  const uint32_t bits = (uint32_t)(*_random >> 32);
  if (bits % 10 == 0)
  {
    return FloatOf(SPECIAL[(bits / 10) % (sizeof SPECIAL / sizeof SPECIAL[0])]);
  }
  return FloatOf(bits);
}

static void Finish(const char* _name, int _arguments)
{
  printf("RESULT %s %llu %llu %llu %llu %llu %llu\n", _name, g_cases, g_wrong, g_errnoWrong, g_byMpfr, g_sampled,
         g_filterWrong);
  for (int index = 0; index < g_hardCount; ++index)
  {
    printf("HARD %s %d %08x %08x %08x %08x %d %.6Lg\n", _name, _arguments, g_hard[index].in[0], g_hard[index].in[1],
           g_hard[index].in[2], g_hard[index].out, g_hard[index].error, g_hard[index].distance);
  }
}

@TABLE@

int main(int _argc, char** _argv)
{
  if (_argc != 6)
  {
    fprintf(stderr, "driver NAME FIRST LAST SEED STEP\n");
    return 2;
  }
  mpfr_set_emin(-148);
  mpfr_set_emax(128);
  const char* name = _argv[1];
  const unsigned long long first = strtoull(_argv[2], NULL, 0);
  const unsigned long long last = strtoull(_argv[3], NULL, 0);
  unsigned long long random = strtoull(_argv[4], NULL, 0) * 2654435761ULL + 1;
  const unsigned long long step = strtoull(_argv[5], NULL, 0);
  for (size_t index = 0; index < sizeof g_functions / sizeof g_functions[0]; ++index)
  {
    const Function* function = &g_functions[index];
    if (strcmp(function->name, name) != 0)
    {
      continue;
    }
    if (function->arguments == 1)
    {
      for (unsigned long long bits = first; bits <= last; bits += step)
      {
        CheckOne(name, function->ours1, function->reference, function->mpfr1, function->everyByMpfr, (uint32_t)bits,
                 &random);
      }
    }
    else
    {
      for (unsigned long long count = first; count <= last; ++count)
      {
        float in[3] = {RandomFloat(&random), RandomFloat(&random), RandomFloat(&random)};
        *nc_NcLibcErrno() = 0;
        const float ours =
          function->arguments == 2 ? function->ours2(in[0], in[1]) : function->ours3(in[0], in[1], in[2]);
        const int oursError = *nc_NcLibcErrno();
        ++g_cases;
        ++g_byMpfr;
        int error;
        const float expected = Expected(function->arguments, NULL, function->mpfr2, function->mpfr3, in, &error);
        Report(name, function->arguments, in, ours, oursError, expected, error);
      }
    }
    Finish(name, function->arguments);
    return 0;
  }
  fprintf(stderr, "driver: no function %s\n", name);
  return 2;
}
"""


# How many of the inputs with the greatest error each double function keeps for the table, and the layout of its lines:
#   HARDD <name> <arguments> <in0> <in1> <in2> <result> <errno> <error in ulps>
# the inputs and the result as 16 hexadecimal digits, the bits of the double (an argument a function does not take is
# zero), the result the correctly rounded double, errno what that result calls for, and the error that our result had
# when this was found. A line of the float table starts with HARD and has eight-digit fields, so the two never mix.
TABLE_DOUBLE = "HARDD"

DRIVER_DOUBLE = r"""
#include <errno.h>
#include <float.h>
#include <math.h>
#include <mpfr.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int* nc_NcLibcErrno(void);
@DECLARATIONS@

typedef struct Range { char kind; double low, high; } Range;
typedef struct Function
{
  const char* name;
  int arguments;
  double (*ours1)(double);
  double (*ours2)(double, double);
  double (*ours3)(double, double, double);
  int (*mpfr1)(mpfr_ptr, mpfr_srcptr, mpfr_rnd_t);
  int (*mpfr2)(mpfr_ptr, mpfr_srcptr, mpfr_srcptr, mpfr_rnd_t);
  int (*mpfr3)(mpfr_ptr, mpfr_srcptr, mpfr_srcptr, mpfr_srcptr, mpfr_rnd_t);
  const Range* ranges[3];
  int rangeCounts[3];
  const double* thresholds;
  int thresholdCount;
} Function;

typedef struct Hard { double error; uint64_t in[3], out; int errorNumber; } Hard;

static Hard g_hard[@HARD_KEPT@];
static int g_hardCount;
static unsigned long long g_cases, g_over, g_errnoWrong, g_specialWrong;
static int g_shown;
static double g_maxError = -1;
static double g_maxIn[3], g_maxOurs;
static mpfr_t g_doubleMax;

static uint64_t BitsOf(double _value) { uint64_t bits; memcpy(&bits, &_value, 8); return bits; }
static double DoubleOf(uint64_t _bits) { double value; memcpy(&value, &_bits, 8); return value; }

static int CheckLgamma(mpfr_ptr _out, mpfr_srcptr _in, mpfr_rnd_t _round)
{
  int sign;
  return mpfr_lgamma(_out, &sign, _in, _round);
}

// MPFR's answer at 256 bits and its ternary value, with C's Annex F where it and MPFR differ. The exponent range is
// wide enough for every double result and yet small enough that an overflow is quick to see.
static int Reference(const Function* _function, const double* _in, mpfr_ptr _out)
{
  mpfr_t a, b, c;
  mpfr_inits2(53, a, b, c, (mpfr_ptr)0);
  mpfr_set_d(a, _in[0], MPFR_RNDN);
  mpfr_set_d(b, _function->arguments > 1 ? _in[1] : 0.0, MPFR_RNDN);
  mpfr_set_d(c, _function->arguments > 2 ? _in[2] : 0.0, MPFR_RNDN);
  int ternary = _function->arguments == 1   ? _function->mpfr1(_out, a, MPFR_RNDN)
                : _function->arguments == 2 ? _function->mpfr2(_out, a, b, MPFR_RNDN)
                                            : _function->mpfr3(_out, a, b, c, MPFR_RNDN);
  mpfr_clears(a, b, c, (mpfr_ptr)0);
  // C's Annex F, F.10.4.4: pow(x, +-0) is 1 for any x, even a NaN; pow(+1, y) is 1 for any y, even a NaN; pow(-1,
  // +-infinity) is 1.
  if (strcmp(_function->name, "pow") == 0 &&
      (_in[1] == 0.0 || _in[0] == 1.0 || (_in[0] == -1.0 && isinf(_in[1]))))
  {
    mpfr_set_d(_out, 1.0, MPFR_RNDN);
    ternary = 0;
  }
  // F.10.4.3: hypot(+-infinity, y) is +infinity for any y, even a NaN, and so is hypot(x, +-infinity).
  if (strcmp(_function->name, "hypot") == 0 && (isinf(_in[0]) || isinf(_in[1])))
  {
    mpfr_set_inf(_out, 1);
    ternary = 0;
  }
  return ternary;
}

// A reference rounded once, to nearest, to a double, subnormals included, and an overflow made an infinity.
static double CorrectlyRounded(mpfr_srcptr _reference)
{
  mpfr_t rounded;
  mpfr_init2(rounded, 53);
  const mpfr_exp_t lowest = mpfr_get_emin(), highest = mpfr_get_emax();
  mpfr_set_emin(-1073);
  mpfr_set_emax(1024);
  int inexact = mpfr_set(rounded, _reference, MPFR_RNDN);
  inexact = mpfr_check_range(rounded, inexact, MPFR_RNDN);
  if (mpfr_regular_p(rounded))
  {
    mpfr_subnormalize(rounded, inexact, MPFR_RNDN);
  }
  mpfr_set_emin(lowest);
  mpfr_set_emax(highest);
  const double result = mpfr_get_d(rounded, MPFR_RNDN);
  mpfr_clear(rounded);
  return result;
}

// |y - r| in units of the last place of r, for a finite y and r.
static double ErrorUlps(double _ours, mpfr_srcptr _reference)
{
  mpfr_t y, distance;
  mpfr_init2(y, 53);
  mpfr_init2(distance, 256);
  mpfr_set_d(y, _ours, MPFR_RNDN);
  mpfr_sub(distance, y, _reference, MPFR_RNDN);
  mpfr_abs(distance, distance, MPFR_RNDN);
  long exponent = mpfr_zero_p(_reference) ? -1022 : (long)mpfr_get_exp(_reference) - 1;
  if (exponent < -1022)
  {
    exponent = -1022;
  }
  mpfr_mul_2si(distance, distance, 52 - exponent, MPFR_RNDN);
  const double result = mpfr_get_d(distance, MPFR_RNDN);
  mpfr_clears(y, distance, (mpfr_ptr)0);
  return result;
}

// What C asks of errno for a value that came back: EDOM for a NaN from numbers, ERANGE for an infinity from finite
// numbers or a zero or subnormal that is not the exact result, nothing otherwise.
static int ErrnoFor(double _value, const double* _in, int _arguments, mpfr_srcptr _reference, int _ternary)
{
  int anyNan = 0, allFinite = 1;
  for (int index = 0; index < _arguments; ++index)
  {
    anyNan |= isnan(_in[index]);
    allFinite &= isfinite(_in[index]);
  }
  if (isnan(_value))
  {
    return anyNan ? 0 : EDOM;
  }
  if (isinf(_value))
  {
    return allFinite ? ERANGE : 0;
  }
  if (fabs(_value) < DBL_MIN)
  {
    return (_ternary == 0 && mpfr_cmp_d(_reference, _value) == 0) ? 0 : ERANGE;
  }
  return 0;
}

static void Keep(double _error, const double* _in, int _arguments, double _out, int _errorNumber)
{
  // Sorted by error, the greatest first, holding the greatest @HARD_KEPT@ seen.
  if (g_hardCount == @HARD_KEPT@ && _error <= g_hard[g_hardCount - 1].error)
  {
    return;
  }
  int at = g_hardCount < @HARD_KEPT@ ? g_hardCount++ : g_hardCount - 1;
  while (at > 0 && g_hard[at - 1].error < _error)
  {
    g_hard[at] = g_hard[at - 1];
    --at;
  }
  g_hard[at].error = _error;
  for (int index = 0; index < 3; ++index)
  {
    g_hard[at].in[index] = index < _arguments ? BitsOf(_in[index]) : 0;
  }
  g_hard[at].out = BitsOf(_out);
  g_hard[at].errorNumber = _errorNumber;
}

static void Show(const char* _label, const Function* _function, const double* _in, double _ours, int _oursError,
                 double _expected, int _error, double _ulps)
{
  if (g_shown++ >= 20)
  {
    return;
  }
  printf("%s %s", _label, _function->name);
  for (int index = 0; index < _function->arguments; ++index)
  {
    printf(" %a", _in[index]);
  }
  printf(" ours %a errno %d expected %a errno %d error %.4g ulp\n", _ours, _oursError, _expected, _error, _ulps);
}

static void CheckOne(const Function* _function, const double* _in, int _special)
{
  mpfr_t reference;
  mpfr_init2(reference, 256);
  *nc_NcLibcErrno() = 0;
  const double ours = _function->arguments == 1   ? _function->ours1(_in[0])
                      : _function->arguments == 2 ? _function->ours2(_in[0], _in[1])
                                                  : _function->ours3(_in[0], _in[1], _in[2]);
  const int oursError = *nc_NcLibcErrno();
  const int ternary = Reference(_function, _in, reference);
  ++g_cases;
  int over = 0, specialWrong = 0;
  double error = 0, rounded;
  if (mpfr_nan_p(reference))
  {
    rounded = NAN;
    over = !isnan(ours);
  }
  else
  {
    rounded = CorrectlyRounded(reference);
    if (isinf(rounded))
    {
      over = ours != rounded;
    }
    else if (isnan(ours))
    {
      over = 1;
    }
    else if (isinf(ours))
    {
      // Only where the result is past what a double holds, and with the sign it has.
      over = !(mpfr_cmpabs(reference, g_doubleMax) > 0 && (signbit(ours) != 0) == (mpfr_signbit(reference) != 0));
    }
    else
    {
      error = ErrorUlps(ours, reference);
      over = !(error <= 1.0);
      // A special value is exact wherever the correctly rounded result is the exact one.
      if (_special && ternary == 0 && mpfr_cmp_d(reference, rounded) == 0 && BitsOf(ours) != BitsOf(rounded))
      {
        specialWrong = 1;
      }
    }
  }
  const int errorNumber = ErrnoFor(ours, _in, _function->arguments, reference, ternary);
  const int wantedError = ErrnoFor(rounded, _in, _function->arguments, reference, ternary);
  if (over)
  {
    ++g_over;
    Show("WRONG", _function, _in, ours, oursError, rounded, wantedError, error);
  }
  else if (specialWrong)
  {
    Show("SPECIAL", _function, _in, ours, oursError, rounded, wantedError, error);
  }
  g_specialWrong += specialWrong;
  if (oursError != errorNumber)
  {
    ++g_errnoWrong;
    Show("ERRNO", _function, _in, ours, oursError, ours, errorNumber, error);
  }
  if (error > g_maxError)
  {
    g_maxError = error;
    g_maxOurs = ours;
    memcpy(g_maxIn, _in, sizeof g_maxIn);
  }
  if (!isnan(rounded) && !isinf(rounded))
  {
    Keep(error, _in, _function->arguments, rounded, wantedError);
  }
  mpfr_clear(reference);
}

static uint64_t g_state;

// splitmix64, so that a run is the same for a seed on every machine.
static uint64_t Next(void)
{
  uint64_t z = (g_state += 0x9e3779b97f4a7c15ULL);
  z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
  z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
  return z ^ (z >> 31);
}

static double Fraction(void) { return (double)(Next() >> 11) * 0x1p-53; }

static double FromRange(const Range* _range)
{
  const double u = Fraction();
  switch (_range->kind)
  {
  case 'l':
  case 's':
  {
    const double value = exp2(log2(_range->low) + u * (log2(_range->high) - log2(_range->low)));
    return _range->kind == 's' && (Next() & 1) ? -value : value;
  }
  case 'i':
    return floor(_range->low + u * (_range->high - _range->low + 1));
  default:
    return _range->low + u * (_range->high - _range->low);
  }
}

// A finite double, uniform over the bit patterns: a random sign, exponent and fraction.
static double FromBits(void)
{
  for (;;)
  {
    const uint64_t bits = Next();
    if (((bits >> 52) & 0x7ff) != 0x7ff)
    {
      return DoubleOf(bits);
    }
  }
}

static void Special(const Function* _function, const double* _values, int _count)
{
  double in[3] = {0, 0, 0};
  for (int first = 0; first < _count; ++first)
  {
    in[0] = _values[first];
    if (_function->arguments == 1)
    {
      CheckOne(_function, in, 1);
      continue;
    }
    for (int second = 0; second < _count; ++second)
    {
      in[1] = _values[second];
      if (_function->arguments == 2)
      {
        CheckOne(_function, in, 1);
        continue;
      }
      for (int third = 0; third < _count; ++third)
      {
        in[2] = _values[third];
        CheckOne(_function, in, 1);
      }
    }
  }
}

static void RunSpecial(const Function* _function)
{
  // The values every function meets, then each threshold, with its neighbors where one or two arguments pair them (for
  // three a triple of all of those is too many).
  static const double BASE[] = {0.0, -0.0, INFINITY, -INFINITY, NAN, DBL_MIN, -DBL_MIN, 0x1p-1074, -0x1p-1074, DBL_MAX,
                                -DBL_MAX, 1.0, -1.0, 0.5, -0.5, 2.0, -2.0};
  const int baseCount = sizeof BASE / sizeof BASE[0];
  const int per = _function->arguments == 3 ? 2 : 6;
  double* values = malloc((baseCount + _function->thresholdCount * per) * sizeof(double));
  int count = 0;
  for (int index = 0; index < baseCount; ++index)
  {
    values[count++] = BASE[index];
  }
  for (int index = 0; index < _function->thresholdCount; ++index)
  {
    const double threshold = _function->thresholds[index];
    values[count++] = threshold;
    values[count++] = -threshold;
    if (_function->arguments != 3)
    {
      values[count++] = nextafter(threshold, INFINITY);
      values[count++] = nextafter(threshold, 0.0);
      values[count++] = -nextafter(threshold, INFINITY);
      values[count++] = -nextafter(threshold, 0.0);
    }
  }
  Special(_function, values, count);
  free(values);
}

static void RunRandom(const Function* _function, unsigned long long _count)
{
  double in[3] = {0, 0, 0};
  for (unsigned long long index = 0; index < _count; ++index)
  {
    const int byBits = (Next() & 1) == 0;
    for (int argument = 0; argument < _function->arguments; ++argument)
    {
      const int pick = (int)(Next() % (unsigned)_function->rangeCounts[argument]);
      in[argument] = byBits ? FromBits() : FromRange(&_function->ranges[argument][pick]);
    }
    CheckOne(_function, in, 0);
  }
}

@TABLE@

int main(int _argc, char** _argv)
{
  if (_argc < 3)
  {
    fprintf(stderr, "driver NAME special | driver NAME random COUNT SEED\n");
    return 2;
  }
  mpfr_set_emin(-4096);
  mpfr_set_emax(4096);
  mpfr_init2(g_doubleMax, 53);
  mpfr_set_d(g_doubleMax, DBL_MAX, MPFR_RNDN);
  for (size_t index = 0; index < sizeof g_functions / sizeof g_functions[0]; ++index)
  {
    const Function* function = &g_functions[index];
    if (strcmp(function->name, _argv[1]) != 0)
    {
      continue;
    }
    if (strcmp(_argv[2], "special") == 0)
    {
      RunSpecial(function);
    }
    else
    {
      g_state = strtoull(_argv[4], NULL, 0) * 2654435761ULL + 1;
      RunRandom(function, strtoull(_argv[3], NULL, 0));
    }
    printf("RESULT %s %llu %llu %llu %llu\n", function->name, g_cases, g_over, g_errnoWrong, g_specialWrong);
    printf("MAX %s %.17g %a %a %a %a\n", function->name, g_maxError, g_maxIn[0], g_maxIn[1], g_maxIn[2], g_maxOurs);
    for (int hard = 0; hard < g_hardCount; ++hard)
    {
      printf("@TABLE_DOUBLE@ %s %d %016llx %016llx %016llx %016llx %d %.6g\n", function->name, function->arguments,
             (unsigned long long)g_hard[hard].in[0], (unsigned long long)g_hard[hard].in[1],
             (unsigned long long)g_hard[hard].in[2], (unsigned long long)g_hard[hard].out, g_hard[hard].errorNumber,
             g_hard[hard].error);
    }
    return 0;
  }
  fprintf(stderr, "driver: no function %s\n", _argv[1]);
  return 2;
}
"""

def run(command, **keywords):
  result = subprocess.run(command, capture_output=True, text=True, **keywords)
  if result.returncode != 0:
    sys.exit(f"CheckMath: {' '.join(str(part) for part in command)} failed:\n{result.stdout}{result.stderr}")
  return result.stdout


def build(clang, directory, names, double_names, sanitize):
  """The library's mathematics with every name it defines renamed, and the drivers, linked into programs.

  Returns the float program, the double program (each None when no function wants it) and the names the library has."""
  flags = ["-std=c23", "-O2", "-fno-builtin", "-ffp-contract=off", "-mlong-double-64", "-nostdinc"]
  flags += ["-isystem", str(LIBC), "-I", str(REPOSITORY / "Apps"), "-I", str(REPOSITORY)]
  sanitizers = ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"] if sanitize else []
  objects = []
  for source in SOURCES:
    target = directory / (source.stem + ".o")
    run([clang, *flags, *sanitizers, "-c", str(source), "-o", str(target)])
    objects.append(str(target))
  library = directory / "library.o"
  run(["ld", "-r", *objects, "-o", str(library)])
  defined = run(["nm", "--defined-only", "--extern-only", str(library)]).split()
  names_defined = {defined[index + 2] for index in range(0, len(defined) - 2, 3)}
  missing = [name for name in names + double_names if name not in names_defined]
  if missing:
    sys.exit(f"CheckMath: the library does not define {', '.join(missing)}")
  renames = directory / "renames.txt"
  renames.write_text("".join(f"{name} nc_{name}\n" for name in sorted(names_defined)))
  run(["objcopy", f"--redefine-syms={renames}", str(library)])
  return library, sanitizers, names_defined


def link(clang, directory, library, sanitizers, text, stem):
  driver_source = directory / (stem + ".c")
  driver_source.write_text(text)
  program = directory / stem
  run([clang, "-std=c23", "-O2", "-ffp-contract=off", *sanitizers, str(driver_source), str(library), "-lmpfr", "-lgmp",
       "-lm", "-o", str(program)])
  return program


def build_float(clang, directory, library, sanitizers, names):
  declarations = []
  table = ["typedef struct Function {", "  const char* name;", "  int arguments;", "  float (*ours1)(float);",
           "  float (*ours2)(float, float);", "  float (*ours3)(float, float, float);",
           "  long double (*reference)(long double);", "  int (*mpfr1)(mpfr_ptr, mpfr_srcptr, mpfr_rnd_t);",
           "  int (*mpfr2)(mpfr_ptr, mpfr_srcptr, mpfr_srcptr, mpfr_rnd_t);",
           "  int (*mpfr3)(mpfr_ptr, mpfr_srcptr, mpfr_srcptr, mpfr_srcptr, mpfr_rnd_t);", "  int everyByMpfr;",
           "} Function;", "static const Function g_functions[] = {"]
  for name in names:
    arguments, mpfr, reference, every = FUNCTIONS[name]
    parameters = ", ".join(["float"] * arguments)
    declarations.append(f"float nc_{name}({parameters});")
    ours = ["NULL", "NULL", "NULL"]
    ours[arguments - 1] = f"nc_{name}"
    calls = ["NULL", "NULL", "NULL"]
    calls[arguments - 1] = mpfr
    table.append(f'  {{"{name}", {arguments}, {ours[0]}, {ours[1]}, {ours[2]}, {reference or "NULL"}, {calls[0]}, '
                 f"{calls[1]}, {calls[2]}, {int(every)}}},")
  table.append("};")
  text = DRIVER.replace("@DECLARATIONS@", "\n".join(declarations)).replace("@TABLE@", "\n".join(table))
  text = text.replace("@HARD_KEPT@", str(HARD_KEPT)).replace("@SAMPLE_ONE_IN@", str(SAMPLE_ONE_IN))
  text = text.replace("@FILTER_ULP_FRACTION@", FILTER_ULP_FRACTION)
  return link(clang, directory, library, sanitizers, text, "driver")


def build_double(clang, directory, library, sanitizers, names):
  declarations = []
  arrays = []
  table = ["static const Function g_functions[] = {"]
  for name in names:
    arguments, mpfr, ranges, thresholds = DOUBLE_FUNCTIONS[name]
    declarations.append(f"double nc_{name}({', '.join(['double'] * arguments)});")
    pointers, counts = [], []
    for index in range(3):
      if index < arguments:
        chosen = ranges[index] if len(ranges) > 1 else ranges[0]
        body = ", ".join(f"{{'{kind}', {low.hex()}, {high.hex()}}}" for kind, low, high in chosen)
        arrays.append(f"static const Range g_{name}Ranges{index}[] = {{{body}}};")
        pointers.append(f"g_{name}Ranges{index}")
        counts.append(str(len(chosen)))
      else:
        pointers.append("NULL")
        counts.append("0")
    values = ", ".join(float(value).hex() for value in thresholds)
    arrays.append(f"static const double g_{name}Thresholds[] = {{{values}}};")
    ours = ["NULL", "NULL", "NULL"]
    ours[arguments - 1] = f"nc_{name}"
    calls = ["NULL", "NULL", "NULL"]
    calls[arguments - 1] = mpfr
    table.append(f'  {{"{name}", {arguments}, {", ".join(ours)}, {", ".join(calls)}, {{{", ".join(pointers)}}}, '
                 f"{{{', '.join(counts)}}}, g_{name}Thresholds, {len(thresholds)}}},")
  table.append("};")
  text = DRIVER_DOUBLE.replace("@DECLARATIONS@", "\n".join(declarations))
  text = text.replace("@TABLE@", "\n".join(arrays + table)).replace("@HARD_KEPT@", str(HARD_KEPT))
  text = text.replace("@TABLE_DOUBLE@", TABLE_DOUBLE)
  return link(clang, directory, library, sanitizers, text, "driverDouble")


def run_float(program, name, arguments):
  count = FUNCTIONS[name][0]
  jobs = []
  if count == 1:
    span = 1 << 32
    chunks = max(arguments.jobs * 8, 1)
    step = span // chunks
    for index in range(chunks):
      first, last = index * step, (index + 1) * step - 1
      jobs.append((first, last))
  else:
    per = max((arguments.random or FLOAT_RANDOM) // (arguments.jobs * 4), 1)
    jobs = [(1, per) for _ in range(arguments.jobs * 4)]
  totals = [0] * 6
  wrong_lines = []
  hard = []

  def one(job, index):
    first, last = job
    seed = arguments.seed * 1_000_003 + index
    # A sampled run takes every --one-in-th float, so it still reaches every exponent.
    return run([str(program), name, str(first), str(last), str(seed), str(max(arguments.one_in, 1))])

  with ThreadPoolExecutor(max_workers=arguments.jobs) as pool:
    outputs = list(pool.map(lambda pair: one(*pair), [(job, index) for index, job in enumerate(jobs)]))
  for output in outputs:
    for line in output.splitlines():
      parts = line.split()
      if parts[0] == "RESULT":
        totals = [total + int(value) for total, value in zip(totals, parts[2:8])]
      elif parts[0] == "HARD":
        hard.append((float(parts[8]), line))
      elif parts[0] in ("WRONG", "FILTER"):
        wrong_lines.append(line)
  cases, wrong, errno_wrong, by_mpfr, sampled, filter_wrong = totals
  print(f"CheckMath: {name}: {cases} inputs, {wrong} results wrong, {errno_wrong} errno wrong; {by_mpfr} by MPFR, "
        f"{sampled} sampled, {filter_wrong} filter wrong")
  for line in wrong_lines[:20]:
    print(f"  {line}")
  hard.sort()
  return bool(wrong or errno_wrong or filter_wrong), [line for _, line in hard[:HARD_KEPT]]


def run_double(program, name, arguments):
  chunks = max(arguments.jobs * 4, 1)
  per = max(-(-(arguments.random or DOUBLE_RANDOM) // chunks), 1)
  commands = [[str(program), name, "special"]]
  for index in range(chunks):
    commands.append([str(program), name, "random", str(per), str(arguments.seed * 1_000_003 + index)])
  with ThreadPoolExecutor(max_workers=arguments.jobs) as pool:
    outputs = list(pool.map(run, commands))
  totals = [0] * 4
  worst = (-1.0, "")
  shown = []
  hard = []
  for output in outputs:
    for line in output.splitlines():
      parts = line.split()
      if parts[0] == "RESULT":
        totals = [total + int(value) for total, value in zip(totals, parts[2:6])]
      elif parts[0] == "MAX":
        if float(parts[2]) > worst[0]:
          worst = (float(parts[2]), " ".join(parts[3:3 + DOUBLE_FUNCTIONS[name][0]]))
      elif parts[0] == TABLE_DOUBLE:
        hard.append((float(parts[8]), line))
      elif parts[0] in ("WRONG", "SPECIAL", "ERRNO"):
        shown.append(line)
  cases, over, errno_wrong, special_wrong = totals
  print(f"CheckMath: {name}: {cases} inputs, max error {worst[0]:.4g} ulp at {worst[1]}; {over} over 1 ulp, "
        f"{errno_wrong} errno wrong, {special_wrong} special wrong")
  for line in shown[:20]:
    print(f"  {line}")
  hard.sort(reverse=True)
  return bool(over or errno_wrong or special_wrong), [line for _, line in hard[:HARD_KEPT]]


def main():
  parser = argparse.ArgumentParser(description="Checks the library's mathematics against MPFR.")
  parser.add_argument("--clang", default="clang", help="the clang binary (default: clang on the PATH)")
  parser.add_argument("--functions", default="", help="a comma-separated list: a name ending in f is a float function, "
                      "any other a double one (default: every float one, and every double one the library has)")
  parser.add_argument("--one-in", type=int, default=1, help="check one float in this many, for a quicker run")
  parser.add_argument("--random", type=int, default=None, help=f"random inputs for a function of more than one float "
                      f"(default {FLOAT_RANDOM}), or for each double function (default {DOUBLE_RANDOM})")
  parser.add_argument("--jobs", type=int, default=os.cpu_count() or 1)
  parser.add_argument("--seed", type=int, default=1)
  parser.add_argument("--sanitize", action="store_true", help="build both under ASan and UBSan, for a sampled run")
  parser.add_argument("--table", help="write the hard cases found to this file, one per line")
  arguments = parser.parse_args()

  requested = [name for name in arguments.functions.split(",") if name]
  unknown = [name for name in requested if name not in FUNCTIONS and name not in DOUBLE_FUNCTIONS]
  if unknown:
    sys.exit(f"CheckMath: no such function: {', '.join(unknown)}")
  names = [name for name in requested if name in FUNCTIONS] if requested else list(FUNCTIONS)
  double_names = [name for name in requested if name in DOUBLE_FUNCTIONS]
  version = run([arguments.clang, "--version"]).splitlines()[0]
  print(f"CheckMath: {version}")

  with tempfile.TemporaryDirectory() as temporary:
    directory = pathlib.Path(temporary)
    library, sanitizers, defined = build(arguments.clang, directory, names, double_names, arguments.sanitize)
    if not requested:
      double_names = [name for name in DOUBLE_FUNCTIONS if name in defined]
    failures = 0
    hard_lines = []
    if names:
      program = build_float(arguments.clang, directory, library, sanitizers, names)
      for name in names:
        failed, lines = run_float(program, name, arguments)
        failures += failed
        hard_lines += lines
    if double_names:
      program = build_double(arguments.clang, directory, library, sanitizers, double_names)
      for name in double_names:
        failed, lines = run_double(program, name, arguments)
        failures += failed
        hard_lines += lines

  if arguments.table:
    pathlib.Path(arguments.table).write_text("".join(f"{line}\n" for line in hard_lines))
  print(f"CheckMath: {len(names) + len(double_names)} functions, {failures} with failures")
  return 1 if failures else 0


if __name__ == "__main__":
  sys.exit(main())
