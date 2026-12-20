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
# It runs on Linux, on demand and not in CI: it needs MPFR and GMP (Ubuntu's libmpfr-dev) and a few hours of processor
# time for the full set. --functions picks some, and --one-in checks a sample of the inputs. The hard cases it finds,
# the inputs closest to a midpoint, are written by --table for the known-answer tests CI runs.
#
# Nothing beyond the Python standard library, a clang, MPFR and GMP.

import argparse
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


def run(command, **keywords):
  result = subprocess.run(command, capture_output=True, text=True, **keywords)
  if result.returncode != 0:
    sys.exit(f"CheckMath: {' '.join(str(part) for part in command)} failed:\n{result.stdout}{result.stderr}")
  return result.stdout


def build(clang, directory, names, sanitize):
  """The library's mathematics with every name it defines renamed, and the driver, linked into one program."""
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
  missing = [name for name in names if name not in names_defined]
  if missing:
    sys.exit(f"CheckMath: the library does not define {', '.join(missing)}")
  renames = directory / "renames.txt"
  renames.write_text("".join(f"{name} nc_{name}\n" for name in sorted(names_defined)))
  run(["objcopy", f"--redefine-syms={renames}", str(library)])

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
  driver_source = directory / "driver.c"
  driver_source.write_text(text)
  program = directory / "driver"
  run([clang, "-std=c23", "-O2", "-ffp-contract=off", *sanitizers, str(driver_source), str(library), "-lmpfr", "-lgmp",
       "-lm", "-o", str(program)])
  return program


def main():
  parser = argparse.ArgumentParser(description="Checks the library's float mathematics against MPFR.")
  parser.add_argument("--clang", default="clang", help="the clang binary (default: clang on the PATH)")
  parser.add_argument("--functions", default="", help="a comma-separated list (default: every one the library has)")
  parser.add_argument("--one-in", type=int, default=1, help="check one float in this many, for a quicker run")
  parser.add_argument("--random", type=int, default=20_000_000, help="random inputs for a function of more than one")
  parser.add_argument("--jobs", type=int, default=os.cpu_count() or 1)
  parser.add_argument("--seed", type=int, default=1)
  parser.add_argument("--sanitize", action="store_true", help="build both under ASan and UBSan, for a sampled run")
  parser.add_argument("--table", help="write the hard cases found to this file, one per line")
  arguments = parser.parse_args()

  names = [name for name in arguments.functions.split(",") if name] or list(FUNCTIONS)
  unknown = [name for name in names if name not in FUNCTIONS]
  if unknown:
    sys.exit(f"CheckMath: no such function: {', '.join(unknown)}")
  version = run([arguments.clang, "--version"]).splitlines()[0]
  print(f"CheckMath: {version}")

  with tempfile.TemporaryDirectory() as temporary:
    program = build(arguments.clang, pathlib.Path(temporary), names, arguments.sanitize)
    failures = 0
    hard_lines = []
    for name in names:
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
        per = max(arguments.random // (arguments.jobs * 4), 1)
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
      if wrong or errno_wrong or filter_wrong:
        failures += 1
      hard.sort()
      hard_lines += [line for _, line in hard[:HARD_KEPT]]

  if arguments.table:
    pathlib.Path(arguments.table).write_text("".join(f"{line}\n" for line in hard_lines))
  print(f"CheckMath: {len(names)} functions, {failures} with failures")
  return 1 if failures else 0


if __name__ == "__main__":
  sys.exit(main())
