# ADR-028 — Several errors from one compile

**Status:** accepted by the owner, 2026-12-21, as written. The owner chose that a compile reports
several errors in the form MSBuild reads, that the parser goes on from the next statement, and that
it stops at 20 errors, as clang does, and then accepted the rest. Warnings, which the owner settled
in the same answers, are [ADR-029](ADR-029-what-ncc-warns-of.md).

## Context

Until now ncc stopped at its first error ([Compiler.md](../Compiler.md#what-simple-means), *It
stops at the first error*), and put "more than one error from a compile" among what is deferred.
Since ADR-027 an app is built in the solution, so ncc's errors are what a developer sees in Visual
Studio's error list, through MSBuild's log of the `Exec` that runs it. Two things fell short there.
One error per build means one round trip per mistake. And the front printed `file(line,column):
what`, which MSBuild does not take for an error: it wants `error` and, by convention, a code, and it
reads the file relative to the project's directory, which is not where ncc runs.

The rules the answer has to fit:

- **An error is a number and a place** ([ADR-002](ADR-002-errors-are-returned.md)). The core
  holds no text, and nothing throws.
- **Every ceiling is stated** (AGENTS.md R16): a list of errors is a list with a bound.
- **The core reads no path of the machine** (R13): only the front knows where a file is.
- **A build is the same bytes each time.** Nothing about errors may reach a component.

## Decision

**A compile returns every error it found, up to 20.** `Compile` returns a `CompileFailure`: the
errors in the order they were found, and whether it stopped at the limit. `COMPILE_ERRORS_MAX` is
20. The list keeps the first 20 and the compile stops at the 21st, so "stopped" means that there was
at least one more. The same error at the same place twice in a row is kept once.

**Each translation unit is read to its end.** The preprocessor still stops at its first error, which
ends that unit, and the next unit is read. The parser goes on, at three levels:

- **A block item**: a statement or a declaration in a block. The rest of it is skipped, and the next
  item is read.
- **A member** of a struct or a union. The struct is completed with the members that were read, so
  that its uses are not errors of their own.
- **An external declaration**, a function definition with its body included.

What is skipped is found by reading the failed item again from where it began, counting brackets
from a place where none was open. It ends at the first of these at or after the last token the
parser took:

- a `;` outside every brace, unless it stands in the parentheses of a `for` (a `(` or a `[` still
  open is one a `)` or a `]` is missing from);
- the `}` that closes a body, with a `;` straight after it. A body is a `{` after a `)` or a `]`,
  after `else`, or one that is the whole item. A `{` after `=`, a tag or `do` begins an initializer,
  a struct or a `do` statement, which go on after its `}`; and an `else` after a body is passed over;
- for a block item or a member, the `}` of the block it stands in, which is left for the block.

A `[` still open when a `{` comes is one a `]` is missing from, and is closed by it. Inside
parentheses a `{` counts only after a `)`, as a compound literal's does. A `}` that closes nothing
the item opened, on the line of the token before it, is a stray one and is passed over when it
stands inside parentheses or has more of the statement after it on that line (`PrintFloa } t(x);`);
any other is taken for the block's own. An item that failed at its first
token, took none, and begins with a keyword or a punctuator skips that one token: a stray `else` or
`)` is one error, and what follows it is read.

**What the failed item pushed is put back.** The parser's scopes, the switches, loops and pending
array sizes of the function being read, and the rest of its state are as they were where the item
began.

**One mistake is one error.** A name that a failed declaration would have declared is *poisoned* in
its scope, and a use of a poisoned name ends its statement with `FollowsAnError`, which is never
reported. A declaration is what began as one, or an item whose first word is an undeclared or
poisoned name followed by a name or a `*`: a declaration of a type that is not known. Its names are
the words outside every bracket and every initializer that a declarator could end at. A run of
statements at file scope, which is what a `}` that closed a function early leaves behind, is one
error. A function whose body had an error is not asked for the labels its `goto`s name, and a unit
with an error is not checked at its end for tentative definitions of an incomplete type.

**What comes after reading runs only when reading found no error, and stops at its first.**
Joining the units, laying them out, the protocol check and generating work on a whole program. A
program with an error in it is not one, and what they would report about it would mostly be the
error again.

**An error's number is its code.** Each `CompileFault` has a fixed value, a hundred to each group:
the source set 1xx, reading tokens 2xx, directives 3xx, macros 4xx, tokens as C 5xx,
declarations 6xx, expressions and statements 7xx, joining 8xx, interfaces 9xx, built-in functions
10xx, what this stage does not build 11xx, and ceilings 12xx. A new fault takes the next number of
its group, and a code once shown keeps its meaning.

**The front prints MSBuild's form.** Each error is one line on stderr:
`C:\path\Apps\Hello\Hello.c(5,3): error NCE0701: a name nothing declares`, or
`ncc : error NCE0101: …` for one that belongs to no file. The path is absolute: the front joins the
directory it runs in to the name it read the file by, so that Visual Studio finds the file whichever
directory it reads a relative name from. A name outside ASCII stays as it was given. After the 20th
error it says `ncc: stopped after 20 errors`, a line MSBuild does not take for one more error. The
core is unchanged by this: it holds numbers and places, and the path is the front's.

## Consequences

- `Compile` returns `std::expected<CompileOutput, CompileFailure>`, and `Parse` adds to an
  `ErrorList` and returns nothing. A caller that wants one error takes `First()`.
- The parser's existing tests are unchanged: the first error a text reports is the one it reported
  before.
- Recovery is a heuristic. A badly damaged source still gives errors that follow from the first;
  the limit bounds how many.
- `CompileFault`'s values are now part of what a developer sees, so they don't move.

## What it forecloses

- **Recovery inside the preprocessor.** A directive with an error ends its unit. Going on from the
  next line is possible later without changing anything decided here.
- **Errors from the later phases past the first.** They would need a program that is whole despite
  an error, which C can't promise.
- **A limit the build chooses.** 20 is a constant, as clang's default is, and the front takes no
  option for it.

## How it was checked

- `NccCoreTests`, built with g++ on Linux under AddressSanitizer and UndefinedBehaviorSanitizer by
  the session's harness: 749 tests, none failing, of which 24 are `ErrorRecoveryTests`. They hold
  the list, each level of recovery and each skipping rule, poisoning, the limit at 20 and 21, and
  that the phases after reading run only without an error. The 725 tests from before are unchanged.
- The ncc front, built the same way on Linux, was run on 2,000 sources made by damaging the
  compiler tests, Hello and part of Libc at random (one to six cuts, insertions or copies each):
  every run ended with status 0 or 2, none hung, and neither sanitizer reported anything. 20 of the
  2,000 reached the limit.
- 800 sources with one token inserted into a line of code: 652 gave one error and 7 reached the
  limit. Each of the 7 was an error inside a macro's replacement list, which is reported where the
  macro is used, once for each use, as clang reports it. Those figures are after the skipping rules
  above. Before the rules on `[`, stray `}` and statements at file scope, 10 reached the limit, most
  of them through a `}` that closed a function early.
- clang-tidy at `CLANG_TIDY_VERSION`, on Linux, over the files this changes: nothing found.
- MSVC and Windows: CI only.
