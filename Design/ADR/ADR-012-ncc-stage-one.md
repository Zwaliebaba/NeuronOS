# ADR-012 — ncc, stage 1

**Status:** implemented. It was built and its suite run with g++ on Linux, under AddressSanitizer and
UndefinedBehaviorSanitizer at -O0 and -O2, and CI builds it with MSVC as Debug|x64 and runs every suite there.
Release has not been built. On 2026-12-19 the owner decided four
things: build stage 1 of [Compiler.md](../Compiler.md#the-stages); take the draft's proposals for its open points;
put the sources of apps in `Apps/Nc/` and `Apps/Libc/`; and land the work in the pull request that holds the draft.
Every proposal that was taken, and every choice made while building that the draft did not settle, is listed under
[Confirmed by the owner](#confirmed-by-the-owner), and the owner confirmed all of them as written on 2026-12-19.
Since then apps have projects and are built with the solution ([ADR-027](ADR-027-building-an-app.md)), errors print
in MSBuild's form ([ADR-028](ADR-028-several-errors-from-one-compile.md)), and ncc takes `--embed-dir`
([ADR-023](ADR-023-stage-3a-language.md)) and writes the names and source lines beside the component
([ADR-098](ADR-098-names-and-source-lines.md)).

## Context

[Compiler.md](../Compiler.md) designs ncc. It names three projects, `NccCore`, `Ncc` and `NccCoreTests`, and says
they are added when the first code is written. It also leaves open where the headers offered to apps and the
library's sources live. Stage 1 needs both of those to exist, because its smallest program prints, and printing
goes through `NcConsoleWrite` and the library's `stdout`.

## Decision

### The projects

- **`Tools/NccCore`** is a static library, `Neuron::NccCore`. It turns sources in memory into a component in
  memory and touches no platform. It depends on `ComponentWriter`, `PCode`, `Crypto` and `CoreLibrary`, and never
  on `Runtime` or `Assembler` ([ADR-010](ADR-010-one-writer-of-a-component.md)).
- **`Tools/Ncc`** is the front: `Ncc.exe`, the `ncc` command. It is the only project of the three that reads or
  writes a file (AGENTS.md R13), and it is in `TOOL_FRONT_PROJECTS`.

  ```
  ncc <component> <source.c>... [-I <directory>]...
  ```

  Each source named is a translation unit. Every `.h` file under an include directory is offered to `#include`,
  and the directories are searched in the order given. A file is named by its path as written, with `/` between
  its parts. The exit codes are those of `Pasm`: 0 done, 1 not run, 2 refused. A refusal prints
  `file(line,column): what`.
- **`Tests/NccCoreTests`** is the suite. It may also use `Runtime`, because it verifies and runs every program it
  compiles, as `RuntimeTests` may use `Assembler`.

### Apps/

- **`Apps/` is a third grouping beside `Tools/` and `Tests/`.** It holds directories of C that ncc compiles and
  MSVC never does. It belonged to no project; since ADR-027 each app has one of its own.
  `Build/CheckProjectFiles.py` gains a fifteenth rule, `Apps`, that checks it:
  - it holds directories only;
  - each directory is PascalCase and flat;
  - each holds `.c` and `.h` files only;
  - file names are PascalCase, except the C standard's own header names in `Apps/Libc`;
  - R2 and R11 hold over the files, with the standard's headers exempt from R2.

  `Build/CheckFormat.py` formats `Apps/` with the rest.
- **`Apps/Nc/`** holds what NeuronCore offers an app, as C headers. At stage 1 they were:
  - `Nc.h`: the outcomes, `NcResult`, the details, and the markers;
  - `NcConsole.h`;
  - `NcProgram.h`, the interface a program exports so that it can be started.

  An app includes them as `"Nc/Nc.h"`.
- **`Apps/Libc/`** holds stage 1 of the C library:
  - the standard headers `<stddef.h>`, `<stdbool.h>`, `<stdint.h>`, `<limits.h>`, `<string.h>`, `<stdlib.h>`,
    `<stdio.h>` and `<assert.h>`, each limited to what stage 1 has;
  - `NcLibc.h`, the library's own declarations;
  - four sources: `Start.c` (program start), `Output.c` (`stdout` and `stderr`), `Exit.c` and `String.c`.

  A program is compiled with `-I Apps/Libc -I Apps`, and with the library's `.c` files named as sources.

### What a program is

- **A program is a component that exports `NcProgram`.** `NcProgramRun(handle, arguments, argumentBytes,
  &status)` hands it its arguments: a 32-bit count, then that many strings, each ending in a zero. `Start.c`
  builds `argv` from them (at most 255) and calls `main`. It flushes `stdout` and returns `main`'s status.
- **`exit(status)` flushes and ends the instance with `end`**, and `abort()` ends it with `stop 6`. The status is
  reported modulo 256 whether or not it is a constant: one the compiler can't work out is reduced
  with `and32`, and `end` reports it from its slot
  ([ADR-014](ADR-014-end-takes-its-status-from-a-slot.md)).
- **`NcProgram` is exported only when `main` is defined**, so a component with no `main` is a library of
  interfaces like any other.

### How C becomes P-code

Compiler.md is followed, and where it was silent the choices below were made.

- **The slots of a function:**
  - slot 0 holds the stack pointer;
  - slot 1 holds the address of the result, when the function returns a struct;
  - then come the parameters, then the locals that live in slots, then temporaries.

  A local whose address is taken, and every struct and array, lives on the stack. The first word of every
  function moves the stack pointer by the size of its frame.
- **A struct is passed and returned by address.** The caller copies an argument into its own frame, and makes
  the room for a result.
- **A 32-bit value is kept with its upper half zero, or with copies of bit 31**, according to its type. A
  narrower value is widened when it is loaded.
- **A function pointer is the function's number**, and is called with `callp` or `callpv`.
- **An exported operation is called through a wrapper** that the compiler writes. The wrapper makes room for the
  `NcResult` at the top of the stack, calls the C function, and returns the result's eight bytes as one slot.
- **An interface is imported when it has no definitions and reached code calls one of its operations, or names
  its handle with `NC_IMPORT`. It is exported when all of its operations are defined.** An interface with some of
  its operations defined, and not all, is an error.
- **A name is joined across translation units by its type.** Two declarations of one name with types that are
  not the same are an error, and so is a second definition. A name that is used and never defined is an error
  only when code that is reached uses it, so that a header may declare more than a program calls.
- **The memory**, from the bottom: the read-only objects and strings, the stack, the data, the zero data, the
  call area, rounded up to 4,096 bytes. The stack is in the memory image, as zeros (Compiler.md, open point 2).
- **The frame slots are the deepest chain of calls** when no function calls itself and none is called through a
  pointer. Otherwise they are the default.

### Tests

`NccCoreTests` holds the phases' own tests (preprocessor, types, parser) and the programs. Each program is held
as text in the test, compiled with the library, verified by the runtime, and run with the console provided by
the test. The test then compares what the program printed and how it ended. One test holds the description of
`NcConsole` written out from Components.md's tables, and requires the compiler to give the same bytes. Another
compiles twice and compares.

## Confirmed by the owner

The owner confirmed every point below as written on 2026-12-19. Three of them come with what follows from them:

- **Point 12** stands for stage 1 only. An `end` that takes its status from a slot is asked of P-code, as a change
  of its own with its own ADR, and the chain in `Apps/Libc/Exit.c` goes when that lands.
- **Point 18** is a known gap: nested blocks stop at 96 where C23's least limit is 127. Closing it would need a
  parser and a generator that do not recurse, and nothing asks for that yet.
- **Point 3**: the front takes the sizes from its command line when the first app needs sizes other than the
  defaults, so that the switches are spelled against a need.

Taken from the draft (Compiler.md, [Open](../Compiler.md#open-for-the-owner)):

1. An operation's name in a description is the function's whole name.
2. The stack is in the memory image.
3. The memory, the stack, the frame slots and the call area are options to the core. The defaults are:
   - a stack of 256 KiB;
   - a call area of 64 KiB, when it can't be worked out;
   - 262,144 frame slots;
   - memory rounded to 4,096 bytes.

   The front does not take them from its command line yet.
4. The compiler works out as little arithmetic as C requires, and does not include `Runtime/Arithmetic.h`.
5. The spellings of the attributes (`[[nc::…]]`), of `__NCC__`, and of the built-ins:
   - `__nc_end` and `__nc_stop`;
   - `__nc_import`;
   - `memcpy`, `memmove`, `memset` and `memcmp`, as built-ins.
6. The core is C++23 and is not meant to be compiled to P-code.
7. The reference compiler is still open, so what a test expects is the test author's belief. Since decided:
   clang on Linux ([ADR-015](ADR-015-the-reference-compiler.md)), and the stage-1 programs it can answer for are
   files in `Apps/CompilerTests/` that it builds as well.
8. One interface can't be both imported and exported by one component.

Chosen while building:

9. `Apps/` as a grouping and its checker rule, above.
10. The C library's standard headers keep the standard's lowercase names, an exception to R7 that the checker
    holds to the list of the standard's headers in `Apps/Libc`.
11. `main` may be declared by `Start.c` as `int main(int, char**)` and defined by a program as `int main(void)`.
    The join does not compare the two types for `main` and for nothing else.
12. A status that is not a constant reaches `end` modulo 256. It went through a chain of 256 `end`s while `end`
    took a constant; [ADR-014](ADR-014-end-takes-its-status-from-a-slot.md) made `end` take a slot, and the
    chain is gone.
13. `abort()` stops the instance with the number 6, which is SIGABRT's on most systems, and means nothing here
    yet.
14. A name that is declared, used only by code that is not reached, and never defined is not an error.
15. An attribute ncc doesn't know is an error, in the `nc` namespace and in any other. C23 recommends ignoring one,
    so a header that carries another compiler's attributes is refused, which is the strict end of what C23 allows.
    The standard's own attributes are accepted.
16. Stage 1 has no heap: `heapBytes` is zero, and the library has no allocator. Stage 2a adds both
    ([ADR-017](ADR-017-the-allocator.md)).
17. `offsetof` is the classic `&((type*)0)->member`, which ncc accepts where a constant is not required. It can't
    size an array or label a `case`.
18. How deeply anything may nest is 96 levels, `NESTING_DEPTH_MAX`, and an `#if` expression's parentheses too,
    `CONDITION_DEPTH_MAX`. The parser and the generator recurse once for each level, and a thread on Windows has
    1 MiB of stack. MSVC's Debug build gives every local and every temporary a slot of its own, so a level costs far
    more there than in g++: one level of parentheses took 11,248 bytes and one struct nested in another about
    26,000, and at 96 levels the suite's test host overflowed its stack in CI. So the functions on each cycle of the
    recursion hold the recursion and little else, and what they build is in functions they call beside it. Measured
    from the `sub rsp` of each function in CI's Debug objects (`dumpbin /disasm`, run 50519853409), a level now
    costs 4,040 bytes in an expression, 4,704 in a struct, 2,104 in a block and 2,000 in a declarator's
    parentheses, so 96 levels take at most about 450 KiB; an `#if` expression's level costs about 3,800, which at
    256 levels did not fit and at 96 does. A function added to one of those cycles keeps to the same shape, and the
    suite's deepest tests are what notice when one does not. 96 is above C23's least limits for nested parentheses
    and structs, 63, and below its limit for nested blocks, 127. Meeting that one would mean a parser and a
    generator that do not recurse.
19. A program's arguments reach it as one counted array of bytes. That is the shape of `NcProgramRun`, which the
    owner has not seen.
20. `ncc` names a file by its path as written, made lexically normal by the front itself and kept in the narrow
    character set that the command line and `fopen_s` use. An include directory, and a header found in one, must
    have a name in ASCII: listing a directory goes through `<filesystem>`, whose conversions between the narrow and
    the wide character set throw when a character has no counterpart, and nothing here throws (ADR-002).

## What this forecloses

- **An app's C anywhere but `Apps/`.** A `.c` file in a C++ project is still an R7 finding.
- **MSVC compiling an app.** An app's project hands its sources to ncc (ADR-027).
- **A solution build of apps.** How the solution builds an app with ncc (AGENTS.md §3) was open here, and is
  settled by ADR-027.
- **`NccCore` reaching the runtime's code.** What the compiler and the runtime share is `PCode`, and the suite
  that runs both.
