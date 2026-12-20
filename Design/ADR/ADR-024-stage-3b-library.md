# ADR-024 — Stage 3b's library: errno, the C23 headers, and the mathematics

**Status:** proposed. It grows with each piece of stage 3b, and is put to the owner when the last piece lands.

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

## How it was measured

Piece 1 compared `strtod` and `strtof`, built natively with the pinned clang, with glibc on about 4,800 random decimal
and hexadecimal numbers near the edges of overflow and underflow, for each of 8 seeds. Every decimal case agreed in
value and in `ERANGE`. The hexadecimal ones agreed except a few subnormals just below the least normal number, such as
`0x3ffffffffffffbp-1076` and `0x1fffffbp-151`, which glibc rounds wrongly or reports without `ERANGE`; the compiler
tests leave them out. The harness is not in the tree.

`Errno.c`, `CheckedArithmetic.c`, `BitUtilities.c`, `WideStrings.c` and `MultibyteConversions.c` in
`Apps/CompilerTests` hold ncc and the reference compiler to the same lines. What only C answers, where glibc departs or
lacks a routine (`mbrtoc8` and `c8rtomb` are not in glibc 2.39), is held by NccCoreTests with written expectations.

## What this forecloses

- A program that needs a locale other than UTF-8, or that compares strings by a locale's collation, does not get it.
- A program that relies on glibc's six-byte UTF-8 forms gets `EILSEQ`.
