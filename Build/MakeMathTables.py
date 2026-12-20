#!/usr/bin/env python3
# MakeMathTables.py — writes the constants and tables the library's mathematics uses, computed here and not copied.
#
# Every number comes from arithmetic on integers, fractions and decimals of the Python standard library: pi from
# Machin's formula, 2/pi from pi, arctangents from the series for the arctangent after halving the angle. Nothing is
# taken from another implementation's tables (AGENTS.md R14). One function below makes each table, and `main` writes
# them to Apps/Libc/MathTrigTables.c, MathGammaTables.c and the other Math*Tables.c files, which are committed. A
# change to a table is made here and regenerated:
#
#   python3 Build/MakeMathTables.py            writes every file
#   python3 Build/MakeMathTables.py --check    fails when a committed file is not what this would write
#
# MathTrigTables.c is used by Apps/Libc/MathTrigonometric.c, and MathTables.c, the double-double constants of the
# logarithms and exponentials, by MathExponential.c and MathDoubleDouble.c. The tables of other parts of the
# mathematics belong in their own functions here, and in their own output files: the error function's, which
# Apps/Libc/MathError.c uses, are written to Apps/Libc/MathErrorTables.c by write_error_tables, and the gamma functions',
# which Apps/Libc/MathGamma.c uses, to Apps/Libc/MathGammaTables.c by write_gamma_tables.

import argparse
import decimal
import fractions
import math
import pathlib
import sys

REPOSITORY = pathlib.Path(__file__).resolve().parent.parent
TRIG_OUTPUT = REPOSITORY / "Apps" / "Libc" / "MathTrigTables.c"
GAMMA_OUTPUT = REPOSITORY / "Apps" / "Libc" / "MathGammaTables.c"
CONSTANTS_OUTPUT = REPOSITORY / "Apps" / "Libc" / "MathTables.c"
ERROR_OUTPUT = REPOSITORY / "Apps" / "Libc" / "MathErrorTables.c"
TRIG_DOUBLE_OUTPUT = REPOSITORY / "Apps" / "Libc" / "MathTrigonometricDoubleTables.c"
EXPONENTIAL_DOUBLE_OUTPUT = REPOSITORY / "Apps" / "Libc" / "MathExponentialDoubleTables.c"
GAMMA_DOUBLE_OUTPUT = REPOSITORY / "Apps" / "Libc" / "MathGammaDoubleTables.c"

DIGITS = 200
decimal.getcontext().prec = DIGITS

# The array sizes below are the ones of Apps/Libc/NcLibcMathTrig.h.
TWO_OVER_PI_WORDS = 11
ATAN_TABLE_STEPS = 8
NC_SINE_TERMS = 7
NC_COSINE_TERMS = 8
NC_ARCTANGENT_TERMS = 6

# The array sizes below are the ones of Apps/Libc/NcLibcMathGamma.h.
GAMMA_LOG_FIRST = 48
GAMMA_LOG_LAST = 96
GAMMA_ATANH_TERMS = 7
GAMMA_STIRLING_TERMS = 17
GAMMA_RECIPROCAL_TERMS = 34
GAMMA_SINE_TERMS = 17


def machin_pi():
  """pi = 16 arctan(1/5) - 4 arctan(1/239), each by its series."""

  def arctan_inverse(n):
    n = decimal.Decimal(n)
    power = 1 / n
    total = power
    square = n * n
    term_count = 1
    sign = 1
    while abs(power) > decimal.Decimal(10) ** -(DIGITS + 5):
      power /= square
      term_count += 2
      sign = -sign
      total += sign * power / term_count
    return total

  return 16 * arctan_inverse(5) - 4 * arctan_inverse(239)


PI = machin_pi()


def arctan(value):
  """arctan of a decimal: the angle is halved six times with arctan(x) = 2 arctan(x / (1 + sqrt(1 + x^2)))."""
  value = decimal.Decimal(value)
  halvings = 6
  for _ in range(halvings):
    value = value / (1 + (1 + value * value).sqrt())
  total = value
  power = value
  square = value * value
  count = 1
  sign = 1
  while abs(power) > decimal.Decimal(10) ** -(DIGITS + 5):
    power *= square
    count += 2
    sign = -sign
    total += sign * power / count
  return total * (1 << halvings)


def round_to_double(value):
  """The double nearest to a decimal, and the double nearest to what is left."""
  high = float(value)
  low = float(value - decimal.Decimal(high))
  return high, low


def round_bits(value, bits):
  """A decimal rounded to `bits` significant bits, as a decimal."""
  value = decimal.Decimal(value)
  if value == 0:
    return value
  exponent = 0
  magnitude = abs(value)
  while magnitude >= 2:
    magnitude /= 2
    exponent += 1
  while magnitude < 1:
    magnitude *= 2
    exponent -= 1
  scaled = value / (decimal.Decimal(2) ** (exponent - bits + 1))
  return scaled.to_integral_value(rounding=decimal.ROUND_HALF_EVEN) * (decimal.Decimal(2) ** (exponent - bits + 1))


def hex_double(value):
  return float(value).hex()


def hex_float(value):
  """The float nearest to a decimal, written as a hexadecimal floating constant with the suffix f."""
  import struct

  single = struct.unpack("<f", struct.pack("<f", float(value)))[0]
  # float() rounds to a double first; the double is within 2^-53 of the value and a float is 2^-24 wide, so the second
  # rounding differs only for a value within 2^-53 relative of a midpoint, which the check below excludes.
  scaled = decimal.Decimal(single)
  next_bits = struct.unpack("<I", struct.pack("<f", single))[0] + 1
  neighbor = decimal.Decimal(struct.unpack("<f", struct.pack("<I", next_bits))[0])
  midpoint = (scaled + neighbor) / 2
  assert abs(value - midpoint) > decimal.Decimal(10) ** -14 * abs(value)
  text = single.hex()
  mantissa, exponent = text.split("p")
  return f"{mantissa}p{exponent}f"


def two_over_pi_words():
  """2/pi as 32-bit words, most significant first. Word w holds the bits of weight 2^(-32w+31) down to 2^(-32w): the
  first word is the integer part and is zero, since 2/pi is below 1, and the table reads as a fixed-point number with
  its binary point after bit 31 of word 0. Payne and Hanek's reduction takes a window of these bits at any position."""
  bits = 32 * TWO_OVER_PI_WORDS - 32
  # floor(2^bits * 2 / pi), with a pi long enough that the floor is exact.
  scale = decimal.Decimal(2) ** (bits + 1)
  fixed = int((scale / PI).to_integral_value(rounding=decimal.ROUND_FLOOR))
  words = [0]
  for index in range(TWO_OVER_PI_WORDS - 1):
    shift = 32 * (TWO_OVER_PI_WORDS - 2 - index)
    words.append((fixed >> shift) & 0xFFFFFFFF)
  return words


