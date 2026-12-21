# ADR-029 — What ncc warns of

**Status:** accepted by the owner, 2026-12-21, as written. The owner chose the four warnings, that a
warning does not fail a build on a developer's machine, and that the app's library raises none of
them, held by a test, so that CI, which builds with `/warnaserror`, fails on one, and then accepted
the rest.

## Context

Until now ncc reported errors and nothing else ([Compiler.md](../Compiler.md#deferred) put
warnings among what is deferred). A C compiler that says nothing about what C allows and is often
a mistake leaves the developer to find each one at run time, and on P-code that is an instance that
stops or prints the wrong number. Since ADR-027 an app is built in the solution, and since ADR-028
ncc prints in the form MSBuild reads, so a warning reaches Visual Studio's error list as one.

The rules the answer has to fit:

- **The same sources give the same component.** A warning may not change a byte of it.
- **Every ceiling is stated** (AGENTS.md R16): a list of warnings is a list with a bound.
- **A warning is a number and a place**, as an error is ([ADR-002](ADR-002-errors-are-returned.md),
  ADR-028). The core holds no text.
- **CI builds with `/warnaserror`.** MSBuild's `Exec` logs a line in its form as a warning, and CI
  turns that into an error. A warning in what every app is built with fails every build there.

## Decision

**There are four warnings, of four kinds.** Each has a fixed number, a hundred to a kind as the
faults have, shown as `NCW` and four digits:

| Code | What | Silenced by |
|---|---|---|
| NCW0101 | a local nothing uses | `[[maybe_unused]]`, or a use: `(void)x;` |
| NCW0102 | a parameter of a definition nothing uses | `[[maybe_unused]]`, leaving it unnamed, or `(void)x;` |
| NCW0201 | an implicit conversion that may change a value | a cast |
| NCW0301 | a `case` or `default` the statement before it falls into | `[[fallthrough]];` |
| NCW0401 | a comparison that converts a signed value to unsigned | a cast |

**A local or a parameter nothing uses.** An object without linkage, a `static` one in a block
included, is used when its name appears in an expression: assigned to, its address taken, under
`sizeof`, or cast to `void`. A name that is only stored to is used; there is no "set but not used".
An object at file scope, which may be used by another unit or not at all, is not warned of. A
function whose body had an error is not looked at, because what the error made the parser skip
may be the use.

**A conversion that may change a value.** It is judged where C converts *as if by assignment*: an
assignment, an initializer, an argument and a `return`. What is warned of:

- an integer into an integer type that does not hold every value it can have: a narrower one, a
  signed one into an unsigned one, or an unsigned one into a signed one of the same width;
- a floating value into an integer type;
- a floating value into a narrower floating type.

What the value can be is judged as clang judges it, so that a narrowing that can't lose anything is
not one: a constant by its value; a comparison, `!`, `&&` and `||` by 0 or 1; a conditional by both
its arms; `x & y` by an operand that is not negative, so a mask the target holds is enough; and a
conversion that keeps every value by what it converts. `_Bool` on either side is not warned of. An
integer into a floating type is warned of only when it is a constant that does not come back the
same: `double d = i;` is exact for an `int`, and warning of `long long` would warn of every use of
one as a count. The conversions inside an expression, of the operands of `+` and `*` and of a
compound assignment, are not judged.

**A `case` the statement before it falls into.** Among the statements of a `switch`'s body, a `case`
or `default` label is warned of when the statement before it may complete normally. One may not when
it is a `break`, `continue`, `return` or `goto`, a call of a function declared `[[noreturn]]` or
`_Noreturn`, an `if` with an `else` neither of whose branches completes, a block whose last
statement does not, or `[[fallthrough]];`. Anything else may, a loop included, which makes the
judgement cautious: a `while (1)` with no `break` before a label is warned of. `case 1: case 2:`, a
label straight after another, is not warned of, and a body with an error is not looked at.

**A comparison that converts a signed value to unsigned.** A relational or equality operator whose
operands are both integers, neither `_Bool`, whose common type is unsigned, and one of which is
signed and not a constant that is not negative.

**A warning changes nothing but what is printed.** The compile goes on, the component is the same
byte for byte, and `ncc` returns the status it would without it: 0 when it wrote a component. A
compile that fails returns its warnings beside its errors. A compile keeps at most
`COMPILE_WARNINGS_MAX`, 1,000; past it the compile goes on, reports no more, and says so with
`ncc: stopped reporting warnings after 1000`.

**The front prints a warning as it prints an error.** `C:\path\Apps\Hello\Hello.c(5,3): warning
NCW0201: an implicit conversion that may change the value`, with the path made absolute as
ADR-028's are. Errors and warnings are printed together, in the order of their places.

**What every app is built with raises none.** `Apps/Libc` and `Apps/Hello` compile with no warning,
and `WarningTests` holds them to it. So a developer's build of an app shows only the app's own
warnings, and CI fails on a warning in the library before any app meets it. The compiler tests are
not held to this: several are about what a conversion or a `switch` does when it loses a value or
falls through, on purpose.

## Consequences

- `CompileOutput` and `CompileFailure` carry `warnings` and `warningsTruncated`, and `Parse` adds
  to a `WarningList`. The parser marks what it needs on the tree: a declaration's `isUsed`,
  `isMaybeUnused` and `isNoreturn`, and a null statement's `isFallthrough`.
- A warning in a change to `Apps/Libc` fails `NccCoreTests` and CI's build of the apps. The fix is
  a cast or an attribute in the library, or a narrower rule here if the warning is wrong.
- On a developer's machine a warning in an app's own code leaves the build green. On CI it does
  not, so an app that is built in CI is kept clean by CI.

## What it forecloses

- **Choosing warnings.** There is no `-W` option, no `#pragma` and no attribute but the two the
  standard gives that silence one. A warning is on, or it is not one of ncc's.
- **A warning as an error on a developer's machine.** The owner chose reported only. CI's
  `/warnaserror` is MSBuild's, not ncc's, and ncc takes no option for it.
- **Other warnings, for now.** A macro defined and never used, a `static` function nothing calls
  and a local read before it is set are not warned of. Each would be a kind with numbers of its own,
  added later without changing those here.

## How it was checked

- `NccCoreTests`, built with g++ on Linux under AddressSanitizer and UndefinedBehaviorSanitizer by
  the session's harness: 761 tests, none failing, of which 12 are `WarningTests`. They hold each
  warning and what silences it, the list and its limit, that a warning leaves the program as it
  would be, and that Libc and Hello raise none. A wrong expectation put into one of them made it
  fail.
- Libc first raised 7 conversion warnings: 6 were conditionals whose arms the target holds (two
  characters into a `char`, 1 and 0 into a `uint64_t`), and 1 a comparison returned as `unsigned
  long long`. Judging a conditional by its arms and a comparison as 0 or 1, as clang does, removed
  all 7; nothing in Libc was changed.
- The ncc front, built the same way, on each of the 53 compiler tests with Libc: 26 warnings, in 4
  of them. All are on purpose: 21 conversions that lose a value and 3 signed comparisons in
  `BitPrecise.c`, `BitUtilities.c` and `UnsignedAndWideArithmetic.c`, and the 2 fallthroughs
  `FunctionPointersSwitchGotoAndEnums.c` prints the effect of.
- clang-tidy at `CLANG_TIDY_VERSION`, on Linux, over the files this changes: nothing found.
- MSVC, Windows and MSBuild's reading of the warning lines: CI only.
