# ADR-005 — The text form as the assembler reads it

**Status:** in force in the code. Where the tests' text lives was decided by the owner on
2026-12-19, and so were the points marked *(owner)*, which answer the independent review. The
rest was settled while writing the assembler and its printer, and was confirmed by the owner, as
written, on 2026-12-22.

## Context

[Components.md](../Components.md#the-text-form) drafted P-code's text form before there was an
assembler. It also promises two things of the tool: that it can write a component the verifier
refuses, one for every rule, and that it prints any component back as text which assembles to
the same bytes. Writing the assembler and holding it to both promises turned up cases the draft
did not reach.

## Decision

**Where a test's text lives** *(owner)*. A test of the verifier or the interpreter that is
written in the text form holds it as text in its own source, and assembles it when the test runs,
by calling the assembler's core. Nothing is assembled when the solution is built, there are no
`.pasm` files beside the tests, and no build step runs `Pasm`. `RuntimeTests` references
`Assembler` for this ([ADR-001](ADR-001-the-first-projects.md)).

**What was added to the draft.** Each is in Components.md now.

- **`.constant n`** writes one entry of the constants section as it is. It was added because the
  verifier accepted a constants section with an entry nothing uses, with one number twice, or in
  another order than the order of first use, which `=` writes none of. *(owner)* The verifier
  now refuses all three ([ADR-004](ADR-004-what-the-verifier-refuses.md)), so `=` writes every
  constants section it accepts, and `.constant` stays only to write one it refuses, as
  `.header` and `.word` do. The printer still prints a section that `=` would not have written
  as `.constant` lines, so that such bytes print at all.
- **`.protocol never`** says that a call is allowed in no state. A protocol left out means
  allowed in every state, so there was no way to write this.
- **A handle's interface may be given by its place in the text**, counted from 0, and `calli`
  may be given its number in place of `Interface.Operation`. One interface may be listed twice
  under one name — the design lets a component import the same interface more than once — and
  then the name does not say which is meant.
- **`.header` names its fields** `mark`, `version`, `zero`, `memory`, `readonly`, `callarea`,
  `frames`, `interface`, `exports`, `functions`, `instructions`, `constants` and `image`.
- **`.memory`, `.frames` and `.callarea` left out mean zero.** `.version` alone is a whole text.
- **A label may stand on the line of what it labels**, as the draft's own example writes it.
- **A number may be written wherever a name stands for one**: a function in `call` and
  `.export`, a jump's target, an entry of the constants section, and *(owner)* the eight bytes
  of `.address`, which first took a name only. That is what lets a text name a function, an
  instruction or an entry that is not there.
- *(owner)* **A handle whose interface is written as the name or the place of the interface it
  stands in means `self`**, and gives the same bytes. It was first refused as an interface
  that names itself, which left one thing with a spelling the assembler would not read.

**What a text may not say.** The assembler refuses a text it can't read, a name nothing has or
that two things have, a number that does not fit its field, and interfaces that pass handles of
each other in a circle, for which no hashes exist. It refuses nothing because the verifier would:
those are the verifier's rules, and a test needs a component that breaks each.

*(owner)* Two things it read at first, it now refuses, since neither is a way to write a
component that some other line does not write better:

- **A floating-point number where bits are not what is wanted.** `1.5f` is 32 bits and fit any
  `k`, and `0.0` fit any field at all, so `ld8u s1, s2, 0.0` assembled. A floating-point number
  is taken as `const32`'s `k`, after `=`, in `.constant`, and in `.f32` and `.f64`, and nowhere
  else. `const64` is not among them: it widens `k` as a signed number, which is not what the
  bits of a binary32 number mean. That last reading narrowed the owner's answer, and the owner
  confirmed it.
- **`.export` in an interface that is not exported.** It wrote an entry of the exports section
  that belonged to no operation the verifier counts. A component with exports that are not one
  for each operation is still written, with two `.export` lines for one operation or none, or
  with `.header exports`.

**Names.** Functions and data labels share one set of names, since either may stand where a
number does. A label of a function belongs to that function. No name is written like a slot.

**Ceilings.** A text of more than 16 MiB and a component of more than 64 MiB are refused
(AGENTS.md R16), and the memory image is not written out before its size is known to fit. They
are named constants in `Tools/Assembler/Assembler.h`, chosen as far above anything a test or an app
needs, not measured. Two more came from the independent review, which found a text of 16 MiB
that made the assembler hold over a gigabyte. A line has at most 2²⁰ tokens: a value of 65,535
runs is written on one line, at up to eight tokens a run, and a token in memory is many times
its size in the text. And what the protocols of all interfaces come to, three bytes for each
operation in each state, is held against the component's ceiling before any of it is built,
since a short line for an operation stands for up to 255 states. Measured on the review's
inputs, with clang at `-O2` on Linux: 943 MB, 1.27 GB and 1.6 GB before, and 103, 89 and 112 MiB
after, most of which is the text itself.

**The tool's files.** `Pasm` removes what it wrote when a write fails, so that half a file
is not left for a later step to find; it ends with 1 when the console does not take what it
prints; and it refuses to write to the path it read from. Two spellings of one path are not told
apart. The review found all three.

**The printer.** It refuses bytes that have no text form and prints everything else, including a
component the verifier refuses where it can: a word that is no instruction as `.word`, and a
jump, a call or an export that names nothing as its number. For a component the verifier
accepts, what it prints assembles to the same bytes. *(owner)* That holds for a component whose
text is within the assembler's 16 MiB: a larger one is not printed at all, and Components.md
now says so. A component's text is as a rule longer than its bytes, so the ceiling on text is the
one a large component meets first. An operation is printed by
its name wherever its interface's name says which interface is meant; the printer no longer
asks whether the operation's own name does, since a description in which two operations share
one is not read ([ADR-004](ADR-004-what-the-verifier-refuses.md)). `Pasm print` assembles
what it printed and says so when the bytes differ. The printer reads bytes from anywhere, so it is a parser in
the sense of AGENTS.md §3 and has a fuzz target, `Fuzz/PrinterFuzz`
([ADR-022](ADR-022-fuzzing-the-component-reader.md)): any bytes end in text or in a fault, and what is
printed from a component that verifies assembles to the same bytes.

## What this forecloses

- **A text is not a build input.** A test can't share a `.pasm` file with another tool, and a
  change to the assembler is seen by the tests when they run, not when they are built.
- **A text that loads a constant by its index ahead of the entries before it**, or holds a
  number nothing loads, assembles to a component the verifier refuses. Data that ends in zeros
  is written without them, so the memory image of a text can be shorter than its data
  ([ADR-010](ADR-010-one-writer-of-a-component.md)).
- **A data label and a function can't have the same name**, and a name can't be `s` and digits.
- **The printer does not print floating-point numbers or text**: a constant is its bits in
  hexadecimal and the memory image is its bytes, because nothing in a component says which
  bytes were which.
