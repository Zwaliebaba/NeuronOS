# ADR-024 — Stage 3b's library: errno, the C23 headers, and the mathematics

**Status:** proposed, with all three pieces, for the owner to accept.

## Context

Stage 3 of [Compiler.md](../Compiler.md#the-stages) is the rest of C23, and the owner split it into the language
([ADR-023](ADR-023-stage-3a-language.md)), the library, which is this ADR, and the check of a call against its
protocol. The owner decided the library's scope and its accuracy on 2026-12-20:

- `errno`, `<stdbit.h>`, `<stdckdint.h>`, the conversions of `<uchar.h>`, and the basics of `<wchar.h>`: its string
  functions, its conversions between UTF-8 and wide characters, and `wcstol` and its kind. Not wide formatted output,
  not `wcstod` and not wide streams.
- All of C17's `<math.h>`, in `double` and in `float`. A `float` function rounds correctly, a `double` one is within
  one unit in the last place, and `fma` is exact.
- MPFR is the oracle for the mathematics. A script under `Build/` checks the library's C against it on demand, and its
  figures are written here; CI runs a fixed table of known answers.

Stage 3b lands in three pieces, one pull request each:

1. `errno`, `<stdckdint.h>`, `<stdbit.h>`, `<uchar.h>`, `<wchar.h>`, and a minimal `<locale.h>`;
2. the `float` mathematics;
3. the `double` mathematics.

As in [ADR-021](ADR-021-stage-2b-library.md), glibc is the comparison a compiler test can make, and where glibc
departs from C the library follows C and no compiler test asks for the difference.

## Decision

### Piece 1: errno and the C23 headers

- **`errno` is one `int` the library holds**, reached as `(*NcLibcErrno())`: a program is one thread, and a function
  keeps the object itself out of the program's names. `EDOM`, `ERANGE` and `EILSEQ` have glibc's numbers, 33, 34 and
  84, so a program that prints one agrees with the reference. Nothing but the program clears it.
- **The conversions of text to numbers set `ERANGE`.**
  - `strtol` and its kind, and `wcstol` and its kind, set it when they clamp. One reader of digits serves the narrow
    and the wide ones. A base that is not 0 or 2 to 36 converts nothing and sets nothing; glibc sets `EINVAL`, which
    C does not name.
  - `strtod`, `strtof` and `strtold` set it when a finite number becomes infinity, and when the result is zero or a
    subnormal that is not the exact value. They also set it when the result is the least normal number but the value
    is below it, as glibc does: `2.2250738585072012e-308` gives `DBL_MIN` and `ERANGE`. An exact subnormal is not an
    error.
- **`<stdckdint.h>` is C, with no help from the compiler.** `ckd_add`, `ckd_sub` and `ckd_mul` find each operand's
  signedness, and the result's type, with `_Generic`, and pass both operands as 64 bits and a sign to one routine
  that works out the exact result, stores it wrapped and says whether it changed. The `_Generic` that names a type has
  no default, so a result or an operand that C23 excludes — `bool`, plain `char`, a bit-precise type — is refused by
  the compiler. An enumerated type is not refused: `_Generic` sees it as its underlying type. Each argument is
  evaluated once.
- **`<stdbit.h>` is all of C23 7.18.** Every routine for each of the five unsigned types, and the type-generic macros,
  which take any unsigned type, `unsigned _BitInt(N)` included: the width is the number of bits in `(typeof(x))-1`,
  which one routine receives with the value. `stdc_bit_floor` and `stdc_bit_ceil` give the operand's type, and a
  `stdc_bit_ceil` that does not fit is 0, as glibc gives it; C leaves it undefined. The byte order is little-endian.
- **The multibyte encoding is UTF-8, always.**
  - `mbrtowc`, `wcrtomb`, `mbrlen`, `mbsinit`, `btowc`, `wctob`, `mbsrtowcs` and `wcsrtombs` in `<wchar.h>`; `mblen`,
    `mbtowc`, `wctomb`, `mbstowcs` and `wcstombs` in `<stdlib.h>`; and `mbrtoc8`, `c8rtomb`, `mbrtoc16`, `c16rtomb`,
    `mbrtoc32` and `c32rtomb` in `<uchar.h>`, which share one `mbstate_t`. `MB_CUR_MAX` and `MB_LEN_MAX` are 4.
  - An overlong form, a surrogate and anything above U+10FFFF are refused with `EILSEQ`, at the first byte that shows
    the sequence can't be valid. glibc accepts the old forms up to six bytes and waits for more bytes after a prefix
    that can never be valid; the compiler tests leave both out.
  - A UTF-16 conversion keeps the second half of a surrogate pair in the state, as C23 7.30.1 describes. After an
    error the state is the initial one.
- **`<wchar.h>`'s string functions mirror `<string.h>`'s**, from `wcslen` to `wmemchr`. `wcscmp`, `wcsncmp` and
  `wmemcmp` return −1, 0 or 1, since the difference of two `wchar_t` may not fit an `int`. White space and digits are
  ASCII only, as in `<ctype.h>`.
- **`<locale.h>` has one locale, and says so.** `setlocale` takes a null pointer, `""`, `"C"`, `"POSIX"` and
  `"C.UTF-8"`, answers `"C.UTF-8"` to each, and refuses any other name. `localeconv` gives the C locale's values. It is
  there so that a compiler test can put glibc, which starts in the `"C"` locale, in the one the library always has.

### Piece 2: the float mathematics

- **Every `float` function of C17's `<math.h>` rounds correctly**: the result is the float nearest the exact value,
  ties to even, subnormal results included. That is `expf`, `exp2f`, `expm1f`, `logf`, `log2f`, `log10f`, `log1pf`,
  `powf`, `sinhf`, `coshf`, `tanhf`, `asinhf`, `acoshf`, `atanhf`, `cbrtf`, `hypotf`, `sinf`, `cosf`, `tanf`, `asinf`,
  `acosf`, `atanf`, `atan2f`, `erff`, `erfcf`, `lgammaf`, `tgammaf` and `fmaf`, beside the exact ones of
  [ADR-021](ADR-021-stage-2b-library.md).
- **Each is computed in tiers, with Ziv's test between them.** A fast tier evaluates in `double` with a relative error
  that is argued at the function and measured against MPFR. If the two ends of a band a few times wider than that
  error round to the same float, that float is the answer. Otherwise an accurate tier repeats the mathematics in
  double-double arithmetic, about 2^-100, and rounds once: to odd in the last bit of a double, then to float, which
  is exact and never rounds twice. The accurate tier runs for fewer than one input in 2^17.
  - `powf` decides first, in integers, whether the result is a float or the midpoint of two (|x| = m·2^e, m odd: the
    power is exact only if e·y is an integer and m^y is an integer of fewer than 26 bits). Nothing is snapped to the
    grid. Its double-double tier has a Ziv test of its own, and behind it is a third tier in 256-bit fixed point,
    good to 2^-150 (`MathExtendedPrecision.c`), which no random input of the measured runs reached.
  - `hypotf`'s header proves that its double-double tier decides every input that is not exact.
  - `sinf`, `cosf` and `tanf` reduce the argument by Cody and Waite's method below 2^16 and by Payne and Hanek's above,
    in unsigned integer arithmetic on 2/π.
- **The constants are computed here.** `Build/MakeMathTables.py` computes π, 2/π, ln 2, the arctangents, the Taylor
  coefficients, the tables of `erf` and `erfc`, and those of the gamma functions (Stirling's coefficients from the
  Bernoulli numbers, the coefficients of 1/Γ(1+z) from ζ(k) and Euler's constant) from integers, fractions and decimals
  of Python's standard library. It writes `MathTrigTables.c`, `MathTables.c`, `MathErrorTables.c` and
  `MathGammaTables.c`, and `--check` fails when a committed file is not what it would write. Nothing is taken from
  another implementation (AGENTS.md R14).
- **`math_errhandling` is `MATH_ERRNO`.** ADR-021's departure ends: errno is set.
  - A function of this piece sets `EDOM` when a number that is not a number comes from arguments that were numbers,
    `ERANGE` when an infinity comes from finite arguments, which includes a pole, and `ERANGE` when the result is zero
    or subnormal and not exact. Nothing else sets it.
  - The exact routines of ADR-021 set it where C17 7.12 says an error occurs. Where C says one *may*, they do what
    glibc 2.39 does, so that a compiler test agrees: `EDOM` for `fmod` and `remainder` of a zero divisor or an infinite
    dividend and for `ilogb` of 0, an infinity or a NaN; `ERANGE` for `scalbn`, `scalbln` and `ldexp` when a finite
    nonzero value becomes 0 or infinity, for `nextafter` and `nexttoward` when the result is infinite from a finite
    one or zero or subnormal, and for `fdim` when it overflows; nothing for `logb(0)`, `remquo`, the `lrint` family
    and `nan`. `Math.c` holds the table.
  - `nan`, `nanf` and `nanl` give a quiet NaN and do not read the string, which C allows.
- **`sqrt` and `sqrtf` are functions, and the instruction is `__nc_sqrt` and `__nc_sqrtf`.** C asks a domain error of
  `sqrt` of a negative number once `math_errhandling` has `MATH_ERRNO`, and an instruction cannot set errno. The two
  built-ins are declared in `NcLibc.h`; `sqrt` sets `EDOM` and then uses its built-in, and a routine of the library
  that never passes a negative number calls the built-in itself. A call of `sqrt` costs an app one call more than in
  stage 2b. [Compiler.md](../Compiler.md#what-the-compiler-knows-beyond-a-header)'s table names the new built-ins.
  The owner chose this over keeping `sqrt` a bare instruction that never sets errno (2026-12-20).
- **`lgammaf` and `tgammaf` use no reflection through `sin` for `tgammaf`, and no third tier.** `tgammaf` writes x as
  an integer plus z with |z| ≤ ½ and multiplies Γ(1+z), from the series of its reciprocal, by exact factors.
  `lgammaf` shifts its argument above 16 for Stirling's series and reflects a negative one. Near a zero of `lgammaf`
  the accurate tier's error stays below 2^-72 of the result, because no float lies closer than 2^-23 to a zero other
  than 1 and 2, where the result is +0 exactly; the full runs below are what shows that no float needs more.

- **Each file of the mathematics stands alone in its arithmetic.** `MathTrigonometric.c` and `MathError.c` carry their
  own double-double helpers, and the exponentials share `MathDoubleDouble.c`. Each file's proof is about its own code,
  and the measured runs below are of that code; bringing them to one module is a change of its own, with the runs
  repeated.

### Piece 3: the double mathematics

- **Every `double` function of C17's `<math.h>` is within one unit in the last place, and `fma` is exact.** That is
  `exp`, `exp2`, `expm1`, `log`, `log2`, `log10`, `log1p`, `pow`, `cbrt`, `hypot`, `sinh`, `cosh`, `tanh`, `asinh`,
  `acosh`, `atanh`, `sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `atan2`, `erf`, `erfc`, `lgamma`, `tgamma` and
  `fma`. Each `long double` function is its `double` one, since `long double` is `double` in ncc.
- **The special values are exact**: where the exact result is a double, as C23 Annex F gives it (`exp(0)`, `log(1)`,
  `pow(x, ±0)`, the signed zeros of `sin`, `atan2`'s multiples of π/4 and the rest), the function returns that double,
  bit for bit. Everywhere else the bound is one unit.
- **Each function works in double-double where it must and rounds once at the end**, with a bound argued in its
  file's header comment, at most about 0.75 of a unit:
  - `sin`, `cos` and `tan` reduce their argument by Cody and Waite's method below 2^20 and by Payne and Hanek's above,
    on 1,248 bits of 2/π, so that the reduced argument keeps its relative accuracy at the double closest to a
    multiple of π/2.
  - `pow` takes ln x to double-double, multiplies by y in double-double and takes the exponential of the result.
    Powers that are doubles come out exact.
  - `lgamma` keeps its relative accuracy beside each of its zeros: about 1 and 2 by series, and about each of the 29
    negative zeros above −17 by a Taylor series about the zero, which is held in three doubles.
  - `fma` is integer arithmetic on four 64-bit words: the exact product, the addend aligned with a sticky bit, and one
    rounding to nearest even, subnormal results included.
  - A subnormal result is rounded from the double-double onto the subnormal grid. Where that rounds twice, as in
    `erf` and `tgamma`, it costs up to a quarter of a unit, which the bound includes.
- **The tables are computed here**, by new writers of `Build/MakeMathTables.py`, which writes
  `MathTrigonometricDoubleTables.c`, `MathExponentialDoubleTables.c` and `MathGammaDoubleTables.c`; the double
  `erf` reuses the float one's tables.
- **errno follows piece 2's rules**, judged on the value returned: `EDOM` for a NaN from arguments that are not,
  `ERANGE` for an infinity from finite arguments and for a zero or subnormal result that is not exact. One
  departure: `pow` sets `ERANGE` on a subnormal result that is exact only because a power with a fractional exponent
  happens to be exact, such as (9·2^-420)^2.5. It detects exactness for powers of two and small positive whole
  exponents, and `MathPowerDouble.c` says so.

## How it was measured

Piece 1 compared `strtod` and `strtof`, built natively with the pinned clang, with glibc on about 4,800 random decimal
and hexadecimal numbers near the edges of overflow and underflow, for each of 8 seeds. Every decimal case agreed in
value and in `ERANGE`. The hexadecimal ones agreed except a few subnormals just below the least normal number, such as
`0x3ffffffffffffbp-1076` and `0x1fffffbp-151`, which glibc rounds wrongly or reports without `ERANGE`; the compiler
tests leave them out. The harness is not in the tree.

`Errno.c`, `CheckedArithmetic.c`, `BitUtilities.c`, `WideStrings.c` and `MultibyteConversions.c` in
`Apps/CompilerTests` hold ncc and the reference compiler to the same lines. What only C answers, where glibc departs or
lacks a routine (`mbrtoc8` and `c8rtomb` are not in glibc 2.39), is held by NccCoreTests with written expectations.

Piece 2 was measured with `Build/CheckMath.py`, which builds the library's mathematics natively with the pinned clang,
beside MPFR 4.2.1, and judges value and errno on every input it tries (it runs on demand and not in CI). Each function
of one argument was run on all 2^32 floats, and each ended with 0 results wrong and 0 errno wrong: the 24 functions
`expf` to `cbrtf`, `sinf` to `atanf`, `erff`, `erfcf`, `lgammaf` and `tgammaf`. Those whose glibc `long double`
counterpart is trusted to 2^-20 of a float's unit were decided by MPFR near a midpoint, at every special result and on
one input in 256 besides; `lgammaf` and `tgammaf` were decided by MPFR on every input. `atan2f`, `powf`, `hypotf` and
`fmaf` were run on 20 million random arguments spread over the exponents, with every pair of special values, and gave 0
wrong. Each family was then checked again by a second run with a different stride or seed from the first (one input in 7
for the six trigonometric functions, in 97 to 997 for the others, 3 million pairs for `atan2f`, `powf` and `hypotf`, 2
million triples for `fmaf`), and all 28 under AddressSanitizer and UndefinedBehaviorSanitizer on one input in 4,099, all
with 0 wrong. `powf`'s 256-bit tier was reached by none of 20 million random pairs, and its double-double tier by
23,450. The inputs nearest a midpoint are known-answer tests in NccCoreTests, and `Apps/CompilerTests/Math*.c` hold ncc
and glibc to the same lines except where glibc rounds wrongly, which each file's comment lists (170 results and 10 errno
settings of `lgammaf` and `tgammaf`, for instance).

Piece 3 was measured with `Build/CheckMath.py`'s double mode, which draws random arguments, half spread over the bit
patterns of finite doubles and half over each function's own range, adds every special value and every edge of overflow,
underflow and pole alone and in pairs, and measures each result against MPFR at 256 bits in units in the last place.
Each function was run on 10 million arguments under two seeds, with 0 results over one unit, 0 errno wrong and 0 special
values wrong. The largest errors measured are 0.62 of a unit for the trigonometric functions (`tan`), 0.54 for the
exponentials and logarithms (`expm1`), 0.75 for `erf` and `tgamma` (subnormal results) and 0.77 for `erfc`; `log`,
`log2`, `log10`, `log1p`, `cbrt`, `hypot` and `atanh` measured no more than half a unit, and `lgamma` 0.502. Each family
was checked again by a second run of 1.5 to 3 million arguments under a seed of its own, and every function under
AddressSanitizer and UndefinedBehaviorSanitizer on a sample, with the same result. `fma` was compared bit for bit with
MPFR on 20 million triples weighted toward ties, cancellation, subnormal results and overflow, and with the x86-64
hardware's own fused multiply-add on 60 million more, with no difference. Beside the random runs, `lgamma` was run on
the 45,952 doubles nearest its zeros and poles (at most 0.5000 of a unit), `tgamma` on 253,632 near its poles, its
overflow and its underflow (0.69), and `sin`, `cos` and `tan` on 1.5 million doubles nearest multiples of π/2 (0.60).
The compiler tests leave out what glibc 2.39 gets wrong, each file's comment saying what: among them `cbrt(27)` and
`tgamma(22)` not exact, `cos` and `tan` several units off at 0x1.6ac5b262ca1ffp+849, and `ERANGE` missing on many
subnormal results.

## What this forecloses

- A program that needs a locale other than UTF-8, or that compares strings by a locale's collation, does not get it.
- A program that relies on glibc's six-byte UTF-8 forms gets `EILSEQ`.
- A program that needs a rounding mode other than to nearest, or the floating-point exception flags, does not get them.
- An app that calls `sqrt` pays a function call; a library routine that knows its argument is not negative calls the
  built-in.
- A program that needs `double` results correctly rounded, or the same bits as another library, does not get them:
  only within one unit, and two correct libraries may differ in the last bit.
- A `long double` wider than `double` is not offered.
