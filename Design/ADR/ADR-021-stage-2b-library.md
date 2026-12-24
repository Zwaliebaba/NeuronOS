# ADR-021 — Stage 2b's library: printing and reading floating numbers, and exact mathematics

**Status:** accepted by the owner, 2026-12-20, as written. [ADR-024](ADR-024-stage-3b-library.md) has since added what
it leaves to stage 3: `errno`, a `math_errhandling` of `MATH_ERRNO`, `exp` and the rest of the mathematics, and `sqrt`
as a function.

## Context

Stage 2b of [Compiler.md](../Compiler.md#the-stages) adds to the library everything that `float` and `double` need, and
[ADR-020](ADR-020-stage-2b-floating-point.md) covers the language. The owner decided three things on 2026-12-19:

- `printf` prints the digits of the exact binary value, rounded once, so its output matches glibc digit for digit.
- `strtod` and its kind round correctly.
- `<math.h>` has now the routines whose result is exact, and its transcendental functions wait for stage 3.

The reference compiler ([ADR-015](ADR-015-the-reference-compiler.md)) runs against glibc. Where C fixes the text,
glibc is therefore the comparison a compiler test can make. Where glibc departs from C, the library follows C, and no
compiler test asks for the difference.

## Decision

- **Conversions between binary and decimal are exact, on big integers.** `Decimal.c` holds them, and each is declared
  in `NcLibc.h`:
  - `NcLibcDecimalRound` rounds the exact decimal expansion of a double, to a number of digits after the point or a
    number of significant digits, to nearest with ties to even.
  - `NcLibcDecimalToDouble` and `NcLibcDecimalToFloat` round decimal digits to the nearest value of the format, once. A
    float is never made by way of a double.
  - `NcLibcBinaryToDouble` and `NcLibcBinaryToFloat` round a binary mantissa, with a sticky bit, into the format, and
    subnormals with it. Hexadecimal text and `scalbn` use them.
  - A big number is 96 limbs of 32 bits, 3072 bits. The widest a conversion makes is 2667 bits: the longest text
    divided by the largest power of five it meets.
- **A decimal number keeps at most `NC_LIBC_DECIMAL_DIGITS_MAX` = 800 significant digits.**
  - A double's exact expansion has at most 767 significant digits, and a midpoint between two doubles at most 768: an
    odd integer of at most 54 bits times 2^-1075.
  - Longer text keeps 799 digits and a final `1` if anything after them is not zero. That final digit can say "above
    the midpoint" but never "equal to it". Rounding from the kept digits is therefore exact, and the argument is
    written beside the constant.
  - A conversion takes 1 to 2 KiB of the instance's stack.
- **`printf`'s floating conversions are `f F e E g G a A`.**
  - The decimal ones round the exact value once, through `NcLibcDecimalRound`. `%a` works on the bits and rounds a
    precision shorter than the fraction to nearest with ties to even. A rounding that carries makes the leading digit
    2, as glibc prints it (`%.0a` of 1.5 is `0x2p+0`).
  - A subnormal number prints with a leading 0 (`0x0.0000000000001p-1022`), and zero as `0x0p+0`.
  - Infinity is `inf` and a value that is not a number is `nan`, with a sign if negative, in capitals for the capital
    conversions. The `0` flag doesn't pad either of them.
  - `L` reads a `double`, since `long double` is one. A `float` arrives as a `double`.
  - Precision may be as large as `int` allows, and the digits past the value's own are zeros.
- **`strtod`, `strtof`, `strtold` and `atof` round correctly** (C23 7.24.1.5).
  - They read decimal and hexadecimal numbers, `INF`, `INFINITY`, and `NAN` with an optional `(n-char-sequence)`, in
    any case.
  - A number too large gives infinity, and one too small gives a subnormal or zero, both with the sign.
  - `strtold` is `strtod`.
  - Hexadecimal text is rounded through `NcLibcBinaryToDouble` and `NcLibcBinaryToFloat`, so it needs no big
    integers.
- **`<math.h>` has the routines whose result is exact or is one correctly rounded operation**:
  - `fabs`, `copysign`;
  - `floor`, `ceil`, `trunc`, `round`, `roundeven`, `rint`, `nearbyint`, and the `lrint`/`lround` forms;
  - `fmod`, `remainder`, `remquo`, `modf`;
  - `frexp`, `ldexp`, `scalbn`, `scalbln`, `ilogb`, `logb`;
  - `nextafter`, `nexttoward`, `fmin`, `fmax`, `fdim`;
  - `sqrt`, built in ([ADR-020](ADR-020-stage-2b-floating-point.md));
  - each in its `f` and `l` form, and the classification and comparison macros.

  How they behave:
  - A routine works on the bits of the value, and on the significands as integers. A remainder never subtracts
    floating numbers in a loop.
  - A `float` form widens to `double`, which is exact, and narrows the result, which is exact where the result is a
    float. `scalbnf` is the one exception, and it rounds once.
  - An `l` form is the `double` routine.
  - `lrint` and its kind saturate outside the type's range, and a value that is not a number gives 0, as P-code's
    conversion does.
  - `remquo` gives the low three bits of the quotient.
  - `fmin` and `fmax` give the second argument when the two compare equal, as glibc does, so `fmax(-0.0, 0.0)` is
    `+0.0` and `fmax(0.0, -0.0)` is `-0.0`. C only recommends otherwise.
  - The macros choose the `float` or the `double` helper by the argument's size, and `islessgreater` and
    `isunordered` evaluate each argument once.
  - The `FP_` class numbers are glibc's, so a program that prints one agrees with the reference.
  - `exp`, `log`, `pow`, the trigonometric functions, `fma`, `hypot` and `cbrt` come in stage 3.
- **No routine sets `errno`, and `math_errhandling` is 0.** There is no `errno` yet
  ([ADR-019](ADR-019-stage-2a-library.md)), and there are no exception flags (ADR-020). C asks `math_errhandling` to
  be `MATH_ERRNO`, `MATH_ERREXCEPT` or both, so 0 is a departure. It says what is true: a domain error, a pole error
  or a range error is reported only by the value C returns for it. This changes when `errno` comes.
- **Where glibc departs from C, the library follows C.** Each case was found by the comparisons below, and the compiler
  tests leave it out:
  - `strtof("0x1.000001p-150")` is 2^-149, the nearest float. The value is just above half the least subnormal, and
    glibc gives 0.
  - A zero result of `remainder` has the sign of the dividend (C23 F.10.7.2). glibc gives +0 for
    `remainder(-0x1.0a13790f58823p-905, 0x0.0000000000bf3p-1022)`, a case one run of the random comparison met and the
    run counted below did not.
  - `printf("%#.2g", 99.75)` is `1.0e+02`: the rounding gives X = 2, which is not below P = 2, so the style is `e` with
    precision P − 1, and `#` keeps its zero. glibc prints `1.e+02`.
- **What P-code does to a NaN shows in what is printed.** Every conversion result that is not a number is the one
  pattern, which is positive (ADR-020). So `printf("%f", -NAN)` prints `nan`: `-NAN` is a `float`, and passing it as a
  further argument converts it to `double`. A negated `double` NaN prints `-nan`.

## How it was measured

Each campaign compares the library's C, built natively with the pinned clang under AddressSanitizer and
UndefinedBehaviorSanitizer (`-fno-builtin -ffp-contract=off`, with the C names renamed), with glibc on the same
inputs, result for result. The harnesses are not in the tree. The counts are those of the run that checked this
commit:

| What | Cases | Different from glibc |
|---|---|---|
| `NcLibcDecimalRound`, as `%.*f` and `%.*e` text, precisions 0 to 1100 | 3,751,992 | 0 |
| `strtod` and `strtof`: result bits and characters taken | 8,128,286 | 4, all the `strtof` case above |
| The `<math.h>` routines, in `double` and `float`, bit for bit | 529,944,307 | 0 |
| `printf`'s floating conversions: random values, flags, widths and precisions | 4,300,000 | 2, both the `%#g` case above |

`StringToFloating.c`, `MathRoutines.c` and `PrintfFloating.c` in `Apps/CompilerTests` hold ncc and the interpreter to
the same expectations, and the reference compiler holds them to glibc.

## What it forecloses

- **The digits are the exact value's, so printing and reading are slow on the interpreter.** A conversion multiplies
  and divides numbers of up to 3072 bits, with no shortcut for short inputs. A faster algorithm, such as one that
  stops at the shortest digits that read back the same value, can be added later behind the same functions. Faster
  must still mean the same digits.
- **`long double` printing is `double`'s.** A program that needs more than 17 significant digits back from a `long
  double` doesn't get them, and `LDBL_DECIMAL_DIG` says so.
