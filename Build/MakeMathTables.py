#!/usr/bin/env python3
# MakeMathTables.py — writes the constants and tables the library's mathematics uses, computed here and not copied.
#
# Every number comes from arithmetic on integers, fractions and decimals of the Python standard library: pi from
# Machin's formula, 2/pi from pi, arctangents from the series for the arctangent after halving the angle. Nothing is
# taken from another implementation's tables (AGENTS.md R14). One function below makes each table, and `main` writes
# them to Apps/Libc/MathTrigTables.c and Apps/Libc/MathTables.c, which are committed. A change to a table is made here
# and regenerated:
#
#   python3 Build/MakeMathTables.py            writes every file
#   python3 Build/MakeMathTables.py --check    fails when a committed file is not what this would write
#
# MathTrigTables.c is used by Apps/Libc/MathTrigonometric.c, and MathTables.c, the double-double constants of the
# logarithms and exponentials, by MathExponential.c and MathDoubleDouble.c. The tables of other parts of the
# mathematics belong in their own functions here, and in their own output files: the error function's, which
# Apps/Libc/MathError.c uses, are written to Apps/Libc/MathErrorTables.c by write_error_tables.

import argparse
import decimal
import fractions
import pathlib
import sys

REPOSITORY = pathlib.Path(__file__).resolve().parent.parent
TRIG_OUTPUT = REPOSITORY / "Apps" / "Libc" / "MathTrigTables.c"
CONSTANTS_OUTPUT = REPOSITORY / "Apps" / "Libc" / "MathTables.c"
ERROR_OUTPUT = REPOSITORY / "Apps" / "Libc" / "MathErrorTables.c"

DIGITS = 200
decimal.getcontext().prec = DIGITS

# The array sizes below are the ones of Apps/Libc/NcLibcMathTrig.h.
TWO_OVER_PI_WORDS = 11
ATAN_TABLE_STEPS = 8
NC_SINE_TERMS = 7
NC_COSINE_TERMS = 8
NC_ARCTANGENT_TERMS = 6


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


def main():
  parser = argparse.ArgumentParser(description="Writes the math tables of Apps/Libc.")
  parser.add_argument("--check", action="store_true", help="fail if the committed tables differ from what is computed")
  arguments = parser.parse_args()
  outputs = [(TRIG_OUTPUT, write_trig_tables), (CONSTANTS_OUTPUT, write_constants), (ERROR_OUTPUT, write_error_tables)]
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