def pi_over_2_parts():
  """pi/2 as three doubles for the reduction by subtraction: the first two have 33 significant bits, so that a small
  integer times one is exact, and the third is the rest as a double."""
  half = PI / 2
  first = round_bits(half, 33)
  second = round_bits(half - first, 33)
  third = float(half - first - second)
  return float(first), float(second), third


def atan_table():
  """arctan(k / 8) for k = 0 to 8, each as two doubles, whose sum is within 2^-106 of it."""
  rows = []
  for step in range(ATAN_TABLE_STEPS + 1):
    value = arctan(decimal.Decimal(step) / ATAN_TABLE_STEPS) if step else decimal.Decimal(0)
    rows.append(round_to_double(value))
  return rows


def double_double(value):
  return round_to_double(value)


def taylor_sine(count):
  """The coefficients of x^3, x^5, ... of sine: (-1)^k / (2k+1)!, as doubles."""
  result = []
  factorial = 1
  for k in range(1, count + 1):
    factorial *= (2 * k) * (2 * k + 1)
    result.append(float(fractions.Fraction((-1) ** k, factorial)))
  return result


def taylor_cosine(count):
  """The coefficients of x^2, x^4, ... of cosine: (-1)^k / (2k)!, as doubles."""
  result = []
  factorial = 1
  for k in range(1, count + 1):
    factorial *= (2 * k - 1) * (2 * k)
    result.append(float(fractions.Fraction((-1) ** k, factorial)))
  return result


def taylor_arctangent(count):
  """The coefficients of x^3, x^5, ... of the arctangent: (-1)^k / (2k+1), as doubles."""
  return [float(fractions.Fraction((-1) ** k, 2 * k + 1)) for k in range(1, count + 1)]


# How many bits the head of a split constant keeps, so that a small integer times it is exact in a double.
SPLIT_HEAD_BITS = 40


def double_double_of(value):
  """(high, low): the double nearest a decimal, and the double nearest what is left."""
  high = float(fractions.Fraction(value))
  return high, float(fractions.Fraction(value) - fractions.Fraction(high))


def split_constant(value):
  """(head, tail): head is the value rounded to SPLIT_HEAD_BITS bits, tail the double nearest what is left."""
  exact = fractions.Fraction(value)
  scale = 1
  while exact * scale < 2 ** (SPLIT_HEAD_BITS - 1):
    scale *= 2
  head = fractions.Fraction(round(exact * scale), scale)
  return float(head), float(exact - head)


def constants_table():
  """The double-double constants the logarithms and exponentials share, indexed as NcLibcMath.h's NC_LIBC_MATH_*."""
  ln2 = decimal.Decimal(2).ln()
  split_comment = "ln 2, its head the first 40 bits and its tail the double nearest the rest"
  entries = [
    ("NC_LIBC_MATH_LN2", "ln 2", double_double_of(ln2)),
    ("NC_LIBC_MATH_LN2_SPLIT", split_comment, split_constant(ln2)),
    ("NC_LIBC_MATH_LOG2E", "1 / ln 2", double_double_of(1 / ln2)),
    ("NC_LIBC_MATH_LOG10E", "1 / ln 10", double_double_of(1 / decimal.Decimal(10).ln())),
  ]
  lines = []
  for name, comment, (high, low) in entries:
    lines.append(f"  // {comment}")
    lines.append(f"  [{name}] = {{{hex_double(high)}, {hex_double(low)}}},")
  return lines


BIG_LIMBS = 8
BIG_FRACTION_BITS = 192


def big_words(value):
  """floor(value * 2^192) as eight 32-bit limbs, least significant first: MathExtendedPrecision.c's fixed point."""
  exact = decimal.Decimal(value) * (decimal.Decimal(2) ** BIG_FRACTION_BITS)
  scaled = int(exact.to_integral_value(decimal.ROUND_FLOOR))
  return [f"0x{(scaled >> (32 * index)) & 0xFFFFFFFF:08x}u" for index in range(BIG_LIMBS)]


def write_constants():
  """The text of MathTables.c."""
  out = []
  out.append("// MathTables.c — the constants and tables the library's mathematics needs. Generated by")
  out.append("// Build/MakeMathTables.py, which says how, and holds nothing typed by hand: change that script and")
  out.append("// write this file again.")
  out.append('#include "NcLibcMath.h"')
  out.append("")
  out.append("const NcLibcDd NcLibcMathConstants[NC_LIBC_MATH_CONSTANT_COUNT] = {")
  out += constants_table()
  out.append("};")
  out.append("")
  out.append("// ln 2 and 1 / ln 2 to 192 fractional bits, as eight 32-bit limbs, least significant first.")
  ln2 = decimal.Decimal(2).ln()
  for name, value in (("NcLibcMathBigLn2", ln2), ("NcLibcMathBigLog2e", 1 / ln2)):
    out.append(format_array("uint32_t", name, big_words(value), 8).rstrip("\n"))
  return "\n".join(out) + "\n"


def format_array(kind, name, values, per_line, labels=None):
  """A C array. With labels, each value has a line of its own and its label as a comment, which clang-format keeps."""
  lines = []
  if labels:
    for value, label in zip(values, labels):
      lines.append(f"  // {label}\n  {value},")
  else:
    for start in range(0, len(values), per_line):
      lines.append("  " + ", ".join(values[start : start + per_line]) + ",")
  return f"const {kind} {name}[{len(values)}] = {{\n" + "\n".join(lines) + "\n};\n"


