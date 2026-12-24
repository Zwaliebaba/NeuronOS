# ADR-020 — Stage 2b's language: float and double

**Status:** accepted by the owner, 2026-12-20, as written. [ADR-024](ADR-024-stage-3b-library.md) replaced one point:
`sqrt` and `sqrtf` are functions of the library, and the instructions are `__nc_sqrt` and `__nc_sqrtf`.

## Context

Stage 2b of [Compiler.md](../Compiler.md#the-stages) adds `float` and `double`. P-code already has them
([Components.md](../Components.md#p-code)): IEEE 754 binary32 and binary64, rounded to nearest with ties to even, with
no flags and no rounding modes. Every result that is not a number is one pattern for each format. A conversion to an
integer saturates, and one that is not a number gives 0. `long double` is `double`
([Compiler.md](../Compiler.md#what-c-means-here)). What is left for the compiler is three things:

- what its constants are;
- what C's constant expressions do with floating values;
- how each operator becomes an instruction.

The reference compiler ([ADR-015](ADR-015-the-reference-compiler.md)) has to compute what P-code computes for every
program that stays inside what C defines. This ADR covers the language. The library's half of stage 2b — `printf`'s
floating conversions, `strtod` and the routines of `<math.h>` whose result is exact — is a piece of its own, with an
ADR of its own.

## Decision

- **A floating constant is rounded once, when it is read, to the type its suffix gives.**
  - The reading is `std::from_chars`, which rounds correctly to nearest, in the decimal form or the hexadecimal form.
  - No suffix gives `double`, `f` gives `float` and `l` gives `long double`. `df`, `dd` and `dl` are not supported
    yet, since there is no decimal floating point. Any other suffix is a bad number.
  - A constant whose value overflows the type is refused as out of range. So is one whose digits are not all zero
    and that rounds to zero. A subnormal result is kept. ncc has no infinity constant to give in their place, and
    `1e999` is more likely a typo than an infinity; `INFINITY` is spelled `1.0f / 0.0f`.
  - The tree holds the constant as its bits, in a kind of node of its own.
- **Floating values follow the usual arithmetic conversions, and nothing else changes C's rules.**
  - `%`, the shifts, the bitwise operators and `~` take integers only. A pointer and a floating value never convert to
    each other, not even by a cast, and a floating value is no index.
  - `++`, `--` and the compound assignments `+=`, `-=`, `*=` and `/=` take any arithmetic type, as C says.
- **In an integer constant expression, a floating value may only be what a cast to an integer type converts** (C23
  6.6). It may be a floating constant or a named constant of a floating type. `(int)2.5` is one and gives 2.
  `(int)-2.5` is not one, because `-2.5` is not a constant but a negation of one; nor is `(int)(1.0 + 1.0)`. Clang
  accepts these as an extension, and ncc does not.
- **Every other constant expression with floating values is worked out by P-code's rules**: the static
  initializers, the `constexpr` objects, and an arithmetic constant expression.
  - Arithmetic rounds in the type, to nearest with ties to even.
  - Every result that is not a number is the one pattern of its format. A negation flips the sign bit and nothing
    else, so `-(0.0 / 0.0)` keeps its minus sign, as `xor` does.
  - A conversion to an integer saturates, and one that is not a number gives 0. A type narrower than `int` goes
    through `int` first, as the generated code does, so `(signed char)255.0` is −1.
  - A conversion from a 64-bit unsigned integer is halved, keeping a sticky bit, and then doubled, as the interpreter
    does, so that it rounds once.
  - Dividing a floating value by zero gives an infinity, or the pattern for a result that is not a number. It is not
    the error that an integer division by zero is.
  - The tests compare what is folded with what the interpreter computes from the same operands.
- **A `constexpr` object converted without a cast must keep its value exactly** (C23 6.7.1). Otherwise it is refused
  as out of range, in the same way as an integer that does not fit. This holds between two floating types, and
  between a floating type and an integer type, in either direction. `constexpr float f = 0.1;` is refused, and
  `constexpr float f = 0.1f;` is not.
- **How each operator becomes an instruction:**
  - Arithmetic is `fadd`, `fsub`, `fmul` and `fdiv` in 32 or 64 bits.
  - `==`, `!=`, `<` and `<=` are their `f` comparisons. `>` and `>=` swap the operands of `flt` and `fle`, so that a
    side that is not a number gives false.
  - A negation is an `xor` with the sign bit, and `!x` is `feq` against zero.
  - A conversion is its own instruction. One to an integer type narrower than `int` converts to `int` and then
    narrows, as above.
  - `++` and `--` add or subtract 1.0 in the type.
- **A floating value in a condition is compared with zero by `fne`**, so that −0.0 is false and a result that is not a
  number is true, as C says. That covers `if`, the loops, `?:`, `&&`, `||`, `!` and a conversion to `bool`.
- **A `float` passed as a further argument is passed as a `double`** (C's default argument promotions). A further
  argument still takes 8 bytes. `va_arg(list, float)` is refused, because no `float` can arrive there.
- **`sqrt` and `sqrtf` are built in, as `fsqrt64` and `fsqrt32`** ([Compiler.md](../Compiler.md#what-the-compiler-knows-beyond-a-header)).
  A declaration marked as built in must have exactly C's type, one argument and the result of the same type, or the
  call is refused as a bad built-in. `math.h`, in the library's piece, declares them so.
- **An interface may carry `float` and `double`**, as the value kinds `F32` and `F64`. `long double` may not cross,
  because an interface names the format and not C's spelling of it.
- **`<float.h>` describes binary32 and binary64**:
  - `FLT_EVAL_METHOD` is 0 and `FLT_ROUNDS` is 1.
  - Each of the `LDBL_` macros is the `DBL_` macro with an `L` suffix.
  - `INFINITY` and `NAN` are spelled exactly as `math.h` spells them.
  - Nothing names a signaling NaN, because P-code has none.
  - `__STDC_IEC_559__` is not defined. Annex F asks for the exception flags and the rounding modes of `<fenv.h>`, and
    P-code has neither ([Components.md](../Components.md#p-code)).
- **The reference compiler is built with `-ffp-contract=off`** *(owner)*. This amends ADR-015's list of flags. Clang
  otherwise fuses `a * b + c` into one multiply-add on a machine that has one, which rounds once where P-code rounds
  twice. The same program would then print two answers on the two sides, and which answer appeared would depend on
  the runner's processor. This is R17's reason for refusing `/fp:contract` (AGENTS.md), applied to the reference.

## What it forecloses

- **No other rounding mode, and no exception flags.** A program that calls `fesetround` or reads `FE_INEXACT` can't
  be built. Adding either would be a change to P-code first.
- **No `long double` wider than `double`.** A program that needs 80-bit or 128-bit precision gets 53 bits, and
  `LDBL_MANT_DIG` says so.
- **Some constants clang accepts are refused by ncc.** These are a constant that overflows to infinity, a nonzero one
  that underflows to zero, an integer constant expression built from a floating expression, and a `constexpr`
  object's conversion that is not exact. A program that relies on any of them is told at the line, and is not given
  a different answer.
- **What ncc folds must keep matching the interpreter's instructions.** The two are written separately, in
  `ConstantEvaluator.cpp` and in `Runtime/Arithmetic.h`, and NccCore may not reference Runtime (AGENTS.md §2). The
  program tests that run both sides on the same operands are what keep them together.
