# ADR-015 — The reference compiler

**Status:** accepted by the owner, 2026-12-19, in three points:
- the reference compiler for ncc's tests is clang, on Linux, in CI;
- the programs those tests run are files in `Apps/CompilerTests/`;
- this comes before stage 2 of [Compiler.md](../Compiler.md#the-stages).

The rest was chosen while building, and the owner confirmed it the same day.

## Context

AGENTS.md §3 says a compiler test builds its program twice, with ncc into P-code and with a reference compiler for the
machine, and that the two must print the same. It is the only outside reference P-code has. Which reference was left
open ([Components.md](../Components.md#deferred), [ADR-012](ADR-012-ncc-stage-one.md#confirmed-by-the-owner) point 7),
so stage 1's program tests held what their author believed a program prints, written into the C++ of the suite.

The difficulty is the width of `long`. P-code lays C out as a C compiler does for 64-bit Linux, with a 64-bit `long`,
and every C compiler on Windows makes `long` 32 bits. The CI workflow already has a Linux job, for clang-format, and it
fetches a pinned LLVM release that has clang in it. A reference compiler is a test tool and never ships, so R14 does
not bar it.

## Decision

- **A compiler test is a file in `Apps/CompilerTests/`.**
  - It is a program with `main`, in C that both compilers take.
  - Its leading comment says what it expects, in lines of the form `// expect key: value`:
    - `arguments`, the arguments after the program's own name, separated by spaces;
    - `status`, the status it ends with, from 0 to 255, required;
    - `output`, one line of standard output, given once for each line in order.
  - Nothing else may be printed, and standard error stays empty.
  - The grammar is stated once, in `Build/RunReferenceTests.py`, and read by two readers that keep to it, that script
    and `Tests/NccCoreTests/CompilerTest.h`.
  - `Apps/` already holds C that ncc compiles and MSVC never does, flat, `.c` and `.h` only, so the checker's rule for
    `Apps/` covers the directory unchanged.
- **ncc's side is one test in `NccCoreTests`, `EveryCompilerTestRunsAsItsFileSays`.**
  - It compiles each file with the app's library, verifies what ncc wrote, runs it on the interpreter, and compares
    the output, standard error and status.
  - It fails on an empty directory, as vstest would otherwise pass one.
  - Each failure is listed by file in the test's log.
  - The library's source set leaves the tests' `.c` files out, since each has a `main` of its own. Their headers stay
    in, which is how `Print.h`, the helper that prints a number, is found.
- **The reference's side is `Build/RunReferenceTests.py`, on a Linux job of its own named `Reference`.**
  - It builds each file with the clang of `LLVM_VERSION`, the same pinned release the format check uses. It is
    verified against the same SHA-256, and the binary, its headers and its sanitizer runtime are unpacked and cached.
  - It runs each program with `argv[0]` set to `program`, as the suite passes it, and compares the output, standard
    error and exit status.
  - The flags are `-std=c23 -mlong-double-64 -Wall -Wextra -Werror`. `-mlong-double-64` is there because P-code's
    `long double` is `double`.
  - [ADR-020](ADR-020-stage-2b-floating-point.md) adds `-ffp-contract=off`, so that clang rounds a multiply and
    an add separately, as P-code does.
  - Each program is built twice, at `-O0` and at `-O2`, both under AddressSanitizer and UndefinedBehaviorSanitizer
    with recovery off. A test program that leaves what C defines then fails on the reference rather than giving an
    answer that two compilers happen to share. MSVC has no sanitizer for undefined behavior (AGENTS.md §3), so this
    job is the only place one runs over the test programs.
- **The two sides agree through the file.**
  - The suite holds ncc to the expectation, and the reference holds the expectation to clang and glibc.
  - Neither job sees the other's output, and a pull request is green only when both pass.
  - What the comparison covers is ncc together with `Apps/Libc`, against clang together with the platform's C
    library.
- **A status is what `main` returned or what `exit` reported.** A process on the reference machine can't tell the two
  apart, so a file can't either, and its status is at most 255. An `exit(300)` already reports 44 on both sides
  ([ADR-012](ADR-012-ncc-stage-one.md)).
- **What only ncc can be asked stays in `ProgramTests.cpp`.** That covers:
  - how an instance stops: a fault, `abort`, an assertion;
  - what a compile refuses;
  - how translation units are joined;
  - what a component holds;
  - programs that are generated, as the nesting test's are.

  None of these has a reference answer. Sixteen programs moved from the suite into files. Nothing was changed in them
  but the helper's spelling as `static inline`, so that a program that doesn't print a number doesn't warn.

## Confirmed by the owner

Chosen while building and confirmed by the owner, 2026-12-19:

1. The expectation lines, and their grammar.
2. `Apps/CompilerTests` as an app directory that holds tests and no app.
3. Both optimization levels under both sanitizers, and `-Werror`.
4. The job's name, `Reference`, and that it is a job of its own rather than steps on the clang-format job. Being
   separate, it is not held up by a formatting failure, and it reports on its own.
5. One suite test for every file, rather than one test per file. CppUnitTest has no tests driven by data, and a
   generated test per file would need a build step.

## What this forecloses

- **A test program whose output the two machines can't agree on is not a compiler test.** This includes:
  - a not-a-number printed with its sign, which x86-64 gives and P-code doesn't
    ([Components.md](../Components.md));
  - anything the standard leaves to the implementation where P-code chooses otherwise;
  - any program that uses an interface NeuronCore offers, or a built-in of ncc's.

  Such programs stay in the suite with a written expectation, which is the weaker kind of test.
- **The reference is the platform's C library as well as clang.** A difference in what `puts` or `putchar` does
  between glibc and `Apps/Libc` fails a test. That is intended, since the library is part of what is compared.
- **Changing the pinned LLVM moves the reference as well as the format check.** One number pins both, so a release
  that formats differently and one that compiles differently arrive together.