def write_trig_tables():
  """The text of MathTrigTables.c."""
  words = two_over_pi_words()
  first, second, third = pi_over_2_parts()
  atan_rows = atan_table()
  pi_high, pi_low = double_double(PI)
  half_high, half_low = double_double(PI / 2)

  out = []
  out.append("// MathTrigTables.c — the constants and tables of the trigonometric functions of math.h")
  out.append("// (MathTrigonometric.c).")
  out.append("//")
  out.append("// Generated by Build/MakeMathTables.py from Machin's formula for pi, the series of the arctangent and")
  out.append("// the Taylor series of the sine and cosine; nothing in it is copied from another library. Do not edit")
  out.append("// it: change the script and run `python3 Build/MakeMathTables.py`. Build/MakeMathTables.py --check")
  out.append("// fails when this file is not what the script writes.")
  out.append('#include "NcLibcMathTrig.h"')
  out.append("")
  out.append("// 2/pi as 32-bit words, most significant first. Word 0 is the integer part, which is zero, so that a")
  out.append("// window of bits can start a little before the point.")
  out.append(format_array("uint32_t", "NcLibcTrigTwoOverPiWords", [f"0x{word:08x}u" for word in words], 6))
  out.append("// pi/2 in three parts: the first two have 33 significant bits and the third is the rest as a double,")
  out.append("// so that the integer k times either of the first two is exact for k up to 2^20.")
  parts = [hex_double(first), hex_double(second), hex_double(third)]
  out.append(format_array("double", "NcLibcTrigHalfPiParts", parts, 1, ["33 bits", "33 bits", "the rest"]))
  out.append("// 2/pi, the double nearest to it, for choosing the multiple of pi/2 nearest an argument.")
  out.append(f"const double NcLibcTrigTwoOverPi = {hex_double(float(2 / PI))};")
  out.append("")
  out.append("// pi and pi/2 as the sum of two doubles, and the floats nearest to pi, pi/2, pi/4 and 3pi/4.")
  out.append(format_array("double", "NcLibcTrigPi", [hex_double(pi_high), hex_double(pi_low)], 1, ["high", "low"]))
  half = [hex_double(half_high), hex_double(half_low)]
  out.append(format_array("double", "NcLibcTrigHalfPi", half, 1, ["high", "low"]))
  floats = [hex_float(PI), hex_float(PI / 2), hex_float(PI / 4), hex_float(3 * PI / 4)]
  out.append(format_array("float", "NcLibcTrigPiFloats", floats, 1, ["pi", "pi/2", "pi/4", "3pi/4"]))
  out.append("// The Taylor coefficients, each the double nearest to the exact fraction: the sine's of x^3 to x^15,")
  out.append("// the cosine's of x^2 to x^16, and the arctangent's of x^3 to x^13.")
  odd = lambda count: [f"x^{2 * k + 1}" for k in range(1, count + 1)]
  even = lambda count: [f"x^{2 * k}" for k in range(1, count + 1)]
  sine = [hex_double(v) for v in taylor_sine(NC_SINE_TERMS)]
  cosine = [hex_double(v) for v in taylor_cosine(NC_COSINE_TERMS)]
  arctangent = [hex_double(v) for v in taylor_arctangent(NC_ARCTANGENT_TERMS)]
  out.append(format_array("double", "NcLibcTrigSineCoefficients", sine, 1, odd(NC_SINE_TERMS)))
  out.append(format_array("double", "NcLibcTrigCosineCoefficients", cosine, 1, even(NC_COSINE_TERMS)))
  out.append(format_array("double", "NcLibcTrigArctangentCoefficients", arctangent, 1, odd(NC_ARCTANGENT_TERMS)))
  out.append("// arctan(k/8) for k = 0 to 8, each as the sum of two doubles, high part first.")
  flat = [hex_double(part) for row in atan_rows for part in row]
  labels = [f"k = {k}, {part}" for k in range(ATAN_TABLE_STEPS + 1) for part in ("high", "low")]
  out.append(format_array("double", "NcLibcTrigArctangentTable", flat, 1, labels))
  return "\n".join(out)


def bernoulli_numbers(count):
  """B_0 to B_count as fractions, by the recurrence sum_{k<=m} C(m+1, k) B_k = 0."""
  numbers = [fractions.Fraction(1)]
  for m in range(1, count + 1):
    numbers.append(-sum(math.comb(m + 1, k) * numbers[k] for k in range(m)) / (m + 1))
  return numbers


BERNOULLI = bernoulli_numbers(150)


def fraction_decimal(value):
  return decimal.Decimal(value.numerator) / decimal.Decimal(value.denominator)


def zeta(s, start=100, terms=60):
  """The Riemann zeta function at an integer s of 2 or more, by Euler and Maclaurin: the terms below `start`, the
  integral from it, half the term at it and `terms` of the correction by Bernoulli numbers. The error is below 10^-70
  for every s used here."""
  total = sum(decimal.Decimal(n) ** -s for n in range(1, start))
  total += decimal.Decimal(start) ** (1 - s) / (s - 1) + decimal.Decimal(start) ** -s / 2
  for j in range(1, terms + 1):
    rising = 1
    for i in range(2 * j - 1):
      rising *= s + i
    total += fraction_decimal(BERNOULLI[2 * j] / math.factorial(2 * j)) * rising * decimal.Decimal(start) ** (-s - 2 * j + 1)
  return total


def euler_constant(start=100, terms=60):
  """gamma = H_N - ln N - 1/(2N) + sum B_2j / (2j N^2j), the expansion of the harmonic number."""
  total = sum(decimal.Decimal(1) / n for n in range(1, start + 1)) - decimal.Decimal(start).ln()
  total -= decimal.Decimal(1) / (2 * start)
  for j in range(1, terms + 1):
    total += fraction_decimal(BERNOULLI[2 * j]) / (2 * j) / decimal.Decimal(start) ** (2 * j)
  return total


def reciprocal_gamma_coefficients(count):
  """c_0 to c_count of 1/Gamma(1+z) = sum c_k z^k: it is exp(sum a_k z^k) with a_1 = gamma and a_k = (-1)^(k+1) zeta(k)/k
  after it (from the series of ln Gamma(1+z)), and the coefficients of an exponential follow from k f_k = sum j a_j f_(k-j)."""
  a = [decimal.Decimal(0), euler_constant()]
  a += [(-1) ** (k + 1) * zeta(k) / k for k in range(2, count + 1)]
  c = [decimal.Decimal(1)]
  for k in range(1, count + 1):
    c.append(sum(j * a[j] * c[k - j] for j in range(1, k + 1)) / k)
  return c


def stirling_coefficients(count):
  """B_2k / (2k (2k-1)) for k = 1 to count, the coefficients of 1/x^(2k-1) in Stirling's series for ln Gamma."""
  return [fraction_decimal(BERNOULLI[2 * k] / (2 * k * (2 * k - 1))) for k in range(1, count + 1)]


def sine_coefficients(count):
  """(-1)^k / (2k+1)! for k = 1 to count."""
  return [decimal.Decimal((-1) ** k) / math.factorial(2 * k + 1) for k in range(1, count + 1)]


def flatten(values):
  """Each value as two doubles, high part first, written as hexadecimal constants."""
  return [hex_double(part) for value in values for part in round_to_double(value)]


