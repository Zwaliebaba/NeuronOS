# ADR-019 — Stage 2a's library: further arguments, printf, strings

**Status:** accepted by the owner, 2026-12-19, as written. Two gaps it names are closed: `printf` prints floating
point since [ADR-021](ADR-021-stage-2b-library.md), and the library has `errno`, which `strtol` and its kind set,
since [ADR-024](ADR-024-stage-3b-library.md).

## Context

Stage 2a of [Compiler.md](../Compiler.md#the-stages) adds functions that take a varying number of arguments and, in
the library, `printf` and its kind for integers and strings, the string routines and the character classes. How the
further arguments travel is already designed ([Compiler.md](../Compiler.md#calls)): one more slot, holding the address
of a block on the caller's stack, 8 bytes to an argument, a struct there as the address of a copy. What is left is how
`<stdarg.h>` reaches that block, what `printf` does with what stage 2a cannot print, and where the library departs from
what C asks of it because something it needs is not there yet. The reference compiler
([ADR-015](ADR-015-the-reference-compiler.md)) runs against glibc, so where C leaves the text to the implementation,
glibc's is the one a compiler test can compare.

## Decision

- **`va_list` is `void*`, a pointer into the block of further arguments.**
  - `va_start` takes the block's address from a built-in, `__nc_va_start`. Only a function that takes further
    arguments may call it, and anywhere else it is refused as a bad built-in.
  - `va_arg(list, type)` is the built-in `__nc_va_arg`. It reads the type from the 8 bytes the list points at,
    a struct through the address stored there, and moves the list on by 8. The list must be a modifiable lvalue of
    pointer type, and the type a complete scalar or record.
  - `va_copy` is an assignment, and `va_end` does nothing.
  - `stdio.h` declares the `v` functions with `__nc_va_list`, the same type under the implementation's name, so that
    including it does not declare `va_list`.
- **A further argument has the default promotions, and it must be a scalar or a record.** An integer narrower than
  `int` is passed as an `int`, as C says. `float` comes with floating point in stage 2b.
- **Reading a further argument wrongly is contained, not caught.** A `va_arg` with a type other than the one passed,
  or past the last argument, is undefined in C. Here it reads 8 bytes of the instance's own stack, so it gives a wrong
  value and never reaches outside the instance's memory (R27). Nothing checks the count of further arguments: the
  block carries no count.
- **`printf` and its kind cover what stage 2a's language has.**
  - The flags are `-`, `+`, space, `#` and `0`. Width and precision may be `*`. The length modifiers are `hh`, `h`,
    `l`, `ll`, `j`, `z` and `t`.
  - The conversions are `d`, `i`, `u`, `o`, `x`, `X`, C23's `b` and `B`, `c`, `s`, `p`, `n` and `%`.
  - The functions are `printf`, `fprintf`, `sprintf`, `snprintf` and the four `v` forms. `snprintf` returns the length
    the whole text would have, and keeps what fits followed by a null.
- **A conversion stage 2a cannot print makes the call fail.** A floating conversion, `%lc`, `%ls`, or a conversion C
  does not have returns a negative number. C leaves an invalid specification undefined, and glibc prints it as text.
  Failing makes the gap visible rather than printing something plausible. What came before it has already been
  written: to a stream, as text, and to a buffer, ended by a null.
- **`%p` prints `0x` and the address in lowercase hexadecimal, and a null pointer as `(nil)`**, as glibc does, so
  that a compiler test can compare the null case. An address itself differs between the two machines and is never in
  a test's expected output.
- **The library has no `errno` yet.** `strtol` and its kind clamp to the type's limits on overflow and say so in
  their result, as C asks, but they do not set `ERANGE`. `errno` comes when a part of the library that needs it does,
  as a plain global: an instance has no threads.
- **There is one locale, the "C" one.** `strcoll` compares as `strcmp` does, `strxfrm` copies, and the character
  classes are ASCII's ([ADR-012](ADR-012-ncc-stage-one.md)).
- **`strtok` keeps its place in a global** of the library, as C says it does.

## Consequences

- `<stdarg.h>` is the library's and no other compiler's. A program that declares `va_list` itself, or reaches the
  block by pointer arithmetic, is outside what this library offers.
- A program that prints a floating value gets a negative result from `printf` until stage 2b, not a wrong digit.
- The ceiling of a further argument is 8 bytes, so a scalar wider than that needs a design of its own. C23's
  `_BitInt` in stage 3 stops at 64 bits ([Compiler.md](../Compiler.md#the-stages)), so it does not.

## What this forecloses

- A `va_list` that carries its own count, so that `va_arg` past the end could stop the instance. Adding one changes
  the call's shape and every variadic call already compiled.
- Printing an invalid conversion as text, as glibc does.
