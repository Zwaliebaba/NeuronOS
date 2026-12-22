# ADR-014 — `end` takes its status from a slot

**Status:** accepted by the owner, 2026-12-19: that `end` keeps its number and takes a slot rather
than a constant, that it reports the slot's low 32 bits, and that the version of P-code does not
change. The rest follows from those and was confirmed by the owner, as written, on 2026-12-22.

## Context

`end`, instruction 80, ended the instance in good order and reported the 32-bit constant written in
it. C's `exit` takes its status at run time, so ncc could only reach `end` with a status it could
not work out by branching to one of 256 `end`s, one for each value of the status modulo 256
([ADR-012](ADR-012-ncc-stage-one.md), its point 12). That is 768 instructions where three would do —
the mask, the `and32` and one `end` — in every function that calls `exit` with such a status. The
owner kept the chain for stage 1 and asked for a change to P-code that removes it.

## Decision

- **`end` is `end a`**: instruction 80 in the form with three fields. It ends the instance in good
  order and reports the low 32 bits of slot `a`, as C's `exit` does. Fields `b` and `c` are unused,
  so the verifier holds them to zero, as it does every unused field.
- **It reports 32 bits, the upper half ignored**, as every instruction that reads 32 bits of a slot
  ignores it. A status is still the app's own number, which NeuronCore does not read.
- **There is one way to end.** A constant status is written into a slot first, `const32 s0, 4`
  and then `end s0`. There is no second instruction for a constant: the cost is one instruction
  where a constant is wanted, against two instructions doing one act for good.
- **The version of P-code stays 1.** No component built for the old `end` exists outside this
  tree: none has shipped, none is stored, and every one in the tree's tests moves in the same
  change. Reading an old one by the new rule gives a defined answer, not a wrong one, because the
  old form kept `k` in the bits that are now `b` and `c`, and kept `a` zero. An old `end` with any
  status but 0 is refused by the verifier as an unused field that is not zero, and an old `end 0`
  reads as `end s0`, which every function has.
- **Bringing the status down to what a host can report is not P-code's business; it is the
  compiler's.** A process on Windows or on Linux reports 8 bits, and `end` reports 32. ncc
  reports every status modulo 256, as a process would (owner decision, 2026-12-19): one it can't
  work out through `and32` before `end`, and a constant one already reduced in its `const32`.
  Before, a constant reached `end` unreduced; only a direct call of the built-in `__nc_end` writes
  one, since `exit` passes its status on as a parameter, so no program's status changed. `stop`'s
  number is not reduced.
- **The text form follows the table**: `end s4`. The assembler refuses `end 4` as an operand of
  the wrong kind.

## What changed with it

The row in `PCode/Instruction.cpp` and in the instruction table of
[Components.md](../Components.md#the-instructions); the interpreter, which reads the slot; ncc,
which no longer writes the chain; ADR-012's account of `exit`, which says what it writes now; and
the tests that wrote `end` with a constant, in PCodeTests, RuntimeTests and AssemblerTests. Two tests
are new: that `end` reports the low half of a slot, whether it was written by `const64` or came in as
a parameter; and that ncc reports `__nc_end(300)` as 44. The assembler's test of operands of the
wrong kind now refuses `end 4`. One count
of steps grew by one, for the `const32` that now comes before an `end`.

## What this forecloses

- **An `end` with a constant.** Any later wish for one is a second instruction, and a new version
  of P-code.
- **A status wider than 32 bits.** `end` reports what C's `exit` can pass.
- **Telling an old component from a new one by what it holds.** Nothing in a component says which
  `end` it was written for. Any component built before this change is to be built again.