def write_gamma_tables():
  """The text of MathGammaTables.c. It also checks the truncation of each series against the term it leaves out."""
  tiny = decimal.Decimal(2) ** -110
  reciprocal = reciprocal_gamma_coefficients(GAMMA_RECIPROCAL_TERMS + 6)
  # z is at most 1/2 in magnitude, and 1/Gamma(1+z) is at least 0.56 there: the rest of the series is below 2^-110.
  assert sum(abs(c) * decimal.Decimal(2) ** -k for k, c in enumerate(reciprocal) if k > GAMMA_RECIPROCAL_TERMS) < tiny
  stirling = stirling_coefficients(GAMMA_STIRLING_TERMS + 1)
  # For x of 16 or more, the first term left out is below 2^-106 of an absolute value.
  assert abs(stirling[-1]) / decimal.Decimal(16) ** (2 * GAMMA_STIRLING_TERMS + 1) < decimal.Decimal(2) ** -106
  del stirling[-1]
  # |u| is at most pi/2 in the sine, and the first term left out is below 2^-110.
  assert (PI / 2) ** (2 * GAMMA_SINE_TERMS + 3) / math.factorial(2 * GAMMA_SINE_TERMS + 3) < tiny
  # The arctangent-hyperbolic series in s with |s| below 2^-7.5: the first term left out is below 2^-110 of the sum.
  assert decimal.Decimal(2) ** (-15 * (GAMMA_ATANH_TERMS + 1)) < tiny * decimal.Decimal(2) ** 15
  logs = [(decimal.Decimal(j) / 64).ln() if j != 64 else decimal.Decimal(0) for j in range(GAMMA_LOG_FIRST, GAMMA_LOG_LAST + 1)]
  atanh = [decimal.Decimal(1) / (2 * k + 1) for k in range(1, GAMMA_ATANH_TERMS + 1)]
  sine = sine_coefficients(GAMMA_SINE_TERMS)
  half_ln_two_pi = (2 * PI).ln() / 2

  out = []
  out.append("// MathGammaTables.c — the constants and tables of lgammaf and tgammaf (MathGamma.c).")
  out.append("//")
  out.append("// Generated by Build/MakeMathTables.py from Machin's formula for pi, the Euler-Maclaurin sums for the zeta")
  out.append("// function and Euler's constant, and the Bernoulli numbers; nothing in it is copied from another library. Do")
  out.append("// not edit it: change the script and run `python3 Build/MakeMathTables.py`. Build/MakeMathTables.py --check")
  out.append("// fails when this file is not what the script writes.")
  out.append('#include "NcLibcMathGamma.h"')
  out.append("")
  out.append("// ln 2, pi and ln(2 pi)/2, each as the sum of two doubles, high part first.")
  out.append(format_array("double", "NcLibcGammaLn2", flatten([decimal.Decimal(2).ln()]), 1, ["high", "low"]))
  out.append(format_array("double", "NcLibcGammaPi", flatten([PI]), 1, ["high", "low"]))
  out.append(format_array("double", "NcLibcGammaHalfLn2Pi", flatten([half_ln_two_pi]), 1, ["high", "low"]))
  out.append("// ln(j/64) for j = 48 to 96, each as the sum of two doubles.")
  labels = [f"j = {j}, {part}" for j in range(GAMMA_LOG_FIRST, GAMMA_LOG_LAST + 1) for part in ("high", "low")]
  out.append(format_array("double", "NcLibcGammaLogTable", flatten(logs), 1, labels))
  out.append("// 1/(2k+1) for k = 1 to 7, the coefficients of the series of the arctangent-hyperbolic.")
  labels = [f"k = {k}, {part}" for k in range(1, GAMMA_ATANH_TERMS + 1) for part in ("high", "low")]
  out.append(format_array("double", "NcLibcGammaAtanhCoefficients", flatten(atanh), 1, labels))
  out.append("// B_2k / (2k (2k-1)) for k = 1 to 17, the coefficients of 1/x^(2k-1) in Stirling's series.")
  labels = [f"k = {k}, {part}" for k in range(1, GAMMA_STIRLING_TERMS + 1) for part in ("high", "low")]
  out.append(format_array("double", "NcLibcGammaStirling", flatten(stirling), 1, labels))
  out.append("// The coefficients c_0 to c_34 of 1/Gamma(1+z) = c_0 + c_1 z + c_2 z^2 + ...")
  labels = [f"k = {k}, {part}" for k in range(GAMMA_RECIPROCAL_TERMS + 1) for part in ("high", "low")]
  out.append(format_array("double", "NcLibcGammaReciprocal", flatten(reciprocal[: GAMMA_RECIPROCAL_TERMS + 1]), 1, labels))
  out.append("// (-1)^k / (2k+1)! for k = 1 to 17, the coefficients of the sine after its first term.")
  labels = [f"k = {k}, {part}" for k in range(1, GAMMA_SINE_TERMS + 1) for part in ("high", "low")]
  out.append(format_array("double", "NcLibcGammaSine", flatten(sine), 1, labels))
  return "\n".join(out)


# ---------------------------------------------------------------------------------------------------------------------
# The error function (Apps/Libc/MathError.c). The sizes are the ones of Apps/Libc/NcLibcMathError.h.

ERF_STEPS = 32  # erf's centers are k/8 from 0 to 4
ERFCX_FIRST = 4  # erfcx's centers are k/8 from 1/2 ...
ERFCX_LAST = 81  # ... to 10 and 1/8
EXP_TERMS = 15  # the coefficients 1/n! of n = 2 to 16, for the exponential's polynomial


def erf_series(value):
  """The sum of 2^n x^(2n+1) / (1 3 5 ... (2n+1)), whose product with exp(-x^2) 2/sqrt(pi) is erf(x). Every term is
  positive, so nothing is lost to cancellation."""
  value = decimal.Decimal(value)
  square = value * value
  term = value
  total = value
  count = 0
  while term > decimal.Decimal(10) ** -(DIGITS + 10) * total:
    count += 1
    term = term * 2 * square / (2 * count + 1)
    total += term
  return total


def two_over_root_pi():
  return 2 / PI.sqrt()


def erf_decimal(value):
  value = decimal.Decimal(value)
  return two_over_root_pi() * (-value * value).exp() * erf_series(value)


def erfcx_decimal(value):
  """exp(x^2) erfc(x) = exp(x^2) - 2/sqrt(pi) * the series, a difference of two numbers that agree to 45 digits at the
  largest x, which the 200 digits cover."""
  value = decimal.Decimal(value)
  return (value * value).exp() - two_over_root_pi() * erf_series(value)


def erfc_decimal(value):
  value = decimal.Decimal(value)
  return erfcx_decimal(value) * (-value * value).exp()


def erf_rows():
  """For each center k/8, k = 0 to 32: erf(c) and the factor 2/sqrt(pi) exp(-c^2), each as two doubles."""
  rows = []
  for step in range(ERF_STEPS + 1):
    center = decimal.Decimal(step) / 8
    erf_value = erf_decimal(center) if step else decimal.Decimal(0)
    gauss = two_over_root_pi() * (-center * center).exp()
    rows.append(round_to_double(erf_value) + round_to_double(gauss))
  return rows


def erfcx_rows():
  """For each center k/8, k = 4 to 81: erfcx(c) as two doubles."""
  return [round_to_double(erfcx_decimal(decimal.Decimal(step) / 8)) for step in range(ERFCX_FIRST, ERFCX_LAST + 1)]


def ln2_decimal():
  """ln 2 = 2 artanh(1/3) = 2 (1/3 + 1/(3 3^3) + 1/(5 3^5) + ...)."""
  third = decimal.Decimal(1) / 3
  square = third * third
  power = third
  total = third
  count = 1
  while power > decimal.Decimal(10) ** -(DIGITS + 5):
    power *= square
    count += 2
    total += power / count
  return 2 * total


def ln2_parts():
  """ln 2 as three doubles, each the double nearest to what the ones before leave."""
  rest = ln2_decimal()
  parts = []
  for _ in range(3):
    part = float(rest)
    parts.append(part)
    rest -= decimal.Decimal(part)
  return parts


def ln2_short():
  """ln 2 as its first 32 significant bits and the rest as a double: k times the first is exact for any k of 20 bits."""
  first = round_bits(ln2_decimal(), 32)
  return float(first), float(ln2_decimal() - first)


def taylor_exponential(count):
  """The coefficients of x^2, x^3, ... of the exponential: 1/n!, as doubles."""
  result = []
  factorial = 1
  for n in range(2, count + 2):
    factorial *= n
    result.append(float(fractions.Fraction(1, factorial)))
  return result


def write_error_tables():
  """The text of MathErrorTables.c."""
  root_high, root_low = double_double(two_over_root_pi())
  ln2 = ln2_parts()
  short = ln2_short()

  out = []
  out.append("// MathErrorTables.c — the constants and tables of erff and erfcf (MathError.c).")
  out.append("//")
  out.append("// Generated by Build/MakeMathTables.py from the series of the error function and of the exponential,")
  out.append("// in 200 decimal digits; nothing in it is copied from another library. Do not edit it: change the")
  out.append("// script and run `python3 Build/MakeMathTables.py`. Build/MakeMathTables.py --check fails when this")
  out.append("// file is not what the script writes.")
  out.append('#include "NcLibcMathError.h"')
  out.append("")
  out.append("// 2/sqrt(pi) as the sum of two doubles, high part first.")
  root = [hex_double(root_high), hex_double(root_low)]
  out.append(format_array("double", "NcLibcErrorTwoOverRootPi", root, 1, ["high", "low"]))
  out.append("// ln 2 in three doubles whose sum is within 2^-159 of it, and in its first 32 bits and the rest.")
  ln2_texts = [hex_double(part) for part in ln2]
  out.append(format_array("double", "NcLibcErrorLn2", ln2_texts, 1, ["first", "second", "third"]))
  short_texts = [hex_double(part) for part in short]
  out.append(format_array("double", "NcLibcErrorLn2Short", short_texts, 1, ["32 bits", "the rest"]))
  out.append("// 1/ln 2, the double nearest to it.")
  out.append(f"const double NcLibcErrorInverseLn2 = {hex_double(float(1 / ln2_decimal()))};")
  out.append("")
  out.append("// The coefficients 1/n! of x^2 to x^16 of the exponential.")
  exponential = [hex_double(value) for value in taylor_exponential(EXP_TERMS)]
  exponential_labels = [f"x^{n}" for n in range(2, EXP_TERMS + 2)]
  out.append(format_array("double", "NcLibcErrorExpCoefficients", exponential, 1, exponential_labels))
  out.append("// For each center k/8, k = 0 to 32, four doubles: erf(k/8) as the sum of two, then")
  out.append("// 2/sqrt(pi) exp(-(k/8)^2) the same way.")
  flat = []
  labels = []
  for step, row in enumerate(erf_rows()):
    for part, value in zip(("erf high", "erf low", "factor high", "factor low"), row):
      flat.append(hex_double(value))
      labels.append(f"k = {step}, {part}")
  out.append(format_array("double", "NcLibcErrorErfTable", flat, 1, labels))
  out.append("// For each center k/8, k = 4 to 81, two doubles: exp(x^2) erfc(x) at x = k/8 as their sum.")
  flat = []
  labels = []
  for step, row in zip(range(ERFCX_FIRST, ERFCX_LAST + 1), erfcx_rows()):
    for part, value in zip(("high", "low"), row):
      flat.append(hex_double(value))
      labels.append(f"k = {step}, {part}")
  out.append(format_array("double", "NcLibcErrorErfcxTable", flat, 1, labels))
  return "\n".join(out)


# The tables of the double trigonometric functions (Apps/Libc/MathTrigonometricDouble.c) are made with integers and
# fractions alone, so that their precision does not hang on the decimal context above.
TRIG_DOUBLE_TWO_OVER_PI_WORDS = 40  # 2/pi to 39 words, 1248 bits: the exponent range of a double and 190 bits more
TRIG_DOUBLE_PI_BITS = 1500  # the fractional bits of pi that the integer arithmetic below holds
TRIG_DOUBLE_TABLE_FIRST = 8  # sin and cos are tabulated at k/32 for k = 8 to 25
TRIG_DOUBLE_TABLE_LAST = 25


def integer_pi(bits):
  """floor(pi * 2^bits) up to a few units, from Machin's formula in fixed point with 64 guard bits."""
  guard = bits + 64

  def arctan_inverse(n):
    power = (1 << guard) // n
    total = power
    square = n * n
    count = 1
    sign = 1
    while power:
      power //= square
      count += 2
      sign = -sign
      total += sign * (power // count)
    return total

  return (16 * arctan_inverse(5) - 4 * arctan_inverse(239)) >> 64


def exact_pi():
  return fractions.Fraction(integer_pi(TRIG_DOUBLE_PI_BITS), 1 << TRIG_DOUBLE_PI_BITS)


def fraction_to_bits(value, bits):
  """A fraction rounded, to nearest, to `bits` significant bits."""
  if value == 0:
    return fractions.Fraction(0)
  exponent = 0
  magnitude = abs(value)
  while magnitude >= 2:
    magnitude /= 2
    exponent += 1
  while magnitude < 1:
    magnitude *= 2
    exponent -= 1
  unit = fractions.Fraction(2) ** (exponent - bits + 1)
  return round(value / unit) * unit


def fraction_double_double(value):
  high = float(value)
  return high, float(value - fractions.Fraction(high))


def fraction_sine_cosine(value):
  """sin and cos of a fraction, by the Taylor series summed exactly until the terms are below 2^-200."""
  sine = cosine = fractions.Fraction(0)
  term = fractions.Fraction(1)
  index = 0
  while abs(term) > fractions.Fraction(1, 1 << 200) or index < 4:
    if index % 4 == 0:
      cosine += term
    elif index % 4 == 1:
      sine += term
    elif index % 4 == 2:
      cosine -= term
    else:
      sine -= term
    index += 1
    term = term * value / index
  return sine, cosine


def write_trig_double_tables():
  """The text of MathTrigonometricDoubleTables.c."""
  pi = exact_pi()
  half = pi / 2
  bits = 32 * (TRIG_DOUBLE_TWO_OVER_PI_WORDS - 1)
  fixed = (2 << (bits + TRIG_DOUBLE_PI_BITS)) // integer_pi(TRIG_DOUBLE_PI_BITS)
  words = [0] + [(fixed >> (32 * (TRIG_DOUBLE_TWO_OVER_PI_WORDS - 2 - index))) & 0xFFFFFFFF
                 for index in range(TRIG_DOUBLE_TWO_OVER_PI_WORDS - 1)]
  assert fixed >> bits == 0
  first = fraction_to_bits(half, 33)
  second = fraction_to_bits(half - first, 33)
  third = fraction_to_bits(half - first - second, 33)
  parts = [float(first), float(second), float(third), float(half - first - second - third)]
  out = []
  out.append("// MathTrigonometricDoubleTables.c — the constants and tables of the double trigonometric functions of")
  out.append("// math.h (MathTrigonometricDouble.c).")
  out.append("//")
  out.append("// Generated by Build/MakeMathTables.py from Machin's formula for pi and the Taylor series of the sine and")
  out.append("// cosine, in integers and fractions; nothing in it is copied from another library. Do not edit it: change")
  out.append("// the script and run `python3 Build/MakeMathTables.py`. Build/MakeMathTables.py --check fails when this")
  out.append("// file is not what the script writes.")
  out.append('#include "NcLibcMathTrigonometricDouble.h"')
  out.append("")
  out.append("// 2/pi as 32-bit words, most significant first. Word 0 is the integer part, which is zero, so that a")
  out.append("// window of bits can start a little before the point.")
  out.append(format_array("uint32_t", "NcLibcTrigDoubleTwoOverPiWords", [f"0x{word:08x}u" for word in words], 10))
  out.append("// pi/2 in four parts: the first three have 33 significant bits and the fourth is the rest as a double,")
  out.append("// so that the integer k times any of the first three is exact for k up to 2^20.")
  out.append(format_array("double", "NcLibcTrigDoubleHalfPiParts", [hex_double(v) for v in parts], 1,
                          ["33 bits", "33 bits", "33 bits", "the rest"]))
  out.append("// pi, pi/2, pi/4 and 3pi/4, each the double nearest to it.")
  nearest = [pi, pi / 2, pi / 4, 3 * pi / 4]
  out.append(format_array("double", "NcLibcTrigDoublePi", [hex_double(float(v)) for v in nearest], 1,
                          ["pi", "pi/2", "pi/4", "3pi/4"]))
  out.append("// sin(k/32) and cos(k/32) for k = 8 to 25, each as the sum of two doubles, high part first.")
  flat = []
  labels = []
  for step in range(TRIG_DOUBLE_TABLE_FIRST, TRIG_DOUBLE_TABLE_LAST + 1):
    sine, cosine = fraction_sine_cosine(fractions.Fraction(step, 32))
    for name, value in (("sin", sine), ("cos", cosine)):
      for part, number in zip(("high", "low"), fraction_double_double(value)):
        flat.append(hex_double(number))
        labels.append(f"{name}(k/32), k = {step}, {part}")
  out.append(format_array("double", "NcLibcTrigDoubleSineCosineTable", flat, 1, labels))
  return "\n".join(out)
# The sizes below are the ones of Apps/Libc/NcLibcMathExponentialDouble.h.
EXPD_POWER_COUNT = 128
EXPD_LOG_FIRST = 90
EXPD_LOG_LAST = 181
EXPD_REDUCTION_HEAD_BITS = 35
EXPD_EXPM1_TERMS = 14
EXPD_EXP2_TERMS = 6
EXPD_LOG_TERMS = 10


def write_exponential_double_tables():
  """The text of MathExponentialDoubleTables.c: the tables of the double exponentials and logarithms."""
  ln2 = ln2_decimal()
  out = []
  out.append("// MathExponentialDoubleTables.c — the tables of the double exponentials and logarithms of")
  out.append("// MathExponentialDouble.c. Generated by Build/MakeMathTables.py, which says how, and holds nothing typed by")
  out.append("// hand: change that script and write this file again. Build/MakeMathTables.py --check fails when this file is")
  out.append("// not what the script writes.")
  out.append('#include "NcLibcMathExponentialDouble.h"')
  out.append("")
  out.append("// 2^(j/128) for j = 0 to 127, as the sum of two doubles.")
  out.append(f"const NcLibcDd NcLibcExpdPowers[{EXPD_POWER_COUNT}] = {{")
  for j in range(EXPD_POWER_COUNT):
    high, low = double_double_of((decimal.Decimal(j) * ln2 / EXPD_POWER_COUNT).exp())
    out.append(f"  // j = {j}")
    out.append(f"  {{{hex_double(high)}, {hex_double(low)}}},")
  out.append("};")
  out.append("")
  out.append("// For each i = 90 to 181, the double c nearest 1 / ((2 i + 1) / 256), and -ln c as the sum of two doubles.")
  count = EXPD_LOG_LAST - EXPD_LOG_FIRST + 1
  out.append(f"const NcLibcExpdLogEntry NcLibcExpdLogTable[{count}] = {{")
  for i in range(EXPD_LOG_FIRST, EXPD_LOG_LAST + 1):
    reciprocal = float(decimal.Decimal(256) / (2 * i + 1))
    high, low = double_double_of(-decimal.Decimal(reciprocal).ln())
    out.append(f"  // i = {i}")
    out.append(f"  {{{hex_double(reciprocal)}, {{{hex_double(high)}, {hex_double(low)}}}}},")
  out.append("};")
  out.append("")
  out.append("// 128 / ln 2, and ln 2 / 128 as its first 35 bits and the double nearest the rest: k times the first is exact for any")
  out.append("// k of 18 bits.")
  head = round_bits(ln2 / EXPD_POWER_COUNT, EXPD_REDUCTION_HEAD_BITS)
  tail = ln2 / EXPD_POWER_COUNT - head
  reduction = [hex_double(EXPD_POWER_COUNT / ln2), hex_double(head), hex_double(tail)]
  out.append(format_array("double", "NcLibcExpdReduction", reduction, 1, ["128 / ln 2", "head", "tail"]).rstrip("\n"))
  out.append("")
  out.append("// 1/k! for k = 2 to 15: the coefficients of x^k in exp(x) - 1.")
  factorial = 1
  values = []
  labels = []
  for k in range(2, EXPD_EXPM1_TERMS + 2):
    factorial = math.factorial(k)
    values.append(hex_double(decimal.Decimal(1) / factorial))
    labels.append(f"k = {k}")
  out.append(format_array("double", "NcLibcExpdExpm1Coefficients", values, 1, labels).rstrip("\n"))
  out.append("")
  out.append("// (ln 2)^k / k! for k = 1 to 6: the coefficients of x^k in 2^x - 1.")
  values = []
  labels = []
  for k in range(1, EXPD_EXP2_TERMS + 1):
    values.append(hex_double(ln2**k / math.factorial(k)))
    labels.append(f"k = {k}")
  out.append(format_array("double", "NcLibcExpdExp2Coefficients", values, 1, labels).rstrip("\n"))
  out.append("")
  out.append("// (-1)^(i+1) / i for i = 3 to 12: the coefficients of x^i in ln(1 + x).")
  values = []
  labels = []
  for i in range(3, EXPD_LOG_TERMS + 3):
    values.append(hex_double(decimal.Decimal((-1) ** (i + 1)) / i))
    labels.append(f"i = {i}")
  out.append(format_array("double", "NcLibcExpdLogCoefficients", values, 1, labels).rstrip("\n"))
  return "\n".join(out) + "\n"
# ---------------------------------------------------------------------------------------------------------------------
# The gamma functions for double (Apps/Libc/MathGammaDouble.c). The sizes are the ones of NcLibcMathGammaDouble.h.

GD_SERIES_TERMS = 48  # the series of ln Gamma about 1 and about 2 have the coefficients of z^1 to z^48
GD_ZERO_TERMS = 5  # the series about a zero of ln|Gamma(x)| below -2 has the coefficients of t^1 to t^5
GD_ZERO_FIRST = 2  # the zeros lie in the intervals (-n-1, -n) for n = 2 to ...
GD_ZERO_LAST = 16  # ... 16, two in each but the last (29 zeros, NC_LIBC_GAMMAD_ZERO_COUNT)
GD_ZERO_COUNT = 29
GD_SHIFT_TO = 200  # the argument of a Stirling series is moved up to at least this


def stirling_value(argument, terms=70):
  """ln Gamma(Y) for a decimal Y of 150 or more: Stirling's series, whose terms fall until far past 2^-300."""
  argument = decimal.Decimal(argument)
  total = (argument - decimal.Decimal(1) / 2) * argument.ln() - argument + (2 * PI).ln() / 2
  for k in range(1, terms + 1):
    total += fraction_decimal(BERNOULLI[2 * k] / (2 * k * (2 * k - 1))) / argument ** (2 * k - 1)
  return total


def lgamma_decimal(value):
  """ln Gamma(y) for a decimal y > 0: Stirling's series at y + N, less the logarithms of y, y+1, ... y+N-1."""
  value = decimal.Decimal(value)
  shift = max(0, GD_SHIFT_TO - int(value))
  total = stirling_value(value + shift)
  for j in range(shift):
    total -= (value + j).ln()
  return total


def polygamma_decimal(order, value):
  """The derivative of order `order` of ln Gamma, plus one: psi (order 0), psi', psi'' ... at a decimal > 0."""
  value = decimal.Decimal(value)
  shift = max(0, GD_SHIFT_TO - int(value))
  top = value + shift
  if order == 0:
    total = top.ln() - decimal.Decimal(1) / (2 * top)
    for k in range(1, 71):
      total -= fraction_decimal(BERNOULLI[2 * k]) / (2 * k) / top ** (2 * k)
    for j in range(shift):
      total -= decimal.Decimal(1) / (value + j)
    return total
  total = decimal.Decimal(math.factorial(order - 1)) / top**order + decimal.Decimal(math.factorial(order)) / (2 * top ** (order + 1))
  for k in range(1, 71):
    ratio = fractions.Fraction(math.factorial(2 * k + order - 1), math.factorial(2 * k))
    total += fraction_decimal(BERNOULLI[2 * k] * ratio) / top ** (2 * k + order)
  total *= (-1) ** (order + 1)
  tail = sum(decimal.Decimal(1) / (value + j) ** (order + 1) for j in range(shift))
  total += (-1) ** (order + 1) * math.factorial(order) * tail
  # The sum over j below the shift was added with the sign of the whole: psi^(m)(y) = psi^(m)(Y) + (-1)^(m+1) m! sum.
  return total


def sine_decimal(value):
  """sin(x) for a decimal |x| below 4, by its series."""
  value = decimal.Decimal(value)
  term = value
  total = value
  count = 0
  while abs(term) > decimal.Decimal(10) ** -(DIGITS + 10):
    count += 2
    term = -term * value * value / (count * (count + 1))
    total += term
  return total


def cosine_decimal(value):
  value = decimal.Decimal(value)
  term = decimal.Decimal(1)
  total = term
  count = 0
  while abs(term) > decimal.Decimal(10) ** -(DIGITS + 10):
    count += 2
    term = -term * value * value / ((count - 1) * count)
    total += term
  return total


def negative_lgamma(x):
  """ln |Gamma(x)| and its derivative at a decimal x < 0 that is not an integer, by the reflection formula."""
  nearest = int((x + decimal.Decimal(1) / 2).to_integral_value(rounding=decimal.ROUND_FLOOR))
  r = x - nearest
  sine = sine_decimal(PI * r)
  cosine = cosine_decimal(PI * r)
  value = PI.ln() - abs(sine).ln() - lgamma_decimal(1 - x)
  slope = -PI * cosine / sine + polygamma_decimal(0, 1 - x)
  return value, slope


def negative_zero_estimates():
  """The zeros of ln |Gamma| in (-n-1, -n) for n = 2 to 16, from sign changes of the double-precision lgamma found on a grid
  that is dense near both ends, where the zeros of the larger n lie."""
  estimates = []
  for n in range(GD_ZERO_FIRST, GD_ZERO_LAST + 1):
    low = -n - 1
    grid = [10 ** (-18 + 17.7 * j / 1999) for j in range(2000)]
    points = [low + g for g in grid] + [low + 1 - g for g in reversed(grid)]
    previous = None
    for point in points:
      if not (low < point < low + 1):
        continue
      value = math.lgamma(point)
      if previous is not None and (value > 0) != (previous[1] > 0):
        left, right = previous[0], point
        for _ in range(200):
          middle = (left + right) / 2
          if (math.lgamma(middle) > 0) == (previous[1] > 0):
            left = middle
          else:
            right = middle
        estimates.append((n, (left + right) / 2))
      previous = (point, value)
  return estimates


def cotangent_series(u, count):
  """The coefficients C_0 ... C_(count-1) of t^k in cot(u + pi t): (k+1) C_(k+1) = -pi (delta_k0 + sum C_i C_(k-i))."""
  coefficients = [cosine_decimal(u) / sine_decimal(u)]
  for k in range(count - 1):
    total = sum(coefficients[i] * coefficients[k - i] for i in range(k + 1)) + (1 if k == 0 else 0)
    coefficients.append(-PI * total / (k + 1))
  return coefficients


def negative_zeros():
  """For each zero x0 of ln |Gamma| in (-17, -2): x0 as three doubles, the radius within which the series is used, and the
  coefficients of t^1 to t^5 of ln |Gamma(x0 + t)|, each as two doubles."""
  rows = []
  for n, estimate in negative_zero_estimates():
    x = decimal.Decimal(estimate)
    for _ in range(8):
      value, slope = negative_lgamma(x)
      x -= value / slope
    value, _ = negative_lgamma(x)
    assert abs(value) < decimal.Decimal(10) ** -150, (n, value)
    nearest = int((x + decimal.Decimal(1) / 2).to_integral_value(rounding=decimal.ROUND_FLOOR))
    cot = cotangent_series(PI * (x - nearest), GD_ZERO_TERMS)
    other = 1 - x
    coefficients = []
    for k in range(1, GD_ZERO_TERMS + 1):
      reflected = -PI * cot[k - 1] / k
      gamma_part = (-1) ** k * polygamma_decimal(k - 1, other) / math.factorial(k)
      coefficients.append(reflected - gamma_part)
    first = float(x)
    second = float(x - decimal.Decimal(first))
    third = float(x - decimal.Decimal(first) - decimal.Decimal(second))
    radius = float(decimal.Decimal(2) ** -26 / abs(coefficients[0]))
    rows.append((x, [first, second, third], radius, coefficients))
  rows.sort(key=lambda row: -row[0])
  return rows


def write_gamma_double_tables():
  """The text of MathGammaDoubleTables.c. It checks the truncation of each series against the term it leaves out."""
  euler = euler_constant()
  at_one = [-euler] + [(-1) ** k * zeta(k) / k for k in range(2, GD_SERIES_TERMS + 1)]
  at_two = [1 - euler] + [(-1) ** k * (zeta(k) - 1) / k for k in range(2, GD_SERIES_TERMS + 1)]
  # Series about 1 is used for |z| at most 0.35 (x from 0.65 to 1.35), the one about 2 for |w| at most 0.65 (x from 1.35 to 2.65).
  # The first term left out must be below 2^-70 of the first term kept: the value is z times the series of the next lines.
  next_one = zeta(GD_SERIES_TERMS + 1) / (GD_SERIES_TERMS + 1) * decimal.Decimal("0.35") ** GD_SERIES_TERMS
  assert next_one < decimal.Decimal(2) ** -70 * euler
  next_two = (zeta(GD_SERIES_TERMS + 1) - 1) / (GD_SERIES_TERMS + 1) * decimal.Decimal("0.65") ** GD_SERIES_TERMS
  assert next_two < decimal.Decimal(2) ** -70 * (1 - euler)
  zeros = negative_zeros()
  assert len(zeros) == GD_ZERO_COUNT

  out = []
  out.append("// MathGammaDoubleTables.c — the tables of lgamma and tgamma for double (MathGammaDouble.c).")
  out.append("//")
  out.append("// Generated by Build/MakeMathTables.py from the values of the zeta function (Euler and Maclaurin), Euler's")
  out.append("// constant, Stirling's series and the reflection formula, in 200 decimal digits; nothing in it is copied from")
  out.append("// another library. Do not edit it: change the script and run `python3 Build/MakeMathTables.py`.")
  out.append("// Build/MakeMathTables.py --check fails when this file is not what the script writes.")
  out.append('#include "NcLibcMathGammaDouble.h"')
  out.append("")
  out.append("// The coefficients of z^1 to z^48 of ln Gamma(1+z): -gamma, then (-1)^k zeta(k) / k, each as two doubles.")
  labels = [f"k = {k}, {part}" for k in range(1, GD_SERIES_TERMS + 1) for part in ("high", "low")]
  out.append(format_array("double", "NcLibcGammaDoubleAtOne", flatten(at_one), 1, labels))
  out.append("// The coefficients of w^1 to w^48 of ln Gamma(2+w): 1 - gamma, then (-1)^k (zeta(k) - 1) / k.")
  out.append(format_array("double", "NcLibcGammaDoubleAtTwo", flatten(at_two), 1, labels))
  out.append("// For each zero of ln |Gamma(x)| below -2 and above -17, 31 numbers: the zero as three doubles, the radius within")
  out.append("// which the series is used, and the coefficients of t^1 to t^5 of ln |Gamma(x0 + t)| as two doubles each.")
  flat = []
  labels = []
  for index, (x, parts, radius, coefficients) in enumerate(zeros):
    for name, value in zip(("x0 first", "x0 second", "x0 third"), parts):
      flat.append(hex_double(value))
      labels.append(f"zero {index}, {name}")
    flat.append(hex_double(radius))
    labels.append(f"zero {index}, radius")
    for k, coefficient in enumerate(coefficients, 1):
      for part, value in zip(("high", "low"), round_to_double(coefficient)):
        flat.append(hex_double(value))
        labels.append(f"zero {index}, c_{k} {part}")
  out.append(format_array("double", "NcLibcGammaDoubleZeros", flat, 1, labels))
  return "\n".join(out)


def main():
  parser = argparse.ArgumentParser(description="Writes the math tables of Apps/Libc.")
  parser.add_argument("--check", action="store_true", help="fail if the committed tables differ from what is computed")
  arguments = parser.parse_args()
  outputs = [
    (TRIG_OUTPUT, write_trig_tables),
    (GAMMA_OUTPUT, write_gamma_tables),
    (CONSTANTS_OUTPUT, write_constants),
    (ERROR_OUTPUT, write_error_tables),
    (TRIG_DOUBLE_OUTPUT, write_trig_double_tables),
    (EXPONENTIAL_DOUBLE_OUTPUT, write_exponential_double_tables),
    (GAMMA_DOUBLE_OUTPUT, write_gamma_double_tables),
  ]
  failed = False
  for path, write in outputs:
    text = write()
    if arguments.check:
      if not path.exists() or path.read_text() != text:
        print(f"MakeMathTables: {path.relative_to(REPOSITORY)} is out of date: run Build/MakeMathTables.py")
        failed = True
    else:
      path.write_text(text)
      print(f"MakeMathTables: wrote {path.relative_to(REPOSITORY)}")
  if arguments.check:
    if failed:
      return 1
    print("MakeMathTables: the tables are current")
  return 0


if __name__ == "__main__":
  sys.exit(main())
